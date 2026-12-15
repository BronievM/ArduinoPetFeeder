#pragma once
#include <Arduino.h>

// Режими (cfg.ledMode): 0 — завжди вимкнений; 1 — лише помилки (червоний, коли немає Wi-Fi); 2 — усі стани.
enum LedState { LED_BOOT, LED_FEEDING, LED_OK, LED_NO_WIFI };

void ledBegin();
void ledSet(uint8_t r, uint8_t g, uint8_t b);   // сирий колір, без урахування режиму
void ledShow(LedState s);                       // з урахуванням режиму
void ledIdle();                                 // LED_OK або LED_NO_WIFI залежно від Wi-Fi
