#include "walkie_app.h"

#include "walkie_link.h"
#include "bsp_audio.h"
#include "bsp_display.h"
#include "bsp_battery.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>

#define TAG "walkie_app"

#define SAMPLE_RATE 16000
#define VOLUME_PERCENT 80

typedef enum {
    APP_MENU = 0,
    APP_WAIT,
    APP_CONNECTED,
} app_state_t;

typedef enum {
    AUDIO_IDLE = 0,
    AUDIO_TX,
    AUDIO_RX,
} audio_mode_t;

typedef struct {
    bsp_btn_t btn;
    bsp_btn_ev_t ev;
} input_event_t;

static QueueHandle_t s_input_q;
static QueueHandle_t s_rx_q;
static TaskHandle_t s_audio_task;

static app_state_t s_state;
static walkie_role_t s_role;
static uint8_t s_menu_sel;
static volatile uint8_t s_audio_mode = AUDIO_IDLE;

static lv_obj_t *s_bat;
static lv_obj_t *s_status;
static lv_obj_t *s_hint;

static int16_t s_tx_buf[WALKIE_AUDIO_SAMPLES];

static void refresh_battery(void)
{
    if (s_bat == NULL) return;
    int soc = bsp_battery_soc();
    char buf[16];
    if (soc < 0) {
        snprintf(buf, sizeof(buf), "--");
    } else {
        snprintf(buf, sizeof(buf), "%d%%", soc);
    }
    lv_label_set_text(s_bat, buf);
}

static lv_obj_t *make_label(lv_obj_t *scr, int32_t x, int32_t y, int32_t w,
                            int32_t h, lv_color_t color, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(scr);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, align, 0);
    return l;
}

static void set_status(const char *text)
{
    if (s_status == NULL) return;
    lv_label_set_text(s_status, text);
}

static void show_menu(uint8_t sel)
{
    if (!bsp_lvgl_lock(500)) return;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x12161f), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_bat = make_label(scr, 190, 6, 44, 18, lv_color_hex(0x8a94a3),
                        LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 30, lv_color_hex(0xf2f5f7),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    lv_color_t host = lv_color_hex(sel == 0 ? 0x4fd1c5 : 0x8a94a3);
    lv_obj_t *h = make_label(scr, 24, 110, 192, 32, host, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(h, "1  Host: open hotspot");

    lv_color_t guest = lv_color_hex(sel == 1 ? 0x4fd1c5 : 0x8a94a3);
    lv_obj_t *g = make_label(scr, 24, 160, 192, 32, guest, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(g, "2  Guest: join host");

    s_hint = make_label(scr, 0, 272, 240, 20, lv_color_hex(0x8a94a3),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "Up/Down select, OK confirm");

    lv_screen_load(scr);
    bsp_lvgl_unlock();
}

static void show_wait(const char *text)
{
    if (!bsp_lvgl_lock(500)) return;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x12161f), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_bat = make_label(scr, 190, 6, 44, 18, lv_color_hex(0x8a94a3),
                       LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 30, lv_color_hex(0xf2f5f7),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    s_status = make_label(scr, 12, 150, 216, 30, lv_color_hex(0xffb020),
                          LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_status, text);

    s_hint = make_label(scr, 0, 272, 240, 20, lv_color_hex(0x8a94a3),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "Long OK: back to menu");

    lv_screen_load(scr);
    bsp_lvgl_unlock();
}

static void show_call(void)
{
    if (!bsp_lvgl_lock(500)) return;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x12161f), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_bat = make_label(scr, 190, 6, 44, 18, lv_color_hex(0x8a94a3),
                       LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 24, lv_color_hex(0xf2f5f7),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    s_status = make_label(scr, 0, 120, 240, 30, lv_color_hex(0x4fd1c5),
                           LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_status, "Listening");

    s_hint = make_label(scr, 0, 272, 240, 20, lv_color_hex(0x8a94a3),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "Hold OK to talk  /  Double OK to leave");

    lv_screen_load(scr);
    bsp_lvgl_unlock();
}

static void set_audio_mode(audio_mode_t mode)
{
    s_audio_mode = mode;
    if (mode != AUDIO_RX) {
        // 清空还没播放完的旧音频,避免切回听筒后放旧帧。
        walkie_link_event_t ev;
        while (xQueueReceive(s_rx_q, &ev, 0) == pdTRUE) { }
    }
}

static void back_to_menu(void)
{
    set_audio_mode(AUDIO_IDLE);
    walkie_link_stop();
    s_state = APP_MENU;
    show_menu(s_menu_sel);
}

static void start_link(void)
{
    esp_err_t err = walkie_link_start((uint8_t)s_role);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "link start failed: %s", esp_err_to_name(err));
        show_wait("Wi-Fi start failed, restart");
        s_state = APP_WAIT;
        return;
    }
    s_state = APP_WAIT;
    show_wait("Waiting for peer...");
}

// ---------- 链路事件 ----------

static void handle_link_event(const walkie_link_event_t *ev)
{
    switch (ev->kind) {
    case LINK_EV_UP:
        walkie_link_send_hello((uint8_t)s_role);
        break;
    case LINK_EV_PEER_HELLO:
        if (s_state == APP_WAIT) {
            s_state = APP_CONNECTED;
            set_audio_mode(AUDIO_RX);
            show_call();
        }
        break;
    case LINK_EV_AUDIO:
        if (s_state == APP_CONNECTED && s_audio_mode == AUDIO_RX) {
            walkie_link_event_t copy = *ev;
            if (xQueueSend(s_rx_q, &copy, 0) != pdTRUE) {
                // 播放跟不上就丢最旧的一帧,保延迟。
                walkie_link_event_t drop;
                xQueueReceive(s_rx_q, &drop, 0);
                xQueueSend(s_rx_q, &copy, 0);
            }
        }
        break;
    case LINK_EV_LEAVE:
    case LINK_EV_LOST:
        set_audio_mode(AUDIO_IDLE);
        s_state = APP_WAIT;
        show_wait("Connection lost");
        break;
    default:
        break;
    }
}

// ---------- 按键 ----------

static void handle_input(const input_event_t *in)
{
    if (s_state == APP_MENU) {
        if (in->ev == BSP_BTN_CLICK) {
            if (in->btn == BSP_BTN_UP) {
                s_menu_sel = 0;
                show_menu(s_menu_sel);
            } else if (in->btn == BSP_BTN_DOWN) {
                s_menu_sel = 1;
                show_menu(s_menu_sel);
            } else if (in->btn == BSP_BTN_OK) {
                s_role = (s_menu_sel == 0) ? WALKIE_ROLE_HOST : WALKIE_ROLE_GUEST;
                start_link();
            }
        }
        return;
    }

    if (s_state == APP_WAIT) {
        if (in->btn == BSP_BTN_OK && in->ev == BSP_BTN_LONG) {
            back_to_menu();
        }
        return;
    }

    // 联机状态:按住 OK 说话,松开听;双击 OK 离开。
    if (in->btn == BSP_BTN_OK) {
        if (in->ev == BSP_BTN_PRESS) {
            set_audio_mode(AUDIO_TX);
            if (bsp_lvgl_lock(250)) {
                set_status("Talking");
                bsp_lvgl_unlock();
            }
        } else if (in->ev == BSP_BTN_RELEASE) {
            set_audio_mode(AUDIO_RX);
            if (bsp_lvgl_lock(250)) {
                set_status("Listening");
                bsp_lvgl_unlock();
            }
        } else if (in->ev == BSP_BTN_DOUBLE) {
            walkie_link_send_leave();
            back_to_menu();
        }
    }
}

// ---------- 音频任务 ----------

static void audio_task(void *arg)
{
    (void)arg;
    walkie_link_event_t ev;

    while (true) {
        if (s_audio_mode == AUDIO_TX) {
            if (bsp_audio_read(s_tx_buf, sizeof(s_tx_buf)) == ESP_OK) {
                walkie_link_send_audio((const uint8_t *)s_tx_buf,
                                       sizeof(s_tx_buf));
            }
        } else if (s_audio_mode == AUDIO_RX) {
            if (xQueueReceive(s_rx_q, &ev, pdMS_TO_TICKS(20)) == pdTRUE) {
                bsp_audio_write(ev.audio, ev.audio_len);
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

static void app_task(void *arg)
{
    (void)arg;
    input_event_t in;
    walkie_link_event_t lev;

    while (true) {
        while (xQueueReceive(s_input_q, &in, 0) == pdTRUE) {
            handle_input(&in);
        }
        while (walkie_link_next_event(&lev)) {
            handle_link_event(&lev);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void walkie_app_start(void)
{
    s_state = APP_MENU;
    s_menu_sel = 0;
    s_role = WALKIE_ROLE_HOST;
    s_audio_mode = AUDIO_IDLE;

    if (bsp_audio_init() != ESP_OK) {
        ESP_LOGE(TAG, "audio init failed");
    } else {
        if (bsp_audio_set_format(SAMPLE_RATE, 16, 1) != ESP_OK) {
            ESP_LOGE(TAG, "audio format failed");
        } else {
            bsp_audio_set_volume(VOLUME_PERCENT);
        }
    }

    s_input_q = xQueueCreate(8, sizeof(input_event_t));
    s_rx_q = xQueueCreate(3, sizeof(walkie_link_event_t));
    if (s_input_q == NULL || s_rx_q == NULL) {
        ESP_LOGE(TAG, "queue alloc failed");
        return;
    }

    if (xTaskCreate(audio_task, "walkie_audio", 4096, NULL, 6, &s_audio_task) != pdPASS) {
        ESP_LOGE(TAG, "audio task create failed");
        return;
    }
    if (xTaskCreate(app_task, "walkie_app", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "app task create failed");
        return;
    }

    show_menu(s_menu_sel);
}

void walkie_app_enqueue_input(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    input_event_t in = { .btn = btn, .ev = ev };
    if (s_input_q != NULL) (void)xQueueSend(s_input_q, &in, 0);
}
