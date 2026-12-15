#pragma once
#include <cstdint>
typedef int esp_err_t;
#define ESP_OK 0
struct esp_partition_t { const char* label; uint32_t size; };
struct esp_app_desc_t { char version[32]; };
inline esp_partition_t g_partA{"app0", 1900u * 1024u}, g_partB{"app1", 1900u * 1024u};
inline const esp_partition_t* g_running = &g_partA;
inline bool g_hasOther = true, g_otherValid = true;
inline const esp_partition_t* g_bootSet = nullptr;
inline const esp_partition_t* esp_ota_get_running_partition() { return g_running; }
inline const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) {
  if (!g_hasOther) return nullptr;
  return g_running == &g_partA ? &g_partB : &g_partA;
}
inline esp_err_t esp_ota_get_partition_description(const esp_partition_t*, esp_app_desc_t*) { return g_otherValid ? 0 : -1; }
inline esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) { g_bootSet = p; return 0; }
