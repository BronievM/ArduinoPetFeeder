#include "bot_ui.h"
#include "config.h"
#include "credentials.h"
#include "settings.h"
#include "led.h"
#include "dosing.h"
#include "schedule.h"
#include "controller.h"
#include "bootwatch.h"
#include "users.h"
#include "api_core.h"
#include "api_server.h"
#include "webhook.h"
#include "tls.h"
#include "events.h"
#include <math.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
#include <Preferences.h>

static WiFiClientSecure secureClient;
// Токен береться з пам'яті пристрою, тож бот створюється при першому зверненні (після Credentials::begin()),
// а не під час статичної ініціалізації.
static UniversalTelegramBot* botInstance = nullptr;
static UniversalTelegramBot& botRef() {
  if (!botInstance) botInstance = new UniversalTelegramBot(Credentials::botToken(), secureClient);
  return *botInstance;
}
#define bot botRef()

// ============================================================================
//  Як це працює (щоб не було спаму в чаті)
//
//  • Нижня reply-клавіатура змінюється разом із меню: навігація й «Назад» живуть у ній,
//    а не в inline-кнопках повідомлення. Натиснуті тексти бот видаляє після обробки.
//  • Панель показує стан і дії поточного розділу; inline-кнопки лишаються для дій,
//    підтверджень і введення значень.
//  • Нова панель з'являється внизу чату, а стара видаляється → кнопки є тільки
//    під останньою.
//  • «✖️ Закрити» видаляє панель. Критичні повідомлення (аварія подачі, нестача
//    корму) самі не видаляються.
//  • Звіт про подачу: попередній звичайний звіт видаляється, коли приходить новий.
//    Звіти з проблемою (мотор, заклинило) лишаються.
//  • Короткі підказки («Не зрозумів», «Щойно годували») зникають при наступній дії.
//  • Повідомлення «я запустилась» НЕ надсилається. Пишемо лише коли є що сказати:
//    аварійний ресет, або світло зникало і через це пропущено планову подачу
//    (див. bootwatch.cpp). Звичайне вмикання після відключення — тихо.
//  • УВАГА: клієнт Telegram показує нижню клавіатуру, поки існує повідомлення, яке її
//    принесло. При зміні меню спершу надсилається новий «якір» клавіатури, а тоді
//    видаляється попередній.
// ============================================================================

enum AwaitState {
  AWAIT_NONE, AWAIT_WEBHOOK_URL, AWAIT_BOWL, AWAIT_PORTION, AWAIT_PORTION_G, AWAIT_CAL_DOSE, AWAIT_CAL_EMPTY, AWAIT_CAL_WEIGHT,
  AWAIT_SCHED_TIME, AWAIT_RTC_TIME, AWAIT_CAPACITY, AWAIT_GRAMS, AWAIT_LOWPCT
};

static AwaitState awaitState = AWAIT_NONE;

enum UiScreen {
  SCREEN_NONE,       // панелі немає
  SCREEN_STATUS,
  SCREEN_HOPPER,
  SCREEN_SCHEDULE,
  SCREEN_MODULES,
  SCREEN_SONAR,
  SCREEN_RTC,
  SCREEN_SCALE,
  SCREEN_SETTINGS,
  SCREEN_FIRMWARE,   // прошивка: версія, оновлення по мережі, відкат (лише головний адмін)
  SCREEN_PORTION,    // розмір порції: грами / оберти / калібрування дозатора
  SCREEN_USERS,      // список користувачів (лише головний адмін)
  SCREEN_USER,       // один користувач
  SCREEN_INVITE,     // запрошення
  SCREEN_WIZARD,     // майстер початкового налаштування
  SCREEN_API         // API та інтеграції: токени, вебхук (лише головний адмін)
};

static UiScreen currentScreen = SCREEN_NONE;
static UiScreen backScreen = SCREEN_NONE;   // куди веде «⬅️ Назад» (NONE = закрити)
static String pendingConfirm;
static unsigned long pendingAt = 0;
static String outbox;
static bool started = false;
static unsigned long lastBotCheck = 0;
static unsigned long lastOutboxTry = 0;
static bool tlsChecked = false;        // самоперевірка сертифікатів після запуску виконана
static const unsigned long BOT_CHECK_INTERVAL = 500;

// ---- відстеження повідомлень бота в чаті ----
static int  panelId = 0;          // повідомлення-панель з inline-кнопками
static bool panelLast = false;    // панель — останнє повідомлення бота (внизу чату)
static int  reportId = 0;         // останній звіт про подачу
static bool reportKeep = false;   // true = звіт критичний, автоматично не видаляти
static int  alertId = 0;          // останнє сповіщення про бункер (з кнопками)
static int  bootNoticeId = 0;     // сповіщення про аварійний ресет / пропущені подачі
static int  kbId = 0;             // повідомлення, яке «тримає» нижню клавіатуру — НІКОЛИ не видаляти
static String kbLayout;
static int  noticeId = 0;         // тимчасова підказка
static bool noticeOnPanel = false;
static String cbId;               // id поточного callback-запиту (поки не відповіли)
static int  cbMsgId = 0;          // повідомлення, під яким натиснули кнопку
static bool inCallback = false;

static const size_t JSON_DOC = 5120;

// Усе, що стосується заліза, — тільки через Controller.
static const Controller::Module M_RTC   = Controller::MODULE_RTC;
static const Controller::Module M_SCALE = Controller::MODULE_SCALE;
static const Controller::Module M_SONAR = Controller::MODULE_SONAR;
static bool modActive(Controller::Module m) { return Controller::moduleState(m) == MOD_OK; }

// ============================================================================
//  Кілька користувачів
//  Змінні вище (панель, підказка, звіт, якір клавіатури, екран...) — це стан ОДНОГО чату.
//  У кожного користувача він свій. Перед обробкою повідомлення ми «завантажуємо» сесію
//  цього користувача в ці змінні, після — зберігаємо назад (activate()). Увесь решта код
//  працює з «поточним» користувачем і про інших не знає.
// ============================================================================
struct Session {
  AwaitState awaitState = AWAIT_NONE;
  UiScreen currentScreen = SCREEN_NONE;
  UiScreen backScreen = SCREEN_NONE;
  String pendingConfirm;
  unsigned long pendingAt = 0;
  int  panelId = 0;
  bool panelLast = false;
  int  reportId = 0;
  bool reportKeep = false;
  int  alertId = 0;
  int  bootNoticeId = 0;
  int  kbId = 0;
  String kbLayout;
  int  noticeId = 0;
  bool noticeOnPanel = false;
};

static Session sess[Users::MAX];
static int curUser = -1;            // чия сесія зараз у змінних вище (-1 = ще нічия)
static int selUser = 0;             // якого користувача відкрито на екрані керування
static String lastFeedBy;           // хто годував востаннє (для статусу)

static void storeSession() {
  if (curUser < 0) return;
  Session& x = sess[curUser];
  x.awaitState = awaitState;   x.currentScreen = currentScreen;   x.backScreen = backScreen;
  x.pendingConfirm = pendingConfirm;   x.pendingAt = pendingAt;
  x.panelId = panelId;   x.panelLast = panelLast;   x.reportId = reportId;   x.reportKeep = reportKeep;
  x.alertId = alertId;   x.bootNoticeId = bootNoticeId;   x.kbId = kbId;
  x.kbLayout = kbLayout;
  x.noticeId = noticeId;   x.noticeOnPanel = noticeOnPanel;
}

static void loadSession(int i) {
  Session& x = sess[i];
  awaitState = x.awaitState;   currentScreen = x.currentScreen;   backScreen = x.backScreen;
  pendingConfirm = x.pendingConfirm;   pendingAt = x.pendingAt;
  panelId = x.panelId;   panelLast = x.panelLast;   reportId = x.reportId;   reportKeep = x.reportKeep;
  alertId = x.alertId;   bootNoticeId = x.bootNoticeId;   kbId = x.kbId;
  kbLayout = x.kbLayout;
  noticeId = x.noticeId;   noticeOnPanel = x.noticeOnPanel;
}

static void activate(int i) {
  if (i < 0 || i >= Users::MAX || i == curUser) return;
  storeSession();
  loadSession(i);
  curUser = i;
}

static String chatOf(int i) { return Users::at(i).id; }
static bool can(Perm p) { return curUser >= 0 && Users::can(curUser, p); }

static const char* BTN_FEED   = "🍽 Погодувати";
static const char* BTN_STATUS = "📟 Статус";
static const char* BTN_HOPPER = "🪣 Бункер";
static const char* BTN_SCHED  = "📅 Розклад";
static const char* BTN_MENU   = "⚙️ Меню";
static const char* BTN_BACK   = "⬅️ Назад";
static const char* BTN_HOME   = "🏠 Головне меню";

// Постійна клавіатура внизу (звичайна reply-клавіатура).
static const char* MAIN_KB =
  "[[\"🍽 Погодувати\",\"📟 Статус\"],[\"⚙️ Меню\"]]";

static String fmtG(float g);

static String moduleButtonLabel(const String& name, ModState state) {
  const char* icon = state == MOD_OK ? "🟢" : state == MOD_ABSENT ? "🔴" : "⏸️";
  return String(icon) + " " + name;
}

static String ledButtonLabel() {
  switch (Controller::ledMode()) {
    case 0: return "⚫ Світлодіод: вимкнено";
    case 1: return "🔴 Світлодіод: лише помилки";
    default: return "💡 Світлодіод: усі стани";
  }
}

static String tlsButtonLabel() {
  return Tls::verifyEnabled() ? "🔐 TLS: перевірка увімкнена" : "🔓 TLS: перевірка вимкнена";
}

static String hopperButtonLabel() {
  HopperInfo h = Controller::hopper();
  if (!h.known) return "🪣 Бункер: ?";
  return "🪣 Бункер: " + String(h.percent) + "%";
}

static String scheduleButtonLabel() {
  int n = Schedule::enabledCount();
  return n > 0 ? "📅 Розклад: " + String(n) + "×" : "📅 Розклад: порожній";
}

static String portionButtonLabel() {
  float target = Controller::portionTargetGrams();
  if (target > 0) return "🌀 Порція: " + fmtG(target) + " г";
  return "🌀 Порція: " + fmtG(Controller::portionRevolutions()) + " об.";
}

static String apiButtonLabel() {
  return ApiCore::enabled() ? "🔌 API: увімкнено" : "🔌 API: вимкнено";
}

static String firmwareButtonLabel() {
  return "⬆️ Прошивка: " + String(Controller::firmwareVersion());
}

struct ReplyKb {
  String rows;
  void add(const String& a, const String& b = "") {
    if (rows.length()) rows += ",";
    rows += "[\"" + a + "\"";
    if (b.length()) rows += ",\"" + b + "\"";
    rows += "]";
  }
  String str() const { return "[" + rows + "]"; }
};

// Нижня клавіатура змінюється разом із вкладеним меню.
static String keyboardFor(Role r) {
  if (r != ROLE_ADMIN) {
    if (r == ROLE_USER)
      return String("[[\"") + BTN_FEED + "\",\"" + BTN_STATUS + "\"],[\"" + BTN_HOPPER + "\",\"" + BTN_SCHED + "\"]]";
    return String("[[\"") + BTN_STATUS + "\",\"" + BTN_HOPPER + "\"],[\"" + BTN_SCHED + "\"]]";
  }

  ReplyKb k;
  switch (currentScreen) {
    case SCREEN_SETTINGS:
      k.add(hopperButtonLabel(), scheduleButtonLabel());
      k.add(portionButtonLabel(), "🔌 Датчики");
      if (can(PERM_USERS)) k.add("👥 Користувачі", firmwareButtonLabel());
      k.add(ledButtonLabel(), "🧭 Майстер");
      if (can(PERM_API)) k.add(apiButtonLabel(), tlsButtonLabel());
      k.add(BTN_HOME);
      return k.str();
    case SCREEN_MODULES:
      k.add(moduleButtonLabel("RTC", Controller::moduleState(M_RTC)),
            moduleButtonLabel("Вага", Controller::moduleState(M_SCALE)));
      k.add(moduleButtonLabel("Сонар", Controller::moduleState(M_SONAR)), "🔍 Знайти модулі");
      k.add(BTN_BACK);
      return k.str();
    case SCREEN_HOPPER:
      k.add("📏 Сонар");
      k.add(BTN_BACK);
      return k.str();
    case SCREEN_SCHEDULE:
      k.add("🕒 Час / RTC");
      k.add(BTN_BACK);
      return k.str();
    case SCREEN_USERS:
      for (int i = 1; i < Users::MAX; i++)
        if (Users::at(i).used) k.add("👤 Користувач " + String(i));
      k.add("➕ Запросити", BTN_BACK);
      return k.str();
    case SCREEN_USER:
    case SCREEN_INVITE:
    case SCREEN_RTC:
    case SCREEN_SCALE:
    case SCREEN_SONAR:
    case SCREEN_PORTION:
    case SCREEN_FIRMWARE:
    case SCREEN_API:
      k.add(BTN_BACK);
      return k.str();
    default:
      return String(MAIN_KB);
  }
}

// ============================================================================
//  Низькорівневі виклики Telegram API
//  (власні, з одним запитом: вбудований sendMessage бібліотеки при будь-якій
//   помилці повторює спроби до 8 секунд, а видаляти повідомлення не вміє)
// ============================================================================

static String tgPost(const char* cmd, DynamicJsonDocument& doc, bool retry = true) {
  String r;
  for (int i = 0; i < (retry ? 2 : 1) && r.length() == 0; i++) {
    r = bot.sendPostToTelegram(bot.buildCommand(cmd), doc.as<JsonObject>());
    secureClient.stop();   // як closeClient() у бібліотеці: не лишаємо хвостів відповіді
  }
  return r;
}

static bool respOk(const String& r) {
  return r.indexOf("\"ok\":true") >= 0;
}

// getMe — найлегший запит до Telegram; true, якщо зв'язок є.
static bool pingTelegram() {
  DynamicJsonDocument d(64);
  return respOk(tgPost("getMe", d, false));
}

// Перезапускаємо з'єднання бота з поточними налаштуваннями перевірки сертифіката.
static void reconfigureTelegramTls() {
  secureClient.stop();
  Tls::configure(secureClient, Tls::GROUP_TELEGRAM);
}

// Відповідь може бути обрізана, але message_id іде на самому початку.
static int respMsgId(const String& r) {
  int i = r.indexOf("\"message_id\":");
  if (i < 0) return 0;
  return r.substring(i + 13).toInt();
}

static void delMsg(const String& chat, int id) {
  if (id <= 0) return;
  DynamicJsonDocument d(256);
  d["chat_id"] = chat;
  d["message_id"] = id;
  tgPost("deleteMessage", d);
}

// Надсилає нове повідомлення. Повертає його id або 0.
static int sendMsg(const String& chat, const String& text, const String& ikb = "") {
  DynamicJsonDocument d(JSON_DOC);
  d["chat_id"] = chat;
  d["text"] = text;
  if (ikb.length()) d.createNestedObject("reply_markup")["inline_keyboard"] = serialized(ikb);
  String r = tgPost("sendMessage", d, false);
  if (!respOk(r)) return 0;
  panelLast = false;       // під панеллю з'явилось інше повідомлення
  noticeOnPanel = false;
  return respMsgId(r);
}

// Повідомлення + постійна клавіатура внизу (для /start і запуску).
static int sendReplyKb(const String& chat, const String& text, const String& kbJson) {
  DynamicJsonDocument d(JSON_DOC);
  d["chat_id"] = chat;
  d["text"] = text;
  JsonObject rm = d.createNestedObject("reply_markup");
  rm["keyboard"] = serialized(kbJson);
  rm["resize_keyboard"] = true;
  rm["is_persistent"] = true;
  String r = tgPost("sendMessage", d, false);
  if (!respOk(r)) return 0;
  panelLast = false;
  noticeOnPanel = false;
  return respMsgId(r);
}

// Відправка, яка НЕ чіпає стан поточної сесії (для чужих чатів: незнайомі, видалені, адмін-сповіщення).
static int sendRaw(const String& chat, const String& text) {
  DynamicJsonDocument d(1024);
  d["chat_id"] = chat;
  d["text"] = text;
  String r = tgPost("sendMessage", d, false);
  return respOk(r) ? respMsgId(r) : 0;
}

// Повідомлення, яке заодно прибирає нижню клавіатуру (коли людині закрили доступ).
static void sendRemoveKb(const String& chat, const String& text) {
  DynamicJsonDocument d(1024);
  d["chat_id"] = chat;
  d["text"] = text;
  d.createNestedObject("reply_markup")["remove_keyboard"] = true;
  tgPost("sendMessage", d, false);
}

// Змінює текст і кнопки існуючого повідомлення. Порожній ikb = прибрати кнопки.
static bool editMsg(const String& chat, int id, const String& text, const String& ikb) {
  DynamicJsonDocument d(JSON_DOC);
  d["chat_id"] = chat;
  d["message_id"] = id;
  d["text"] = text;
  String mk = ikb.length() ? ikb : String("[]");
  d.createNestedObject("reply_markup")["inline_keyboard"] = serialized(mk);
  String r = tgPost("editMessageText", d);
  // «message is not modified» — це не помилка, просто нічого міняти
  return respOk(r) || r.indexOf("not modified") >= 0;
}

static void answerNow(const String& text = "") {
  if (!cbId.length()) return;
  DynamicJsonDocument d(512);
  d["callback_query_id"] = cbId;
  if (text.length()) d["text"] = text;
  cbId = "";
  tgPost("answerCallbackQuery", d);
}

// ---- inline-клавіатури ----
static String ib(const String& label, const String& data) {
  return "{\"text\":\"" + label + "\",\"callback_data\":\"" + data + "\"}";
}

struct Kb {
  String s;
  void add(const String& a, const String& b = "") {
    if (s.length()) s += ",";
    s += "[" + a;
    if (b.length()) s += "," + b;
    s += "]";
  }
  String str() const { return "[" + s + "]"; }
};

static String withNote(const String& note, const String& text) {
  return note.length() ? note + "\n\n" + text : text;
}

// ---- тимчасові підказки ----
static void clearNotice(const String& chat) {
  if (noticeId <= 0) return;
  delMsg(chat, noticeId);
  noticeId = 0;
  if (noticeOnPanel) panelLast = true;   // після видалення підказки панель знову внизу
  noticeOnPanel = false;
}

static void notice(const String& chat, const String& text) {
  clearNotice(chat);
  bool was = panelLast;
  int id = sendMsg(chat, text);
  if (id > 0) {
    noticeId = id;
    noticeOnPanel = was && panelId > 0;
  }
}

// Повідомлення з постійною клавіатурою. Не є підказкою і не видаляється автоматично.
// Id зберігається в пам'яті пристрою, щоб після перезавантаження прибрати попередній
// якір (але лише ПІСЛЯ того, як новий успішно надіслано, — клавіатура не блимає).
static String keyboardTitle() {
  switch (currentScreen) {
    case SCREEN_SETTINGS: return "⚙️ Налаштування";
    case SCREEN_MODULES: return "🔌 Датчики";
    case SCREEN_HOPPER: return "🪣 Бункер";
    case SCREEN_SCHEDULE: return "📅 Розклад";
    case SCREEN_USERS: return "👥 Користувачі";
    case SCREEN_USER: return "👤 Користувач";
    case SCREEN_INVITE: return "➕ Запрошення";
    case SCREEN_RTC: return "🕒 RTC";
    case SCREEN_SCALE: return "⚖️ Вага";
    case SCREEN_SONAR: return "📏 Сонар";
    case SCREEN_PORTION: return "🌀 Розмір порції";
    case SCREEN_FIRMWARE: return "⬆️ Прошивка";
    case SCREEN_API: return "🔌 API та інтеграції";
    default: return "⌨️ Головне меню";
  }
}

static void anchorKeyboard(const String& chat, const String& text, bool force = false, int* replacedId = nullptr) {
  if (replacedId) *replacedId = 0;
  String layout = keyboardFor(Users::at(curUser).role);
  if (!force && kbLayout == layout) return;

  int id = sendReplyKb(chat, text, layout);
  if (id <= 0) return;

  int old = kbId;
  if (old <= 0) old = Users::at(curUser).kbId;
  Users::setKbId(curUser, id);
  if (old > 0 && old != id) {
    if (replacedId) *replacedId = old;
    else delMsg(chat, old);
  }
  kbId = id;
  kbLayout = layout;
}

// ---- панель ----
// Редагує панель на місці, якщо вона внизу; інакше прибирає стару і шле нову.
static void showPanel(const String& chat, const String& text, const String& ikb) {
  int replacedKeyboard = 0;
  if (kbId <= 0 || kbLayout != keyboardFor(Users::at(curUser).role))
    anchorKeyboard(chat, keyboardTitle(), false, &replacedKeyboard);
  if (panelId > 0 && panelLast) {
    if (editMsg(chat, panelId, text, ikb)) {
      if (replacedKeyboard > 0) delMsg(chat, replacedKeyboard);
      return;
    }
    panelId = 0;                 // редагування не вдалось (видалено вручну) — шлемо нову
  } else if (panelId > 0) {
    delMsg(chat, panelId);       // стара панель лишилась вище в чаті
    panelId = 0;
  }
  int id = sendMsg(chat, text, ikb);
  if (id > 0) {
    panelId = id;
    panelLast = true;
  }
  if (replacedKeyboard > 0) delMsg(chat, replacedKeyboard);
}

static void closePanel(const String& chat) {
  int id = inCallback ? cbMsgId : panelId;
  delMsg(chat, id);
  if (id == panelId) {
    panelId = 0;
    panelLast = false;
  }
  currentScreen = SCREEN_NONE;
  backScreen = SCREEN_NONE;
  awaitState = AWAIT_NONE;
  pendingConfirm = "";
  int replacedKeyboard = 0;
  anchorKeyboard(chat, keyboardTitle(), false, &replacedKeyboard);
  if (replacedKeyboard > 0) delMsg(chat, replacedKeyboard);
}

// ============================================================================
//  Екрани
// ============================================================================

static void showStatus(const String& chat, const String& note = "");
static void showHopperMenu(const String& chat, const String& note = "");
static void showScheduleMenu(const String& chat, const String& note = "");
static void showModulesMenu(const String& chat, const String& note = "");
static void showSonarMenu(const String& chat, const String& note = "");
static void showRtcMenu(const String& chat, const String& note = "");
static void showScaleMenu(const String& chat, const String& note = "");
static void showSettingsMenu(const String& chat, const String& note = "");
static void showPortionMenu(const String& chat, const String& note = "");
static void showFirmwareMenu(const String& chat, const String& note = "");
static void showWizard(const String& chat, const String& note = "");
static void showApiMenu(const String& chat, const String& note = "");
static void doOta(const String& chat);   // визначена нижче, разом із прийомом файлу
static String otaUrl, otaName;           // посилання на файл (може містити токен бота) — лише в RAM, у чат не виводиться
static uint32_t otaSize = 0;
static unsigned long otaOfferAt = 0;
static Ota::Release ghRel;               // результат останньої перевірки GitHub
static bool ghHave = false;
static unsigned long ghAt = 0;
static void showUsersMenu(const String& chat, const String& note = "");
static void showUserMenu(const String& chat, const String& note = "");
static void showInviteMenu(const String& chat, const String& note = "");
static String fmtDuration(uint32_t sec);

// Які екрани доступні за правами (захист і від старих кнопок після зміни ролі).
static bool screenAllowed(UiScreen s) {
  switch (s) {
    case SCREEN_MODULES: case SCREEN_SONAR: case SCREEN_RTC:
    case SCREEN_SCALE:   case SCREEN_SETTINGS:   case SCREEN_PORTION:   case SCREEN_WIZARD:
      return can(PERM_SETTINGS);
    case SCREEN_USERS: case SCREEN_USER: case SCREEN_INVITE:
      return can(PERM_USERS);
    case SCREEN_FIRMWARE:
      return can(PERM_OTA);
    case SCREEN_API:
      return can(PERM_API);
    default:
      return can(PERM_VIEW);
  }
}

static void showCurrentScreen(const String& chat, const String& note = "") {
  if (currentScreen != SCREEN_NONE && !screenAllowed(currentScreen)) {   // роль змінилась, поки панель була відкрита
    currentScreen = SCREEN_STATUS;
    backScreen = SCREEN_NONE;
  }
  switch (currentScreen) {
    case SCREEN_STATUS:   showStatus(chat, note); break;
    case SCREEN_HOPPER:   showHopperMenu(chat, note); break;
    case SCREEN_SCHEDULE: showScheduleMenu(chat, note); break;
    case SCREEN_MODULES:  showModulesMenu(chat, note); break;
    case SCREEN_SONAR:    showSonarMenu(chat, note); break;
    case SCREEN_RTC:      showRtcMenu(chat, note); break;
    case SCREEN_SCALE:    showScaleMenu(chat, note); break;
    case SCREEN_SETTINGS: showSettingsMenu(chat, note); break;
    case SCREEN_PORTION:  showPortionMenu(chat, note); break;
    case SCREEN_FIRMWARE: showFirmwareMenu(chat, note); break;
    case SCREEN_WIZARD:   showWizard(chat, note); break;
    case SCREEN_API:      showApiMenu(chat, note); break;
    case SCREEN_USERS:    showUsersMenu(chat, note); break;
    case SCREEN_USER:     showUserMenu(chat, note); break;
    case SCREEN_INVITE:   showInviteMenu(chat, note); break;
    default:
      if (inCallback) {                            // кнопка зі старої панелі
        backScreen = SCREEN_NONE;
        showStatus(chat, note);
      }
      else if (note.length()) notice(chat, note);
      break;
  }
}

static void sendPrompt(const String& chat, const String& text) {
  Kb k;
  k.add(ib("❌ Скасувати", "can"));
  showPanel(chat, text, k.str());
}

// Текст без кнопок (поки виконується довга дія).
static void showBusy(const String& chat, const String& text) {
  showPanel(chat, text, "");
}

static void askConfirm(const String& chat, const String& text, const String& action) {
  pendingConfirm = action;
  pendingAt = millis();
  Kb k;
  k.add(ib("✅ Так", "y"), ib("❌ Ні", "n"));
  showPanel(chat, text, k.str());
}

static bool takeConfirm(const String& chat, const String& action) {
  bool ok = pendingConfirm == action && millis() - pendingAt < CONFIRM_TIMEOUT_MS;
  pendingConfirm = "";
  if (!ok) showCurrentScreen(chat, "⌛ Запит застарів — повтори дію.");
  return ok;
}

static bool parsePositive(String s, float& out) {
  s.replace(',', '.');
  s.trim();
  out = s.toFloat();
  return out > 0;
}

static String stateShort(ModState s) {
  if (s == MOD_OK) return "✅";
  if (s == MOD_ABSENT) return "не знайдено";
  return "вимкнено";
}

static String stateLabel(ModState s) {
  if (s == MOD_OK) return "✅ працює";
  if (s == MOD_ABSENT) return "⚠️ не знайдено";
  return "⏸ вимкнено";
}

static String uptimeLine() {
  unsigned long sec = millis() / 1000;
  unsigned d = sec / 86400, h = (sec / 3600) % 24, m = (sec / 60) % 60;
  char buf[24];
  if (d) snprintf(buf, sizeof(buf), "%ud %02u:%02u", d, h, m);
  else snprintf(buf, sizeof(buf), "%02u:%02u", h, m);
  return String("⏱ Працює: ") + buf;
}

static String moduleSummary() {
  return "🔍 Модулі: RTC " + stateShort(Controller::moduleState(M_RTC)) +
         " · Вага " + stateShort(Controller::moduleState(M_SCALE)) +
         " · Сонар " + stateShort(Controller::moduleState(M_SONAR));
}

static String timeLine() {
  struct tm t;
  if (!Controller::now(t)) return "🕒 Час: не синхронізовано (немає RTC/NTP)";
  char buf[40];
  snprintf(buf, sizeof(buf), "%02d.%02d.%04d %02d:%02d",
           t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, t.tm_hour, t.tm_min);
  String s = "🕒 " + String(buf) + " (" + Controller::timeSource() + ")";
  if (Controller::rtcLostPower()) s += "\n⚠️ RTC втратив живлення — синхронізуй час";
  return s;
}

static String hopperLine(const HopperInfo& h) {
  if (h.known) {
    String s = "🪣 Бункер: ≈ " + String(h.percent) + "% (" +
               (h.fromSonar ? "сонар" : "лічильник порцій") + ")";
    if (h.remainingG >= 0) s += ", ≈ " + String((int)(h.remainingG + 0.5f)) + " г";
    return s;
  }
  ModState ss = Controller::moduleState(M_SONAR);
  if (ss == MOD_OK) {
    if (h.distanceCm >= 0)
      return "🪣 Бункер: до корму " + String(h.distanceCm, 1) + " см — відкалібруй сонар (⚙️ Меню → 🔌 Датчики → 📏 Сонар)";
    return "🪣 Бункер: сонар не відповідає";
  }
  if (ss == MOD_ABSENT) return "🪣 Бункер: сонар не знайдено (⚙️ Меню → 🔌 Датчики → 📏 Сонар)";
  return "🪣 Бункер: сонар вимкнено (⚙️ Меню → 🔌 Датчики → 📏 Сонар)";
}

static String forecastLine(const HopperInfo& h) {
  if (!h.known) return "";
  if (h.portionsLeft < 0)
    return "⏳ Щоб порахувати, на скільки вистачить, увімкни вагу або вкажи «Грам/порція»";
  String s = "⏳ Залишилось ≈ " + String((int)(h.portionsLeft + 0.5f)) + " порцій";
  if (h.daysLeft >= 0) s += " (≈ " + String(h.daysLeft, 1) + " дн.)";
  else s += " (розклад порожній — днів не порахувати)";
  return s;
}

// ---- порція: показуємо так, як її задали ----
static String fmtG(float g) {
  char b[16];
  if (fabsf(g - roundf(g)) < 0.05f) snprintf(b, sizeof(b), "%.0f", g);
  else snprintf(b, sizeof(b), "%.1f", g);
  return String(b);
}

// «25 г (≈ 3.12 обертів)» / «3.00 обертів (≈ 24 г)» / «3.00 обертів»
static String portionText() {
  float rev = Controller::portionRevolutions();
  float tg = Controller::portionTargetGrams();
  float gp = Controller::gramsPerPortion();
  if (tg > 0) return fmtG(tg) + " г (≈ " + String(rev, 2) + " обертів)";
  if (gp > 0) return String(rev, 2) + " обертів (≈ " + fmtG(gp) + " г)";
  return String(rev, 2) + " обертів";
}

static String feedReportText(bool manual, const FeedResult& r) {
  if (r.scaleBlocked)
    return "⛔ Подачу заблоковано: вага не відкалібрована.\nСпершу відкалібруй вагу в меню «⚙️ Меню → 🔌 Датчики → Вага».";
  if (r.bowlRemoved)
    return "⛔ Подачу заблоковано: основну миску знято або вага показує від'ємне значення (" +
           fmtG(r.bowlG) + " г).\nПоверни миску і спробуй ще раз.";
  if (r.skipped)
    return String("⏭ ") + (manual ? "Ручну" : "Планову") + " подачу пропущено: у мисці ще " + fmtG(r.bowlG) + " г (ліміт " +
           fmtG(Controller::bowlSkipGrams()) + " г).\nКорм не з'їдено — наступна подача за розкладом.";
  String m;
  if (!r.motorOk) m = "❌ Помилка подачі: мотор не завершив рух (перевір шнек і драйвер).\n";
  else m = manual ? "🍽 Ручна подача виконана.\n" : "⏰ Планова подача виконана.\n";
  m += "🌀 Порція: " + portionText() + "\n";
  if (!modActive(M_SCALE)) {
    m += "⚖️ Вагу вимкнено або не знайдено.\n";
  } else if (!r.weightKnown) {
    m += "⚖️ Не вдалось зчитати вагу.\n";
  } else {
    m += "⚖️ Видано: " + String(r.deltaG, 1) + " г · у мисці: " + String(r.bowlG, 1) + " г\n";
    if (r.suspectJam)
      m += "⚠️ Вага майже не змінилась — перевір, чи є корм у бункері і чи не заклинило шнек.\n";
  }
  HopperInfo h = Controller::hopper();
  m += hopperLine(h) + "\n";
  String f = forecastLine(h);
  if (f.length()) m += f;
  return m;
}

// Звіт із проблемою не видаляємо автоматично.
static bool feedCritical(const FeedResult& r) {
  return !r.motorOk || (r.weightKnown && r.suspectJam);
}

static void showSettingsMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_SETTINGS;
  String text = "⚙️ Налаштування\nОберіть розділ. Стани перемикачів показані на кнопках:";
  showPanel(chat, withNote(note, text), "");
}

static void showModulesMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_MODULES;
  ModState rs = Controller::moduleState(M_RTC);
  ModState ws = Controller::moduleState(M_SCALE);
  ModState ss = Controller::moduleState(M_SONAR);

  String text = "🔌 Датчики і модулі\n"
                "Обери модуль для деталей. Стан видно на кнопках:\n"
                "🟢 працює · 🔴 не знайдено · ⏸️ вимкнено.";
  if (rs == MOD_ABSENT || ws == MOD_ABSENT || ss == MOD_ABSENT)
    text += "\n🔴 Перевір підключення модулів.";

  Kb k;
  k.add(ib("🧹 Скинути все", "reset"));
  showPanel(chat, withNote(note, text), k.str());
}

static void showRtcMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_RTC;
  ModState rs = Controller::moduleState(M_RTC);

  String text = "🕒 Час і RTC\n";
  text += "Стан: " + stateLabel(rs) + "\n";
  text += timeLine() + "\n";
  if (rs == MOD_ABSENT)
    text += "\n⚠️ RTC не знайдено.";
  else if (rs == MOD_OFF)
    text += "\n⏸ RTC вимкнено.";
  else
    text += "\nЧас береться з RTC або інтернету.";

  Kb k;
  k.add(ib(Controller::moduleUserEnabled(M_RTC) ? "⏸ Вимкнути RTC" : "▶️ Увімкнути RTC", "e_rtc"),
        ib("🔍 Знайти RTC", "f_rtc"));
  k.add(ib("🌐 Синхр. з інтернетом", "ntp"));
  if (modActive(M_RTC)) k.add(ib("✍️ Задати вручну", "rtcset"));
  k.add(ib("🔄 Оновити", "r"));
  showPanel(chat, withNote(note, text), k.str());
}

static void showScaleMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_SCALE;
  ModState ws = Controller::moduleState(M_SCALE);

  String text = "⚖️ Вага (HX711)\n";
  text += "Стан: " + stateLabel(ws) + "\n";
  if (ws == MOD_OK) {
    float g;
    if (!Controller::scaleCalibrated()) {
      text += "⛔ Не відкалібровано: подачі заблоковано\n";
    } else if (Controller::readScale(g, 5)) {
      if (g < 0) text += "⛔ Миску знято: " + String(g, 1) + " г\n";
      else text += "У мисці: " + String(g, 1) + " г\n";
    } else {
      text += "⚠️ Вага недоступна\n";
    }
  } else if (ws == MOD_ABSENT) {
    text += "\n⚠️ Вага не знайдена.";
  } else {
    text += "\n⏸ Вага вимкнена.";
  }

  Kb k;
  k.add(ib(Controller::moduleUserEnabled(M_SCALE) ? "⏸ Вимкнути вагу" : "▶️ Увімкнути вагу", "e_scale"),
        ib("🔍 Знайти вагу", "f_scale"));
  if (ws == MOD_OK) k.add(ib("⚖️ Тарувати", "tare"), ib("🎚 Калібрувати", "cal"));
  k.add(ib("🔄 Оновити", "r"));
  showPanel(chat, withNote(note, text), k.str());
}

static void showScheduleMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_SCHEDULE;
  String text = "📅 Поточний розклад:\n";
  Kb k;
  bool any = false;

  for (int i = 0; i < MAX_SCHED; i++) {
    const SchedSlot& s = Schedule::slot(i);
    if (s.hour < 0) continue;
    any = true;
    char buf[8], code[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", s.hour, s.minute);
    snprintf(code, sizeof(code), "%02d%02d", s.hour, s.minute);
    text += String(i + 1) + ") " + buf + (s.enabled ? " ✅" : " ❌") + "\n";
    if (can(PERM_SETTINGS))
      k.add(ib("🗑 " + String(buf), "d" + String(code)),
            ib((s.enabled ? "⏸ " : "▶️ ") + String(buf), "t" + String(code)));
  }

  if (!any) text += "(порожньо)\n";
  struct tm t;
  if (!Controller::now(t))
    text += (can(PERM_SETTINGS) ? "\n⚠️ Час не синхронізовано — розклад не спрацює. Відкрий «🕒 Час / RTC» і синхронізуй."
                                : "\n⚠️ Час не синхронізовано — розклад не спрацює. Скажи адміну.");

  if (can(PERM_SETTINGS)) k.add(ib("➕ Додати час", "add"));

  showPanel(chat, withNote(note, text), k.str());
}

static void showStatus(const String& chat, const String& note) {
  currentScreen = SCREEN_STATUS;
  String text = "📟 Статус годівниці\n";
  text += timeLine() + "\n";
  text += "🍽 Сьогодні подач: " + String(Controller::feedsToday()) +
          " · остання: " + Controller::lastFeedTime() + "\n";

  HopperInfo h = Controller::hopper();
  if (h.known) {
    text += "🪣 Бункер: ≈ " + String(h.percent) + "%";
    if (h.remainingG >= 0) text += " (" + String((int)(h.remainingG + 0.5f)) + " г)";
    text += "\n";
  } else {
    text += "🪣 Бункер: немає даних\n";
  }

  float g;
  ModState ws = Controller::moduleState(M_SCALE);
  if (ws == MOD_OFF) text += "⚖️ Миска: датчик вимкнено\n";
  else if (ws == MOD_ABSENT) text += "⚠️ Миска: датчик не знайдено\n";
  else if (!Controller::scaleCalibrated()) text += "⛔ Миска: вага не відкалібрована\n";
  else if (Controller::readScale(g, 5)) {
    if (g < 0) text += "⛔ Миску знято\n";
    else text += "⚖️ У мисці: " + String(g, 1) + " г\n";
  }
  else text += "⚠️ Вага недоступна\n";

  text += "🌀 Порція: " + portionText();

  Kb k;
  k.add(ib("🔄 Оновити", "r"), ib("✖️ Закрити", "x"));
  showPanel(chat, withNote(note, text), k.str());
}

static void showHopperMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_HOPPER;
  HopperInfo h = Controller::hopper();
  String text = "🪣 Бункер\n" + hopperLine(h) + "\n";
  String f = forecastLine(h);
  float gp = Controller::gramsPerPortion();
  text += "\nЄмність: " + String(cfg.hopperCapacityG, 0) + " г · порція: " +
          (gp > 0 ? "≈ " + String(gp, 0) + " г" : String("невідомо")) +
          " · сповіщення при ≤ " + String(cfg.lowAlertPct) + "%";

  Kb k;
  if (can(PERM_REFILL)) k.add(ib("✅ Бункер заповнено", "refill"));
  if (can(PERM_SETTINGS)) {
    k.add(ib("📦 Ємність", "cap"), ib("⚖️ Грам/порція", "gpp"));
    k.add(ib("🔔 Поріг %", "low"), ib("🔄 Оновити", "r"));
  } else {
    k.add(ib("🔄 Оновити", "r"));
  }
  showPanel(chat, withNote(note, text), k.str());
}

static void showSonarMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_SONAR;
  ModState ss = Controller::moduleState(M_SONAR);

  String text = "📏 Сонар (HC-SR04)\n";
  text += "Стан: " + stateLabel(ss) + "\n";
  text += "Підключення: TRIG GPIO" + String(HCSR04_TRIG) + ", ECHO GPIO" + String(HCSR04_ECHO) + "\n";

  if (ss == MOD_OK) {
    HopperInfo h = Controller::hopper();
    text += hopperLine(h) + "\n";
    if (h.distanceCm >= 0) text += "Відстань до корму зараз: " + String(h.distanceCm, 1) + " см\n";
    text += "Збережено: повний = " +
            (cfg.sonarFullCm > 0 ? String(cfg.sonarFullCm, 1) + " см" : String("—")) +
            ", порожній = " +
            (cfg.sonarEmptyCm > 0 ? String(cfg.sonarEmptyCm, 1) + " см" : String("—")) + "\n";
    text += "\nКалібрування: 1) Наповни бункер повністю → «Зараз ПОВНИЙ». "
            "2) Коли бункер порожній → «Зараз ПОРОЖНІЙ». Кожне натискання запам'ятовує поточну відстань.";
  } else if (ss == MOD_ABSENT) {
    text += "\n⚠️ Сонар не відповідає. Перевір дроти TRIG/ECHO і живлення, потім «🔍 Знайти сонар».";
  } else {
    text += "\n⏸ Вимкнено: рівень корму рахується за кількістю обертів від останнього наповнення.";
  }

  Kb k;
  k.add(ib(Controller::moduleUserEnabled(M_SONAR) ? "⏸ Вимкнути сонар" : "▶️ Увімкнути сонар", "e_sonar"),
        ib("🔍 Знайти сонар", "f_sonar"));
  if (ss == MOD_OK) k.add(ib("📗 Зараз ПОВНИЙ", "sonfull"), ib("📕 Зараз ПОРОЖНІЙ", "sonempty"));
  k.add(ib("🔄 Оновити", "r"));
  showPanel(chat, withNote(note, text), k.str());
}

// ---- прошивка ----
static void showFirmwareMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_FIRMWARE;
  if (ghHave && millis() - ghAt > 3600000UL) ghHave = false;          // дані про реліз старіють за годину
  bool allowed = Controller::otaAllowed();
  bool gh = Controller::githubConfigured();

  String text = "⬆️ Прошивка\nВерсія: " + String(Controller::firmwareVersion()) +
                " (збірка " + Controller::firmwareBuild() + ")\n";
  text += allowed ? "🔓 Оновлення по мережі: дозволено\n" : "🔒 Оновлення по мережі: ЗАБОРОНЕНО (відкат працює й так)\n";
  if (Controller::otaAvailable())
    text += "Місце під прошивку: до " + String(Controller::otaMaxImageSize() / 1024) + " КБ.\n";
  else
    text += "⚠️ Оновлення по мережі НЕДОСТУПНЕ — у таблиці розділів немає другого слота. "
            "Один раз прошій кабелем зі схемою розділів «OTA» (PlatformIO: board_build.partitions = min_spiffs.csv).\n";
  text += Controller::otaSignatureRequired()
          ? "🔏 Підпис прошивки: вимагається ✅ (чужий або змінений файл не пройде)\n"
          : "⚠️ Підпис прошивки не налаштовано: підійде будь-який файл від власника чи з GitHub. Увімкнути: tools/gen_signing_key.py (див. OTA.md)\n";
  if (gh) text += String("GitHub: ") + Controller::githubRepo() + (Controller::otaNotifyEnabled() ? " · повідомляю про нові версії\n" : "\n");
  else text += "GitHub не підключено (GITHUB_REPO у secrets.h) — оновлення лише файлом у чат.\n";
  if (ghHave) {
    if (ghRel.newer) {
      text += "\n🆕 Доступна " + ghRel.tag + " (" + String(ghRel.assetSize / 1024) + " КБ)";
      if (ghRel.notes.length()) text += "\n" + ghRel.notes;
      text += "\n";
    } else {
      text += "\n✅ Остання версія на GitHub: " + ghRel.tag + " — оновлення не потрібне.\n";
    }
  }
  if (Controller::otaPendingConfirmation())
    text += "\n🧪 Нова прошивка ще на випробуванні: якщо вона аварійно перезавантажуватиметься, я сама поверну попередню.\n";
  String uploadName = Controller::otaSignatureRequired() ? "підписаний firmware.signed.bin" : "firmware.bin";
  text += "\nЯк оновити: або «🔍 Перевірити GitHub», або надішли сюди файл " + uploadName +
          " як документ (скріпка → Файл). Я попрошу підтвердження, завантажу, перевірю й перезавантажусь.";

  Kb k;
  if (allowed && gh && Controller::otaAvailable()) {
    if (ghHave && ghRel.newer) k.add(ib("⬇️ Встановити " + ghRel.tag, "fwi"));
    k.add(ib("🔍 Перевірити GitHub", "fwc"), ib(Controller::otaNotifyEnabled() ? "🔔 Нові версії: так" : "🔕 Нові версії: ні", "fwn"));
  }
  k.add(ib(allowed ? "🔒 Заборонити оновлення" : "🔓 Дозволити оновлення", "fwt"));
  if (Controller::otaCanRollback()) k.add(ib("↩️ Відкотити на попередню", "orb"));
  showPanel(chat, withNote(note, text), k.str());
}

// ---- майстер початкового налаштування ----
// Кожен крок — «вузол» зі станом і кнопками, що відкривають звичайні екрани (датчики, порція, бункер, розклад);
// «⬅️ Назад» із них повертає у майстер. Нічого не дублюється: усе налаштування — в тих самих екранах.
static int wizStep = 0;
static const int WIZ_LAST = 7;

static String wizModule(Controller::Module m, const char* name, const char* what) {
  ModState st = Controller::moduleState(m);
  String state = st == MOD_OK ? "✅ працює" : (st == MOD_ABSENT ? "⚠️ не знайдено" : "⏸ вимкнено");
  return String(name) + ": " + state + " — " + what + "\n";
}

static void wizAddPreset(const int (*times)[2], int n, String& added) {
  for (int i = 0; i < n; i++) {
    bool exists = false;
    for (int k = 0; k < MAX_SCHED; k++) {
      const SchedSlot& sl = Schedule::slot(k);
      if (sl.hour == times[i][0] && sl.minute == times[i][1]) exists = true;
    }
    if (exists) continue;
    if (!Schedule::add(times[i][0], times[i][1])) break;
    char b[16];
    snprintf(b, sizeof(b), "%02d:%02d", times[i][0], times[i][1]);
    if (added.length()) added += ", ";
    added += b;
  }
}

static void showWizard(const String& chat, const String& note) {
  currentScreen = SCREEN_WIZARD;
  backScreen = SCREEN_NONE;
  if (wizStep < 0) wizStep = 0;
  if (wizStep > WIZ_LAST) wizStep = WIZ_LAST;

  String text;
  Kb k;
  switch (wizStep) {
    case 0:
      text = "👋 Вітаю! Це автогодівниця.\n\nЗа кілька хвилин налаштуємо:\n"
             "1) датчики  2) час  3) порцію  4) бункер  5) розклад  6) миску\n\n"
             "Будь-який крок можна пропустити — усе змінюється потім у ⚙️ Меню. Майстер можна повторити командою /setup.";
      k.add(ib("▶️ Почати", "wn"), ib("⏭ Пропустити майстер", "wq"));
      break;

    case 1: {
      text = "🔌 Крок 1 з 6 · Датчики\n";
      text += wizModule(M_RTC, "⏱ RTC", "годинник із батарейкою, тримає час без інтернету й після відключення світла");
      text += wizModule(M_SCALE, "⚖️ Вага", "зважує миску: звіти про видане, пропуск подачі, коли корм не з'їдено, калібрування");
      text += wizModule(M_SONAR, "📏 Сонар", "міряє рівень корму в бункері й попереджає про нестачу");
      text += "\nЩо не підключено — не страшно: годівниця працює й без нього (час тоді береться з інтернету).";
      if (Controller::moduleState(M_RTC) == MOD_ABSENT || Controller::moduleState(M_SCALE) == MOD_ABSENT ||
          Controller::moduleState(M_SONAR) == MOD_ABSENT)
        text += "\n⚠️ Якщо щось має бути, але «не знайдено» — перевір дроти й натисни «🔍 Знайти».";
      k.add(ib("🔍 Знайти датчики", "wd"), ib("🔌 Керувати", "wm"));
      break;
    }

    case 2:
      text = "🕒 Крок 2 з 6 · Час\n" + timeLine() + "\nЗа часом працює розклад. Без RTC час береться з інтернету (NTP): після відключення світла він з'являється, щойно повернеться Wi-Fi.";
      k.add(ib("🌐 Синхронізувати з інтернетом", "wt"));
      if (modActive(M_RTC)) k.add(ib("🕒 Годинник RTC", "wr"));
      break;

    case 3: {
      float gpr = Controller::gramsPerRevolution();
      text = "🌀 Крок 3 з 6 · Порція\nЗараз: " + portionText() + "\n";
      text += gpr > 0 ? "1 оберт ≈ " + fmtG(gpr) + " г — порцію можна задавати в грамах."
                      : String("Щоб задавати порцію в грамах, відкалібруй дозатор (🧪 у розділі нижче): він подасть тестову порцію й визначить, скільки грамів дає один оберт.");
      k.add(ib("🌀 Налаштувати порцію", "wo"));
      break;
    }

    case 4:
      text = "🪣 Крок 4 з 6 · Бункер\nЄмність: " + fmtG(cfg.hopperCapacityG) + " г\n" + hopperLine(Controller::hopper()) + "\n"
             "У розділі вкажи ємність і (якщо є сонар) відкалібруй його: «зараз повний» і «зараз порожній».";
      k.add(ib("🪣 Налаштувати бункер", "wh"));
      break;

    case 5: {
      text = "📅 Крок 5 з 6 · Розклад\n";
      bool any = false;
      for (int i = 0; i < MAX_SCHED; i++) {
        const SchedSlot& sl = Schedule::slot(i);
        if (sl.hour < 0) continue;
        any = true;
        char b[16];
        snprintf(b, sizeof(b), "%02d:%02d", sl.hour, sl.minute);
        text += String(b) + (sl.enabled ? " ✅\n" : " ❌\n");
      }
      if (!any) text += "(порожньо — без розкладу годівниця сама не годуватиме)\n";
      text += "\nОбери готовий розклад або склади свій.";
      k.add(ib("🕗 2 рази: 08:00, 20:00", "wa"));
      k.add(ib("🕗 3 рази: 08:00, 14:00, 20:00", "wb"));
      k.add(ib("✍️ Свій розклад", "ws"));
      break;
    }

    case 6: {
      float bl = Controller::bowlSkipGrams();
      text = "🥣 Крок 6 з 6 · Миска\n";
      if (modActive(M_SCALE)) {
        text += "Якщо в мисці ще лежить корм, планова подача пропускається — щоб не перегодовувати. "
                "Скільки грамів у мисці вважати «ще не з'їдено»?\nПорада: 10–20 г (шум ваги ±2 г).\n";
        text += "Зараз: " + (bl > 0 ? fmtG(bl) + " г" : String("вимкнено"));
        k.add(ib("🚫 Вимкнено", "w0"), ib("10 г", "w10"));
        k.add(ib("20 г", "w20"), ib("40 г", "w40"));
      } else {
        text += "Ця можливість потребує ваги (⚖️), а її зараз немає. Крок можна пропустити — повернутись можна пізніше в 🌀 Розмір порції.";
      }
      break;
    }

    default: {
      text = "✅ Майже готово\n";
      text += timeLine() + "\n";
      text += "🌀 Порція: " + portionText() + "\n";
      text += "🪣 Ємність бункера: " + fmtG(cfg.hopperCapacityG) + " г\n";
      int n = Schedule::enabledCount();
      text += "📅 Подач у розкладі: " + String(n) + (n == 0 ? " ⚠️ без розкладу годівниця сама не годуватиме" : "") + "\n";
      float bl = Controller::bowlSkipGrams();
      text += "🥣 Пропуск, якщо корм у мисці: " + (bl > 0 ? "від " + fmtG(bl) + " г" : String("вимкнено")) + "\n";
      text += "\nДалі: 👥 запросити близьких (⚙️ Меню), ⬆️ оновлення прошивки по мережі.";
      k.add(ib("✅ Завершити", "wf"));
      break;
    }
  }

  if (wizStep > 0) {
    k.add(ib("⬅️ Назад", "wp"), wizStep < WIZ_LAST ? ib("➡️ Далі", "wn") : ib("⏭ Пізніше", "wq"));
    if (wizStep < WIZ_LAST) k.add(ib("✖️ Вийти з майстра", "wq"));
  }
  showPanel(chat, withNote(note, text), k.str());
}

// ---- API та інтеграції ----
static void showApiMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_API;
  bool apiOn = ApiCore::enabled();
  bool hookOn = Webhook::enabled();
  String text = "🔌 API та інтеграції\n";
  text += apiOn ? "HTTP API: ✅ увімкнено — " + Api::baseUrl() + "/api/v1/…\n" : String("HTTP API: ⏸ вимкнено\n");
  text += "Для скриптів у вашій локальній мережі (Home Assistant, Node-RED, curl). Токени: «🔑 Токени».\n";
  String u = Webhook::url();
  text += String("\n📡 Вебхук (для окремого сервера й аналітики): ") + (hookOn ? "✅ увімкнено" : "⏸ вимкнено") + "\n";
  text += u.length() ? "URL: " + u + "\n" : String("URL не задано.\n");
  int tm = Webhook::telemetryMinutes();
  text += "⏱ Телеметрія: " + (tm > 0 ? "кожні " + String(tm) + " хв" : String("вимкнено")) + "\n";
  Webhook::Stats st = Webhook::stats();
  text += "Надіслано: " + String(st.sent) + " · помилок: " + String(st.failed);
  if (st.lastCode) text += " · остання відповідь: " + String(st.lastCode);
  text += "\n\n⚠️ HTTP API працює без шифрування: тримай його лише в домашній мережі й не відкривай у інтернет.";

  Kb k;
  k.add(ib(apiOn ? "🔌 API: вимкнути" : "🔌 API: увімкнути", "ap1"), ib("🔑 Токени", "ap2"));
  k.add(ib("📡 URL вебхука", "ap3"), ib(hookOn ? "📡 Вебхук: вимкнути" : "📡 Вебхук: увімкнути", "ap4"));
  k.add(ib("⏱ Телеметрія", "ap5"), ib("🧪 Тест вебхука", "ap6"));
  k.add(ib("🔄 Нові токени", "ap7"));
  showPanel(chat, withNote(note, text), k.str());
}

// ---- розмір порції ----
static void showPortionMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_PORTION;
  float gpr = Controller::gramsPerRevolution();
  float tg = Controller::portionTargetGrams();

  String text = "🌀 Розмір порції\n" + portionText();
  text += tg > 0 ? " · грами\n" : " · оберти\n";
  if (gpr > 0) text += "1 оберт ≈ " + fmtG(gpr) + " г\n";
  else text += "Грам на оберт невідомий\n";
  text += "Ліміт порції: " + String((int)Dosing::MAX_PORTION_G) + " г\n";
  float bl = Controller::bowlSkipGrams();
  text += "🥣 Не годувати, якщо в мисці ≥ " + (bl > 0 ? fmtG(bl) + " г" : String("— (вимкнено)"));
  if (!modActive(M_SCALE)) text += " · потрібна вага";

  Kb k;
  k.add(ib("⚖️ Задати в грамах", "pg"), ib("🌀 Задати в обертах", "pr"));
  k.add(ib("🧪 Калібрувати дозатор", "pcal"), ib("🥣 Ліміт у мисці", "bl"));
  showPanel(chat, withNote(note, text), k.str());
}

// ---- користувачі (лише головний адмін) ----
static const char* notifIcon(bool n) { return n ? "🔔" : "🔕"; }

static void showUsersMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_USERS;
  String text = "👥 Користувачі\n";

  for (int i = 0; i < Users::MAX; i++) {
    const UserRec& u = Users::at(i);
    if (!u.used) continue;
    text += String(Users::roleIcon(u.role)) + " " + Users::displayName(i) + " — " + Users::roleName(u.role) +
            " " + notifIcon(u.notify) + (i == 0 ? " (ви)" : "") + "\n";
  }

  if (Users::count() == 1) text += "\nПоки що лише ви. Натисни «➕ Запросити», щоб додати людину.\n";

  text += "\n🔔 — отримує звіти про подачі й сповіщення про бункер.\n"
          "👑 адмін — усе, крім керування користувачами.\n"
          "🍽 користувач — годувати, дивитись стан, позначати «бункер заповнено».\n"
          "👀 спостерігач — лише дивитись стан.";
  if (Users::inviteActive())
    text += "\n\n🎟 Є активне запрошення (" + String(Users::roleIcon(Users::inviteRole())) + " " +
            Users::roleName(Users::inviteRole()) + "), ще " + fmtDuration(Users::inviteSecondsLeft()) + ".";

  showPanel(chat, withNote(note, text), "");
}

static void showUserMenu(const String& chat, const String& note) {
  if (selUser <= 0 || selUser >= Users::MAX || !Users::at(selUser).used) {
    showUsersMenu(chat, note);
    return;
  }
  currentScreen = SCREEN_USER;
  const UserRec& u = Users::at(selUser);
  Role next = (u.role == ROLE_VIEWER) ? ROLE_USER : (u.role == ROLE_USER) ? ROLE_ADMIN : ROLE_VIEWER;

  String text = "👤 " + Users::displayName(selUser) + "\n" +
                "Роль: " + Users::roleIcon(u.role) + " " + Users::roleName(u.role) + "\n" +
                "Сповіщення: " + (u.notify ? "🔔 увімкнено" : "🔕 вимкнено") + "\n" +
                "Chat id: " + u.id;

  Kb k;
  k.add(ib("🔄 Роль → " + String(Users::roleIcon(next)) + " " + Users::roleName(next), "ur" + String(selUser)),
        ib(u.notify ? "🔕 Вимкнути сповіщення" : "🔔 Увімкнути сповіщення", "un" + String(selUser)));
  k.add(ib("🗑 Видалити", "ud" + String(selUser)));
  showPanel(chat, withNote(note, text), k.str());
}

static void showInviteMenu(const String& chat, const String& note) {
  currentScreen = SCREEN_INVITE;
  String text;
  Kb k;

  if (Users::inviteActive()) {
    text = "🎟 Запрошення на роль: " + String(Users::roleIcon(Users::inviteRole())) + " " +
           Users::roleName(Users::inviteRole()) + "\n\n" +
           "Код:  " + Users::inviteCode() + "\n\n" +
           "Діє ще " + fmtDuration(Users::inviteSecondsLeft()) + ", працює один раз.\n" +
           "Людині треба відкрити цього бота в Telegram і надіслати йому цей код (або «/start " + Users::inviteCode() + "»).\n" +
           "Не публікуй код у загальних чатах.";
    k.add(ib("❌ Скасувати запрошення", "ivx"));
  } else {
    text = "➕ Нове запрошення\nОбери роль для нової людини:\n"
           "🍽 користувач — годує, дивиться стан, позначає «бункер заповнено»\n"
           "👀 спостерігач — тільки дивиться стан і отримує сповіщення\n"
           "👑 адмін — усе, крім керування користувачами";
    k.add(ib("🍽 Користувач", "iv2"), ib("👀 Спостерігач", "iv1"));
    k.add(ib("👑 Адмін", "iv3"));
  }
  showPanel(chat, withNote(note, text), k.str());
}

// ---- навігація між екранами ----
static UiScreen defaultBack(UiScreen s) {
  switch (s) {
    case SCREEN_MODULES: return SCREEN_SETTINGS;
    case SCREEN_PORTION: return SCREEN_SETTINGS;
    case SCREEN_FIRMWARE: return SCREEN_SETTINGS;
    case SCREEN_API:      return SCREEN_SETTINGS;
    case SCREEN_USERS:   return SCREEN_SETTINGS;
    case SCREEN_USER:
    case SCREEN_INVITE:  return SCREEN_USERS;
    case SCREEN_RTC:
    case SCREEN_SCALE:
    case SCREEN_SONAR:   return SCREEN_MODULES;
    default:             return SCREEN_NONE;
  }
}

// Відкриває екран. from = звідки прийшли (куди поверне «Назад»); NONE = за замовчуванням.
static void openScreen(const String& chat, UiScreen s, UiScreen from = SCREEN_NONE) {
  if (!screenAllowed(s)) {
    notice(chat, "⛔ Недостатньо прав для цього розділу.");
    return;
  }
  backScreen = (from != SCREEN_NONE) ? from : defaultBack(s);
  currentScreen = s;
  showCurrentScreen(chat);
}

static void goBack(const String& chat) {
  if (backScreen == SCREEN_NONE) closePanel(chat);
  else openScreen(chat, backScreen);
}

// ============================================================================
//  Сповіщення і звіти
// ============================================================================

// Критичне сповіщення про бункер — усім підписаним. Кнопка «Бункер заповнено» лише тим, хто має право.
static void sendHopperAlert(HopperAlert a, const HopperInfo& h) {
  String text = a == HOPPER_CRITICAL ? "🚨 Бункер майже порожній!\n" : "⚠️ Корм закінчується.\n";
  text += hopperLine(h) + "\n";
  String f = forecastLine(h);
  if (f.length()) text += f + "\n";
  text += "Поповни бункер.";

  int saved = curUser;
  for (int i = 0; i < Users::MAX; i++) {
    const UserRec& u = Users::at(i);
    if (!u.used || !u.notify) continue;
    activate(i);

    bool ok = false;
    if (WiFi.status() == WL_CONNECTED) {
      Kb k;
      if (can(PERM_REFILL)) k.add(ib("✅ Бункер заповнено", "refill"), ib("🪣 Бункер", "h"));
      else k.add(ib("🪣 Бункер", "h"));
      int old = alertId;
      int id = sendMsg(chatOf(i), text, k.str());
      if (id > 0) {
        if (old > 0) delMsg(chatOf(i), old);   // старе нагадування більше не потрібне
        alertId = id;
        ok = true;
      }
    }
    if (!ok && i == 0 && outbox.length() < 800) outbox += text + "\n\n";   // недоставлене адміну — в чергу
  }
  if (saved >= 0) activate(saved);
}

static String fmtDuration(uint32_t sec) {
  uint32_t m = sec / 60, h = m / 60, d = h / 24;
  char buf[32];
  if (d) snprintf(buf, sizeof(buf), "%u дн. %u год", (unsigned)d, (unsigned)(h % 24));
  else if (h) snprintf(buf, sizeof(buf), "%u год %u хв", (unsigned)h, (unsigned)(m % 60));
  else snprintf(buf, sizeof(buf), "%u хв", (unsigned)m);
  return String(buf);
}

// Після аварійного ресету — адмінам; після відключення світла з пропущеними подачами — усім підписаним.
static void sendBootNotice(const BootEvent& ev) {
  int saved = curUser;
  for (int i = 0; i < Users::MAX; i++) {
    const UserRec& u = Users::at(i);
    if (!u.used || !u.notify) continue;
    activate(i);

    String text;
    if (ev.crash && can(PERM_SETTINGS)) {
      text += "⚠️ Годівниця аварійно перезавантажилась: " + ev.reason +
              ".\nЯкщо це повторюється — перевір живлення і дроти двигуна.\n";
    }
    if (ev.hasOutage) {
      if (text.length()) text += "\n";
      text += (ev.crash ? "⏱ Годівниця не працювала ≈ " : "⚡ Світло було відсутнє ≈ ") + fmtDuration(ev.outageSec) + ".\n";
      text += "🍽 Пропущено подач: " + String(ev.missedCount) + " (" + ev.missed + ").";
    }
    if (text.length() == 0) continue;

    Kb k;
    if (ev.hasOutage && can(PERM_FEED)) k.add(ib("🍽 Погодувати зараз", "bf"), ib("👌 Зрозуміло", "bn"));
    else k.add(ib("👌 Зрозуміло", "bn"));

    bool ok = false;
    if (WiFi.status() == WL_CONNECTED) {
      int old = bootNoticeId;
      int id = sendMsg(chatOf(i), text, k.str());
      if (id > 0) {
        if (old > 0) delMsg(chatOf(i), old);
        bootNoticeId = id;
        ok = true;
      }
    }
    if (!ok && i == 0 && outbox.length() < 800) outbox += text + "\n\n";
  }
  if (saved >= 0) activate(saved);
}

// Звіт для одного користувача: попередній звичайний звіт видаляється, критичні лишаються.
static bool deliverReport(const String& chat, const String& text, bool critical) {
  int oldId = reportId;
  bool oldKeep = reportKeep;
  int id = sendMsg(chat, text);
  if (id <= 0) return false;
  if (oldId > 0 && !oldKeep) delMsg(chat, oldId);
  reportId = id;
  reportKeep = critical;
  return true;
}

// Усім підписаним (крім exceptIdx — того, хто сам натиснув «Погодувати»).
static void broadcastReport(const String& text, bool critical, int exceptIdx = -1, const String& prefix = "") {
  int saved = curUser;
  for (int i = 0; i < Users::MAX; i++) {
    const UserRec& u = Users::at(i);
    if (!u.used || !u.notify || i == exceptIdx) continue;
    activate(i);
    bool ok = WiFi.status() == WL_CONNECTED && deliverReport(chatOf(i), prefix + text, critical);
    if (!ok && i == 0 && outbox.length() < 800) outbox += prefix + text + "\n\n";
  }
  if (saved >= 0) activate(saved);
}

// Планова подача (з main).
static void sendReport(const String& text, bool critical) {
  broadcastReport(text, critical);
}

static FeedResult doFeed(const String& chat, bool force = false) {
  int me = curUser;
  int id = sendMsg(chat, "🍽 Подаю порцію...");

  FeedResult r = Controller::feed(true, force, Users::displayName(me));
  if (r.scaleBlocked) {
    if (id > 0) delMsg(chat, id);
    sendMsg(chat, "⛔ Подачу заблоковано: вага не відкалібрована.\nВідкалібруй вагу в меню «⚙️ Меню → 🔌 Датчики → Вага».");
    return r;
  }
  if (r.bowlRemoved) {
    if (id > 0) delMsg(chat, id);
    sendMsg(chat, "⛔ Подачу заблоковано: основну миску знято або вага показує від'ємне значення (" +
                  fmtG(r.bowlG) + " г).\nПоверни миску і спробуй ще раз.");
    return r;
  }
  if (r.skipped) {
    // у мисці ще є корм — без підтвердження не годуємо
    if (id > 0) delMsg(chat, id);
    askConfirm(chat, "🥣 У мисці ще " + fmtG(r.bowlG) + " г (ліміт " + fmtG(Controller::bowlSkipGrams()) +
                     " г) — схоже, корм не з'їдено.\nВсе одно годувати?", "do_feedforce");
    return r;
  }

  int oldId = reportId;
  bool oldKeep = reportKeep;
  if (oldId > 0 && !oldKeep) delMsg(chat, oldId);

  lastFeedBy = Users::displayName(me);
  String text = feedReportText(true, r);

  // «Подаю...» перетворюється на звіт — без нового повідомлення
  if (id <= 0 || !editMsg(chat, id, text, "")) {
    if (id > 0) delMsg(chat, id);
    id = sendMsg(chat, text);
  }
  if (id > 0) {
    reportId = id;
    reportKeep = feedCritical(r);
  } else if (outbox.length() < 800) {
    outbox += text + "\n\n";
  }

  // решта підписаних дізнаються, хто саме погодував
  broadcastReport(text, feedCritical(r), me, "👤 " + lastFeedBy + " погодував(ла) вручну:\n");
  return r;
}

static void requestFeed(const String& chat) {
  if (!can(PERM_FEED)) {
    notice(chat, "⛔ У тебе немає права годувати вручну.");
    return;
  }
  uint32_t left;
  if (Controller::feedCooldown(left)) {
    notice(chat, "⏳ Щойно вже годували. Спробуй через " + String(left) + " с.");
    return;
  }
#if CONFIRM_MANUAL_FEED
  askConfirm(chat, "Погодувати зараз? Порція: " + portionText() + ".", "do_feed");
#else
  doFeed(chat);
#endif
}

static void runConfirmed(const String& chat, const String& data) {
  Perm need = PERM_SETTINGS;
  if (data == "do_feed" || data == "do_feedforce") need = PERM_FEED;
  else if (data == "do_refill") need = PERM_REFILL;
  else if (data == "do_deluser") need = PERM_USERS;
  else if (data == "do_ota" || data == "do_otagh" || data == "do_orb") need = PERM_OTA;
  else if (data == "do_apiregen") need = PERM_API;
  if (!can(need)) {
    notice(chat, "⛔ Недостатньо прав для цієї дії.");
    return;
  }

  if (data == "do_feed") {
    closePanel(chat);
    doFeed(chat);
  } else if (data == "do_tare") {
    showScaleMenu(chat, Controller::tare() ? "✅ Вагу обнулено." : "❌ Не вдалось обнулити: вага вимкнена або не відповідає.");
  } else if (data == "do_cal") {
    if (!modActive(M_SCALE)) {
      showScaleMenu(chat, "⚖️ Вагу вимкнено або не знайдено.");
      return;
    }
    awaitState = AWAIT_CAL_EMPTY;
    sendPrompt(chat, "🎚 Зніми все з ваги і надішли будь-яке повідомлення для тарування.");
  } else if (data == "do_refill") {
    Controller::markRefilled();
    showHopperMenu(chat, "✅ Записано: бункер заповнено.");
  } else if (data == "do_sonfull") {
    float d = Controller::captureSonarFull();
    showSonarMenu(chat, d < 0 ? "❌ Сонар не відповідає." : "📗 Повний бункер: " + String(d, 1) + " см.");
  } else if (data == "do_sonempty") {
    float d = Controller::captureSonarEmpty();
    String note = d < 0 ? "❌ Сонар не відповідає." : "📕 Порожній бункер: " + String(d, 1) + " см.";
    if (d >= 0 && !Controller::sonarCalibrated())
      note += "\n⚠️ Для порожнього відстань має бути більшою, ніж для повного. Перевір обидва виміри.";
    showSonarMenu(chat, note);
  } else if (data == "do_apiregen") {
    ApiCore::regenerateTokens();
    Webhook::regenerateSecret();
    showApiMenu(chat, "✅ Токени й секрет вебхука оновлено — старі перестали діяти. Нові: «🔑 Токени».");
  } else if (data == "do_feedforce") {
    doFeed(chat, true);
  } else if (data == "do_ota") {
    doOta(chat);
  } else if (data == "do_otagh") {
    if (!ghHave || !ghRel.newer || millis() - ghAt > 3600000UL) {
      showFirmwareMenu(chat, "⌛ Інформація про реліз застаріла — перевір GitHub ще раз.");
      return;
    }
    otaUrl = ghRel.assetUrl;
    otaSize = ghRel.assetSize;
    otaName = ghRel.tag;
    otaOfferAt = millis();
    doOta(chat);
  } else if (data == "do_orb") {
    if (Controller::otaRollback()) {
      sendMsg(chat, "↩️ Перемикаю на попередню прошивку й перезавантажуюсь...");
      delay(1000);
      Controller::restart();
    } else {
      showFirmwareMenu(chat, "❌ Попередньої прошивки немає або вона пошкоджена.");
    }
  } else if (data == "do_pcal") {
    uint32_t left;
    if (Controller::feedCooldown(left)) {
      showPortionMenu(chat, "⏳ Щойно вже годували. Спробуй через " + String(left) + " с.");
      return;
    }
    FeedResult r = doFeed(chat, true);                 // звичайна подача: звіт піде й підписаним (миска тут не заважає)
    if (!r.motorOk) {
      showPortionMenu(chat, "❌ Мотор не завершив рух — калібрування скасовано.");
    } else if (r.weightKnown && r.deltaG >= FEED_MIN_DELTA_G) {
      Controller::setGramsPerPortion(r.deltaG);        // вимірювання вагою: точне, а не «плаваюче»
      showPortionMenu(chat, "✅ Виміряно вагою: 1 оберт ≈ " + fmtG(Controller::gramsPerRevolution()) + " г.");
    } else {
      awaitState = AWAIT_CAL_DOSE;
      sendPrompt(chat, "⚖️ Вага не дала результату. Зваж корм, що випав у миску, і напиши скільки це грамів:");
    }
  } else if (data == "do_deluser") {
    int idx = selUser;
    if (idx > 0 && Users::at(idx).used) {
      String gone = chatOf(idx);
      String who = Users::displayName(idx);
      Users::remove(idx);
      sess[idx] = Session();
      sendRemoveKb(gone, "⛔ Твій доступ до годівниці скасовано.");
      showUsersMenu(chat, "✅ Користувача «" + who + "» видалено.");
    } else {
      showUsersMenu(chat, "❌ Користувача не знайдено.");
    }
  } else if (data == "do_reset") {
    showBusy(chat, "♻️ Налаштування скинуто. Перезавантажуюсь...");
    Controller::resetAllSettings();   // не повертається
  }
}

// ============================================================================
//  Розклад
// ============================================================================

static int findScheduleSlot(int h, int m) {
  for (int i = 0; i < MAX_SCHED; i++) {
    const SchedSlot& s = Schedule::slot(i);
    if (s.hour == h && s.minute == m) return i;
  }
  return -1;
}

// code = "ГГХХ", наприклад "0830"
static void scheduleAction(const String& chat, bool remove, const String& code) {
  int v = code.toInt();
  int h = v / 100, m = v % 100;
  int i = findScheduleSlot(h, m);
  if (i < 0) {
    showScheduleMenu(chat, "❌ Такий час не знайдено.");
    return;
  }
  if (remove) {
    Schedule::remove(i);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", h, m);
    showScheduleMenu(chat, "✅ Час " + String(buf) + " видалено.");
  } else {
    Schedule::toggle(i);
    showScheduleMenu(chat);
  }
}

// ============================================================================
//  Введення тексту (після inline-кнопки бот чекає число/час)
// ============================================================================

static void handleAwaitedInput(const String& chat, const String& text) {
  float v;
  switch (awaitState) {
    case AWAIT_WEBHOOK_URL: {
      String err;
      String u = text;
      u.trim();
      if (Webhook::setUrl(u, err)) {
        awaitState = AWAIT_NONE;
        showApiMenu(chat, "✅ URL збережено. Увімкни вебхук і перевір «🧪 Тест вебхука».");
      } else sendPrompt(chat, "❌ " + err + "\nНадішли інший URL або «Скасувати».");
      break;
    }

    case AWAIT_BOWL: {
      String t = text;
      t.replace(',', '.');
      t.trim();
      float bv = t.toFloat();
      if (t.length() > 0 && t[0] >= '0' && t[0] <= '9' && bv >= 0 && bv <= 2000) {
        Controller::setBowlSkip(bv);
        awaitState = AWAIT_NONE;
        showPortionMenu(chat, bv > 0 ? "✅ Не годуватиму, якщо в мисці вже ≥ " + fmtG(bv) + " г."
                                     : String("✅ Перевірку миски вимкнено."));
      } else sendPrompt(chat, "❌ Введи число грамів (0 — вимкнути) або «Скасувати».");
      break;
    }

    case AWAIT_PORTION:
      if (parsePositive(text, v) && v >= 0.1f && v <= 50) {
        Controller::setPortion(v);
        awaitState = AWAIT_NONE;
        showPortionMenu(chat, "✅ Порція: " + portionText() + ".");
      } else sendPrompt(chat, "❌ Введи число обертів від 0.1 до 50 (або «Скасувати»).");
      break;

    case AWAIT_PORTION_G:
      if (parsePositive(text, v)) {
        DoseResult dr = Controller::setPortionGrams(v);
        if (dr == DOSE_OK) {
          awaitState = AWAIT_NONE;
          showPortionMenu(chat, "✅ Порція: " + portionText() + ".");
        } else if (dr == DOSE_NEEDS_CAL) {
          awaitState = AWAIT_NONE;
          showPortionMenu(chat, "❓ Спершу відкалібруй дозатор (🧪) — інакше не знаю, скільки грамів дає оберт.");
        } else {
          sendPrompt(chat, "❌ Дозатор може видати від " + fmtG(Controller::portionMinGrams()) + " до " +
                           fmtG(Controller::portionMaxGrams()) + " г за подачу. Введи значення в цих межах (або «Скасувати»).");
        }
      } else sendPrompt(chat, "❌ Введи число грамів (або «Скасувати»).");
      break;

    case AWAIT_CAL_DOSE:
      if (parsePositive(text, v) && v <= (int)Dosing::MAX_PORTION_G) {
        Controller::setGramsPerPortion(v);
        awaitState = AWAIT_NONE;
        showPortionMenu(chat, "✅ Дозатор відкалібровано: 1 оберт ≈ " + fmtG(Controller::gramsPerRevolution()) + " г.");
      } else sendPrompt(chat, "❌ Введи вагу корму числом у грамах (або «Скасувати»).");
      break;

    case AWAIT_CAL_EMPTY:
      if (!Controller::tare()) {
        awaitState = AWAIT_NONE;
        showScaleMenu(chat, "❌ Вага не відповідає. Калібрування скасовано.");
        break;
      }
      awaitState = AWAIT_CAL_WEIGHT;
      sendPrompt(chat, "Тарування виконано. Поклади вантаж і напиши його вагу в грамах:");
      break;

    case AWAIT_CAL_WEIGHT:
      if (parsePositive(text, v)) {
        String note = Controller::calibrateScale(v)
          ? "✅ Калібрування завершено. Коефіцієнт: " + String(cfg.calFactor, 2)
          : "❌ Не вдалось відкалібрувати (вага не відповідає або нульовий сигнал).";
        awaitState = AWAIT_NONE;
        showScaleMenu(chat, note);
      } else sendPrompt(chat, "❌ Введи вагу вантажу числом у грамах (або «Скасувати»).");
      break;

    case AWAIT_SCHED_TIME: {
      int h, m;
      if (sscanf(text.c_str(), "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60) {
        String note = Schedule::add(h, m) ? String("✅ Додано.")
                                         : "❌ Розклад повний (макс. " + String(MAX_SCHED) + "). Видали зайвий час.";
        awaitState = AWAIT_NONE;
        showScheduleMenu(chat, note);
      } else sendPrompt(chat, "❌ Формат ГГ:ХХ, наприклад 08:30 (або «Скасувати»).");
      break;
    }

    case AWAIT_RTC_TIME: {
      int y, mo, d, h, mi, s;
      if (sscanf(text.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) == 6 && y >= 2024) {
        String note = Controller::setRtcTime(y, mo, d, h, mi, s)
          ? "✅ Час RTC оновлено."
          : "❌ RTC не знайдено. Перевір підключення і натисни «🔍 Знайти RTC».";
        awaitState = AWAIT_NONE;
        showRtcMenu(chat, note);
      } else sendPrompt(chat, "❌ Формат: РРРР-ММ-ДД ГГ:ХХ:СС (або «Скасувати»).");
      break;
    }

    case AWAIT_CAPACITY:
      if (parsePositive(text, v) && v >= 50 && v <= 50000) {
        Controller::setHopperCapacity(v);
        awaitState = AWAIT_NONE;
        showHopperMenu(chat, "✅ Ємність бункера: " + String(v, 0) + " г.");
      } else sendPrompt(chat, "❌ Введи число грамів від 50 до 50000 (або «Скасувати»).");
      break;

    case AWAIT_GRAMS:
      if (parsePositive(text, v) && v <= 1000) {
        Controller::setGramsPerPortion(v);
        awaitState = AWAIT_NONE;
        showHopperMenu(chat, "✅ Порція: ≈ " + String(v, 0) + " г.");
      } else sendPrompt(chat, "❌ Введи число грамів (або «Скасувати»).");
      break;

    case AWAIT_LOWPCT:
      if (parsePositive(text, v) && v >= 1 && v <= 90) {
        Controller::setLowAlertPct((int)v);
        awaitState = AWAIT_NONE;
        showHopperMenu(chat, "✅ Попереджатиму при ≤ " + String(cfg.lowAlertPct) + "%.");
      } else sendPrompt(chat, "❌ Введи число від 1 до 90 (або «Скасувати»).");
      break;

    default:
      awaitState = AWAIT_NONE;
      break;
  }
}

// ============================================================================
//  Обробка текстових повідомлень (постійна клавіатура, команди, введення)
// ============================================================================

static void resetInput() {
  awaitState = AWAIT_NONE;
  pendingConfirm = "";
}

static void handleCallback(const String& chat, const String& data, int msgId, const String& queryId);

static String replyKeyboardAction(const String& text) {
  if (text == BTN_BACK) return "b";

  switch (currentScreen) {
    case SCREEN_SETTINGS:
      if (text == BTN_HOPPER || text.startsWith("🪣 Бункер:")) return "sh";
      if (text == BTN_SCHED || text.startsWith("📅 Розклад:")) return "ss";
      if (text == "🌀 Розмір порції" || text.startsWith("🌀 Порція:")) return "port";
      if (text == "🔌 Датчики") return "mod";
      if (text == "👥 Користувачі") return "us";
      if (text == "⬆️ Прошивка" || text.startsWith("⬆️ Прошивка:")) return "fw";
      if (text == "💡 Світлодіод" || text.startsWith("⚫ Світлодіод:") ||
          text.startsWith("🔴 Світлодіод:") || text.startsWith("💡 Світлодіод:")) return "led";
      if (text == "🧭 Майстер") return "wz";
      if (text == "🔌 API та інтеграції" || text.startsWith("🔌 API:")) return "api";
      if (text == "🔐 Сертифікати" || text.startsWith("🔐 TLS:") || text.startsWith("🔓 TLS:")) return "tls";
      break;
    case SCREEN_MODULES:
      if (text == "🕒 RTC" || text.endsWith(" RTC")) return "o_rtc";
      if (text == "⚖️ Вага" || text.endsWith(" Вага")) return "o_scale";
      if (text == "📏 Сонар" || text.endsWith(" Сонар")) return "o_sonar";
      if (text == "🔍 Знайти модулі") return "find";
      break;
    case SCREEN_HOPPER:
      if (text == "📏 Сонар") return "o_sonar_h";
      break;
    case SCREEN_SCHEDULE:
      if (text == "🕒 Час / RTC") return "o_rtc_s";
      break;
    case SCREEN_USERS:
      if (text == "➕ Запросити") return "inv";
      for (int i = 1; i < Users::MAX; i++)
        if (Users::at(i).used && text == "👤 Користувач " + String(i))
          return "ui" + String(i);
      break;
    default:
      break;
  }
  return "";
}

static void processText(const String& chat, String text) {
  text.trim();

  if (text == "/cancel") {
    resetInput();
    if (currentScreen != SCREEN_NONE && panelId > 0) showCurrentScreen(chat, "👌 Скасовано.");
    else notice(chat, "👌 Скасовано.");
    return;
  }

  if (text == "/start") {
    resetInput();
    currentScreen = SCREEN_NONE;
    backScreen = SCREEN_NONE;
    int replacedKeyboard = 0;
    anchorKeyboard(chat, "🐱 Автогодівниця. Кнопки внизу — для швидких дій.\nТвоя роль: " +
                         String(Users::roleIcon(Users::at(curUser).role)) + " " + Users::roleName(Users::at(curUser).role),
                   true, &replacedKeyboard);
    if (replacedKeyboard > 0) delMsg(chat, replacedKeyboard);
    // перший запуск: пропонуємо майстер (не набридаємо, якщо розклад уже налаштовано раніше)
    if (curUser == 0 && !Controller::setupDone()) {
      if (Schedule::enabledCount() > 0) Controller::markSetupDone(true);
      else { wizStep = 0; openScreen(chat, SCREEN_WIZARD); }
    }
    return;
  }

  if (text == "/setup") {
    resetInput();
    if (!can(PERM_SETTINGS)) { notice(chat, "⛔ Налаштування доступні лише адміну."); return; }
    wizStep = 0;
    openScreen(chat, SCREEN_WIZARD);
    return;
  }

  if (text == BTN_FEED || text == "/feed") {
    resetInput();
    requestFeed(chat);
    return;
  }
  if (text == BTN_STATUS || text == "/status") {
    resetInput();
    openScreen(chat, SCREEN_STATUS);
    return;
  }
  if (text == BTN_HOPPER || text == "/hopper") {
    resetInput();
    openScreen(chat, SCREEN_HOPPER,
               text == BTN_HOPPER && currentScreen == SCREEN_SETTINGS ? SCREEN_SETTINGS : SCREEN_NONE);
    return;
  }
  if (text == BTN_SCHED || text == "/schedule") {
    resetInput();
    openScreen(chat, SCREEN_SCHEDULE,
               text == BTN_SCHED && currentScreen == SCREEN_SETTINGS ? SCREEN_SETTINGS : SCREEN_NONE);
    return;
  }
  if (text == BTN_MENU || text == "/menu") {
    resetInput();
    openScreen(chat, SCREEN_SETTINGS);
    return;
  }
  if (text == BTN_HOME) {
    resetInput();
    closePanel(chat);
    return;
  }

  String action = replyKeyboardAction(text);
  if (action.length()) {
    resetInput();
    handleCallback(chat, action, panelId, "");
    return;
  }

  if (awaitState != AWAIT_NONE) {
    handleAwaitedInput(chat, text);
    return;
  }

  notice(chat, "Не зрозумів. Скористайся кнопками внизу або /menu.");
}

static void handleText(const String& chat, const String& text, int userMsgId) {
  clearNotice(chat);
  processText(chat, text);
  delMsg(chat, userMsgId);   // прибираємо повідомлення користувача, щоб не засмічувати чат
}

// ============================================================================
//  Обробка натискань inline-кнопок
// ============================================================================

// Яке право потрібне для кнопки. Навігація доступна всім; «Так» перевіряється на самій дії.
static bool callbackAllowed(const String& d) {
  if (d == "x" || d == "b" || d == "r" || d == "can" || d == "n" || d == "y") return true;
  if (d == "h") return can(PERM_VIEW);
  if (d == "refill") return can(PERM_REFILL);
  if (d.startsWith("fw") || d == "orb") return can(PERM_OTA);
  if (d == "api" || d == "tls" || d.startsWith("ap")) return can(PERM_API);
  if (d == "us" || d == "inv" || d.startsWith("iv") || d.startsWith("ui") ||
      d.startsWith("ur") || d.startsWith("un") || d.startsWith("ud"))
    return can(PERM_USERS);
  return can(PERM_SETTINGS);           // усе інше — налаштування (за замовчуванням закрито)
}

// Роль людини змінилась: її нижня клавіатура має відповідати новим правам.
static void onRoleChanged(int idx) {
  int saved = curUser;
  activate(idx);
  resetInput();
  String c = chatOf(idx);
  if (panelId > 0) delMsg(c, panelId);
  panelId = 0;
  panelLast = false;
  currentScreen = SCREEN_NONE;
  backScreen = SCREEN_NONE;
  const UserRec& u = Users::at(idx);
  int replacedKeyboard = 0;
  anchorKeyboard(c, "🔑 Твій доступ змінено: " + String(Users::roleIcon(u.role)) + " " + Users::roleName(u.role) +
                    ".\nКнопки внизу оновлено.", true, &replacedKeyboard);
  if (replacedKeyboard > 0) delMsg(c, replacedKeyboard);
  if (saved >= 0) activate(saved);
}

static void handleCallback(const String& chat, const String& data, int msgId, const String& queryId) {
  inCallback = true;
  cbId = queryId;
  cbMsgId = msgId;

  String callbackToast;
  if (data == "r") callbackToast = "🔄 Оновлюю...";
  else if (data == "fwc") callbackToast = "🔍 Перевіряю GitHub...";
  answerNow(callbackToast);                         // одразу знімаємо «годинник» з кнопки
  clearNotice(chat);

  // Кнопки сповіщення про ресет/відключення: це не панель, її не «усиновлюємо».
  if (data == "bf" || data == "bn") {
    bool fresh = (msgId == bootNoticeId);   // після перезавантаження id втрачається — старі кнопки не годують
    delMsg(chat, msgId);
    if (fresh) bootNoticeId = 0;
    answerNow();
    inCallback = false;
    cbMsgId = 0;
    if (data == "bf") {
      if (fresh) requestFeed(chat);
      else notice(chat, "⌛ Це старе сповіщення. Скористайся кнопкою «🍽 Погодувати» внизу.");
    }
    return;
  }

  if (!callbackAllowed(data)) {
    inCallback = false;
    cbMsgId = 0;
    notice(chat, "⛔ Недостатньо прав для цієї дії.");
    return;
  }

  // Повідомлення, під яким натиснули кнопку, стає активною панеллю;
  // інша панель (якщо була) видаляється — кнопки лишаються тільки в одному місці.
  if (panelId > 0 && panelId != msgId) delMsg(chat, panelId);
  panelId = msgId;
  panelLast = true;
  if (msgId == alertId) {
    alertId = 0;                    // сповіщення про бункер перетворюється на звичайну панель
    currentScreen = SCREEN_HOPPER;
    backScreen = SCREEN_NONE;
  }

  awaitState = AWAIT_NONE;

  if (data == "x") {
    closePanel(chat);
  } else if (data == "b") {
    goBack(chat);
  } else if (data == "r") {
    showCurrentScreen(chat);
  } else if (data == "h") {
    openScreen(chat, SCREEN_HOPPER);
  } else if (data == "sh") {
    openScreen(chat, SCREEN_HOPPER, SCREEN_SETTINGS);
  } else if (data == "ss") {
    openScreen(chat, SCREEN_SCHEDULE, SCREEN_SETTINGS);
  } else if (data == "mod") {
    openScreen(chat, SCREEN_MODULES);
  } else if (data == "can") {
    pendingConfirm = "";
    showCurrentScreen(chat, "👌 Скасовано.");

  } else if (data == "y") {
    String action = pendingConfirm;
    if (action.length() == 0) showCurrentScreen(chat, "⌛ Запит застарів — повтори дію.");
    else if (takeConfirm(chat, action)) runConfirmed(chat, action);
  } else if (data == "n") {
    pendingConfirm = "";
    showCurrentScreen(chat, "👌 Скасовано.");

  // ---- введення значень ----
  } else if (data == "port") {
    openScreen(chat, SCREEN_PORTION);
  } else if (data == "pr") {
    awaitState = AWAIT_PORTION;
    sendPrompt(chat, "Зараз: " + portionText() + ".\nНапиши нове число обертів шнека (0.1–50):");
  } else if (data == "pg") {
    if (Controller::gramsPerRevolution() <= 0) {
      showPortionMenu(chat, "❓ Спершу відкалібруй дозатор (🧪) — інакше не знаю, скільки грамів дає оберт.");
    } else {
      awaitState = AWAIT_PORTION_G;
      sendPrompt(chat, "Зараз: " + portionText() + ".\nСкільки грамів корму видавати за одну подачу? (від " +
                       fmtG(Controller::portionMinGrams()) + " до " + fmtG(Controller::portionMaxGrams()) + " г)");
    }
  } else if (data == "pcal") {
    askConfirm(chat, "🧪 Калібрування дозатора\nПодам тестову порцію (" + String(Controller::portionRevolutions(), 2) +
                     " обертів) у миску й визначу, скільки грамів це дає. З вагою — автоматично, без неї доведеться зважити самому. "
                     "Краще, щоб поруч не було тварини. Продовжити?", "do_pcal");
  } else if (data == "cap") {
    awaitState = AWAIT_CAPACITY;
    sendPrompt(chat, "Скільки грамів корму вміщає повний бункер? (зараз " + String(cfg.hopperCapacityG, 0) + " г)");
  } else if (data == "gpp") {
    awaitState = AWAIT_GRAMS;
    sendPrompt(chat, "Скільки грамів в одній порції? Якщо ввімкнена вага — значення далі підлаштовується за приростом у мисці.");
  } else if (data == "low") {
    awaitState = AWAIT_LOWPCT;
    sendPrompt(chat, "При якому рівні (%) попереджати про нестачу? Зараз " + String(cfg.lowAlertPct) + "%.");
  } else if (data == "add") {
    awaitState = AWAIT_SCHED_TIME;
    sendPrompt(chat, "Напиши час у форматі ГГ:ХХ:");
  } else if (data == "rtcset") {
    awaitState = AWAIT_RTC_TIME;
    sendPrompt(chat, "Напиши час: РРРР-ММ-ДД ГГ:ХХ:СС");

  // ---- розклад ----
  } else if (data == "ntp") {
    showBusy(chat, "🔄 Отримую час з інтернету...");
    bool ok = Controller::syncTime();
    showRtcMenu(chat, ok ? (modActive(M_RTC) ? "✅ Час отримано, RTC оновлено." : "✅ Системний час оновлено.")
                         : "❌ Не вдалося отримати час (Wi-Fi або NTP-сервер).");
  } else if (data.length() == 5 && data[0] == 'd') {
    scheduleAction(chat, true, data.substring(1));
  } else if (data.length() == 5 && data[0] == 't') {
    scheduleAction(chat, false, data.substring(1));

  // ---- модулі ----
  } else if (data == "o_rtc") {
    openScreen(chat, SCREEN_RTC);
  } else if (data == "o_rtc_s") {
    openScreen(chat, SCREEN_RTC, SCREEN_SCHEDULE);
  } else if (data == "o_scale") {
    openScreen(chat, SCREEN_SCALE);
  } else if (data == "o_sonar") {
    openScreen(chat, SCREEN_SONAR);
  } else if (data == "o_sonar_h") {
    openScreen(chat, SCREEN_SONAR, SCREEN_HOPPER);
  } else if (data == "e_rtc") {
    Controller::setModuleEnabled(M_RTC, !Controller::moduleUserEnabled(M_RTC));
    showRtcMenu(chat);
  } else if (data == "e_scale") {
    Controller::setModuleEnabled(M_SCALE, !Controller::moduleUserEnabled(M_SCALE));
    showScaleMenu(chat);
  } else if (data == "e_sonar") {
    Controller::setModuleEnabled(M_SONAR, !Controller::moduleUserEnabled(M_SONAR));
    showSonarMenu(chat);
  } else if (data == "f_rtc") {
    showBusy(chat, "🔍 Шукаю RTC...");
    Controller::detectModule(M_RTC);
    showRtcMenu(chat, "🔍 RTC: " + stateLabel(Controller::moduleState(M_RTC)));
  } else if (data == "f_scale") {
    showBusy(chat, "🔍 Шукаю вагу...");
    Controller::detectModule(M_SCALE);
    showScaleMenu(chat, "🔍 Вага: " + stateLabel(Controller::moduleState(M_SCALE)));
  } else if (data == "f_sonar") {
    showBusy(chat, "🔍 Шукаю сонар...");
    Controller::detectModule(M_SONAR);
    showSonarMenu(chat, "🔍 Сонар: " + stateLabel(Controller::moduleState(M_SONAR)));
  } else if (data == "find") {
    showBusy(chat, "🔍 Шукаю підключені модулі...");
    Controller::detectAllModules();
    showModulesMenu(chat, moduleSummary());
  } else if (data == "reset") {
    askConfirm(chat, "🧹 Скинути ВСІ налаштування (розклад, порцію, калібрування, модулі)?\nЦе незворотно.", "do_reset");

  // ---- вага ----
  } else if (data == "tare") {
    if (!modActive(M_SCALE)) showScaleMenu(chat, "⚖️ Вагу вимкнено або не знайдено.");
    else askConfirm(chat, "🔄 Обнулити вагу?\nМиска має бути в тому стані, який вважати нулем (зазвичай порожня).", "do_tare");
  } else if (data == "cal") {
    if (!modActive(M_SCALE)) showScaleMenu(chat, "⚖️ Вагу вимкнено або не знайдено.");
    else askConfirm(chat, "🎚 Калібрування змінить коефіцієнт ваги. Потрібен вантаж відомої ваги. Почати?", "do_cal");

  // ---- бункер / сонар ----
  } else if (data == "refill") {
    askConfirm(chat, "✅ Бункер щойно заповнено? Лічильник залишку буде обнулено.", "do_refill");
  } else if (data == "sonfull") {
    askConfirm(chat, "📗 Зберегти поточну відстань як «бункер ПОВНИЙ»?", "do_sonfull");
  } else if (data == "sonempty") {
    askConfirm(chat, "📕 Зберегти поточну відстань як «бункер ПОРОЖНІЙ»?", "do_sonempty");


  // ---- зручності ----
  } else if (data == "led") {
    static const char* LED_N[3] = {"вимкнений", "лише помилки", "усі стани"};
    Controller::setLedMode((Controller::ledMode() + 1) % 3);
    showSettingsMenu(chat, String("💡 Світлодіод: ") + LED_N[Controller::ledMode()] + ".");
  } else if (data == "bl") {
    awaitState = AWAIT_BOWL;
    float g;
    String cur = Controller::readScale(g, 3) ? "Зараз у мисці: " + fmtG(g) + " г.\n" : String("");
    float bl = Controller::bowlSkipGrams();
    sendPrompt(chat, "🥣 Скільки грамів у мисці вважати «корм ще не з'їдено»? Планова подача пропуститься, якщо в мисці вже стільки або більше.\n"
                     "Напиши 0, щоб вимкнути. Рекомендую 10–20 г (шум ваги ±2 г).\n" + cur +
                     "Зараз ліміт: " + (bl > 0 ? fmtG(bl) + " г" : String("вимкнено")));

  // ---- майстер налаштування ----
  } else if (data == "wz") {
    wizStep = 0;
    openScreen(chat, SCREEN_WIZARD);
  } else if (data == "wn") {
    wizStep++;
    showWizard(chat);
  } else if (data == "wp") {
    wizStep--;
    showWizard(chat);
  } else if (data == "wq" || data == "wf") {
    Controller::markSetupDone(true);
    currentScreen = SCREEN_STATUS;
    backScreen = SCREEN_NONE;
    showCurrentScreen(chat, data == "wf" ? "🎉 Налаштування завершено! Змінити що завгодно можна в ⚙️ Меню; майстер — /setup."
                                         : "👌 Майстер закрито. Повернутись до нього: /setup або ⚙️ Меню → 🧭 Майстер.");
  } else if (data == "wd") {
    Controller::detectAllModules();
    showWizard(chat, "🔍 Датчики перевірено.");
  } else if (data == "wm") {
    openScreen(chat, SCREEN_MODULES, SCREEN_WIZARD);
  } else if (data == "wt") {
    bool ok = Controller::syncTime();
    showWizard(chat, ok ? String("✅ Час отримано.") : String("❌ Не вдалося отримати час (Wi-Fi або NTP-сервер)."));
  } else if (data == "wr") {
    openScreen(chat, SCREEN_RTC, SCREEN_WIZARD);
  } else if (data == "wo") {
    openScreen(chat, SCREEN_PORTION, SCREEN_WIZARD);
  } else if (data == "wh") {
    openScreen(chat, SCREEN_HOPPER, SCREEN_WIZARD);
  } else if (data == "ws") {
    openScreen(chat, SCREEN_SCHEDULE, SCREEN_WIZARD);
  } else if (data == "wa" || data == "wb") {
    static const int TWO[2][2] = {{8, 0}, {20, 0}};
    static const int THREE[3][2] = {{8, 0}, {14, 0}, {20, 0}};
    String added;
    if (data == "wa") wizAddPreset(TWO, 2, added);
    else wizAddPreset(THREE, 3, added);
    showWizard(chat, added.length() ? "✅ Додано: " + added + "." : String("👌 Ці часи вже є в розкладі."));
  } else if (data == "w0" || data == "w10" || data == "w20" || data == "w40") {
    float v = data == "w0" ? 0.0f : (float)data.substring(1).toInt();
    Controller::setBowlSkip(v);
    showWizard(chat, v > 0 ? "✅ Пропускатиму подачу, якщо в мисці ≥ " + fmtG(v) + " г." : String("✅ Перевірку миски вимкнено."));

  // ---- перевірка сертифікатів ----
  } else if (data == "tls") {
    if (Tls::verifyEnabled()) {
      Tls::setVerify(false);
      reconfigureTelegramTls();
      showSettingsMenu(chat, "🔓 Перевірку сертифікатів вимкнено.");
    } else if (!Tls::available(Tls::GROUP_TELEGRAM)) {
      showSettingsMenu(chat, "❓ У прошивці немає кореневих сертифікатів. На комп'ютері: python3 tools/fetch_roots.py > src/trust_roots.h, потім перепрошити (див. OTA.md).");
    } else if (!Tls::systemTimeValid()) {
      showSettingsMenu(chat, "⏳ Годинник ще не синхронізовано — для перевірки сертифікатів потрібен точний час. Спробуй за хвилину.");
    } else {
      Tls::setVerify(true);
      reconfigureTelegramTls();
      if (pingTelegram()) {
        showSettingsMenu(chat, "🔐 Перевірку сертифікатів увімкнено: з'єднання з Telegram перевірено.");
      } else {                                   // з перевіркою зв'язку немає — повертаємо як було, щоб не втратити керування
        Tls::setVerify(false);
        reconfigureTelegramTls();
        pingTelegram();
        showSettingsMenu(chat, "❌ З перевіркою сертифікатів зв'язатися з Telegram не вдалося (застарілий корінь чи годинник). Лишаю вимкненою.");
      }
    }

  // ---- API та інтеграції ----
  } else if (data == "api") {
    openScreen(chat, SCREEN_API);
  } else if (data == "ap1") {
    bool on = !ApiCore::enabled();
    ApiCore::setEnabled(on);
    showApiMenu(chat, on ? "✅ HTTP API ввімкнено. Токени — «🔑 Токени»." : "⏸ HTTP API вимкнено: порт закрито.");
  } else if (data == "ap2") {
    // токени — окремим повідомленням, яке можна прибрати («Сховати» не чіпає панель)
    Kb tk;
    tk.add(ib("🙈 Сховати", "bn"));
    sendMsg(chat, "🔑 Токени (не показуй їх нікому, не пересилай)\n\n"
                  "Читання (лише GET):\n" + ApiCore::readToken() + "\n\n"
                  "Керування (GET + подача):\n" + ApiCore::controlToken() + "\n\n"
                  "Секрет вебхука (перевірка підпису на вашому сервері):\n" + Webhook::secret() + "\n\n"
                  "Приклад:\ncurl -H \"Authorization: Bearer <токен>\" " + Api::baseUrl() + "/api/v1/status\n"
                  "Подача: curl -X POST -H \"Authorization: Bearer <токен керування>\" " + Api::baseUrl() + "/api/v1/feed", tk.str());
  } else if (data == "ap3") {
    awaitState = AWAIT_WEBHOOK_URL;
    sendPrompt(chat, "📡 Надішли URL вебхука (https://… або http://адреса-в-локальній-мережі/…).\nНа нього годівниця надсилатиме події: подачі, тривоги бункера, ресети, оновлення й телеметрію.");
  } else if (data == "ap4") {
    bool on = !Webhook::enabled();
    if (on && Webhook::url().length() == 0) { showApiMenu(chat, "❓ Спершу задай URL («📡 URL вебхука»)."); return; }
    Webhook::setEnabled(on);
    showApiMenu(chat, on ? "✅ Вебхук увімкнено: надсилатиму нові події." : "⏸ Вебхук вимкнено.");
  } else if (data == "ap5") {
    static const int STEPS[5] = {0, 5, 15, 60, 360};
    int cur = Webhook::telemetryMinutes(), next = STEPS[0];
    for (int i = 0; i < 5; i++) if (STEPS[i] == cur) next = STEPS[(i + 1) % 5];
    Webhook::setTelemetryMinutes(next);
    showApiMenu(chat, next > 0 ? "⏱ Телеметрія: кожні " + String(next) + " хв (працює, коли вебхук увімкнено)." : String("⏱ Телеметрію вимкнено."));
  } else if (data == "ap6") {
    String err;
    bool ok = Webhook::sendTest(err);
    showApiMenu(chat, ok ? String("✅ Сервер прийняв тестову подію.") : "❌ Тест не пройшов: " + err + ".");
  } else if (data == "ap7") {
    askConfirm(chat, "🔄 Створити нові токени й секрет вебхука?\nСтарі одразу перестануть діяти — скрипти треба буде оновити.", "do_apiregen");

  // ---- прошивка ----
  } else if (data == "fwt") {
    bool on = !Controller::otaAllowed();
    Controller::setOtaAllowed(on);
    if (!on) { ghHave = false; otaUrl = ""; }
    showFirmwareMenu(chat, on ? String("🔓 Оновлення по мережі дозволено.") : String("🔒 Оновлення по мережі заборонено. Файли й GitHub ігноруються."));
  } else if (data == "fwn") {
    bool on = !Controller::otaNotifyEnabled();
    Controller::setOtaNotify(on);
    showFirmwareMenu(chat, on ? String("🔔 Повідомлятиму про нові версії (перевірка раз на добу).") : String("🔕 Автоперевірку вимкнено."));
  } else if (data == "fwc") {
    String why, err;
    if (!Controller::otaCanStart(why)) { showFirmwareMenu(chat, "⏳ Зараз не можна: " + why + "."); return; }
    showBusy(chat, "🔍 Перевіряю GitHub…\nЦе може зайняти до 15 секунд.");
    ghHave = Controller::otaCheckGithub(ghRel, err);
    ghAt = millis();
    if (!ghHave) showFirmwareMenu(chat, "❌ " + err + ".");
    else showFirmwareMenu(chat, ghRel.newer ? "🆕 Знайдено нову версію " + ghRel.tag + "." : "✅ У тебе найновіша версія (останній реліз " + ghRel.tag + ").");
  } else if (data == "fwi") {
    if (!ghHave || !ghRel.newer) showFirmwareMenu(chat, "⌛ Спершу перевір GitHub.");
    else askConfirm(chat, "⬇️ Встановити " + ghRel.tag + " з GitHub?\nЗараз: " + Controller::firmwareVersion() + " · файл " +
                          String(ghRel.assetSize / 1024) + " КБ\nЗавантаження займе 1–3 хв, годівниця на цей час не реагуватиме, потім сама перезавантажиться. "
                          "Налаштування збережуться.", "do_otagh");
  } else if (data == "fw") {
    openScreen(chat, SCREEN_FIRMWARE);
  } else if (data == "orb") {
    askConfirm(chat, "↩️ Відкотити на попередню прошивку?\nПристрій перезавантажиться; налаштування збережуться.", "do_orb");

  // ---- користувачі ----
  } else if (data == "us") {
    openScreen(chat, SCREEN_USERS);
  } else if (data == "inv") {
    openScreen(chat, SCREEN_INVITE);
  } else if (data == "iv1" || data == "iv2" || data == "iv3") {
    Users::createInvite((Role)(data[2] - '0'));
    showInviteMenu(chat);
  } else if (data == "ivx") {
    Users::cancelInvite();
    showInviteMenu(chat, "👌 Запрошення скасовано.");
  } else if (data.startsWith("ui") && data.length() > 2) {
    selUser = data.substring(2).toInt();
    openScreen(chat, SCREEN_USER);
  } else if (data.startsWith("ur") && data.length() > 2) {
    int idx = data.substring(2).toInt();
    if (idx > 0 && Users::at(idx).used) {
      Users::cycleRole(idx);
      selUser = idx;
      onRoleChanged(idx);
      showUserMenu(chat, "✅ Роль змінено, клавіатура користувача оновлена.");
    } else showUsersMenu(chat);
  } else if (data.startsWith("un") && data.length() > 2) {
    int idx = data.substring(2).toInt();
    if (idx > 0 && Users::at(idx).used) {
      bool on = Users::toggleNotify(idx);
      selUser = idx;
      showUserMenu(chat, on ? "🔔 Сповіщення увімкнено." : "🔕 Сповіщення вимкнено.");
    } else showUsersMenu(chat);
  } else if (data.startsWith("ud") && data.length() > 2) {
    int idx = data.substring(2).toInt();
    if (idx > 0 && Users::at(idx).used) {
      selUser = idx;
      askConfirm(chat, "🗑 Видалити «" + Users::displayName(idx) + "»?\nЛюдина втратить доступ до годівниці.", "do_deluser");
    } else showUsersMenu(chat);

  } else {
    showCurrentScreen(chat);   // невідома кнопка (стара панель) — просто оновлюємо екран
  }

  answerNow();     // якщо ще не відповіли
  inCallback = false;
  cbMsgId = 0;
}

// ---- оновлення прошивки документом у чаті ----
static int otaMsgId = 0;
static String otaMsgChat;
static int otaShown = 0;

static void otaProgress(int pct) {
  int step = pct / 25 * 25;                 // у чаті показуємо 25 / 50 / 75 %, щоб не гальмувати завантаження запитами
  if (step > otaShown && step < 100 && otaMsgId > 0) {
    otaShown = step;
    editMsg(otaMsgChat, otaMsgId, "⬇️ Завантажую прошивку: " + String(step) + "%", "");
  }
}

static void doOta(const String& chat) {
  if (otaUrl.length() == 0 || millis() - otaOfferAt > 3000000UL) {      // посилання Telegram живе ≥ 1 год, беремо запас
    otaUrl = "";
    notice(chat, "⌛ Запит застарів — надішли файл ще раз.");
    return;
  }
  String why;
  if (!Controller::otaCanStart(why)) {
    notice(chat, "⏳ Зараз оновлювати не можна: " + why + ".");
    return;
  }

  otaMsgChat = chat;
  otaShown = 0;
  otaMsgId = sendMsg(chat, "⬇️ Завантажую прошивку: 0%\nНе вимикай живлення. Поки йде оновлення, годівниця не реагує на кнопки.");

  String err;
  bool ok = Controller::otaInstall(otaUrl, otaSize, otaProgress, err);
  otaUrl = "";

  String text = ok ? String("✅ Прошивку записано й перевірено. Перезавантажуюсь — після запуску напишу версію.")
                   : "❌ Оновлення не вдалось: " + err + ".\nСтара прошивка не змінена, годівниця працює як раніше.";
  if (otaMsgId <= 0 || !editMsg(chat, otaMsgId, text, "")) sendMsg(chat, text);
  if (ok) {
    delay(1000);
    Controller::restart();
  }
}

// Файл прислали в чат: пропонуємо оновитись (з підтвердженням).
static void handleDocument(const String& chat, const String& name, String url, long size) {
  if (!can(PERM_OTA)) {
    notice(chat, "⛔ Оновлювати прошивку може лише головний адмін.");
    return;
  }
  if (!(name.endsWith(".bin") || name.endsWith(".BIN"))) {
    notice(chat, Controller::otaSignatureRequired()
      ? "📎 Це не файл прошивки. Надішли підписаний файл .bin, наприклад firmware.signed.bin."
      : "📎 Це не файл прошивки. Надішли firmware.bin (файл із розширенням .bin), зібраний для цього пристрою.");
    return;
  }
  if (!url.startsWith("http")) url = String("https://api.telegram.org/file/bot") + Credentials::botToken() + "/" + url;

  String why;
  if (!Controller::otaCanStart(why)) {
    notice(chat, "⏳ Зараз оновлювати не можна: " + why + ".");
    return;
  }
  if (size > 0 && (uint32_t)size > Controller::otaMaxImageSize()) {
    notice(chat, "❌ Файл завеликий: " + String((long)(size / 1024)) + " КБ, а місця під прошивку " +
                 String(Controller::otaMaxImageSize() / 1024) + " КБ.");
    return;
  }

  otaUrl = url;
  otaName = name;
  otaSize = size > 0 ? (uint32_t)size : 0;
  otaOfferAt = millis();
  askConfirm(chat, "⬆️ Оновити прошивку?\nФайл: " + name + " (" + String((long)(size / 1024)) + " КБ)\n"
                   "Зараз: " + Controller::firmwareVersion() + "\n"
                   "Завантаження займе 1–3 хв, годівниця на цей час не реагуватиме, потім сама перезавантажиться. "
                   "Налаштування збережуться.", "do_ota");
}

// ---- незнайомі: доступ лише за кодом-запрошенням ----
struct StrangerSlot { String chat; unsigned long at = 0; };
static StrangerSlot strangers[8];

// Щоб сторонні не змушували годівницю годинами відповідати (кожна відповідь — HTTPS-запит).
static bool strangerMayReply(const String& key, unsigned long minGapMs) {
  unsigned long now = millis();
  int freeIdx = -1, oldest = 0;
  for (int i = 0; i < 8; i++) {
    if (strangers[i].chat == key) {
      if (now - strangers[i].at < minGapMs) return false;
      strangers[i].at = now;
      return true;
    }
    if (strangers[i].chat.length() == 0 && freeIdx < 0) freeIdx = i;
    if (strangers[i].at < strangers[oldest].at) oldest = i;
  }
  int j = freeIdx >= 0 ? freeIdx : oldest;
  strangers[j].chat = key;
  strangers[j].at = now;
  return true;
}

static void tellAdmin(const String& text) {
  int saved = curUser;
  activate(0);
  notice(chatOf(0), text);
  if (saved >= 0) activate(saved);
}

static void handleStranger(const String& chat, const String& text, const String& name, int msgId) {
  String code;
  if (!Users::looksLikeCode(text, code)) {
    if (strangerMayReply(chat + "|t", 600000UL))      // звичайний текст: не частіше разу на 10 хв
      sendRaw(chat, "⛔ Це приватна годівниця.\nЩоб отримати доступ, попроси власника створити запрошення і надішли мені 6-значний код.");
    return;
  }

  int idx = -1;
  JoinResult r = Users::tryJoin(chat, name, code, idx);
  delMsg(chat, msgId);                         // код не лишаємо в чаті

  switch (r) {
    case JOIN_OK: {
      sess[idx] = Session();
      activate(idx);
      const UserRec& u = Users::at(idx);
      String role = String(Users::roleIcon(u.role)) + " " + Users::roleName(u.role);
      int replacedKeyboard = 0;
      anchorKeyboard(chat, "👋 Вітаю, " + Users::displayName(idx) + "!\nТвоя роль: " + role +
                           ".\nКнопки внизу — для швидких дій.", false, &replacedKeyboard);
      if (replacedKeyboard > 0) delMsg(chat, replacedKeyboard);
      tellAdmin("👤 " + Users::displayName(idx) + " приєднався(лась) як " + role + ".");
      break;
    }
    case JOIN_LOCKED:
      if (strangerMayReply(chat + "|c", 3000UL)) sendRaw(chat, "⏳ Забагато невдалих спроб. Спробуй пізніше.");
      break;
    case JOIN_FULL:
      sendRaw(chat, "😕 Усі місця зайняті. Скажи власнику, щоб звільнив місце.");
      tellAdmin("⚠️ Хтось ввів правильний код, але місць немає. Видали зайвого користувача.");
      break;
    default:
      if (strangerMayReply(chat + "|c", 3000UL)) sendRaw(chat, "❌ Невірний або прострочений код.");
      break;
  }
}

static void handleNewMessages(int n) {
  for (int i = 0; i < n; i++) {
    telegramMessage& m = bot.messages[i];
    String chat = m.chat_id;
    if (chat.startsWith("-")) continue;        // групи й канали не обслуговуємо

    int ui = Users::find(chat);
    if (ui < 0) {
      if (m.type == "message") handleStranger(chat, m.text, m.from_name, m.message_id);
      continue;                                // кнопки від сторонніх ігноруємо
    }
    activate(ui);
    Users::setNameIfEmpty(ui, m.from_name);

#if OTA_VIA_TELEGRAM
    if (m.type == "message" && m.hasDocument) {
      handleDocument(chat, m.file_name, m.file_path, m.file_size);
      continue;
    }
#endif

    if (m.type == "callback_query") {
      if (m.message_id > 0) handleCallback(chat, m.text, m.message_id, m.query_id);
    } else if (m.type == "message") {
      handleText(chat, m.text, m.message_id);
    }
  }
}

static void flushPending() {
  for (int i = 0; i < 30; i++) {
    if (bot.getUpdates(bot.last_message_received + 1) == 0) break;
  }
}

namespace BotUi {

void begin() {
  Tls::configure(secureClient, Tls::GROUP_TELEGRAM);
  tlsChecked = false;
  // Відповідь Telegram на натискання inline-кнопки містить увесь текст повідомлення
  // та клавіатуру, причому кирилиця в JSON приходить як \uXXXX (6 байт на літеру).
  // З дефолтними 1500 байтами відповідь обрізається, JSON не розбирається — і бот
  // «застрягає» на цьому оновленні. Тому буфер збільшено.
  bot.maxMessageLength = 8192;
  outbox.reserve(900);
  Users::begin(Credentials::ownerChatId());
  ApiCore::setFeedHook(&BotUi::reportApiFeed);
  for (int i = 0; i < Users::MAX; i++) {
    sess[i] = Session();
    sess[i].kbId = Users::at(i).kbId;
  }
}

void reportApiFeed(const FeedResult& r) {
  lastFeedBy = "API";
  broadcastReport(feedReportText(true, r), feedCritical(r), -1, "🔌 API погодувало вручну:\n");
}

void reportFeed(bool manual, const FeedResult& r) {
  if (!manual) lastFeedBy = "розклад";
  sendReport(feedReportText(manual, r), feedCritical(r));
}

void tick() {
  if (WiFi.status() != WL_CONNECTED) return;

  if (!started) {
    started = true;
    flushPending();                 // старі натискання, зроблені поки пристрій не працював, ігноруємо
    currentScreen = SCREEN_NONE;    // жодного «я запустилась»: нижня клавіатура лишається з попереднього /start
  }

  // Самоперевірка: сертифікати ввімкнено, а зв'язку немає — раптом через них? Якщо без перевірки зв'язок є, вимикаємо
  // перевірку й повідомляємо власника (краще працююча годівниця без перевірки, ніж «німа» з нею). Мережі немає — нічого не чіпаємо.
  if (!tlsChecked && Tls::verifyEnabled() && Tls::systemTimeValid()) {
    tlsChecked = true;
    reconfigureTelegramTls();
    if (!pingTelegram()) {
      Tls::setVerify(false);
      reconfigureTelegramTls();
      if (pingTelegram()) {
        tellAdmin("⚠️ Перевірку сертифікатів вимкнено автоматично: з нею не вдалося зв'язатися з Telegram "
                  "(застарілий корінь чи годинник). Перегенеруй trust_roots.h (tools/fetch_roots.py) і ввімкни знову: ⚙️ Меню → 🔐 Сертифікати.");
      } else {
        Tls::setVerify(true);
        reconfigureTelegramTls();
      }
    }
  }

  if (outbox.length() && millis() - lastOutboxTry > 30000) {
    lastOutboxTry = millis();

    if (sendRaw(chatOf(0), "📨 Не вдалось надіслати раніше:\n\n" + outbox) > 0) {
      outbox = "";
    }
  }

  if (millis() - lastBotCheck >= BOT_CHECK_INTERVAL) {
    lastBotCheck = millis();

    int n = bot.getUpdates(bot.last_message_received + 1);

    if (n > 0) {
      handleNewMessages(n);
    }
  }

  BootEvent ev;
  if (BootWatch::takeEvent(ev)) {
    String f = String("\"crash\":") + (ev.crash ? "true" : "false");
    if (ev.crash) f += ",\"reason\":\"" + Events::esc(ev.reason) + "\"";
    if (ev.hasOutage) f += ",\"outage_s\":" + String(ev.outageSec) + ",\"missed_feeds\":" + String(ev.missedCount) + ",\"missed\":\"" + Events::esc(ev.missed) + "\"";
    Events::push("boot", f);
    sendBootNotice(ev);
  }

  String fwFrom, fwTo;
  bool fwRolledBack = false;
  if (Controller::otaTakeNotice(fwFrom, fwTo, fwRolledBack)) {
    Events::push("ota", "\"from\":\"" + Events::esc(fwFrom) + "\",\"to\":\"" + Events::esc(fwTo) + "\",\"rolled_back\":" + (fwRolledBack ? "true" : "false"));
    tellAdmin(fwRolledBack
      ? "↩️ Прошивку відкочено: " + fwFrom + " → " + fwTo + ".\nНова версія не запустилась стабільно або відкат запрошено вручну."
      : "✅ Прошивку оновлено: " + fwFrom + " → " + fwTo + ".");
  }

  // Раз на добу питаємо GitHub про нову прошивку (лише повідомляємо; встановлює людина). Не під час подач.
  static unsigned long ghNext = GITHUB_FIRST_CHECK_MS;
  if (Controller::otaNotifyEnabled() && Controller::otaAllowed() && Controller::githubConfigured() &&
      (long)(millis() - ghNext) >= 0) {
    String why;
    if (Controller::otaCanStart(why)) {
      ghNext = millis() + GITHUB_CHECK_INTERVAL_MS;
      Ota::Release rel;
      String err;
      if (Controller::otaCheckGithub(rel, err) && rel.newer && Controller::otaMarkSeen(rel.tag)) {
        ghRel = rel;
        ghHave = true;
        ghAt = millis();
        tellAdmin("🆕 Вийшла нова прошивка " + rel.tag + " (зараз " + Controller::firmwareVersion() +
                  ").\nВідкрий ⚙️ Меню → ⬆️ Прошивка, щоб встановити.");
      }
    } else {
      ghNext = millis() + 600000UL;                // скоро подача чи мало пам'яті — спробуємо за 10 хв
    }
  }

  HopperInfo hi;
  HopperAlert a = Controller::checkHopperAlert(hi);

  if (a != HOPPER_OK) {
    sendHopperAlert(a, hi);
  }
}

}  // namespace BotUi