#pragma once
#include "Arduino.h"

inline long g_hxTareRaw = 0;
inline long g_hxRaw = 0;
inline long g_hxAppliedOffset = 0;
inline float g_hxAppliedScale = 1;

class HX711 {
  long offset = 0;
  float scale = 1;
 public:
  void begin(uint8_t, uint8_t) {}
  void set_scale(float value) { scale = value; g_hxAppliedScale = value; }
  void set_offset(long value) { offset = value; g_hxAppliedOffset = value; }
  long get_offset() { return offset; }
  bool wait_ready_timeout(unsigned long) { return true; }
  void tare(uint8_t = 10) { offset = g_hxTareRaw; }
  long get_value(uint8_t = 1) { return g_hxRaw - offset; }
  float get_units(uint8_t = 1) { return (g_hxRaw - offset) / scale; }
};
