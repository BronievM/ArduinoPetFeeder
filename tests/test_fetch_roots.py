#!/usr/bin/env python3
"""Тест логіки fetch_roots.py (без мережі): вибір кореня за ланцюжком, форма C-макросу."""
import datetime, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import fetch_roots
from cryptography import x509
from cryptography.x509.oid import NameOID
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec

fails = checks = 0
def check(cond, msg):
    global fails, checks
    checks += 1
    if not cond:
        fails += 1; print("  ПРОВАЛ:", msg)

def issue(subject_cn, issuer_cert, issuer_key, is_ca):
    key = ec.generate_private_key(ec.SECP256R1())
    now = datetime.datetime.now(datetime.timezone.utc)
    subj = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, subject_cn)])
    issuer_name = issuer_cert.subject if issuer_cert is not None else subj
    b = (x509.CertificateBuilder().subject_name(subj).issuer_name(issuer_name).public_key(key.public_key())
         .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
         .not_valid_after(now + datetime.timedelta(days=365))
         .add_extension(x509.BasicConstraints(ca=is_ca, path_length=None), critical=True))
    cert = b.sign(issuer_key or key, hashes.SHA256())
    return cert, key

root, rkey = issue("Root A", None, None, True)
other, _ = issue("Other Root", None, None, True)
inter, ikey = issue("Intermediate", root, rkey, True)
leaf, _ = issue("host.example", inter, ikey, False)

print("1) сервер не надсилає корінь: беремо його з довірчого сховища")
got = fetch_roots.find_root([leaf, inter], [other, root])
check(got.subject == root.subject, "знайшовся корінь Root A")
print("2) сервер надіслав і корінь: він і є результат")
check(fetch_roots.find_root([leaf, inter, root], [other]).subject == root.subject, "самопідписаний у ланцюжку")
print("3) кореня немає в сховищі → зрозуміла помилка, а не мовчазна підміна")
try:
    fetch_roots.find_root([leaf, inter], [other]); check(False, "мало впасти")
except LookupError as e:
    check("Intermediate" in str(e) or "Root A" in str(e), "повідомлення називає видавця")
print("4) збіг лише за назвою без справжнього підпису не береться")
fake_root, _ = issue("Root A", None, None, True)             # та сама назва, інший ключ
try:
    fetch_roots.find_root([leaf, inter], [fake_root]); check(False, "підроблений корінь не має пройти")
except LookupError:
    check(True, "відхилено")
print("5) розбір ланцюжка та формат макросу")
pem = fetch_roots.to_pem(root) + fetch_roots.to_pem(inter)
check(len(fetch_roots.parse_chain(pem)) == 2, "parse_chain бачить 2 сертифікати")
d = fetch_roots.c_define("X", [fetch_roots.to_pem(root)])
check(d.startswith("#define TRUST_ROOTS_X \\\n") and '"-----BEGIN CERTIFICATE-----\\n"' in d and d.rstrip().endswith('"'), "макрос у вигляді конкатенації рядків")
check(fetch_roots.c_define("Y", []) == '#define TRUST_ROOTS_Y ""\n', "порожня група")
check(fetch_roots.unique(["a", "b", "a"]) == ["a", "b"], "дублікатів немає")
print("%d перевірок, провалів: %d" % (checks, fails))
sys.exit(1 if fails else 0)
