#pragma once
#include <deque>
#include "WiFiClientSecure.h"
#include "ArduinoJson.h"
struct telegramMessage {
  String text, chat_id, chat_title, from_id, from_name, date, type, query_id, file_caption, file_path, file_name;
  int message_id = 0;
  bool hasDocument = false;
  long file_size = 0;
};
struct Sent { std::string cmd; std::map<std::string, std::string> f; int id = 0; };
struct In { std::string type, chat, text, name, query; int msgId = 0; bool doc = false; std::string fname, fpath; long fsize = 0; };
inline std::vector<Sent> g_sent;
inline std::deque<In> g_in;
inline int g_nextId = 1000;
inline bool g_tgDown = false;                // до Telegram мережі немає зовсім
inline bool g_tlsFailWhenVerified = false;   // з перевіркою сертифіката з'єднання не виходить, без неї — виходить
class UniversalTelegramBot {
 public:
  WiFiClientSecure* cl = nullptr;
  UniversalTelegramBot(const String&, WiFiClientSecure& c) : cl(&c) {}
  telegramMessage messages[1];
  long last_message_received = 0;
  int maxMessageLength = 1500;
  int getUpdates(long) {
    if (g_in.empty()) return 0;
    In x = g_in.front(); g_in.pop_front();
    messages[0] = telegramMessage();
    messages[0].type = x.type; messages[0].chat_id = x.chat; messages[0].text = x.text;
    messages[0].from_name = x.name; messages[0].message_id = x.msgId; messages[0].query_id = x.query;
    messages[0].hasDocument = x.doc; messages[0].file_name = x.fname.c_str(); messages[0].file_path = x.fpath.c_str(); messages[0].file_size = x.fsize;
    return 1;
  }
  String buildCommand(const String& c) { return c; }
  String sendPostToTelegram(const String& cmd, JsonObject payload) {
    if (g_tgDown) return String();
    if (g_tlsFailWhenVerified && cl && cl->ca) return String();
    Sent s; s.cmd = cmd.s; s.f = *payload.m;
    std::string resp = "{\"ok\":true,\"result\":{}}";
    if (cmd.s == "getMe") resp = "{\"ok\":true,\"result\":{\"username\":\"feed_bookie_bot\"}}";
    if (cmd.s == "sendMessage") { s.id = ++g_nextId; resp = "{\"ok\":true,\"result\":{\"message_id\":" + std::to_string(s.id) + ",\"chat\":{}}}"; }
    g_sent.push_back(s);
    return String(resp);
  }
};
