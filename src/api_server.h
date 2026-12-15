#pragma once
#include <Arduino.h>

// Вебсервер для ApiCore. Вмикається/вимикається з Telegram (⚙️ Меню → 🔌 API); вимкнений не слухає порт.
namespace Api {
  void tick();               // у loop(): піднімає/зупиняє сервер за налаштуванням і обслуговує запити
  String baseUrl();          // "http://192.168.1.50:8080"
}
