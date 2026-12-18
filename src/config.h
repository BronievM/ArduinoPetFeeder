#pragma once
#include <Arduino.h>

// ============ ПІНИ — ESP32-S3 SuperMini ============
#define I2C_SDA        4
#define I2C_SCL        5

#define HX_DT          6
#define HX_SCK         7

#define STEPPER_STEP   8
#define STEPPER_DIR    9
#define STEPPER_EN     10

#define HCSR04_TRIG    11
#define HCSR04_ECHO    12

#define LED_PIN        48   // вбудований WS2812
#define NUM_PIXELS     1

// ============ ЧАС ============
#define NTP_SERVER     "pool.ntp.org"
#define TZ_INFO        "EET-2EEST,M3.5.0/3,M10.5.0/4"

// ============ МОТОР ============
#define STEPPER_MAX_SPEED   800.0f
#define STEPPER_ACCEL       400.0f
#define FULL_STEPS_PER_REV  200
#define MICROSTEPS          8

// ============ ГОДУВАННЯ ============
#define MAX_SCHED                5
#define MANUAL_FEED_COOLDOWN_MS  30000UL   // захист від подвійного натискання
#define FEED_MIN_DELTA_G         2.0f      // менше приросту ваги = підозра на заклинило/порожньо
#define CONFIRM_MANUAL_FEED      false     // true = питати "Так/Ні" перед ручною подачею
#define CONFIRM_TIMEOUT_MS       60000UL   // скільки діє кнопка "Так"

// ============ БУНКЕР ============
#define HOPPER_CHECK_INTERVAL_MS 60000UL
#define HOPPER_CRITICAL_PCT      5
#define HOPPER_REMIND_MS         (12UL * 3600UL * 1000UL)

// ============ ВІДКЛЮЧЕННЯ СВІТЛА / ПЕРЕЗАВАНТАЖЕННЯ ============
#define ALIVE_SAVE_INTERVAL_MS   300000UL  // як часто запам'ятовувати "останній момент роботи" (5 хв)
#define BOOT_EVENT_DELAY_MS      90000UL   // скільки чекати на час, перш ніж повідомити про аварійний ресет
#define OUTAGE_MAX_PLAUSIBLE_SEC (14UL * 86400UL)  // довший "простій" вважаємо збоєм годинника

// ============ КОРИСТУВАЧІ ============
#define INVITE_TTL_MS        (24UL * 3600UL * 1000UL)  // код-запрошення діє 24 год і лише один раз
#define INVITE_MAX_FAILS     5                         // стільки хибних кодів підряд → блокування
#define INVITE_LOCK_MS       (10UL * 60UL * 1000UL)    // на 10 хв

// ============ ПРОШИВКА / ОНОВЛЕННЯ ПО МЕРЕЖІ (OTA) ============
#define FW_VERSION               "1.0.5"       // підніми номер при кожній новій збірці — він видно в статусі й після оновлення
#define OTA_VIA_TELEGRAM         true          // прийом прошивки документом у чаті; якщо бібліотека бота не знає
                                               // поля hasDocument/file_path — постав false
#define OTA_MIN_IMAGE_BYTES      200000UL      // менше — це точно не прошивка
#define OTA_STABLE_MS            180000UL      // стільки нова прошивка має пропрацювати без аварій, щоб її "прийняли"
#define OTA_MAX_CRASHES          2             // стільки аварій до "прийняття" → автоматичний відкат
#define OTA_STALL_MS             20000UL       // без даних довше — вважаємо, що з'єднання зависло
#define OTA_TOTAL_MS             240000UL      // загальна межа на завантаження
#define OTA_GUARD_MIN            6             // не оновлюємось, якщо найближча подача ближче (хв)
#define OTA_MIN_FREE_HEAP        70000UL       // потрібна вільна пам'ять під TLS

// ============ ЕНЕРГОЗБЕРЕЖЕННЯ / GITHUB ============
#define CPU_FREQ_MHZ             160           // 240 за замовчуванням; 160 — майже та сама швидкість, помітно менше тепла.
                                               // Для Wi-Fi потрібно ≥ 80. Якщо щось поводиться дивно — поставте 240.
#define GITHUB_ASSET             "firmware.bin"        // ім'я файлу прошивки у релізі
#define GITHUB_FIRST_CHECK_MS    120000UL              // перша автоперевірка через 2 хв після запуску
#define GITHUB_CHECK_INTERVAL_MS (24UL * 3600UL * 1000UL)

// ============ WI-FI ============
#define WIFI_AP_FALLBACK_MS      (5UL * 60UL * 1000UL)

// ============ API ДЛЯ СКРИПТІВ ============
#define API_PORT                 8080          // порт HTTP API (лише локальна мережа; див. OTA.md/API.md)
