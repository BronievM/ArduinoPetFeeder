#include "hw_stubs.h"
#include "scale.h"
#include "sonar.h"
#include "timekeeper.h"
#include "stepper.h"
#include "bootwatch.h"

static ModState st(bool user, bool present) { return !user ? MOD_OFF : (present ? MOD_OK : MOD_ABSENT); }

namespace Scale {
  void begin() {}
  bool detect() { return hw.scalePresent; }
  ModState state() { return st(hw.scaleUser, hw.scalePresent); }
  bool userEnabled() { return hw.scaleUser; }
  bool enabled() { return hw.scaleUser && hw.scalePresent; }
  void setEnabled(bool on) { hw.scaleUser = on; }
  bool read(float& g, uint8_t) { if (!enabled()) return false; g = hw.fed ? hw.bowlAfter : hw.bowl; return true; }
  bool tare() { return enabled(); }
  bool calibrate(float) { return enabled(); }
  bool calibrated() { return true; }
}
namespace Sonar {
  void begin() {}
  bool detect() { return hw.sonarPresent; }
  ModState state() { return st(hw.sonarUser, hw.sonarPresent); }
  bool userEnabled() { return hw.sonarUser; }
  bool enabled() { return hw.sonarUser && hw.sonarPresent; }
  void setEnabled(bool on) { hw.sonarUser = on; }
  float readCm() { return -1; }
  bool calibrated() { return false; }
  int levelPercent(float) { return -1; }
  float captureFull() { return enabled() ? 5 : -1; }
  float captureEmpty() { return enabled() ? 20 : -1; }
}
namespace Timekeeper {
  void begin() {}
  bool detect() { return hw.rtcPresent; }
  void startNtp() {}
  void tick() {}
  ModState rtcState() { return st(hw.rtcUser, hw.rtcPresent); }
  bool rtcUserEnabled() { return hw.rtcUser; }
  bool rtcEnabled() { return hw.rtcUser && hw.rtcPresent; }
  void setRtcEnabled(bool on) { hw.rtcUser = on; }
  bool now(struct tm& t) { memset(&t, 0, sizeof t); t.tm_year = 126; t.tm_mon = 9; t.tm_mday = 12; t.tm_hour = hw.hour; t.tm_min = hw.minute; t.tm_yday = 284; return true; }
  const char* source() { return "NTP"; }
  bool rtcLostPower() { return false; }
  bool syncNtp() { return hw.ntpOk; }
  bool setManual(int, int, int, int, int, int) { return hw.rtcPresent; }
}
void stepperInit() {}
bool stepperStart(float) { hw.motorStarts++; hw.fed = true; return true; }
void stepperTick() {}
bool stepperBusy() { return false; }
bool stepperFinished() { return true; }
bool stepperResult() { return hw.motorOk; }
namespace BootWatch {
  void begin() {}
  void tick() {}
  bool takeEvent(BootEvent&) { return false; }
}
