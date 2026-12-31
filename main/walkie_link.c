#include "walkie_link.h"

#include "radio_prep.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"
#include <errno.h>
#include <string.h>
#include <stddef.h>

#define TAG "walkie_link"

#define WALKIE_SSID          "WALKIE-HOST"
#define WALKIE_CHANNEL       6
#define WALKIE_HOST_ADDR     "192.168.4.1"
#define WALKIE_TCP_PORT      3333
#define WALKIE_RX_TIMEOUT_MS 200

#define BIT_CONNECTED      (1u << 0)
#define BIT_DISCONNECTED   (1u << 1)

static QueueHandle_t s_q;
static SemaphoreHandle_t s_tx_mutex;
static EventGroupHandle_t s_ev;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static TaskHandle_t s_task;

static volatile bool s_running;
static walkie_role_t s_role;
static int s_socket = -1;
static int s_listen_fd = -1;
static walkie_parser_t s_parser;

static void post_event(const walkie_link_event_t *ev)
{
    if (s_q != NULL) {
        xQueueSend(s_q, ev, 0);
    }
}

static void post_simple(uint8_t kind)
{
    walkie_link_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = kind;
    post_event(&ev);
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_AP_START:
            ESP_LOGI(TAG, "host hotspot up: %s", WALKIE_SSID);
            break;
        case WIFI_EVENT_STA_DISCONNECTED:
            ESP_LOGW(TAG, "guest disconnected, retrying");
            xEventGroupClearBits(s_ev, BIT_CONNECTED);
            xEventGroupSetBits(s_ev, BIT_DISCONNECTED);
            if (s_running) {
                esp_wifi_connect();
            }
            break;
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_ev, BIT_CONNECTED);
    }
}

static void close_socket(int *fd)
{
    if (fd != NULL && *fd >= 0) {
        lwip_close(*fd);
        *fd = -1;
    }
}

static void link_shutdown(void)
{
    s_running = false;
    close_socket(&s_socket);
    close_socket(&s_listen_fd);
    esp_wifi_stop();
    esp_wifi_disconnect();
}

// 把解析出的报文翻译成队列事件。
static void dispatch_frame(uint8_t type, const uint8_t *payload, uint16_t len)
{
    walkie_link_event_t ev;
    memset(&ev, 0, sizeof(ev));

    switch (type) {
    case WALKIE_MSG_HELLO:
        ev.kind = LINK_EV_PEER_HELLO;
        ev.peer_role = (len >= 1) ? payload[0] : WALKIE_ROLE_GUEST;
        break;
    case WALKIE_MSG_AUDIO:
        ev.kind = LINK_EV_AUDIO;
        ev.audio_len = len;
        for (uint16_t i = 0; i < len; i++) ev.audio[i] = payload[i];
        break;
    case WALKIE_MSG_LEAVE:
        ev.kind = LINK_EV_LEAVE;
        break;
    default:
        return;
    }
    post_event(&ev);
}

static void recv_loop(int fd)
{
    uint8_t buf[WALKIE_PROTO_FRAME_MAX];
    while (s_running) {
        int n = lwip_recv(fd, buf, sizeof(buf), 0);
        if (n == 0) {
            break; // 对方正常关闭连接
        }
        if (n < 0) {
            // 收超时只是这一小段时间没数据,不等于断线;真正的错误才退出。
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            break;
        }
        for (int i = 0; i < n; i++) {
            uint8_t type;
            uint8_t payload[WALKIE_PROTO_PAYLOAD_MAX];
            uint16_t plen = 0;
            if (walkie_parser_feed(&s_parser, buf[i], &type, payload, &plen)) {
                dispatch_frame(type, payload, plen);
            }
        }
    }
}

static void link_task(void *arg)
{
    (void)arg;

    if (s_role == WALKIE_ROLE_HOST) {
        s_listen_fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
        if (s_listen_fd < 0) goto fail;

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(WALKIE_TCP_PORT);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

        int one = 1;
        lwip_setsockopt(s_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (lwip_bind(s_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            goto fail;
        }
        if (lwip_listen(s_listen_fd, 1) < 0) {
            goto fail;
        }
        post_simple(LINK_EV_UP);

        while (s_running) {
            struct sockaddr_in peer;
            socklen_t peer_len = sizeof(peer);
            int fd = lwip_accept(s_listen_fd, (struct sockaddr *)&peer, &peer_len);
            if (fd < 0) break;
            close_socket(&s_socket);
            s_socket = fd;

            struct timeval tv;
            tv.tv_sec = WALKIE_RX_TIMEOUT_MS / 1000;
            tv.tv_usec = (WALKIE_RX_TIMEOUT_MS % 1000) * 1000;
            lwip_setsockopt(s_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

            walkie_parser_init(&s_parser);
            post_simple(LINK_EV_UP);
            recv_loop(s_socket);
            close_socket(&s_socket);
            post_simple(LINK_EV_LOST);
        }
    } else {
        // 等拿到 IP 后再拨号。
        xEventGroupWaitBits(s_ev, BIT_CONNECTED, pdFALSE, pdTRUE,
                            pdMS_TO_TICKS(10000));
        while (s_running) {
            s_socket = lwip_socket(AF_INET, SOCK_STREAM, 0);
            if (s_socket < 0) {
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
            struct sockaddr_in addr;
            memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_port = htons(WALKIE_TCP_PORT);
            inet_pton(AF_INET, WALKIE_HOST_ADDR, &addr.sin_addr);

            if (lwip_connect(s_socket, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
                close_socket(&s_socket);
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }
            struct timeval tv;
            tv.tv_sec = WALKIE_RX_TIMEOUT_MS / 1000;
            tv.tv_usec = (WALKIE_RX_TIMEOUT_MS % 1000) * 1000;
            lwip_setsockopt(s_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

            walkie_parser_init(&s_parser);
            post_simple(LINK_EV_UP);
            recv_loop(s_socket);
            close_socket(&s_socket);
            post_simple(LINK_EV_LOST);
            vTaskDelay(pdMS_TO_TICKS(300));
        }
    }

fail:
    link_shutdown();
    vTaskDelete(NULL);
}

esp_err_t walkie_link_start(uint8_t role)
{
    if (s_running) return ESP_ERR_INVALID_STATE;

    s_role = (role == WALKIE_ROLE_GUEST) ? WALKIE_ROLE_GUEST : WALKIE_ROLE_HOST;
    s_q = xQueueCreate(4, sizeof(walkie_link_event_t));
    s_tx_mutex = xSemaphoreCreateMutex();
    s_ev = xEventGroupCreate();
    if (s_q == NULL || s_tx_mutex == NULL || s_ev == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(radio_nvs_prepare());
    ESP_ERROR_CHECK(radio_network_prepare());

    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               wifi_event_handler, NULL));

    if (s_role == WALKIE_ROLE_HOST) {
        wifi_config_t wc = {0};
        wc.ap.ssid_len = (uint8_t)strlen(WALKIE_SSID);
        wc.ap.channel = WALKIE_CHANNEL;
        wc.ap.authmode = WIFI_AUTH_OPEN;
        wc.ap.max_connection = 1;
        memcpy(wc.ap.ssid, WALKIE_SSID, strlen(WALKIE_SSID));
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wc));
    } else {
        wifi_config_t wc = {0};
        memcpy(wc.sta.ssid, WALKIE_SSID, strlen(WALKIE_SSID));
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    if (s_role == WALKIE_ROLE_GUEST) {
        ESP_ERROR_CHECK(esp_wifi_connect());
    }

    s_running = true;
    walkie_parser_init(&s_parser);
    xTaskCreate(link_task, "walkie_link", 6144, NULL, 5, &s_task);
    return ESP_OK;
}

esp_err_t walkie_link_stop(void)
{
    if (!s_running) return ESP_OK;
    s_running = false;
    link_shutdown();
    if (s_task != NULL) {
        vTaskDelete(s_task);
        s_task = NULL;
    }
    if (s_q != NULL) {
        vQueueDelete(s_q);
        s_q = NULL;
    }
    if (s_tx_mutex != NULL) {
        vSemaphoreDelete(s_tx_mutex);
        s_tx_mutex = NULL;
    }
    if (s_ev != NULL) {
        vEventGroupDelete(s_ev);
        s_ev = NULL;
    }
    return ESP_OK;
}

bool walkie_link_next_event(walkie_link_event_t *out)
{
    if (out == NULL || s_q == NULL) return false;
    return xQueueReceive(s_q, out, 0) == pdTRUE;
}

static void send_frame(uint8_t type, const uint8_t *payload, uint16_t len)
{
    if (!s_running || s_socket < 0 || s_tx_mutex == NULL) return;
    uint8_t frame[WALKIE_PROTO_FRAME_MAX];
    uint16_t flen = walkie_proto_encode(type, payload, len, frame);
    if (flen == 0) return;

    xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
    uint16_t sent = 0;
    while (sent < flen && s_running) {
        int n = lwip_send(s_socket, frame + sent, flen - sent, 0);
        if (n <= 0) break;
        sent += (uint16_t)n;
    }
    xSemaphoreGive(s_tx_mutex);
}

void walkie_link_send_hello(uint8_t role)
{
    send_frame(WALKIE_MSG_HELLO, &role, 1);
}

void walkie_link_send_audio(const uint8_t *pcm, uint16_t len)
{
    if (len > WALKIE_PROTO_PAYLOAD_MAX) len = WALKIE_PROTO_PAYLOAD_MAX;
    send_frame(WALKIE_MSG_AUDIO, pcm, len);
}

void walkie_link_send_leave(void)
{
    send_frame(WALKIE_MSG_LEAVE, NULL, 0);
}
