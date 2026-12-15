#include "bootwatch.h"
#include "config.h"
#include "schedule.h"
#include "timekeeper.h"
#include <Preferences.h>
#include <esp_system.h>

namespace BootWatch {

static bool trackOutage = false;      // за такої причини ресету є сенс рахувати простій
static bool crash = false;
static String crashReason;
static uint32_t prevAlive = 0;        // "місцеві" секунди останнього збереженого моменту роботи (0 = невідомо)

static bool evaluated = false;
static bool crashSent = false, outageSent = false;
static bool outageHas = false;
static uint32_t outageSec = 0;
static int missedCount = 0;
static String missedStr;

static bool saved = false;
static uint32_t lastSaveMs = 0;

// Секунди "за настінним годинником" від 1970-01-01. Без mktime(), щоб не залежати від DST
// і від того, чи tm прийшов з RTC, чи з NTP. Для тривалостей цього достатньо.
static int32_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= (m <= 2);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int)doe - 719468;
}

static uint32_t localSecs(const struct tm& t) {
  int32_t days = daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
  return (uint32_t)days * 86400UL + t.tm_hour * 3600UL + t.tm_min * 60UL + t.tm_sec;
}

void begin() {
  esp_reset_reason_t rr = esp_reset_reason();
  switch (rr) {
    case ESP_RST_POWERON:
      trackOutage = true;                 // світло зникало і з'явилось — штатно
      break;
    case ESP_RST_BROWNOUT:
      crash = true; trackOutage = true;
      crashReason = "просадка живлення (brownout)";
      break;
    case ESP_RST_PANIC:
      crash = true; trackOutage = true;
      crashReason = "збій програми (panic)";
      break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      crash = true; trackOutage = true;
      crashReason = "зависання (watchdog)";
      break;
    default:
      break;                              // програмний ресет, USB, deep sleep тощо — тихо
  }

  Preferences pr;
  if (pr.begin("alive", true)) {          // read-only: якщо ще нічого не писали, просто false
    prevAlive = pr.getUInt("t", 0);
    pr.end();
  }
  Serial.printf("[boot] reset=%d crash=%d trackOutage=%d prevAlive=%lu\n",
                (int)rr, crash, trackOutage, (unsigned long)prevAlive);
}

static void saveAlive(const struct tm& t) {
  Preferences pr;
  if (pr.begin("alive", false)) {
    pr.putUInt("t", localSecs(t));
    pr.end();
  }
  lastSaveMs = millis();
  saved = true;
}

static void appendMissed(int daysBack, int hour, int minute) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", hour, minute);
  if (missedStr.length()) missedStr += ", ";
  if (daysBack == 1) missedStr += "вчора ";
  else if (daysBack >= 2) missedStr += "позавчора ";
  missedStr += buf;
  missedCount++;
}

static void evaluate(const struct tm& now) {
  evaluated = true;
  if (!trackOutage || prevAlive == 0) return;

  uint32_t nowS = localSecs(now);
  if (nowS <= prevAlive) return;                       // годинник збився — нічого не рахуємо
  uint32_t gap = nowS - prevAlive;
  if (gap > OUTAGE_MAX_PLAUSIBLE_SEC) return;
  outageHas = true;
  outageSec = gap;

  uint32_t dayStart = nowS - (now.tm_hour * 3600UL + now.tm_min * 60UL + now.tm_sec);
  const uint32_t staleSec = ALIVE_SAVE_INTERVAL_MS / 1000;

  for (int back = 2; back >= 0; back--) {              // позавчора, вчора, сьогодні
    if (dayStart < back * 86400UL) continue;
    uint32_t d0 = dayStart - back * 86400UL;
    for (int i = 0; i < MAX_SCHED; i++) {
      const SchedSlot& s = Schedule::slot(i);
      if (s.hour < 0 || !s.enabled) continue;
      uint32_t st = d0 + s.hour * 3600UL + s.minute * 60UL;

      if (st <= prevAlive) continue;                   // годівниця тоді ще працювала
      if (st + 60 > nowS) continue;                    // ця хвилина ще не минула: Schedule::due() встигне
      if (back == 0) {
        if (Schedule::wasFedToday(i, now.tm_yday)) continue;
      } else if (st <= prevAlive + staleSec) {
        continue;                                      // "живий" зберігається раз на 5 хв: міг встигнути
      }
      appendMissed(back, s.hour, s.minute);
    }
  }
}

void tick() {
  static uint32_t lastCheck = 0;
  if (millis() - lastCheck < 1000) return;
  lastCheck = millis();

  struct tm t;
  if (!Timekeeper::now(t)) return;
  if (t.tm_year + 1900 < 2024) return;                 // RTC без батарейки показує 2000 рік — не довіряємо

  if (!evaluated) evaluate(t);
  if (!saved || millis() - lastSaveMs >= ALIVE_SAVE_INTERVAL_MS) saveAlive(t);
}

bool takeEvent(BootEvent& ev) {
  bool ready = evaluated || millis() > BOOT_EVENT_DELAY_MS;
  if (!ready) return false;

  ev = BootEvent();
  bool any = false;

  if (crash && !crashSent) {
    crashSent = true;
    ev.crash = true;
    ev.reason = crashReason;
    any = true;
  }
  if (evaluated && !outageSent) {
    outageSent = true;
    if (outageHas && missedCount > 0) {
      ev.hasOutage = true;
      ev.outageSec = outageSec;
      ev.missedCount = missedCount;
      ev.missed = missedStr;
      any = true;
    } else if (outageHas) {
      Serial.printf("[boot] простій %lu с, пропущених подач немає — мовчимо\n", (unsigned long)outageSec);
    }
  }
  return any;
}

}  // namespace BootWatch
