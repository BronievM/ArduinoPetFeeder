#pragma once
#include <Arduino.h>

// Ролі та права. Головний адмін — це ALLOWED_CHAT_ID із secrets.h (слот 0): його не можна
// видалити чи понизити, і лише він керує іншими користувачами.
//
//   👑 адмін        — усе, що й головний адмін, крім керування користувачами
//   🍽 користувач   — годувати, дивитись стан/бункер/розклад, позначати «бункер заповнено»
//   👀 спостерігач  — лише дивитись стан/бункер/розклад і отримувати сповіщення
//
// Права змінюються в одному місці — basePerms() у users.cpp.
enum Role : uint8_t { ROLE_VIEWER = 1, ROLE_USER = 2, ROLE_ADMIN = 3 };

enum Perm : uint8_t {
  PERM_VIEW     = 1,    // статус, бункер, розклад (лише перегляд)
  PERM_FEED     = 2,    // ручна подача
  PERM_REFILL   = 4,    // позначити «бункер заповнено»
  PERM_SETTINGS = 8,    // налаштування, датчики, редагування розкладу
  PERM_USERS    = 16,   // додавати/видаляти користувачів, змінювати ролі
  PERM_OTA      = 32,   // оновлення/відкат прошивки (лише головний адмін)
  PERM_API      = 64    // API та інтеграції: токени, вебхук (лише головний адмін)
};

struct UserRec {
  bool   used   = false;
  String id;                    // chat id (у приватному чаті збігається з id користувача)
  Role   role   = ROLE_USER;
  bool   notify = true;         // чи надсилати звіти про подачі та сповіщення про бункер
  String name;
  int    kbId   = 0;            // повідомлення, що «тримає» нижню клавіатуру цього користувача
};

enum JoinResult { JOIN_OK, JOIN_BAD, JOIN_LOCKED, JOIN_FULL };

namespace Users {
  constexpr int MAX = 6;                   // разом із головним адміном

  void begin(const String& primaryAdminId);

  int  find(const String& chatId);         // індекс або -1
  int  count();
  const UserRec& at(int i);
  bool isPrimary(int i);
  uint8_t perms(int i);
  bool can(int i, Perm p);

  const char* roleName(Role r);
  const char* roleIcon(Role r);
  String displayName(int i);

  // ---- запрошення (код з 6 цифр, діє один раз) ----
  String   createInvite(Role r);
  void     cancelInvite();
  bool     inviteActive();
  Role     inviteRole();
  String   inviteCode();
  uint32_t inviteSecondsLeft();
  // "123456" або "/start 123456" (глибоке посилання t.me/<бот>?start=123456)
  bool     looksLikeCode(const String& text, String& codeOut);
  JoinResult tryJoin(const String& chatId, const String& name, const String& code, int& idxOut);

  // ---- керування ----
  bool remove(int i);                      // не чіпає головного адміна
  Role cycleRole(int i);                   // спостерігач → користувач → адмін → спостерігач
  bool toggleNotify(int i);                // повертає нове значення
  void setKbId(int i, int id);
  void setNameIfEmpty(int i, const String& name);
}
