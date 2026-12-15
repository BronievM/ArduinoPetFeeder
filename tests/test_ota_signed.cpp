// Тест обов'язкового підпису прошивки (signing_key.h із відкритим ключем). Файли готує make_signed_images.py.
#include "Arduino.h"
#include "Preferences.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "WiFi.h"
#include "Update.h"
#include "HTTPClient.h"
#include "config.h"
#include "ota.h"
#include <fstream>
#include <iterator>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool has(const String& s, const char* sub) { return s.s.find(sub) != std::string::npos; }
static const char* TG = "https://api.telegram.org/file/botX/documents/file_1.bin";
static std::string DIR;

static std::vector<uint8_t> load(const char* name) {
  std::ifstream f(DIR + "/" + name, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static void fresh(std::vector<uint8_t> d, size_t chunk = 700) { g_net.reset(); g_pages.clear(); Update.reset(); g_millis = 100000; g_net.data = d; g_net.chunk = chunk; }
static bool flag(const char* k) { Preferences p; p.begin("ota", false); return p.getBool(k, false); }

int main(int argc, char** argv) {
  DIR = argc > 1 ? argv[1] : ".";
  String err;
  CHECK(Ota::signatureRequired());

  printf("1) правильно підписана прошивка проходить; хвіст-підпис теж записано (ESP-IDF ігнорує дані після образу)\n");
  g_nvs.clear(); g_nvs_s.clear();
  { auto d = load("ok.bin"); CHECK(d.size() > 300000); fresh(d);
    CHECK(Ota::install(TG, 0, nullptr, err) && Update.ended && Update.data == d && flag("pend")); }

  printf("2) той самий файл дрібними шматками (вікно-«хвіст» працює на межах шматків)\n");
  for (size_t chunk : {7u, 13u, 80u, 81u, 1460u}) {
    g_nvs.clear(); fresh(load("ok.bin"), chunk);
    CHECK(Ota::install(TG, 0, nullptr, err) && Update.ended);
  }

  printf("3) відмови: нічого не активується, налаштування не чіпаємо\n");
  struct Case { const char* file; const char* expect; } cases[] = {
    {"unsigned.bin", "не підписана"},
    {"tampered_image.bin", "недійсний"},
    {"tampered_sig.bin", "недійсний"},
    {"other_key.bin", "недійсний"},
    {"no_magic.bin", "не підписана"},
    {"bad_len.bin", "пошкоджено"},
    {"swapped_sig.bin", "недійсний"},
  };
  for (auto& c : cases) {
    g_nvs.clear(); g_nvs_s.clear(); fresh(load(c.file));
    bool ok = Ota::install(TG, 0, nullptr, err);
    printf("   %-20s → %s\n", c.file, err.c_str());
    CHECK(!ok && has(err, c.expect) && Update.aborted && !Update.ended && !flag("pend") && !flag("nt"));
  }

  printf("4) GitHub-джерело теж вимагає підпис\n");
  g_nvs.clear(); fresh(load("unsigned.bin"));
  CHECK(!Ota::install("https://github.com/owner/repo/releases/download/v1/firmware.bin", 0, nullptr, err) && has(err, "не підписана"));
  g_nvs.clear(); fresh(load("ok.bin"));
  CHECK(Ota::install("https://github.com/owner/repo/releases/download/v1/firmware.bin", 0, nullptr, err));

  printf("%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
