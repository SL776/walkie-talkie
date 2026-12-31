// main/walkie_app.h —— 对讲应用:串起按键、链路、音频和界面。
#pragma once

#include "bsp_button.h"

void walkie_app_start(void);

// 由 main.c 的按键回调调用,把按键事件放进应用队列。
void walkie_app_enqueue_input(bsp_btn_t btn, bsp_btn_ev_t ev);
