#include "controller.h"
#include "settings.h"
#include "dosing.h"
#include "feeder.h"
#include "scale.h"
#include "sonar.h"
#include "timekeeper.h"
#include "schedule.h"
#include "ota.h"
#include "events.h"
#include "led.h"
#include "config.h"
#include <WiFi.h>

namespace Controller {

// ---- годування ----
FeedResult feed(bool manual, bool force, const String& actor) {
  FeedResult r = Feeder::feed(manual, force);
  String f = String("\"source\":\"") + (manual ? "manual" : "schedule") + "\",\"actor\":\"" + Events::esc(actor) +
             "\",\"ok\":" + ((r.motorOk && !r.skipped) ? "true" : "false") + ",\"skipped\":" + (r.skipped ? "true" : "false") +
             ",\"portion_rev\":" + String(cfg.portionRev, 2);
  if (r.scaleBlocked) f += ",\"scale_blocked\":true";
  if (r.bowlRemoved) f += ",\"bowl_removed\":true";
  if (r.weightKnown) f += ",\"bowl_g\":" + String(r.bowlG, 1) + ",\"delta_g\":" + String(r.deltaG, 1);
  if (r.suspectJam) f += ",\"suspect_jam\":true";
  Events::push("feed", f);
  return r;
}
bool feedCooldown(uint32_t& secondsLeft)   { return Feeder::cooldownActive(secondsLeft); }
int  feedsToday()                          { return Feeder::feedsToday(); }
const char* lastFeedTime()                 { return Feeder::lastFeedTime(); }

// ---- вага ----
bool readScale(float& grams, uint8_t samples) { return Scale::read(grams, samples); }
bool tare()                                   { return Scale::tare(); }
bool calibrateScale(float knownGrams)         { return Scale::calibrate(knownGrams); }
bool scaleCalibrated()                        { return Scale::calibrated(); }

// ---- бункер і сонар ----
HopperInfo  hopper()                       { return Feeder::hopper(); }
HopperAlert checkHopperAlert(HopperInfo& i) {
  HopperAlert a = Feeder::checkAlert(i);
  if (a != HOPPER_OK)
    Events::push("hopper_alert", String("\"level\":\"") + (a == HOPPER_CRITICAL ? "critical" : "low") + "\",\"percent\":" + String(i.percent));
  return a;
}
void  markRefilled()                       { Feeder::markRefilled(); }
float captureSonarFull()                   { return Sonar::captureFull(); }
float captureSonarEmpty()                  { return Sonar::captureEmpty(); }
bool  sonarCalibrated()                    { return Sonar::calibrated(); }

// ---- час ----
bool  now(struct tm& t)                    { return Timekeeper::now(t); }
const char* timeSource()                   { return Timekeeper::source(); }
bool  rtcLostPower()                       { return Timekeeper::rtcLostPower(); }
bool  syncTime()                           { return Timekeeper::syncNtp(); }
bool  setRtcTime(int y, int mo, int d, int h, int mi, int s) {
  return Timekeeper::setManual(y, mo, d, h, mi, s);
}

// ---- налаштування ----
void setPortion(float revolutions)      { Dosing::setRevolutions(revolutions); }
DoseResult setPortionGrams(float grams) { return Dosing::setGrams(grams); }
float portionRevolutions()              { return cfg.portionRev; }
float portionTargetGrams()              { return cfg.portionTargetG; }
float gramsPerRevolution()              { return cfg.gramsPerRev; }
float portionMinGrams()                 { return Dosing::minGrams(); }
float portionMaxGrams()                 { return Dosing::maxGrams(); }

float gramsPerPortion() { return Feeder::gramsPerPortion(); }

void setGramsPerPortion(float grams) { Dosing::calibrateFromPortion(grams); }

void setHopperCapacity(float grams) {
  cfg.hopperCapacityG = grams;
  settingsSave();
}

void setLowAlertPct(int pct) {
  cfg.lowAlertPct = pct;
  settingsSave();
}

// ---- модулі ----
ModState moduleState(Module m) {
  switch (m) {
    case MODULE_RTC:   return Timekeeper::rtcState();
    case MODULE_SCALE: return Scale::state();
    case MODULE_SONAR: return Sonar::state();
  }
  return MOD_OFF;
}

bool moduleUserEnabled(Module m) {
  switch (m) {
    case MODULE_RTC:   return Timekeeper::rtcUserEnabled();
    case MODULE_SCALE: return Scale::userEnabled();
    case MODULE_SONAR: return Sonar::userEnabled();
  }
  return false;
}

void setModuleEnabled(Module m, bool on) {
  switch (m) {
    case MODULE_RTC:   Timekeeper::setRtcEnabled(on); break;
    case MODULE_SCALE: Scale::setEnabled(on);         break;
    case MODULE_SONAR: Sonar::setEnabled(on);         break;
  }
}

void detectModule(Module m) {
  switch (m) {
    case MODULE_RTC:   Timekeeper::detect(); break;
    case MODULE_SCALE: Scale::detect();      break;
    case MODULE_SONAR: Sonar::detect();      break;
  }
}

void detectAllModules() {
  detectModule(MODULE_RTC);
  detectModule(MODULE_SCALE);
  detectModule(MODULE_SONAR);
}

// ---- зручності ----
void  setBowlSkip(float grams) { cfg.bowlSkipG = grams < 0 ? 0 : grams; settingsSave(); }
float bowlSkipGrams()          { return cfg.bowlSkipG; }
int   ledMode()                { return cfg.ledMode; }
void  setLedMode(int mode)     { cfg.ledMode = (mode < 0 || mode > 2) ? 2 : mode; settingsSave(); ledIdle(); }
bool  setupDone()              { return cfg.setupDone; }
void  markSetupDone(bool done) { cfg.setupDone = done; settingsSave(); }

// ---- прошивка (OTA) ----
bool  otaAllowed()             { return cfg.otaAllowed; }
void  setOtaAllowed(bool on)   { cfg.otaAllowed = on; settingsSave(); }
bool  otaNotifyEnabled()       { return cfg.otaNotify; }
void  setOtaNotify(bool on)    { cfg.otaNotify = on; settingsSave(); }
bool  githubConfigured()       { return Ota::githubConfigured(); }
const char* githubRepo()       { return Ota::githubRepo(); }
bool  otaCheckGithub(Ota::Release& rel, String& err) { return Ota::githubCheck(rel, err); }
bool  otaMarkSeen(const String& tag) { return Ota::markSeen(tag); }
const char* firmwareVersion()  { return Ota::version(); }
const char* firmwareBuild()    { return Ota::buildId(); }
bool     otaAvailable()        { return Ota::available(); }
uint32_t otaMaxImageSize()     { return Ota::maxImageSize(); }
bool     otaPendingConfirmation() { return Ota::pendingConfirmation(); }
bool     otaSignatureRequired() { return Ota::signatureRequired(); }
bool     otaCanRollback()      { return Ota::canRollback(); }
bool     otaRollback()         { return Ota::rollback(); }
bool     otaTakeNotice(String& f, String& t, bool& rb) { return Ota::takeNotice(f, t, rb); }
void     restart()             { ESP.restart(); }

bool otaInstall(const String& url, uint32_t size, void (*progress)(int), String& err) {
  return Ota::install(url, size, progress, err);
}

// Оновлення блокує loop() на 1–3 хв, тож не починаємо, якщо скоро планова подача.
bool otaCanStart(String& why) {
  if (!cfg.otaAllowed) {
    why = "оновлення по мережі заборонено в налаштуваннях (⚙️ Меню → ⬆️ Прошивка)";
    return false;
  }
  if (!Ota::available()) {
    why = "у таблиці розділів немає другого слота для OTA (потрібна схема min_spiffs.csv; див. розділ «Прошивка»)";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) { why = "немає Wi-Fi"; return false; }
  if (ESP.getFreeHeap() < OTA_MIN_FREE_HEAP) { why = "мало вільної пам'яті — спробуй після перезавантаження"; return false; }
  struct tm t;
  if (Timekeeper::now(t)) {
    int m = Schedule::minutesToNext(t);
    if (m >= 0 && m < OTA_GUARD_MIN) {
      why = "найближча подача за розкладом через " + String(m) + " хв — спробуй пізніше";
      return false;
    }
  }
  return true;
}

// ---- службове ----
void resetAllSettings() {
  settingsClearAll();
  delay(500);
  ESP.restart();
}

DeviceInfo getDeviceInfo() {
  DeviceInfo d;
  d.rtc        = Timekeeper::rtcState();
  d.scale      = Scale::state();
  d.sonar      = Sonar::state();
  d.wifiUp     = (WiFi.status() == WL_CONNECTED);
  d.timeSource = Timekeeper::source();
  return d;
}

}  // namespace Controller
