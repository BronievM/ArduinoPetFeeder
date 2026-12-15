#!/usr/bin/env python3
"""Готує набір файлів для тесту підпису: правильні й навмисно зіпсовані прошивки.
Використання: make_signed_images.py <каталог_виходу> <каталог_з_tools> <каталог_для_ключів>"""
import os, subprocess, sys
out, tools, keys = [os.path.abspath(a) for a in sys.argv[1:4]]
sys.path.insert(0, tools)
from sign_firmware import sign
os.makedirs(out, exist_ok=True); os.makedirs(keys, exist_ok=True)

def gen(dirname):
    d = os.path.join(keys, dirname); os.makedirs(d, exist_ok=True)
    subprocess.check_call([sys.executable, os.path.join(tools, "gen_signing_key.py"), d], cwd=d, stdout=subprocess.DEVNULL)
    return open(os.path.join(d, "signing_private.pem"), "rb").read()

main_key, other_key = gen("main"), gen("other")
image = bytearray((i * 31 + 7) & 0xFF for i in range(300000)); image[0] = 0xE9; image[12] = 9; image[13] = 0
image = bytes(image)
signed = sign(image, main_key)
w = lambda name, data: open(os.path.join(out, name), "wb").write(data)

w("ok.bin", signed)
w("unsigned.bin", image)
tampered = bytearray(signed); tampered[100000] ^= 0x01; w("tampered_image.bin", bytes(tampered))
n = int.from_bytes(signed[-6:-4], "big")
tsig = bytearray(signed); tsig[-6 - n + 10] ^= 0x01; w("tampered_sig.bin", bytes(tsig))
w("other_key.bin", sign(image, other_key))
w("no_magic.bin", signed[:-2])
badlen = bytearray(signed); badlen[-6] = 0; badlen[-5] = 200; w("bad_len.bin", bytes(badlen))
other_image = bytearray(image); other_image[5000] ^= 0xFF
w("swapped_sig.bin", bytes(other_image) + signed[len(image):])       # чужий образ із «справжнім» підписом від іншого образу
print("готово:", sorted(os.listdir(out)))
