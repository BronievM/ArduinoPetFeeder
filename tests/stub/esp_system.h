#pragma once
typedef enum { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT,
               ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_BROWNOUT } esp_reset_reason_t;
inline esp_reset_reason_t g_reason = ESP_RST_POWERON;
inline esp_reset_reason_t esp_reset_reason() { return g_reason; }
