#pragma once
#include <cstdint>
inline uint32_t g_rand_state = 123456789u;
inline uint32_t esp_random() { g_rand_state = g_rand_state * 1664525u + 1013904223u; return g_rand_state; }
