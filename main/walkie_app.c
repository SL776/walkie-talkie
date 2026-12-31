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

// 科幻 HUD 配色:深青黑底,青蓝描边,荧光绿选中,橙标题,红告警。
#define HUD_BG       0x070b0d
#define HUD_PANEL    0x10181a
#define HUD_LINE     0x23343a
#define HUD_CYAN     0x37e6ff
#define HUD_CYAN_DIM 0x2b5a63
#define HUD_GREEN    0xc9f22e
#define HUD_GREEN_DIM 0x667d55
#define HUD_ORANGE   0xff7a1a
#define HUD_RED      0xff3b30
#define HUD_AMBER    0xffb020
#define HUD_GRAY     0x708088

static lv_obj_t *s_bat;
static lv_obj_t *s_status;
static lv_obj_t *s_hint;
static lv_obj_t *s_opt[2];
static lv_obj_t *s_opt_text[2];
static lv_obj_t *s_opt_mark[2];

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

static lv_obj_t *make_rect(lv_obj_t *scr, int32_t x, int32_t y, int32_t w,
                           int32_t h, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *r = lv_obj_create(scr);
    lv_obj_set_pos(r, x, y);
    lv_obj_set_size(r, w, h);
    lv_obj_set_style_radius(r, 0, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(r, opa, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_style_shadow_width(r, 0, 0);
    return r;
}

static lv_obj_t *make_panel(lv_obj_t *scr, int32_t x, int32_t y, int32_t w,
                           int32_t h)
{
    lv_obj_t *p = lv_obj_create(scr);
    lv_obj_set_pos(p, x, y);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_radius(p, 4, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(HUD_LINE), 0);
    lv_obj_set_style_border_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(HUD_PANEL), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_40, 0);
    lv_obj_set_style_pad_all(p, 0, 0);
    lv_obj_set_style_shadow_width(p, 0, 0);
    return p;
}

// 屏幕四角框线:做一圈科幻 HUD 外框。
static void make_frame(lv_obj_t *scr)
{
    lv_obj_t *f = lv_obj_create(scr);
    lv_obj_set_pos(f, 4, 4);
    lv_obj_set_size(f, 232, 312);
    lv_obj_set_style_radius(f, 6, 0);
    lv_obj_set_style_border_width(f, 1, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(HUD_CYAN_DIM), 0);
    lv_obj_set_style_border_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(f, 0, 0);
    lv_obj_set_style_shadow_width(f, 0, 0);
}

// 选中卡片:亮绿描边 + 浅绿底 + 高亮字 + 右侧箭头;未选中:暗线 + 灰绿字。
static void style_option(uint8_t idx, bool selected)
{
    lv_obj_t *p = s_opt[idx];
    lv_obj_t *t = s_opt_text[idx];
    lv_obj_t *m = s_opt_mark[idx];
    if (p == NULL || t == NULL) return;

    if (selected) {
        lv_obj_set_style_border_width(p, 2, 0);
        lv_obj_set_style_border_color(p, lv_color_hex(HUD_GREEN), 0);
        lv_obj_set_style_bg_color(p, lv_color_hex(0x15220f), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_set_style_outline_width(p, 2, 0);
        lv_obj_set_style_outline_color(p, lv_color_hex(HUD_GREEN), 0);
        lv_obj_set_style_outline_opa(p, LV_OPA_50, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(HUD_GREEN), 0);
        if (m != NULL) {
            lv_label_set_text(m, ">");
            lv_obj_set_style_text_color(m, lv_color_hex(HUD_GREEN), 0);
        }
    } else {
        lv_obj_set_style_border_width(p, 1, 0);
        lv_obj_set_style_border_color(p, lv_color_hex(HUD_LINE), 0);
        lv_obj_set_style_bg_color(p, lv_color_hex(HUD_PANEL), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_40, 0);
        lv_obj_set_style_outline_width(p, 0, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(HUD_GREEN_DIM), 0);
        if (m != NULL) {
            lv_label_set_text(m, " ");
            lv_obj_set_style_text_color(m, lv_color_hex(HUD_GRAY), 0);
        }
    }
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
    lv_obj_set_style_bg_color(scr, lv_color_hex(HUD_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    make_frame(scr);

    lv_obj_t *head = make_label(scr, 16, 14, 120, 16, lv_color_hex(HUD_CYAN),
                                LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(head, "NERV COMM // 01");

    s_bat = make_label(scr, 186, 14, 48, 16, lv_color_hex(HUD_GRAY),
                        LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 30, lv_color_hex(HUD_ORANGE),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    make_rect(scr, 24, 72, 192, 1, HUD_CYAN_DIM, LV_OPA_COVER);

    lv_obj_t *sub = make_label(scr, 0, 80, 240, 16, lv_color_hex(HUD_GRAY),
                               LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(sub, "HALF-DUPLEX PTT LINK");

    s_opt[0] = make_panel(scr, 24, 112, 192, 56);
    lv_obj_t *no0 = lv_label_create(s_opt[0]);
    lv_obj_set_pos(no0, 12, 8);
    lv_obj_set_size(no0, 24, 16);
    lv_obj_set_style_text_color(no0, lv_color_hex(HUD_GRAY), 0);
    lv_label_set_text(no0, "01");
    s_opt_text[0] = lv_label_create(s_opt[0]);
    lv_obj_center(s_opt_text[0]);
    lv_label_set_text(s_opt_text[0], "HOST - OPEN HOTSPOT");
    s_opt_mark[0] = lv_label_create(s_opt[0]);
    lv_obj_set_pos(s_opt_mark[0], 166, 20);
    lv_obj_set_size(s_opt_mark[0], 20, 16);

    s_opt[1] = make_panel(scr, 24, 180, 192, 56);
    lv_obj_t *no1 = lv_label_create(s_opt[1]);
    lv_obj_set_pos(no1, 12, 8);
    lv_obj_set_size(no1, 24, 16);
    lv_obj_set_style_text_color(no1, lv_color_hex(HUD_GRAY), 0);
    lv_label_set_text(no1, "02");
    s_opt_text[1] = lv_label_create(s_opt[1]);
    lv_obj_center(s_opt_text[1]);
    lv_label_set_text(s_opt_text[1], "GUEST - JOIN HOST");
    s_opt_mark[1] = lv_label_create(s_opt[1]);
    lv_obj_set_pos(s_opt_mark[1], 166, 20);
    lv_obj_set_size(s_opt_mark[1], 20, 16);

    style_option(0, sel == 0);
    style_option(1, sel == 1);

    lv_obj_t *ch = make_label(scr, 16, 246, 90, 16, lv_color_hex(HUD_GRAY),
                              LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(ch, "CH-06");
    lv_obj_t *port = make_label(scr, 134, 246, 90, 16, lv_color_hex(HUD_GRAY),
                                LV_TEXT_ALIGN_RIGHT);
    lv_label_set_text(port, "TCP 3333");

    s_hint = make_label(scr, 0, 276, 240, 20, lv_color_hex(HUD_GRAY),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "UP / DOWN SELECT   OK CONFIRM");

    lv_screen_load(scr);
    bsp_lvgl_unlock();
}

static void show_wait(const char *text)
{
    if (!bsp_lvgl_lock(500)) return;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(HUD_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    make_frame(scr);

    lv_obj_t *head = make_label(scr, 16, 14, 120, 16, lv_color_hex(HUD_CYAN),
                                LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(head, "NERV COMM // 02");
    s_bat = make_label(scr, 186, 14, 48, 16, lv_color_hex(HUD_GRAY),
                       LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 30, lv_color_hex(HUD_ORANGE),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    make_rect(scr, 24, 72, 192, 1, HUD_CYAN_DIM, LV_OPA_COVER);

    lv_obj_t *panel = make_panel(scr, 16, 136, 208, 52);
    lv_obj_set_style_border_color(panel, lv_color_hex(HUD_AMBER), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1a1608), 0);
    s_status = lv_label_create(panel);
    lv_obj_center(s_status);
    lv_obj_set_style_text_color(s_status, lv_color_hex(HUD_AMBER), 0);
    lv_label_set_text(s_status, text);

    lv_obj_t *code = make_label(scr, 0, 204, 240, 16, lv_color_hex(HUD_GRAY),
                                LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(code, "CODE:102 // STANDBY");

    s_hint = make_label(scr, 0, 272, 240, 20, lv_color_hex(HUD_GRAY),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "LONG OK: BACK TO MENU");

    lv_screen_load(scr);
    bsp_lvgl_unlock();
}

static void show_call(void)
{
    if (!bsp_lvgl_lock(500)) return;

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(HUD_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    make_frame(scr);

    lv_obj_t *head = make_label(scr, 16, 14, 120, 16, lv_color_hex(HUD_CYAN),
                                LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(head, "NERV COMM // 03");
    s_bat = make_label(scr, 186, 14, 48, 16, lv_color_hex(HUD_GRAY),
                       LV_TEXT_ALIGN_RIGHT);
    refresh_battery();

    lv_obj_t *title = make_label(scr, 0, 34, 240, 24, lv_color_hex(HUD_ORANGE),
                                 LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_label_set_text(title, "WALKIE TALKIE");

    make_rect(scr, 24, 72, 192, 1, HUD_CYAN_DIM, LV_OPA_COVER);

    lv_obj_t *panel = make_panel(scr, 16, 120, 208, 56);
    lv_obj_set_style_border_color(panel, lv_color_hex(HUD_GREEN), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x14200f), 0);
    s_status = lv_label_create(panel);
    lv_obj_center(s_status);
    lv_obj_set_style_text_color(s_status, lv_color_hex(HUD_GREEN), 0);
    lv_label_set_text(s_status, "LISTENING");

    lv_obj_t *code = make_label(scr, 0, 196, 240, 16, lv_color_hex(HUD_GRAY),
                                LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(code, "PTT CH-06 // TCP 3333");

    s_hint = make_label(scr, 0, 272, 240, 20, lv_color_hex(HUD_GRAY),
                        LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(s_hint, "HOLD OK TO TALK / DOUBLE OK LEAVE");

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
                set_status("TALKING");
                if (s_status != NULL) {
                    lv_obj_set_style_text_color(s_status, lv_color_hex(HUD_RED), 0);
                }
                bsp_lvgl_unlock();
            }
        } else if (in->ev == BSP_BTN_RELEASE) {
            set_audio_mode(AUDIO_RX);
            if (bsp_lvgl_lock(250)) {
                set_status("LISTENING");
                if (s_status != NULL) {
                    lv_obj_set_style_text_color(s_status, lv_color_hex(HUD_GREEN), 0);
                }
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
