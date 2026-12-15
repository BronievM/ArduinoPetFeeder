#include "events.h"
#include <time.h>

namespace Events {

static const int N = 32;
struct Slot { uint32_t id = 0; String json; };
static Slot ring[N];
static uint32_t nextId = 1;
static uint32_t delivered = 0;
static uint32_t dropped = 0;

String esc(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if ((unsigned char)c < 0x20) o += ' ';
    else o += c;                                          // UTF-8 лишаємо як є — це допустимий JSON
  }
  return o;
}

uint32_t lastId() { return nextId - 1; }

void push(const char* type, const String& fields) {
  uint32_t id = nextId++;
  time_t t = time(nullptr);
  uint32_t epoch = (t >= 1700000000) ? (uint32_t)t : 0;
  String j = "{\"id\":" + String(id) + ",\"t\":" + String(epoch) + ",\"uptime_s\":" + String(millis() / 1000) +
             ",\"type\":\"" + type + "\"";
  if (fields.length()) j += "," + fields;
  j += "}";
  Slot& s = ring[(id - 1) % N];
  s.id = id;
  s.json = j;
}

static uint32_t oldestId() {
  uint32_t last = lastId();
  return last >= N ? last - N + 1 : 1;
}

String since(uint32_t id, int limit) {
  if (limit < 1) limit = 1;
  if (limit > 50) limit = 50;
  uint32_t first = id + 1;
  if (first < oldestId()) first = oldestId();
  String out = "{\"events\":[";
  int n = 0;
  for (uint32_t i = first; i <= lastId() && n < limit; i++) {
    const Slot& s = ring[(i - 1) % N];
    if (s.id != i) continue;
    if (n++) out += ",";
    out += s.json;
  }
  out += "],\"last_id\":" + String(lastId()) + "}";
  return out;
}

bool nextPending(String& json, uint32_t& id) {
  if (lastId() == 0) return false;
  uint32_t first = delivered + 1;
  if (first < oldestId()) {                     // частина подій уже затерта — рахуємо втрати й пропускаємо
    dropped += oldestId() - first;
    first = oldestId();
    delivered = first - 1;
  }
  if (first > lastId()) return false;
  const Slot& s = ring[(first - 1) % N];
  if (s.id != first) { delivered = first; return nextPending(json, id); }
  json = s.json;
  id = first;
  return true;
}

void markDelivered(uint32_t id) { if (id > delivered) delivered = id; }
void markAllDelivered() { delivered = lastId(); }
uint32_t droppedCount() { return dropped; }

}  // namespace Events
