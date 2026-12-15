// Тест режимів світлодіода
#include "Arduino.h"
#include "Preferences.h"
#include "WiFi.h"
#include "Adafruit_NeoPixel.h"
#include "settings.h"
#include "led.h"
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
static uint32_t show(LedState s) { g_ledColor = 0xFFFFFF; ledShow(s); return g_ledColor; }
int main() {
  const uint32_t GREEN = 0x003200, RED = 0x320000, BLUE = 0x000032, PURPLE = 0x320032;
  cfg.ledMode = 2;
  CHECK(show(LED_OK) == GREEN && show(LED_NO_WIFI) == RED && show(LED_BOOT) == BLUE && show(LED_FEEDING) == PURPLE);
  cfg.ledMode = 1;                                    // лише помилки: тихо, поки все гаразд
  CHECK(show(LED_OK) == 0 && show(LED_BOOT) == 0 && show(LED_FEEDING) == 0 && show(LED_NO_WIFI) == RED);
  cfg.ledMode = 0;                                    // вимкнено: навіть помилка не світиться
  CHECK(show(LED_OK) == 0 && show(LED_NO_WIFI) == 0 && show(LED_FEEDING) == 0);
  cfg.ledMode = 2; g_ledColor = 0xFFFFFF; ledIdle();  // Wi-Fi в заглушці «є» → зелений
  CHECK(g_ledColor == GREEN);
  cfg.ledMode = 0; ledIdle();
  CHECK(g_ledColor == 0);
  printf("%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
