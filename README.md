# Автогодівниця — код і документація

| Файл | Про що |
|---|---|
| `OTA.md` | оновлення по мережі: Telegram/GitHub, підпис прошивки, перевірка сертифікатів, секрети |
| `API.md` | HTTP API і вебхук для скриптів та аналітики |
| `secrets.example.h` | шаблон `secrets.h` (Wi-Fi, токен бота, GitHub-репозиторій) |
| `signing_key.h`, `trust_roots.h` | відкритий ключ підпису й корені TLS (порожні, поки не згенеруєш — див. OTA.md) |
| `tools/` | `gen_signing_key.py`, `sign_firmware.py`, `fetch_roots.py` |
| `examples/` | клієнти API: `poll_status.py`, `webhook_receiver.py` |
| `github_workflows/release.yml` | автозбірка й підпис релізу на GitHub |
| `tests/` | хост-тести без заліза: `cd tests && ./run_tests.sh ..` (потрібні g++, python3, openssl, `pip install cryptography`) |
| `todo.md` | що зроблено й що лишилось |

Порядок на новому пристрої: `secrets.example.h` → `secrets.h`; схема розділів OTA (див. OTA.md); прошити кабелем; `/start` у боті — запуститься майстер налаштування.

Якщо Wi-Fi-кредентиали порожні або хибні, пристрій запускає точку доступу `AutoFeeder-Setup-*`.
Підключіться до неї телефоном або ноутбуком, відкрийте будь-яку сторінку для каптив-порталу та введіть SSID і пароль у формі налаштування.

## Публікація на GitHub

1. Створіть публічний репозиторій і завантажте сюди лише вихідний код. Не завантажуйте `src/secrets.h`, приватні ключі та папку `.pio`.
2. У GitHub перейдіть до **Settings → Secrets and variables → Actions**.
3. Додайте необов'язковий secret `FW_SIGNING_KEY` з повним вмістом `signing_private.pem`. Без нього релізи будуть збиратися, але не підписуватимуться.
4. Створіть tag і запуште його:
   ```sh
   git add .
   git commit -m "Release v1.1.0"
   git tag v1.1.0
   git push origin main --tags
   ```
5. GitHub Actions збере `firmware.bin`, підпише його автоматично, якщо налаштовано `FW_SIGNING_KEY`, і створить публічний Release.
6. На пристрої оновлення перевіряються через меню бота у розділі «Прошивка». Релізи не встановлюються автоматично без підтвердження.
