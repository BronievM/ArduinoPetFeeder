#include "timekeeper.h"
#include "config.h"
#include "settings.h"
#include <Wire.h>
#include <RTClib.h>
#include <WiFi.h>

namespace Timekeeper {

static RTC_DS3231 rtc;
static bool rtcOk = false;   // DS3231 відповів на I2C

static const time_t VALID_AFTER = 1700000000;  // ~листопад 2023

static bool useRtcNow() { return cfg.useRTC && rtcOk; }

bool detect() {
  Wire.beginTransmission(0x68);                 // адреса DS3231
  bool found = (Wire.endTransmission() == 0);
  rtcOk = found && rtc.begin();
  return rtcOk;
}

void begin() {
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(400000); // 400kHz замість дефолтних 100kHz — швидші I2C-транзакції з DS3231
  setenv("TZ", TZ_INFO, 1);
  tzset();
  detect();
}

void startNtp() {
  configTzTime(TZ_INFO, NTP_SERVER);
}

bool rtcEnabled() { return useRtcNow(); }
bool rtcUserEnabled() { return cfg.useRTC; }

ModState rtcState() {
  if (!cfg.useRTC) return MOD_OFF;
  return rtcOk ? MOD_OK : MOD_ABSENT;
}

void setRtcEnabled(bool on) {
  cfg.useRTC = on;
  settingsSave();
  if (on && !rtcOk) detect();
}

bool now(struct tm& t) {
  if (useRtcNow()) {
    DateTime d = rtc.now();
    memset(&t, 0, sizeof(t));
    t.tm_year = d.year() - 1900;
    t.tm_mon  = d.month() - 1;
    t.tm_mday = d.day();
    t.tm_hour = d.hour();
    t.tm_min  = d.minute();
    t.tm_sec  = d.second();
    t.tm_wday = d.dayOfTheWeek();
    struct tm c = t;          // копія, щоб mktime не зсунув годину на переході DST
    c.tm_isdst = -1;
    mktime(&c);
    t.tm_yday = c.tm_yday;
    return true;
  }
  time_t n = time(nullptr);
  if (n < VALID_AFTER) return false;
  localtime_r(&n, &t);
  return true;
}

const char* source() {
  if (useRtcNow()) return "RTC";
  if (time(nullptr) >= VALID_AFTER) return "NTP";
  return "—";
}

bool rtcLostPower() {
  return useRtcNow() && rtc.lostPower();
}

static void writeRtc(const struct tm& t) {
  rtc.adjust(DateTime(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec));
}

void tick() {
  static uint32_t last = 0;
  if (!useRtcNow()) return;
  if (last != 0 && millis() - last < 6UL * 3600UL * 1000UL) return;
  time_t n = time(nullptr);
  if (n < VALID_AFTER) return;          // NTP ще не синхронізувався
  last = millis();
  struct tm t;
  localtime_r(&n, &t);
  writeRtc(t);
}

bool syncNtp() {
  if (WiFi.status() != WL_CONNECTED) return false;
  configTzTime(TZ_INFO, NTP_SERVER);
  struct tm ti;
  if (!getLocalTime(&ti, 10000)) return false;
  if (useRtcNow()) writeRtc(ti);
  return true;
}

bool setManual(int y, int mo, int d, int h, int mi, int s) {
  if (!rtcOk) return false;
  rtc.adjust(DateTime(y, mo, d, h, mi, s));
  return true;
}

}  // namespace Timekeeper
