#include "crypto.h"
#include <mbedtls/pk.h>
#include <string.h>

namespace Crypto {

bool ecdsaVerify(const char* pubKeyPem, const uint8_t hash[32], const uint8_t* sig, size_t sigLen) {
  if (!pubKeyPem || !*pubKeyPem || !sig || sigLen == 0) return false;
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  // PEM має бути завершений нулем, а довжина — враховувати його (вимога mbedtls)
  int rc = mbedtls_pk_parse_public_key(&pk, (const unsigned char*)pubKeyPem, strlen(pubKeyPem) + 1);
  bool ok = false;
  if (rc == 0) ok = (mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, sig, sigLen) == 0);
  mbedtls_pk_free(&pk);
  return ok;
}

}  // namespace Crypto
