// Інтеграційний тест: справжній bot_ui + controller + feeder + dosing + ota + schedule + users + settings поверх підміненого заліза
#include "Arduino.h"
#include "Preferences.h"
#include "hw_stubs.h"
#include "settings.h"
#include "config.h"
#include "controller.h"
#include "schedule.h"
#include "users.h"
#include "bot_ui.h"
#include "api_core.h"
#include "webhook.h"
#include "events.h"
#include "tls.h"
#include "credentials.h"
#include "HTTPClient.h"
#include "Update.h"
#include "Adafruit_NeoPixel.h"
#include "UniversalTelegramBot.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void step() { g_millis += 1000; BotUi::tick(); }
static void msg(const char* chat, const char* text, const char* name = "") {
  g_in.push_back({"message", chat, text, name, "", 7000 + (int)g_in.size()}); step();
}
static void cb(const char* chat, const char* data, int msgId) {
  g_in.push_back({"callback_query", chat, data, "", "q1", msgId}); step();
}
static void doc(const char* chat, const char* name, const char* path, long size) {
  In x; x.type = "message"; x.chat = chat; x.text = ""; x.msgId = 9000 + (int)g_in.size(); x.doc = true; x.fname = name; x.fpath = path; x.fsize = size;
  g_in.push_back(x); step();
}
static bool has(const std::string& s, const std::string& sub) { return s.find(sub) != std::string::npos; }
static std::string F(const Sent& s, const char* k) { auto it = s.f.find(k); return it == s.f.end() ? "" : it->second; }
static int sentTo(size_t mark, const std::string& chat, const std::string& sub = "") {
  int n = 0;
  for (size_t i = mark; i < g_sent.size(); i++)
    if (g_sent[i].cmd == "sendMessage" && F(g_sent[i], "chat_id") == chat && has(F(g_sent[i], "text"), sub)) n++;
  return n;
}
static int shownTo(size_t mark, const std::string& chat, const std::string& sub) {
  int n = 0;
  for (size_t i = mark; i < g_sent.size(); i++)
    if ((g_sent[i].cmd == "sendMessage" || g_sent[i].cmd == "editMessageText") && F(g_sent[i], "chat_id") == chat && has(F(g_sent[i], "text"), sub)) n++;
  return n;
}
static int lastPanel(const std::string& chat) {
  for (int i = (int)g_sent.size() - 1; i >= 0; i--)
    if (g_sent[i].cmd == "sendMessage" && F(g_sent[i], "chat_id") == chat && has(F(g_sent[i], "reply_markup.inline_keyboard"), "callback_data")) return g_sent[i].id;
  return 0;
}
static const Sent* lastOf(size_t mark, const std::string& cmd, const std::string& chat) {
  for (int i = (int)g_sent.size() - 1; i >= (int)mark; i--)
    if (g_sent[i].cmd == cmd && F(g_sent[i], "chat_id") == chat) return &g_sent[i];
  return nullptr;
}
static const Sent* lastReplyKeyboard(const std::string& chat) {
  for (int i = (int)g_sent.size() - 1; i >= 0; i--)
    if (g_sent[i].cmd == "sendMessage" && F(g_sent[i], "chat_id") == chat &&
        !F(g_sent[i], "reply_markup.keyboard").empty())
      return &g_sent[i];
  return nullptr;
}
static std::string lastText(const std::string& chat) {
  for (int i = (int)g_sent.size() - 1; i >= 0; i--)
    if ((g_sent[i].cmd == "sendMessage" || g_sent[i].cmd == "editMessageText") && F(g_sent[i], "chat_id") == chat) return F(g_sent[i], "text");
  return "";
}
static bool anyButton(const std::string& chat, const std::string& data) {      // чи є кнопка в останній клавіатурі чату
  for (int i = (int)g_sent.size() - 1; i >= 0; i--)
    if (F(g_sent[i], "chat_id") == chat && has(F(g_sent[i], "reply_markup.inline_keyboard"), "callback_data"))
      return has(F(g_sent[i], "reply_markup.inline_keyboard"), "\"" + data + "\"");
  return false;
}
static bool replyButton(const std::string& chat, const std::string& label) {
  const Sent* kb = lastReplyKeyboard(chat);
  return kb && has(F(*kb, "reply_markup.keyboard"), label);
}
static std::vector<uint8_t> image(size_t n) {
  std::vector<uint8_t> v(n); for (size_t i = 0; i < n; i++) v[i] = (uint8_t)(i * 31 + 7);
  v[0] = 0xE9; v[12] = 9; v[13] = 0; return v;
}
#define PANEL(chat) lastPanel(chat)

int main() {
  g_millis = 100000;
  prefs.begin("feeder", false);
  Schedule::load();
  ApiCore::begin();
  Webhook::begin();
  Credentials::begin();
  BotUi::begin();

  printf("1) старт: жодного повідомлення про запуск\n");
  step();
  CHECK(g_sent.empty());

  printf("2) перший /start: клавіатура + майстер налаштування\n");
  size_t m = g_sent.size();
  msg("111", "/start", "Максим");
  { auto s = lastOf(m, "sendMessage", "111"); CHECK(sentTo(m, "111", "Автогодівниця") == 1); (void)s; }
  { auto kb = lastReplyKeyboard("111"); CHECK(kb && has(F(*kb, "reply_markup.keyboard"), "Погодувати") &&
      has(F(*kb, "reply_markup.keyboard"), "Статус") && has(F(*kb, "reply_markup.keyboard"), "Меню") &&
      !has(F(*kb, "reply_markup.keyboard"), "Бункер") && !has(F(*kb, "reply_markup.keyboard"), "Розклад")); }
  CHECK(has(lastText("111"), "Вітаю! Це автогодівниця") && !cfg.setupDone);

  printf("3) прохід майстра: датчики → час → порція → бункер → розклад → миска → фініш\n");
  int p = PANEL("111");
  cb("111", "wn", p);                                                  // крок 1
  CHECK(has(lastText("111"), "Крок 1 з 6") && has(lastText("111"), "Вага: ✅") && has(lastText("111"), "Сонар: ⚠️ не знайдено"));
  cb("111", "wd", p); CHECK(has(lastText("111"), "Датчики перевірено"));
  cb("111", "wm", p); CHECK(has(lastText("111"), "Датчики і модулі"));
  cb("111", "b", p);  CHECK(has(lastText("111"), "Крок 1 з 6"));           // «Назад» із підекрана повертає у майстер
  cb("111", "wn", p); CHECK(has(lastText("111"), "Крок 2 з 6") && anyButton("111", "wr"));
  cb("111", "wt", p); CHECK(has(lastText("111"), "Час отримано"));
  hw.ntpOk = false; cb("111", "wt", p); CHECK(has(lastText("111"), "Не вдалося отримати час")); hw.ntpOk = true;
  cb("111", "wn", p); CHECK(has(lastText("111"), "Крок 3 з 6") && has(lastText("111"), "відкалібруй дозатор"));
  cb("111", "wo", p); CHECK(has(lastText("111"), "Розмір порції") && has(lastText("111"), "Не годувати, якщо в мисці"));
  cb("111", "b", p);  CHECK(has(lastText("111"), "Крок 3 з 6"));
  cb("111", "wn", p); CHECK(has(lastText("111"), "Крок 4 з 6"));
  cb("111", "wh", p); CHECK(has(lastText("111"), "Бункер"));
  cb("111", "b", p);  CHECK(has(lastText("111"), "Крок 4 з 6"));
  cb("111", "wn", p); CHECK(has(lastText("111"), "Крок 5 з 6") && has(lastText("111"), "порожньо"));
  cb("111", "wa", p); CHECK(Schedule::enabledCount() == 2 && has(lastText("111"), "Додано: 08:00, 20:00"));
  cb("111", "wa", p); CHECK(Schedule::enabledCount() == 2 && has(lastText("111"), "вже є"));      // без дублікатів
  cb("111", "wb", p); CHECK(Schedule::enabledCount() == 3 && has(lastText("111"), "Додано: 14:00"));
  cb("111", "wn", p); CHECK(has(lastText("111"), "Крок 6 з 6") && anyButton("111", "w20"));
  cb("111", "w20", p); CHECK(cfg.bowlSkipG == 20.0f && has(lastText("111"), "≥ 20"));
  cb("111", "wn", p); CHECK(has(lastText("111"), "Майже готово") && has(lastText("111"), "Подач у розкладі: 3"));
  cb("111", "wp", p); CHECK(has(lastText("111"), "Крок 6 з 6"));
  cb("111", "wn", p);
  cb("111", "wf", p); CHECK(cfg.setupDone && has(lastText("111"), "Налаштування завершено"));
  m = g_sent.size(); msg("111", "/start");
  CHECK(sentTo(m, "111", "Вітаю! Це автогодівниця") == 0);                // вдруге не набридає
  msg("111", "/setup"); CHECK(has(lastText("111"), "Вітаю! Це автогодівниця"));      // а за запитом — знову
  cb("111", "wp", PANEL("111")); CHECK(has(lastText("111"), "Вітаю! Це автогодівниця"));  // назад з 0 не виходить за межі
  cb("111", "wq", PANEL("111")); CHECK(has(lastText("111"), "Майстер закрито"));

  printf("3a) короткий статус: основне без технічних подробиць\n");
  msg("111", "📟 Статус");
  {
    std::string status = lastText("111");
    CHECK(has(status, "Статус годівниці") && has(status, "Сьогодні подач") &&
          has(status, "Бункер") && has(status, "Порція"));
    CHECK(!has(status, "Модулі:") && !has(status, "Прошивка:") &&
          !has(status, "Працює:") && !has(status, "Wi-Fi:") && !has(status, "Залишилось"));
  }

  printf("4) уже налаштована годівниця: /start не пропонує майстер\n");
  cfg.setupDone = false; m = g_sent.size();
  msg("111", "/start");
  CHECK(cfg.setupDone && sentTo(m, "111", "Вітаю! Це автогодівниця") == 0);

  printf("5) калібрування дозатора з вагою → порція в грамах\n");
  hw.reset(); hw.bowl = 0; hw.bowlAfter = 24;
  msg("111", "⚙️ Меню"); msg("111", "🌀 Розмір порції");
  CHECK(has(lastText("111"), "ще невідомо"));
  cb("111", "pg", PANEL("111")); CHECK(has(lastText("111"), "Спершу відкалібруй"));
  cb("111", "pcal", PANEL("111"));
  int motor0 = hw.motorStarts;
  cb("111", "y", PANEL("111"));
  CHECK(hw.motorStarts == motor0 + 1 && has(lastText("111"), "Виміряно вагою") && cfg.gramsPerRev > 7.9f && cfg.gramsPerRev < 8.1f);
  cb("111", "pg", PANEL("111")); msg("111", "25");
  CHECK(cfg.portionTargetG == 25.0f && has(lastText("111"), "Порція: 25 г"));

  printf("6) ліміт у мисці: налаштування\n");
  cb("111", "bl", PANEL("111"));
  CHECK(has(lastText("111"), "корм ще не з'їдено"));
  msg("111", "abc"); CHECK(has(lastText("111"), "Введи число грамів"));
  msg("111", "0");   CHECK(cfg.bowlSkipG == 0 && has(lastText("111"), "вимкнено"));
  cb("111", "bl", PANEL("111")); msg("111", "20,5");
  CHECK(cfg.bowlSkipG > 20.4f && cfg.bowlSkipG < 20.6f);
  cb("111", "bl", PANEL("111")); msg("111", "20");
  CHECK(cfg.bowlSkipG == 20.0f);

  printf("7) ручна подача при корму в мисці: питає, «Ні» — не годує, «Так» — годує\n");
  hw.bowl = 45; hw.fed = false; hw.bowlAfter = 69; g_millis += 60000;     // кулдаун після калібрувальної подачі минув
  m = g_sent.size(); motor0 = hw.motorStarts;
  msg("111", "🍽 Погодувати");
  CHECK(hw.motorStarts == motor0 && has(lastText("111"), "У мисці ще 45 г") && has(lastText("111"), "Все одно годувати?"));
  cb("111", "can", PANEL("111"));
  CHECK(hw.motorStarts == motor0);
  hw.fed = false; g_millis += 60000;
  msg("111", "🍽 Погодувати");
  cb("111", "y", PANEL("111"));
  CHECK(hw.motorStarts == motor0 + 1 && has(lastText("111"), "Ручна подача виконана"));
  hw.fed = false; hw.bowl = 5; hw.bowlAfter = 29; g_millis += 60000; motor0 = hw.motorStarts;       // миска майже порожня
  msg("111", "🍽 Погодувати");
  CHECK(hw.motorStarts == motor0 + 1 && !has(lastText("111"), "Все одно годувати?"));

  printf("8) планова подача при корму в мисці: пропуск і звіт\n");
  hw.fed = false; hw.bowl = 45; g_millis += 60000; motor0 = hw.motorStarts; m = g_sent.size();
  { FeedResult r = Controller::feed(false); CHECK(r.skipped); BotUi::reportFeed(false, r); }
  CHECK(hw.motorStarts == motor0 && sentTo(m, "111", "Планову подачу пропущено") == 1 && sentTo(m, "111", "у мисці ще 45 г") == 1);

  printf("9) світлодіод: усі стани → вимкнений → лише помилки → усі стани\n");
  msg("111", "⚙️ Меню");
  CHECK(replyButton("111", "🟢 Бункер") && replyButton("111", "🟢 Розклад") &&
        !anyButton("111", "sh") && !anyButton("111", "ss"));
  int oldKeyboardId = lastReplyKeyboard("111")->id;
  size_t navigationStart = g_sent.size();
  msg("111", "🟢 Бункер");
  size_t panelIndex = g_sent.size(), oldKeyboardDeleteIndex = g_sent.size();
  for (size_t i = navigationStart; i < g_sent.size(); i++) {
    if (g_sent[i].cmd == "sendMessage" && has(F(g_sent[i], "reply_markup.inline_keyboard"), "callback_data"))
      panelIndex = i;
    if (g_sent[i].cmd == "deleteMessage" && F(g_sent[i], "message_id") == std::to_string(oldKeyboardId))
      oldKeyboardDeleteIndex = i;
  }
  CHECK(panelIndex < oldKeyboardDeleteIndex && has(lastText("111"), "Бункер"));
  msg("111", "⬅️ Назад"); CHECK(has(lastText("111"), "Налаштування"));
  msg("111", "🟢 Розклад"); CHECK(has(lastText("111"), "Розклад"));
  msg("111", "⬅️ Назад"); CHECK(has(lastText("111"), "Налаштування"));
  CHECK(replyButton("111", "⬆️ Прошивка") && replyButton("111", "⏸️ API") &&
        replyButton("111", "🔓 Сертифікати") && replyButton("111", "⚖️ Порція") &&
        !replyButton("111", "⬆️ Прошивка: 1.0.6a"));
  msg("111", "⚖️ Порція"); CHECK(has(lastText("111"), "Розмір порції"));
  msg("111", "⬅️ Назад"); CHECK(has(lastText("111"), "Налаштування"));
  msg("111", "🔌 Датчики");
  CHECK(replyButton("111", "🔴 Сонар"));
  msg("111", "🔴 Сонар"); CHECK(has(lastText("111"), "Сонар (HC-SR04)"));
  msg("111", "⬅️ Назад"); CHECK(has(lastText("111"), "Датчики і модулі"));
  msg("111", "⬅️ Назад"); CHECK(has(lastText("111"), "Налаштування"));
  CHECK(replyButton("111", "💡 Світлодіод"));
  msg("111", "💡 Світлодіод");
  CHECK(cfg.ledMode == 0 && g_ledColor == 0 && has(lastText("111"), "вимкнений") &&
        replyButton("111", "⚫ Світлодіод"));
  msg("111", "⚫ Світлодіод");
  CHECK(cfg.ledMode == 1 && g_ledColor == 0 && has(lastText("111"), "лише помилки") &&
        replyButton("111", "🔴 Світлодіод"));    // Wi-Fi є — діод мовчить
  msg("111", "🔴 Світлодіод");
  CHECK(cfg.ledMode == 2 && g_ledColor == 0x003200 &&
        replyButton("111", "💡 Світлодіод"));

  printf("10) оновлення: заборонити/дозволити, файл у чат\n");
  g_net.reset(); g_pages.clear();
  msg("111", "⬆️ Прошивка");
  CHECK(has(lastText("111"), "Прошивка " FW_VERSION) && !has(lastText("111"), "збірка") &&
        anyButton("111", "fwc") && has(lastText("111"), "Перевірка підпису вимкнена") &&
        has(lastText("111"), "https://github.com/owner/repo"));
  cb("111", "fwt", PANEL("111"));
  CHECK(!cfg.otaAllowed && has(lastText("111"), "оновлення вимкнено") && !anyButton("111", "fwc"));       // GitHub-кнопок немає
  m = g_sent.size();
  doc("111", "firmware.bin", "documents/file_1.bin", 1200000);
  CHECK(sentTo(m, "111", "заборонено") == 1 && !has(lastText("111"), "Оновити прошивку?"));
  cb("111", "fwt", PANEL("111")); CHECK(cfg.otaAllowed && has(lastText("111"), "дозволено"));

  printf("11) GitHub: перевірка, встановлення (редірект, розмір, дозволене джерело), відмова поруч із подачею\n");
  const std::string REL = std::string("{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"firmware.bin\",\"size\":300000,\"browser_download_url\":\"https://github.com/owner/repo/releases/download/v9.9.9/firmware.bin\"}],\"body\":\"Нове: порція в грамах\"}");
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = REL;
  hw.hour = 13; hw.minute = 57;                                                                  // до подачі 14:00 лишилось 3 хв
  m = g_sent.size();
  cb("111", "fwc", PANEL("111"));
  CHECK(has(lastText("111"), "найближча подача") && !has(lastText("111"), "v9.9.9"));
  hw.hour = 12; hw.minute = 0;
  m = g_sent.size();
  cb("111", "fwc", PANEL("111"));
  CHECK(shownTo(m, "111", "Перевіряю GitHub") >= 1);
  CHECK(has(lastText("111"), "Знайдено нову версію v9.9.9") &&
        !has(lastText("111"), "Нове: порція в грамах") && anyButton("111", "fwi"));
  cb("111", "fwi", PANEL("111")); CHECK(has(lastText("111"), "Встановити v9.9.9"));
  g_net.reset(); g_net.data = image(300000); Update.reset(); g_restarts = 0;
  cb("111", "y", PANEL("111"));
  CHECK(g_net.url == "https://github.com/owner/repo/releases/download/v9.9.9/firmware.bin" && g_net.followed);
  CHECK(Update.ended && Update.data == g_net.data && g_restarts == 1 && has(lastText("111"), "Прошивку записано"));
  { Preferences pr; pr.begin("ota", false); CHECK(pr.getBool("pend", false) && pr.getBool("nt", false)); }
  // зламаний файл: старе лишається, перезавантаження немає
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = REL;
  cb("111", "fwc", PANEL("111")); cb("111", "fwi", PANEL("111"));
  g_net.reset(); g_net.data = image(300000); g_net.data[0] = 0x00; Update.reset(); g_restarts = 0;
  cb("111", "y", PANEL("111"));
  CHECK(g_restarts == 0 && has(lastText("111"), "Оновлення не вдалось") && has(lastText("111"), "не схожий"));
  // «Так» без запиту нічого не запускає
  Update.reset(); g_restarts = 0; cb("111", "y", PANEL("111")); CHECK(!Update.begun && g_restarts == 0);

  printf("12) автоповідомлення про нову версію: раз на версію, не під час подач\n");
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = REL;
  { Preferences pr; pr.begin("ota", false); pr.putString("seen", ""); }
  msg("111", "⬆️ Прошивка");
  g_millis += 200000; m = g_sent.size();                                                          // минув GITHUB_FIRST_CHECK_MS
  cb("111", "fwn", PANEL("111")); CHECK(cfg.otaNotify);                                           // ввімкнули → перевірка в наступному ж циклі
  CHECK(shownTo(m, "111", "Вийшла нова прошивка v9.9.9") == 1);
  g_millis += GITHUB_CHECK_INTERVAL_MS + 1000; m = g_sent.size(); step();
  CHECK(shownTo(m, "111", "Вийшла нова прошивка") == 0);                                           // про ту саму версію не повторюємо
  cb("111", "fwn", PANEL("111")); CHECK(!cfg.otaNotify);

  printf("13) другий користувач: бачить і годує, але не налаштовує, не оновлює\n");
  msg("111", "⚙️ Меню"); msg("111", "👥 Користувачі"); msg("111", "➕ Запросити");
  m = g_sent.size(); cb("111", "iv2", PANEL("111"));
  std::string t = lastText("111"); size_t q = t.find("Код: "); CHECK(q != std::string::npos);
  std::string code = t.substr(q + std::string("Код: ").size(), 6);
  bool shareButton = false;
  for (size_t i = m; i < g_sent.size(); i++)
    if (F(g_sent[i], "chat_id") == "111" &&
        has(F(g_sent[i], "reply_markup.inline_keyboard"),
            "https://t.me/share/url?url=https%3A%2F%2Ft.me%2Ffeed_bookie_bot%3Fstart%3D"))
      shareButton = true;
  CHECK(has(t, "https://t.me/feed_bookie_bot?start=") && has(t, "натисне Start") && shareButton);
  msg("222", ("/start " + code).c_str(), "Аня");
  CHECK(Users::find("222") == 1);
  for (const char* d : {"wz", "bl", "led", "fwt", "fwc", "pcal", "pg", "port"}) {
    m = g_sent.size(); cb("222", d, 1);
    CHECK(sentTo(m, "222", "Недостатньо прав") == 1);
  }
  m = g_sent.size(); msg("222", "/setup"); CHECK(sentTo(m, "222", "лише адміну") == 1);
  m = g_sent.size(); doc("222", "firmware.bin", "documents/file_2.bin", 1200000); CHECK(sentTo(m, "222", "лише головний адмін") == 1);
  cfg.bowlSkipG = 20; hw.fed = false; hw.bowl = 5; hw.bowlAfter = 29; g_millis += 60000; motor0 = hw.motorStarts;
  msg("222", "🍽 Погодувати");                                                                       // корм у мисці немає — годує
  CHECK(hw.motorStarts == motor0 + 1);
  hw.fed = false; hw.bowl = 50; g_millis += 60000; motor0 = hw.motorStarts;
  msg("222", "🍽 Погодувати");                                                                       // корм у мисці є — питає й його
  CHECK(hw.motorStarts == motor0 && has(lastText("222"), "Все одно годувати?"));
  { bool leak = false; for (auto& s : g_sent) if (has(F(s, "text"), "TESTTOKEN123")) leak = true; CHECK(!leak); }   // токен ніколи не в чаті

  printf("14) API та інтеграції: екран, токени, вебхук, права, повідомлення про подачу через API\n");
  g_net.reset(); g_pages.clear();
  msg("111", "⚙️ Меню"); msg("111", "⏸️ API");
  CHECK(has(lastText("111"), "API та інтеграції") && has(lastText("111"), "HTTP API: ⏸ вимкнено") && has(lastText("111"), "без шифрування"));
  cb("111", "ap1", PANEL("111"));
  CHECK(ApiCore::enabled() && has(lastText("111"), "http://192.168.1.50:8080/api/v1"));
  msg("111", "⬅️ Назад"); CHECK(replyButton("111", "🟢 API"));
  msg("111", "🟢 API"); CHECK(has(lastText("111"), "API та інтеграції"));
  m = g_sent.size(); cb("111", "ap2", PANEL("111"));
  { std::string t = lastText("111");
    CHECK(has(t, ApiCore::readToken().c_str()) && has(t, ApiCore::controlToken().c_str()) && has(t, Webhook::secret().c_str()) && has(t, "Authorization: Bearer"));
    int tokMsg = 0; for (size_t i = m; i < g_sent.size(); i++) if (g_sent[i].cmd == "sendMessage" && has(F(g_sent[i], "text"), "Токени")) tokMsg = g_sent[i].id;
    CHECK(tokMsg > 0);
    m = g_sent.size(); cb("111", "bn", tokMsg);                                                    // «Сховати» прибирає повідомлення з токенами
    { auto d = lastOf(m, "deleteMessage", "111"); CHECK(d && F(*d, "message_id") == std::to_string(tokMsg)); } }
  cb("111", "ap3", PANEL("111")); msg("111", "http://example.com/hook");
  CHECK(has(lastText("111"), "https") && Webhook::url().length() == 0);                               // чужий http заборонено
  msg("111", "https://analytics.example.com/hook");
  CHECK(Webhook::url() == "https://analytics.example.com/hook" && has(lastText("111"), "URL збережено"));
  cb("111", "ap4", PANEL("111")); CHECK(Webhook::enabled() && has(lastText("111"), "Вебхук увімкнено"));
  cb("111", "ap5", PANEL("111")); CHECK(Webhook::telemetryMinutes() == 5);
  cb("111", "ap5", PANEL("111")); CHECK(Webhook::telemetryMinutes() == 15);
  g_net.postCode = 200; cb("111", "ap6", PANEL("111")); CHECK(has(lastText("111"), "Сервер прийняв"));
  g_net.postCode = 500; cb("111", "ap6", PANEL("111")); CHECK(has(lastText("111"), "Тест не пройшов") && has(lastText("111"), "500"));
  g_net.postCode = 200;
  { std::string oldRead = ApiCore::readToken().c_str();
    cb("111", "ap7", PANEL("111")); CHECK(has(lastText("111"), "нові токени") || has(lastText("111"), "Створити нові"));
    cb("111", "y", PANEL("111")); CHECK(oldRead != std::string(ApiCore::readToken().c_str()) && has(lastText("111"), "оновлено")); }
  // подача через API → усі підписані в Telegram дізнаються
  hw.fed = false; hw.bowl = 0; hw.bowlAfter = 24; cfg.bowlSkipG = 0; g_millis += 60000; m = g_sent.size();
  { ApiRequest rq; rq.method = "POST"; rq.path = "/api/v1/feed"; rq.auth = String("Bearer ") + ApiCore::controlToken(); ApiResponse r = ApiCore::handle(rq); CHECK(r.status == 200); }
  CHECK(shownTo(m, "111", "API погодувало вручну") == 1 && shownTo(m, "222", "API погодувало вручну") == 1);
  // подача з Telegram потрапляє в журнал із ім'ям
  hw.fed = false; g_millis += 60000; uint32_t evBefore = Events::lastId(); msg("111", "🍽 Погодувати");
  { String ev = Events::since(evBefore, 5); CHECK(has(ev.s, "\"type\":\"feed\"") && has(ev.s, "\"actor\":\"Максим\"") && has(ev.s, "\"source\":\"manual\"")); }
  // користувач без прав не бачить розділ
  for (const char* d : {"api", "ap1", "ap2", "ap3", "ap4", "ap7"}) { m = g_sent.size(); cb("222", d, 1); CHECK(sentTo(m, "222", "Недостатньо прав") == 1); }
  { bool leak = false; for (auto& sm : g_sent) if (F(sm, "chat_id") == "222" && (has(F(sm, "text"), ApiCore::readToken().c_str()) || has(F(sm, "text"), ApiCore::controlToken().c_str()))) leak = true; CHECK(!leak); }   // токени бачить лише власник

  printf("15) сертифікати: вимкнено за замовчуванням, вмикається з перевіркою зв'язку, відкат при збої, автовідключення при старті\n");
  CHECK(!cfg.tlsVerify);
  msg("111", "⚙️ Меню");
  CHECK(replyButton("111", "🔓 Сертифікати") && has(lastText("111"), "Налаштування"));
  msg("111", "🔓 Сертифікати");
  CHECK(cfg.tlsVerify && has(lastText("111"), "Перевірку сертифікатів увімкнено") &&
        replyButton("111", "🔐 Сертифікати"));
  msg("111", "🔐 Сертифікати");
  CHECK(!cfg.tlsVerify && has(lastText("111"), "вимкнено") &&
        replyButton("111", "🔓 Сертифікати"));
  g_tlsFailWhenVerified = true;                                    // з перевіркою зв'язку немає — не лишаємо годівницю «німою»
  msg("111", "🔓 Сертифікати");
  CHECK(!cfg.tlsVerify && has(lastText("111"), "Лишаю вимкненою") &&
        replyButton("111", "🔓 Сертифікати"));
  g_tlsFailWhenVerified = false;
  Tls::setClockForTest([]() -> time_t { return 1000; });           // годинник не синхронізовано
  msg("111", "🔐 Сертифікати");
  CHECK(!cfg.tlsVerify && has(lastText("111"), "Годинник ще не синхронізовано"));
  Tls::setClockForTest(nullptr);
  m = g_sent.size(); cb("222", "tls", 1); CHECK(sentTo(m, "222", "Недостатньо прав") == 1);

  // самоперевірка після запуску: ввімкнено, зв'язок із перевіркою зламався → вимикаємо й повідомляємо власника
  cfg.tlsVerify = true; g_tlsFailWhenVerified = true; BotUi::begin(); m = g_sent.size(); step();
  CHECK(!cfg.tlsVerify && shownTo(m, "111", "вимкнено автоматично") == 1);
  // з перевіркою все гаразд → лишається ввімкненою, без повідомлень
  cfg.tlsVerify = true; g_tlsFailWhenVerified = false; BotUi::begin(); m = g_sent.size(); step();
  CHECK(cfg.tlsVerify && shownTo(m, "111", "вимкнено автоматично") == 0);
  // мережі немає зовсім — причина не в сертифікатах, нічого не чіпаємо
  cfg.tlsVerify = true; g_tgDown = true; BotUi::begin(); m = g_sent.size(); step();
  CHECK(cfg.tlsVerify); g_tgDown = false; cfg.tlsVerify = false;

  printf("\n%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
