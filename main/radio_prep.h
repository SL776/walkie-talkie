// main/radio_prep.h —— Wi-Fi 联网前的 NVS 与全局网络服务准备。
#pragma once

#include "esp_err.h"

// Wi-Fi 依赖 NVS；只初始化，失败时不擦除用户数据。
esp_err_t radio_nvs_prepare(void);

// Wi-Fi netif 依赖 esp_netif 与默认事件循环，按应用生命周期保留。
esp_err_t radio_network_prepare(void);
