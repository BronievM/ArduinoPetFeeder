#pragma once
#include <Arduino.h>
#include "config.h"
#include <time.h>

struct SchedSlot {
  int  hour;      // -1 = слот вільний
  int  minute;
  bool enabled;
};

namespace Schedule {
  void load();
  void save();

  const SchedSlot& slot(int i);     // перевіряє межі
  bool add(int hour, int minute);   // false, якщо немає вільних слотів
  void remove(int i);
  void toggle(int i);
  int  enabledCount();
  // Хвилин до найближчої увімкненої подачі (0 = зараз), -1 якщо розклад порожній.
  int  minutesToNext(const struct tm& now);
  // Чи відпрацював слот i сьогодні (yday = tm_yday). Переживає відключення світла.
  bool wasFedToday(int i, int yday);

  // Повертає індекс слота, час якого настав (і позначає його виконаним), або -1.
  // Працює без Wi-Fi: час береться з RTC або NTP.
  int  due();
}
