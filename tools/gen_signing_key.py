#!/usr/bin/env python3
"""Створює пару ключів для підпису прошивки (ECDSA P-256).

  signing_private.pem — ПРИВАТНИЙ ключ. Тримай у секреті, не коміть. Ним підписуєш прошивки.
  signing_key.h       — ВІДКРИТИЙ ключ у вигляді C-рядка. Кладеться в проєкт: годівниця приймає лише прошивки,
                        підписані відповідним приватним ключем.

Потрібно: pip install cryptography
Запуск:   python3 gen_signing_key.py [каталог_для_signing_key.h]
"""
import os, sys
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives import serialization

out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
if os.path.exists("signing_private.pem"):
    sys.exit("signing_private.pem уже існує — не перезаписую (інакше втратиш можливість оновлювати вже прошиті пристрої).")

key = ec.generate_private_key(ec.SECP256R1())
with open("signing_private.pem", "wb") as f:
    f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
os.chmod("signing_private.pem", 0o600)

pub = key.public_key().public_bytes(serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo).decode()
lines = "\n".join('  "%s\\n"' % l for l in pub.strip().splitlines())
with open(os.path.join(out_dir, "signing_key.h"), "w") as f:
    f.write("#pragma once\n// Відкритий ключ для перевірки підпису прошивки (створено gen_signing_key.py). Порожній рядок = підпис не вимагається.\n"
            "#define FW_PUBKEY_PEM \\\n" + lines.replace("\n", " \\\n") + "\n")
print("Готово: signing_private.pem (СЕКРЕТ!) і %s/signing_key.h" % out_dir)
