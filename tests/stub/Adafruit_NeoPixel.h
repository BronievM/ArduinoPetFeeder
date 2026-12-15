#pragma once
#include "Arduino.h"
#define NEO_GRB 0
#define NEO_KHZ800 0
inline uint32_t g_ledColor = 0xFFFFFFu;     // останній показаний колір (0 = вимкнено)
struct Adafruit_NeoPixel {
  Adafruit_NeoPixel(int, int, int) {}
  void begin() {}
  void show() {}
  uint32_t Color(uint8_t r, uint8_t g, uint8_t b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }
  void setPixelColor(int, uint32_t c) { g_ledColor = c; }
};
