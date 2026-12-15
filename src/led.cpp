#include "led.h"
#include "config.h"
#include "settings.h"
#include <WiFi.h>
#include <Adafruit_NeoPixel.h>

static Adafruit_NeoPixel strip(NUM_PIXELS, LED_PIN, NEO_GRB + NEO_KHZ800);

void ledBegin() {
  strip.begin();
  strip.show();
}

void ledSet(uint8_t r, uint8_t g, uint8_t b) {
  strip.setPixelColor(0, strip.Color(r, g, b));
  strip.show();
}

static bool visible(LedState s) {
  switch (cfg.ledMode) {
    case 0:  return false;
    case 1:  return s == LED_NO_WIFI;
    default: return true;
  }
}

void ledShow(LedState s) {
  if (!visible(s)) { ledSet(0, 0, 0); return; }          // вимкнений діод не споживає й не гріє
  switch (s) {
    case LED_BOOT:    ledSet(0, 0, 50);  break;
    case LED_FEEDING: ledSet(50, 0, 50); break;
    case LED_OK:      ledSet(0, 50, 0);  break;
    case LED_NO_WIFI: ledSet(50, 0, 0);  break;
  }
}

void ledIdle() {
  ledShow(WiFi.status() == WL_CONNECTED ? LED_OK : LED_NO_WIFI);
}
