#pragma once
#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

// Hàm kiểm tra NVS và tự động kết nối WiFi nếu đã có cấu hình
esp_err_t wifi_prov_init(void);

// Hàm bật chế độ Access Point (phát WiFi) để người dùng cấu hình
esp_err_t wifi_prov_start_ap(void);

// Hàm đọc URL/IP Server từ bộ nhớ NVS
esp_err_t nvs_get_server_url(char *buf, size_t buf_len);