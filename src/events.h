#pragma once
#include <Arduino.h>

// Журнал подій (кільцевий буфер на 32): подачі, тривоги бункера, ресети, оновлення, телеметрія.
// Його читають HTTP API (GET /api/v1/events) і вебхук (доставка на зовнішній сервер із повторами).
namespace Events {
  String esc(const String& s);                           // екранування для JSON-рядка
  void   push(const char* type, const String& fields = "");   // fields: `"k":1,"s":"x"` (без фігурних дужок)
  uint32_t lastId();
  String since(uint32_t id, int limit = 20);             // JSON: {"events":[...],"last_id":N}

  // Черга доставки вебхуком
  bool nextPending(String& json, uint32_t& id);          // найстаріша ще не доставлена подія
  void markDelivered(uint32_t id);
  void markAllDelivered();                               // не заливати старими подіями при ввімкненні вебхука
  uint32_t droppedCount();                               // скільки подій випало з буфера, не діставшись
}
