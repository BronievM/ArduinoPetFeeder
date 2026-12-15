#include "schedule.h"
#include "settings.h"
#include "timekeeper.h"

namespace Schedule {

static SchedSlot slots[MAX_SCHED];
static const SchedSlot EMPTY_SLOT = {-1, 0, false};

// Які слоти вже відпрацювали сьогодні. Зберігається в NVS, тож переживає і ресет, і
// відключення світла: після перезавантаження в ту ж хвилину годівниця не нагодує вдруге,
// а BootWatch знає, які подачі справді були пропущені.
static int      fedDay  = -1;   // tm_yday
static uint32_t fedMask = 0;

static void saveFed() {
  prefs.putInt("fedDay", fedDay);
  prefs.putUInt("fedMask", fedMask);
}

void load() {
  for (int i = 0; i < MAX_SCHED; i++) {
    String kh = "sH" + String(i), km = "sM" + String(i), ke = "sE" + String(i);
    slots[i].hour    = prefs.getInt(kh.c_str(), -1);
    slots[i].minute  = prefs.getInt(km.c_str(), 0);
    slots[i].enabled = prefs.getBool(ke.c_str(), false);
  }
  fedDay  = prefs.getInt("fedDay", -1);
  fedMask = prefs.getUInt("fedMask", 0);
}

void save() {
  for (int i = 0; i < MAX_SCHED; i++) {
    prefs.putInt(("sH" + String(i)).c_str(), slots[i].hour);
    prefs.putInt(("sM" + String(i)).c_str(), slots[i].minute);
    prefs.putBool(("sE" + String(i)).c_str(), slots[i].enabled);
  }
}

const SchedSlot& slot(int i) {
  if (i < 0 || i >= MAX_SCHED) return EMPTY_SLOT;
  return slots[i];
}

bool add(int hour, int minute) {
  for (int i = 0; i < MAX_SCHED; i++) {
    if (slots[i].hour < 0) {
      slots[i] = {hour, minute, true};
      fedMask &= ~(1UL << i);
      saveFed();
      save();
      return true;
    }
  }
  return false;
}

void remove(int i) {
  if (i < 0 || i >= MAX_SCHED) return;
  slots[i].hour = -1;
  slots[i].enabled = false;
  fedMask &= ~(1UL << i);
  saveFed();
  save();
}

void toggle(int i) {
  if (i < 0 || i >= MAX_SCHED || slots[i].hour < 0) return;
  slots[i].enabled = !slots[i].enabled;
  save();
}

bool wasFedToday(int i, int yday) {
  if (i < 0 || i >= MAX_SCHED) return false;
  return fedDay == yday && (fedMask & (1UL << i));
}

int minutesToNext(const struct tm& now) {
  int nowMin = now.tm_hour * 60 + now.tm_min;
  int best = -1;
  for (int i = 0; i < MAX_SCHED; i++) {
    if (slots[i].hour < 0 || !slots[i].enabled) continue;
    int d = slots[i].hour * 60 + slots[i].minute - nowMin;
    if (d < 0) d += 1440;
    if (best < 0 || d < best) best = d;
  }
  return best;
}

int enabledCount() {
  int n = 0;
  for (int i = 0; i < MAX_SCHED; i++) {
    if (slots[i].hour >= 0 && slots[i].enabled) n++;
  }
  return n;
}

int due() {
  static uint32_t lastCheck = 0;
  if (millis() - lastCheck < 1000) return -1;   // не смикаємо I2C щоразу
  lastCheck = millis();

  struct tm t;
  if (!Timekeeper::now(t)) return -1;

  if (t.tm_yday != fedDay) {
    fedDay = t.tm_yday;
    fedMask = 0;
    saveFed();
  }

  for (int i = 0; i < MAX_SCHED; i++) {
    if (slots[i].hour < 0 || !slots[i].enabled) continue;
    if (fedMask & (1UL << i)) continue;
    if (t.tm_hour == slots[i].hour && t.tm_min == slots[i].minute) {
      fedMask |= (1UL << i);
      saveFed();
      return i;
    }
  }
  return -1;
}

}  // namespace Schedule
