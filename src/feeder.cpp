#include "feeder.h"
#include "config.h"
#include "settings.h"
#include "dosing.h"
#include "led.h"
#include "stepper.h"
#include "scale.h"
#include "sonar.h"
#include "schedule.h"
#include "timekeeper.h"

namespace Feeder {

static uint32_t lastFeedMs = 0;
static bool     haveFed = false;
static bool     haveLastBowlWeight = false;
static float    lastBowlWeightG = 0;

static int  feedsDay = -1;
static int  feedsCount = 0;
static char lastFeed[8] = "--:--";

// стан сповіщень
static bool     lowSent = false, critSent = false;
static int      lowStreak = 0;
static uint32_t lastAlertMs = 0;

float gramsPerPortion() {
  return Dosing::gramsPerPortion();
}

bool cooldownActive(uint32_t& secondsLeft) {
  if (!haveFed) return false;
  uint32_t el = millis() - lastFeedMs;
  if (el >= MANUAL_FEED_COOLDOWN_MS) return false;
  secondsLeft = (MANUAL_FEED_COOLDOWN_MS - el + 999) / 1000;
  return true;
}

static void noteFeed() {
  struct tm t;
  if (Timekeeper::now(t)) {
    if (t.tm_yday != feedsDay) { feedsDay = t.tm_yday; feedsCount = 0; }
    snprintf(lastFeed, sizeof(lastFeed), "%02d:%02d", t.tm_hour, t.tm_min);
  }
  feedsCount++;
}

int feedsToday() {
  struct tm t;
  if (Timekeeper::now(t) && t.tm_yday != feedsDay) return 0;
  return feedsCount;
}

const char* lastFeedTime() { return lastFeed; }

// Підлаштовуємо "грам на оберт" за реальним приростом ваги в мисці.
static void learnGramsPerRev(float delta) {
  if (delta < FEED_MIN_DELTA_G || cfg.portionRev <= 0) return;
  float gpr = delta / cfg.portionRev;
  if (cfg.gramsPerRev <= 0) {
    cfg.gramsPerRev = gpr;
  } else if (gpr > cfg.gramsPerRev * 0.5f && gpr < cfg.gramsPerRev * 2.0f) {
    cfg.gramsPerRev = 0.7f * cfg.gramsPerRev + 0.3f * gpr;   // відкидаємо викиди
  } else {
    return;
  }
  Dosing::onGramsPerRevChanged();   // якщо порцію задано в грамах — перерахує оберти; зберігає налаштування
}

// Зчитування ваги з однією повторною спробою (HX711 може не бути готовим одразу).
static bool readWeight(float& g) {
  if (!Scale::enabled()) return false;
  if (Scale::read(g, 5)) return true;
  delay(200);
  return Scale::read(g, 5);
}

FeedResult feed(bool manual, bool force) {
  FeedResult r;

  // Вага в мисці ДО подачі
  float before = 0;
  bool haveBefore = readWeight(before);
  if (haveBefore) {
    haveLastBowlWeight = true;
    lastBowlWeightG = before;
  }

  // Захист від подачі при небезпечному стані ваги. Увімкнений датчик, який
  // не калібрований, або миска зі знятого/перевернутого тензодатчика не дозволяють мотору крутитись.
  if (Scale::enabled() && !Scale::calibrated()) {
    r.skipped = true;
    r.scaleBlocked = true;
    r.weightKnown = true;
    r.bowlG = before;
    Serial.println("[feed] пропуск: вага не відкалібрована");
    return r;
  }
  if (haveBefore && before < 0) {
    r.skipped = true;
    r.bowlRemoved = true;
    r.weightKnown = true;
    r.bowlG = before;
    Serial.printf("[feed] пропуск: миску знято або вага від'ємна (%.1f г)\n", before);
    return r;
  }

  // Для планової подачі не годуємо всліпу, якщо вага тимчасово недоступна,
  // а останній надійний показник все ще перевищує ліміт миски.
  bool useWeight = haveBefore;
  float knownBowlG = before;
  if (!manual && !haveBefore && haveLastBowlWeight) {
    useWeight = true;
    knownBowlG = lastBowlWeightG;
  }

  // Корм у мисці ще не з'їдено — не годуємо, коли вагу вдалося зчитати прямо зараз
  // або для планової подачі є останній надійний показник ваги миски.
  if (!force && cfg.bowlSkipG > 0 && useWeight && knownBowlG >= cfg.bowlSkipG) {
    r.skipped = true;
    r.weightKnown = true;
    r.bowlG = knownBowlG;
    Serial.printf("[feed] пропуск: у мисці %.1f г ≥ ліміт %.1f г\n", knownBowlG, cfg.bowlSkipG);
    return r;
  }

  ledShow(LED_FEEDING);

  if (stepperStart(cfg.portionRev)) {
    // Женемо неблокуючий степпер до завершення (або спрацювання таймауту —
    // див. stepper.cpp: це і є захист від заклинювання шнека).
    while (!stepperFinished()) {
      stepperTick();
      delay(1);
    }
    r.motorOk = stepperResult();
  } else {
    r.motorOk = false; // мотор вже зайнятий (малоймовірно, але про всяк випадок)
  }

  ledIdle();

  if (r.motorOk) {
    cfg.revsSinceRefill += cfg.portionRev;
    settingsSave();
    noteFeed();
  }
  lastFeedMs = millis();
  haveFed = true;

  // Вага ПІСЛЯ подачі: даємо корму осісти, а живленню — стабілізуватись після мотора.
  r.weightKnown = false;
  if (r.motorOk && haveBefore && Scale::enabled()) {
    delay(1500);
    float after = 0;
    if (readWeight(after)) {
      r.weightKnown = true;
      r.bowlG = after;
      if (!manual) {
        haveLastBowlWeight = true;
        lastBowlWeightG = after;
      }
      r.deltaG = after - before;
      r.suspectJam = r.deltaG < FEED_MIN_DELTA_G;
      if (!r.suspectJam) learnGramsPerRev(r.deltaG);
    }
    Serial.printf("[feed] before=%.1f after=%.1f known=%d\n", before, after, r.weightKnown);
  } else {
    Serial.printf("[feed] weight skipped: motorOk=%d haveBefore=%d\n", r.motorOk, haveBefore);
  }

  return r;
}

HopperInfo hopper() {
  HopperInfo h;

  if (Sonar::enabled()) {
    h.distanceCm = Sonar::readCm();
    int p = Sonar::levelPercent(h.distanceCm);
    if (p >= 0) {
      h.known = true;
      h.fromSonar = true;
      h.percent = p;
      h.remainingG = cfg.hopperCapacityG * p / 100.0f;
    }
  }

  // запасний варіант без сонара — лічильник обертів від останнього наповнення
  if (!h.known && cfg.gramsPerRev > 0 && cfg.hopperCapacityG > 0) {
    float rem = cfg.hopperCapacityG - cfg.revsSinceRefill * cfg.gramsPerRev;
    if (rem < 0) rem = 0;
    h.known = true;
    h.remainingG = rem;
    h.percent = (int)(rem / cfg.hopperCapacityG * 100.0f + 0.5f);
  }

  float gp = gramsPerPortion();
  if (h.known && gp > 0) {
    h.portionsLeft = h.remainingG / gp;
    int perDay = Schedule::enabledCount();
    if (perDay > 0) h.daysLeft = h.portionsLeft / perDay;
  }
  return h;
}

void markRefilled() {
  cfg.revsSinceRefill = 0;
  settingsSave();
  lowSent = critSent = false;
  lowStreak = 0;
}

HopperAlert checkAlert(HopperInfo& info) {
  static uint32_t lastCheck = 0;
  if (!Sonar::enabled() || !Sonar::calibrated()) return HOPPER_OK;
  if (millis() - lastCheck < HOPPER_CHECK_INTERVAL_MS) return HOPPER_OK;
  lastCheck = millis();

  info = hopper();
  if (!info.fromSonar) return HOPPER_OK;       // вимір не вдався — пропускаємо раунд

  if (info.percent > cfg.lowAlertPct + 5) {    // наповнили — знову "озброюємось"
    lowSent = critSent = false;
    lowStreak = 0;
    return HOPPER_OK;
  }
  if (info.percent > cfg.lowAlertPct) {        // мертва зона, щоб не мигало біля порога
    lowStreak = 0;
    return HOPPER_OK;
  }

  if (lowStreak < 100) lowStreak++;
  if (lowStreak < 2) return HOPPER_OK;         // два підряд — захист від шумового виміру

  bool critical = info.percent <= HOPPER_CRITICAL_PCT;
  if (critical && !critSent) {
    critSent = lowSent = true;
    lastAlertMs = millis();
    return HOPPER_CRITICAL;
  }
  if (!lowSent) {
    lowSent = true;
    lastAlertMs = millis();
    return critical ? HOPPER_CRITICAL : HOPPER_LOW;
  }
  if (millis() - lastAlertMs > HOPPER_REMIND_MS) {   // нагадування, якщо досі не наповнили
    lastAlertMs = millis();
    return critical ? HOPPER_CRITICAL : HOPPER_LOW;
  }
  return HOPPER_OK;
}

}  // namespace Feeder