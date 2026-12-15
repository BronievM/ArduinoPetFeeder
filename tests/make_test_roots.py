#!/usr/bin/env python3
"""Для тестів: створює два тестові «корені» й пише trust_roots.h через ту саму c_define, що й справжній fetch_roots.py.
Використання: make_test_roots.py <каталог_tools> <файл_виходу>"""
import datetime, os, sys
sys.path.insert(0, os.path.abspath(sys.argv[1]))
import fetch_roots
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec

def make_root(cn):
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
            .not_valid_after(now + datetime.timedelta(days=3650))
            .add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True).sign(key, hashes.SHA256()))
    return fetch_roots.to_pem(cert)

tg = [make_root("Test Telegram Root")]
gh = [make_root("Test GitHub Root A"), make_root("Test GitHub Root B")]
with open(sys.argv[2], "w") as f:
    f.write("#pragma once\n" + fetch_roots.c_define("TELEGRAM", tg) + "\n" + fetch_roots.c_define("GITHUB", gh) + "\n" + fetch_roots.c_define("WEBHOOK", []))
print("тестові корені:", sys.argv[2])
