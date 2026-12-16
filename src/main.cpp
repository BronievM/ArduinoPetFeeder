#include <Arduino.h>
#include <WiFi.h>
#include "config.h"
#include "credentials.h"
#include "settings.h"
#include "led.h"
#include "scale.h"
#include "sonar.h"
#include "timekeeper.h"
#include "schedule.h"
#include "stepper.h"
#include "feeder.h"
#include "controller.h"
#include "bootwatch.h"
#include "ota.h"
#include "api_core.h"
#include "api_server.h"
#include "webhook.h"
#include "bot_ui.h"

// Неблокуюче підтримання Wi-Fi: розклад годування від мережі не залежить.
static uint32_t wifiUnavailableSince = 0;

static void wifiConnect() {
  String ssid = Credentials::wifiSsid(), pass = Credentials::wifiPassword();
  WiFi.begin(ssid.c_str(), pass.c_str());
}

static void wifiMaintain() {
  static uint32_t lastTry = 0;
  static bool wasUp = false;
  static bool portalWasActive = false;

  if (Credentials::portalActive()) {
    portalWasActive = true;
    Credentials::portalTick();
    return;
  }
  if (portalWasActive) {
    portalWasActive = false;
    wifiUnavailableSince = millis();
    lastTry = millis();
  }

  bool up = (WiFi.status() == WL_CONNECTED);
  if (up != wasUp) {
    wasUp = up;
    ledIdle();
    if (up) {
      wifiUnavailableSince = 0;
      Timekeeper::startNtp();
    }
  }
  if (up) return;

  if (Credentials::wifiSsid().length() == 0) {
    Credentials::startCaptivePortal();
    return;
  }
  if (wifiUnavailableSince == 0) wifiUnavailableSince = millis();
  if (millis() - wifiUnavailableSince >= WIFI_AP_FALLBACK_MS) {
    Credentials::startCaptivePortal();
    return;
  }
  if (millis() - lastTry >= 10000) {
    lastTry = millis();
    WiFi.disconnect();
    wifiConnect();
  }
}

void setup() {
  setCpuFrequencyMhz(CPU_FREQ_MHZ);   // менше тепла; див. config.h
  Serial.begin(115200);
  delay(300);

  ledBegin();
  ledShow(LED_BOOT);             // синій під час завантаження (якщо діод увімкнено)

  Ota::begin();                  // якомога раніше: нестабільну нову прошивку відкотить і перезавантажить

  settingsLoad();
  Credentials::begin();           // секрети: з secrets.h → у пам'ять пристрою, або з пам'яті, якщо збірка без секретів
  Schedule::load();
  ApiCore::begin();              // токени API (за замовчуванням API вимкнено)
  Webhook::begin();
  BootWatch::begin();            // чому перезавантажились і чи не пропустили подач

  Sonar::begin();
  Scale::begin();
  Timekeeper::begin();
  stepperInit();
  BotUi::begin();

  WiFi.mode(WIFI_STA);
  if (Credentials::wifiSsid().length() == 0) {
    Credentials::startCaptivePortal();
  } else {
    wifiConnect();
    wifiUnavailableSince = millis();
  }
  ledIdle();
}

void loop() {
  wifiMaintain();
  Timekeeper::tick();
  stepperTick(); // безпечно: якщо мотор не рухається, функція одразу виходить

  BootWatch::tick();
  Ota::tick();
  Api::tick();                   // HTTP API (якщо ввімкнено)
  Webhook::tick();               // події → зовнішній сервер (якщо ввімкнено)                   // «приймає» нову прошивку, коли вона пропрацювала достатньо довго

  if (Schedule::due() >= 0) {
    FeedResult r = Controller::feed(false, false, "schedule");
    BotUi::reportFeed(false, r);
  }

  BotUi::tick();
  delay(10);
}
