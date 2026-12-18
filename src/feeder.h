#pragma once
#include <Arduino.h>

struct FeedResult {
  bool  motorOk     = false;
  bool  weightKnown = false;
  float bowlG       = 0;      // вага в мисці після подачі
  float deltaG      = 0;      // приріст ваги за подачу
  bool  suspectJam  = false;  // вага майже не змінилась
  bool  skipped     = false;  // подачу не виконано: у мисці ще є корм (bowlG = скільки)
  bool  scaleBlocked = false;// подачу заблоковано: вага не відкалібрована
  bool  bowlRemoved  = false;// подачу заблоковано: основну миску знято або вага показує від'ємне значення
};

struct HopperInfo {
  bool  known       = false;  // є хоч якась оцінка залишку
  bool  fromSonar   = false;  // true = сонар, false = лічильник обертів
  int   percent     = -1;
  float remainingG  = -1;
  float portionsLeft = -1;
  float daysLeft    = -1;     // -1 = невідомо (немає розкладу або грам/порцію)
  float distanceCm  = -1;     // сира відстань сонара
};

enum HopperAlert { HOPPER_OK, HOPPER_LOW, HOPPER_CRITICAL };

namespace Feeder {
  // антиподвійне натискання для ручних подач
  bool cooldownActive(uint32_t& secondsLeft);

  // force=true — годувати, навіть якщо в мисці ще є корм (людина підтвердила)
  FeedResult feed(bool manual, bool force = false);

  float gramsPerPortion();           // 0 = невідомо
  HopperInfo hopper();               // робить вимір сонара (~0.2 с)
  void markRefilled();
  // Не частіше ніж раз на хвилину. Повертає тип сповіщення, яке треба надіслати.
  HopperAlert checkAlert(HopperInfo& info);

  int feedsToday();
  const char* lastFeedTime();
}
