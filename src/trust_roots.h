#pragma once
// Кореневі сертифікати для перевірки TLS (щоб підроблений Wi-Fi не міг підмінити Telegram чи GitHub).
// Порожній рядок = для цієї групи перевірка недоступна (лишається як було: без перевірки сертифіката).
// Згенерувати на комп'ютері з інтернетом:   python3 tools/fetch_roots.py > src/trust_roots.h
// Потім перепрошити й увімкнути в боті: ⚙️ Меню → 🔐 Сертифікати.
#define TRUST_ROOTS_TELEGRAM ""
#define TRUST_ROOTS_GITHUB   ""
#define TRUST_ROOTS_WEBHOOK  ""
