#pragma once
#include <Arduino.h>
#include "feeder.h"

namespace BotUi {
  void begin();
  void tick();   // опитування бота, сповіщення про бункер, відправка відкладених повідомлень
  // Звіт про подачу. Якщо Wi-Fi немає — звіт чекає в черзі й піде, коли мережа повернеться.
  void reportFeed(bool manual, const FeedResult& r);
  void reportApiFeed(const FeedResult& r);   // подача, запущена через HTTP API — повідомити людей у Telegram
}
