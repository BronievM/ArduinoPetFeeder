#pragma once
// Підміна заліза для інтеграційного тесту: справжні controller/feeder/dosing/ota/schedule/settings/users/bot_ui
// працюють поверх цих «датчиків».
#include "Arduino.h"
#include "module_state.h"
struct Hw {
  bool scaleUser = true, scalePresent = true;     // вага
  float bowl = 0, bowlAfter = 24; bool fed = false; // вага в мисці до/після подачі (після — коли мотор уже крутився)
  bool sonarUser = true, sonarPresent = false;    // сонар
  bool rtcUser = true, rtcPresent = true;         // RTC
  bool ntpOk = true;
  int hour = 12, minute = 0;
  int motorStarts = 0; bool motorOk = true;
  bool bootPending = false;
  void reset() { *this = Hw(); }
};
inline Hw hw;
