#!/usr/bin/env python3
"""Підписує firmware.bin: дописує в кінець підпис ECDSA-SHA256, довжину підпису й мітку FSIG.

  python3 sign_firmware.py firmware.bin signing_private.pem [firmware.signed.bin]

Формат: [образ][DER-підпис n байт][n: 2 байти, big-endian]["FSIG"]. Образ при цьому не змінюється,
завантажувач ESP-IDF ігнорує дані після нього. Підписаний файл надсилай боту або клади в реліз GitHub.
Потрібно: pip install cryptography
"""
import sys
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

def sign(image: bytes, private_pem: bytes) -> bytes:
    key = serialization.load_pem_private_key(private_pem, password=None)
    sig = key.sign(image, ec.ECDSA(hashes.SHA256()))          # DER
    if not 8 <= len(sig) <= 72:
        raise ValueError("несподівана довжина підпису %d" % len(sig))
    return image + sig + len(sig).to_bytes(2, "big") + b"FSIG"

if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, keyfile = sys.argv[1], sys.argv[2]
    dst = sys.argv[3] if len(sys.argv) > 3 else src.rsplit(".", 1)[0] + ".signed.bin"
    data = open(src, "rb").read()
    if data.endswith(b"FSIG"):
        sys.exit("Файл уже підписаний.")
    open(dst, "wb").write(sign(data, open(keyfile, "rb").read()))
    print("Підписано:", dst)
