#include "users.h"
#include "config.h"
#include <Preferences.h>
#if __has_include(<esp_random.h>)
#include <esp_random.h>
#endif
#include <esp_system.h>

namespace Users {

static UserRec recs[MAX];

static struct {
  bool     active = false;
  Role     role   = ROLE_USER;
  String   code;
  uint32_t at     = 0;
} inv;

static uint8_t  fails    = 0;
static bool     locked   = false;
static uint32_t lockedAt = 0;

static String K(const char* prefix, int i) { return String(prefix) + String(i); }

// Імена приходять від Telegram (чужий текст), а потрапляють у JSON кнопок і в тексти:
// прибираємо лапки, зворотні скісні й керівні символи, обрізаємо по межі UTF-8.
static String sanitize(const String& in) {
  String out;
  for (unsigned i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"') c = '\'';
    else if (c == '\\') c = '/';
    else if ((unsigned char)c < 0x20) c = ' ';
    out += c;
  }
  out.trim();
  const unsigned LIMIT = 24;
  if (out.length() > LIMIT) {
    unsigned cut = LIMIT;
    while (cut > 0 && (((unsigned char)out[cut]) & 0xC0) == 0x80) cut--;   // не рвемо багатобайтовий символ
    out = out.substring(0, cut);
  }
  return out;
}

static uint8_t basePerms(Role r) {
  switch (r) {
    case ROLE_ADMIN:  return PERM_VIEW | PERM_FEED | PERM_REFILL | PERM_SETTINGS;
    case ROLE_USER:   return PERM_VIEW | PERM_FEED | PERM_REFILL;
    case ROLE_VIEWER: return PERM_VIEW;
  }
  return 0;
}

static void saveSlot(int i) {
  Preferences pr;
  if (!pr.begin("users", false)) return;
  pr.putInt(K("rl", i).c_str(), (int)recs[i].role);
  pr.putBool(K("nt", i).c_str(), recs[i].notify);
  pr.putString(K("nm", i).c_str(), recs[i].name);
  pr.putInt(K("kb", i).c_str(), recs[i].kbId);
  if (i > 0) pr.putString(K("id", i).c_str(), recs[i].id);     // слот 0 = ALLOWED_CHAT_ID, не зберігаємо
  pr.end();
}

void begin(const String& primaryAdminId) {
  for (int i = 0; i < MAX; i++) recs[i] = UserRec();
  recs[0].used = true;
  recs[0].id   = primaryAdminId;
  recs[0].role = ROLE_ADMIN;

  Preferences pr;
  if (pr.begin("users", false)) {
    recs[0].notify = pr.getBool("nt0", true);
    recs[0].name   = pr.getString("nm0", "");
    recs[0].kbId   = pr.getInt("kb0", 0);
    for (int i = 1; i < MAX; i++) {
      String id = pr.getString(K("id", i).c_str(), "");
      if (id.length() == 0 || id == primaryAdminId) continue;
      recs[i].used   = true;
      recs[i].id     = id;
      int r = pr.getInt(K("rl", i).c_str(), (int)ROLE_USER);
      recs[i].role   = (r >= ROLE_VIEWER && r <= ROLE_ADMIN) ? (Role)r : ROLE_VIEWER;
      recs[i].notify = pr.getBool(K("nt", i).c_str(), true);
      recs[i].name   = pr.getString(K("nm", i).c_str(), "");
      recs[i].kbId   = pr.getInt(K("kb", i).c_str(), 0);
    }
    pr.end();
  }

  // міграція: у версії без користувачів якір клавіатури лежав в "botui"/"kb"
  if (recs[0].kbId == 0) {
    Preferences old;
    if (old.begin("botui", true)) {
      recs[0].kbId = old.getInt("kb", 0);
      old.end();
    }
  }
}

int find(const String& chatId) {
  for (int i = 0; i < MAX; i++)
    if (recs[i].used && recs[i].id == chatId) return i;
  return -1;
}

int count() {
  int n = 0;
  for (int i = 0; i < MAX; i++) if (recs[i].used) n++;
  return n;
}

static const UserRec EMPTY_REC;
const UserRec& at(int i) { return (i < 0 || i >= MAX) ? EMPTY_REC : recs[i]; }
bool isPrimary(int i) { return i == 0; }

uint8_t perms(int i) {
  if (i < 0 || i >= MAX || !recs[i].used) return 0;
  uint8_t p = basePerms(recs[i].role);
  if (i == 0) p |= PERM_USERS | PERM_OTA | PERM_API;
  return p;
}

bool can(int i, Perm p) { return (perms(i) & p) != 0; }

const char* roleName(Role r) {
  switch (r) {
    case ROLE_ADMIN:  return "адмін";
    case ROLE_USER:   return "користувач";
    case ROLE_VIEWER: return "спостерігач";
  }
  return "?";
}

const char* roleIcon(Role r) {
  switch (r) {
    case ROLE_ADMIN:  return "👑";
    case ROLE_USER:   return "🍽";
    case ROLE_VIEWER: return "👀";
  }
  return "👤";
}

String displayName(int i) {
  if (i < 0 || i >= MAX || !recs[i].used) return "—";
  if (recs[i].name.length()) return recs[i].name;
  return i == 0 ? String("Адмін") : "Користувач " + String(i);
}

// ---------------------------------------------------------------- запрошення

static bool inviteExpired() {
  return millis() - inv.at >= INVITE_TTL_MS;
}

String createInvite(Role r) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%06u", (unsigned)(esp_random() % 1000000UL));
  inv.active = true;
  inv.role   = r;
  inv.code   = String(buf);
  inv.at     = millis();
  return inv.code;
}

void cancelInvite() { inv.active = false; }

bool inviteActive() {
  if (inv.active && inviteExpired()) inv.active = false;
  return inv.active;
}

Role   inviteRole() { return inv.role; }
String inviteCode() { return inviteActive() ? inv.code : String(""); }

uint32_t inviteSecondsLeft() {
  if (!inviteActive()) return 0;
  return (INVITE_TTL_MS - (millis() - inv.at)) / 1000;
}

bool looksLikeCode(const String& text, String& codeOut) {
  String t = text;
  t.trim();
  if (t.startsWith("/start")) {
    t = t.substring(6);
    t.trim();
  }
  if (t.length() != 6) return false;
  for (int i = 0; i < 6; i++) if (t[i] < '0' || t[i] > '9') return false;
  codeOut = t;
  return true;
}

JoinResult tryJoin(const String& chatId, const String& name, const String& code, int& idxOut) {
  idxOut = -1;

  if (locked) {
    if (millis() - lockedAt < INVITE_LOCK_MS) return JOIN_LOCKED;
    locked = false;
    fails = 0;
  }

  if (!(inviteActive() && code == inv.code)) {
    if (++fails >= INVITE_MAX_FAILS) {
      locked = true;
      lockedAt = millis();
      fails = 0;
    }
    return JOIN_BAD;
  }

  for (int i = 1; i < MAX; i++) {
    if (recs[i].used) continue;
    recs[i] = UserRec();
    recs[i].used   = true;
    recs[i].id     = chatId;
    recs[i].role   = inv.role;
    recs[i].notify = true;
    recs[i].name   = sanitize(name);
    saveSlot(i);
    inv.active = false;          // код одноразовий
    fails = 0;
    idxOut = i;
    return JOIN_OK;
  }
  return JOIN_FULL;              // код не спалюємо: місце може звільнитись
}

// ---------------------------------------------------------------- керування

bool remove(int i) {
  if (i <= 0 || i >= MAX || !recs[i].used) return false;
  recs[i] = UserRec();
  Preferences pr;
  if (pr.begin("users", false)) {
    pr.remove(K("id", i).c_str());
    pr.remove(K("rl", i).c_str());
    pr.remove(K("nt", i).c_str());
    pr.remove(K("nm", i).c_str());
    pr.remove(K("kb", i).c_str());
    pr.end();
  }
  return true;
}

Role cycleRole(int i) {
  if (i <= 0 || i >= MAX || !recs[i].used) return ROLE_VIEWER;
  Role r = recs[i].role;
  recs[i].role = (r == ROLE_VIEWER) ? ROLE_USER : (r == ROLE_USER) ? ROLE_ADMIN : ROLE_VIEWER;
  saveSlot(i);
  return recs[i].role;
}

bool toggleNotify(int i) {
  if (i < 0 || i >= MAX || !recs[i].used) return false;
  recs[i].notify = !recs[i].notify;
  saveSlot(i);
  return recs[i].notify;
}

void setKbId(int i, int id) {
  if (i < 0 || i >= MAX || !recs[i].used) return;
  if (recs[i].kbId == id) return;
  recs[i].kbId = id;
  saveSlot(i);
}

void setNameIfEmpty(int i, const String& name) {
  if (i < 0 || i >= MAX || !recs[i].used || recs[i].name.length()) return;
  String n = sanitize(name);
  if (n.length() == 0) return;
  recs[i].name = n;
  saveSlot(i);
}

}  // namespace Users
