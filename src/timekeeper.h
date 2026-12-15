#pragma once
#include <Arduino.h>
#include <time.h>
#include "module_state.h"

// RTC DS3231 + NTP. Якщо RTC вимкнено або не знайдено — береться системний час (NTP).
namespace Timekeeper {
  void begin();                 // Wire, часовий пояс, автовизначення RTC
  bool detect();                // повторний пошук RTC на I2C
  void startNtp();              // викликати, коли з'явився Wi-Fi
  void tick();                  // у loop(): раз на 6 год підтягує RTC з NTP (DST тощо)

  ModState rtcState();
  bool rtcUserEnabled();
  bool rtcEnabled();            // увімкнено І знайдено
  void setRtcEnabled(bool on);

  bool now(struct tm& t);       // false, якщо час ще невідомий
  const char* source();         // "RTC" / "NTP" / "—"
  bool rtcLostPower();

  bool syncNtp();               // блокує до 10 с; true якщо час отримано
  bool setManual(int y, int mo, int d, int h, int mi, int s);
}
