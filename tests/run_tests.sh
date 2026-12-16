#!/bin/sh
# Хост-тести логіки годівниці (без заліза). Потрібно: g++ (C++17), python3, openssl; бажано pip install cryptography.
# Запуск:  ./run_tests.sh [каталог_із_кодом]   (за замовчуванням — батьківський)
SRC=${1:-..}
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$SRC" && pwd)
TMP=$(mktemp -d)
fail=0
PYOK=0
python3 -c "import cryptography" 2>/dev/null && PYOK=1

# Копії коду: без секретів і без файлів заліза (їх замінюють заглушки). Три варіанти заголовків-налаштувань.
prep() {
  mkdir -p "$1"
  cp "$ROOT"/*.cpp "$ROOT"/*.h "$1"/ 2>/dev/null
  (cd "$1" && rm -f secrets.h main.cpp stepper.cpp scale.cpp sonar.cpp timekeeper.cpp bootwatch.cpp crypto_verify.cpp)
}
prep "$TMP/src"; prep "$TMP/empty"; prep "$TMP/signed"
if [ $PYOK -eq 1 ]; then
  python3 "$HERE/make_test_roots.py" "$ROOT/tools" "$TMP/src/trust_roots.h" >/dev/null
  python3 "$HERE/make_signed_images.py" "$TMP/img" "$ROOT/tools" "$TMP/keys" >/dev/null
  cp "$TMP/keys/main/signing_key.h" "$TMP/signed/signing_key.h"
else
  printf '#pragma once\n#define TRUST_ROOTS_TELEGRAM "-----BEGIN CERTIFICATE-----\\nAAAA\\n-----END CERTIFICATE-----\\n"\n#define TRUST_ROOTS_GITHUB "-----BEGIN CERTIFICATE-----\\nAAAA\\n-----END CERTIFICATE-----\\n-----BEGIN CERTIFICATE-----\\nBBBB\\n-----END CERTIFICATE-----\\n"\n#define TRUST_ROOTS_WEBHOOK ""\n' > "$TMP/src/trust_roots.h"
  echo "(!) немає python-пакета cryptography — тести підпису прошивки пропущено: pip install cryptography"
fi
printf '#pragma once\n#define TRUST_ROOTS_TELEGRAM ""\n#define TRUST_ROOTS_GITHUB ""\n#define TRUST_ROOTS_WEBHOOK ""\n' > "$TMP/empty/trust_roots.h"
cp "$TMP/src/trust_roots.h" "$TMP/signed/trust_roots.h"
printf '#pragma once\n#define FW_PUBKEY_PEM ""\n' > "$TMP/src/signing_key.h"; cp "$TMP/src/signing_key.h" "$TMP/empty/signing_key.h"

BASE="-std=c++17 -w -DCONFIG_IDF_TARGET_ESP32S3 -DGITHUB_REPO=\"owner/repo\" -I$HERE/stub -I$HERE"
# run <назва> <каталог_коду> <додаткові -D> <аргументи_тесту> <файли...>
run() {
  name=$1; dir=$2; defs=$3; args=$4; shift 4
  echo "== $name"
  if g++ $BASE $defs -I"$dir" -o "$TMP/t_$name" "$@" 2>"$TMP/err_$name"; then
    "$TMP/t_$name" $args >"$TMP/out_$name" 2>&1; rc=$?
    grep -E 'перевірок|ПРОВАЛ' "$TMP/out_$name" | tail -4
    [ $rc -eq 0 ] || fail=1
  else
    head -20 "$TMP/err_$name"; fail=1
  fi
}
S="$TMP/src"; E="$TMP/empty"; G="$TMP/signed"
CORE="$S/controller.cpp $S/feeder.cpp $S/dosing.cpp $S/ota.cpp $S/schedule.cpp $S/settings.cpp $S/led.cpp $S/crypto.cpp $S/tls.cpp"
run ui          "$S" "" "" "$HERE/test_ui.cpp" "$HERE/hw_stubs.cpp" "$HERE/crypto_verify_host.cpp" $CORE "$S/bot_ui.cpp" "$S/users.cpp" "$S/credentials.cpp" "$S/events.cpp" "$S/api_core.cpp" "$S/api_server.cpp" "$S/webhook.cpp"
run api         "$S" "" "" "$HERE/test_api.cpp" "$HERE/hw_stubs.cpp" "$HERE/crypto_verify_host.cpp" $CORE "$S/events.cpp" "$S/api_core.cpp" "$S/webhook.cpp"
run ota         "$S" "" "" "$HERE/test_ota.cpp" "$S/ota.cpp" "$S/crypto.cpp" "$S/tls.cpp" "$S/settings.cpp" "$HERE/crypto_verify_host.cpp"
[ $PYOK -eq 1 ] && run ota_signed "$G" "" "$TMP/img" "$HERE/test_ota_signed.cpp" "$G/ota.cpp" "$G/crypto.cpp" "$G/tls.cpp" "$G/settings.cpp" "$HERE/crypto_verify_host.cpp"
run tls_roots   "$S" "-DROOTS_EXPECTED=1" "" "$HERE/test_tls.cpp" "$S/tls.cpp" "$S/settings.cpp"
run tls_empty   "$E" "-DROOTS_EXPECTED=0" "" "$HERE/test_tls.cpp" "$E/tls.cpp" "$E/settings.cpp"
run feeder      "$S" "" "" "$HERE/test_feeder.cpp" "$S/feeder.cpp" "$S/dosing.cpp" "$S/led.cpp" "$S/settings.cpp"
run led         "$S" "" "" "$HERE/test_led.cpp" "$S/led.cpp" "$S/settings.cpp"
run scale       "$S" "" "" "$HERE/test_scale.cpp" "$S/scale.cpp" "$S/settings.cpp"
run credentials "$S" "" "" "$HERE/test_credentials.cpp" "$S/credentials.cpp"
if [ $PYOK -eq 1 ]; then echo "== fetch_roots (python)"; python3 "$HERE/test_fetch_roots.py" | tail -1 || fail=1; python3 "$HERE/test_fetch_roots.py" >/dev/null 2>&1 || fail=1; fi
rm -rf "$TMP"
[ $fail -eq 0 ] && echo "УСЕ ОК" || { echo "ПРОВАЛИ — дивись вище"; exit 1; }
