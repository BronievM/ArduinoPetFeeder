#include "tls.h"
#include "trust_roots.h"
#include "settings.h"
#include <time.h>

namespace Tls {

static const char* rootPem(Group g) {
  switch (g) {
    case GROUP_TELEGRAM: return TRUST_ROOTS_TELEGRAM;
    case GROUP_GITHUB:   return TRUST_ROOTS_GITHUB;
    case GROUP_WEBHOOK:  return TRUST_ROOTS_WEBHOOK;
  }
  return "";
}

bool available(Group g) { return rootPem(g)[0] != '\0'; }
bool verifyEnabled() { return cfg.tlsVerify; }

void setVerify(bool on) {
  cfg.tlsVerify = on;
  settingsSave();
}

static time_t (*clockFn)() = nullptr;
void setClockForTest(time_t (*fn)()) { clockFn = fn; }
bool systemTimeValid() { return (clockFn ? clockFn() : time(nullptr)) >= 1700000000; }

Mode configure(WiFiClientSecure& c, Group g) {
  if (!cfg.tlsVerify) { c.setInsecure(); return INSECURE; }
  if (available(g) && systemTimeValid()) { c.setCACert(rootPem(g)); return VERIFIED; }
  c.setInsecure();
  return FALLBACK;
}

Group groupForUrl(const String& url) {
  if (url.startsWith("https://api.telegram.org/")) return GROUP_TELEGRAM;
  if (url.startsWith("https://github.com/") || url.startsWith("https://api.github.com/") || url.indexOf("githubusercontent.com") >= 0)
    return GROUP_GITHUB;
  return GROUP_WEBHOOK;
}

}  // namespace Tls
