// Хост-підміна Crypto::ecdsaVerify: перевіряє підпис через `openssl pkeyutl` (на пристрої — mbedtls у crypto_verify.cpp).
#include "crypto.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

static bool writeFile(const std::string& path, const void* data, size_t n) {
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fwrite(data, 1, n, f);
  fclose(f);
  return true;
}

namespace Crypto {
bool ecdsaVerify(const char* pem, const uint8_t hash[32], const uint8_t* sig, size_t sigLen) {
  if (!pem || !*pem || !sig || !sigLen) return false;
  char tmpl[] = "/tmp/fwverifyXXXXXX";
  if (!mkdtemp(tmpl)) return false;
  std::string d = tmpl;
  bool ok = writeFile(d + "/pub.pem", pem, std::string(pem).size()) && writeFile(d + "/hash.bin", hash, 32) && writeFile(d + "/sig.der", sig, sigLen);
  int rc = -1;
  if (ok) {
    std::string cmd = "openssl pkeyutl -verify -pubin -inkey " + d + "/pub.pem -in " + d + "/hash.bin -sigfile " + d +
                      "/sig.der -pkeyopt digest:sha256 >/dev/null 2>&1";
    rc = system(cmd.c_str());
  }
  std::string rm = "rm -rf " + d;
  (void)!system(rm.c_str());
  return rc == 0;
}
}  // namespace Crypto
