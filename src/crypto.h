#pragma once
#include <Arduino.h>

// Криптографія для оновлень і API. SHA-256/HMAC — власна портативна реалізація (без залежностей, однакова
// на ESP32 і в хост-тестах). Перевірка ECDSA-підпису — через mbedtls (crypto_verify.cpp), у тестах — підміна.
namespace Crypto {
  struct Sha256 {
    uint32_t h[8];
    uint64_t total;
    uint8_t  buf[64];
    size_t   bufLen;
    void begin();
    void update(const uint8_t* data, size_t n);
    void finish(uint8_t out[32]);
  };

  void sha256(const uint8_t* data, size_t n, uint8_t out[32]);
  void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen, uint8_t out[32]);

  String hex(const uint8_t* d, size_t n);
  bool   constTimeEquals(const String& a, const String& b);   // не залежить від того, де саме рядки розійшлись
  String randomHex(size_t bytes);                              // esp_random(); на хості — підміна

  // ECDSA P-256 над готовим SHA-256 (DER-підпис, як дає `openssl dgst -sha256 -sign`). pubKeyPem — PEM відкритого ключа.
  bool ecdsaVerify(const char* pubKeyPem, const uint8_t hash[32], const uint8_t* sig, size_t sigLen);
}
