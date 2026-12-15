#!/usr/bin/env python3
"""Створює trust_roots.h — кореневі сертифікати Telegram і GitHub (та, за бажанням, вашого сервера) для перевірки TLS.

    python3 fetch_roots.py > ../src/trust_roots.h
    python3 fetch_roots.py --webhook analytics.example.com > ../src/trust_roots.h

Скрипт підключається до серверів, бере ланцюжок сертифікатів і шукає КОРЕНЕВИЙ у довірчому сховищі вашої ОС
(сервери зазвичай не надсилають корінь). Потрібно: openssl у PATH та pip install cryptography.
Корені діють роками, але змінюються: якщо перевірка раптом зламалась — перегенеруй файл і перепрошій.
"""
import argparse, re, ssl, subprocess, sys
from cryptography import x509
from cryptography.hazmat.primitives import serialization

GROUPS = {
    "TELEGRAM": ["api.telegram.org"],
    "GITHUB": ["github.com", "api.github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com"],
}

PEM_RE = re.compile(r"-----BEGIN CERTIFICATE-----.+?-----END CERTIFICATE-----", re.S)

def parse_chain(text: str):
    return [x509.load_pem_x509_certificate(m.encode()) for m in PEM_RE.findall(text)]

def fetch_chain(host: str):
    out = subprocess.run(["openssl", "s_client", "-showcerts", "-servername", host, "-connect", host + ":443"],
                         input=b"", capture_output=True, timeout=20).stdout.decode("utf-8", "replace")
    chain = parse_chain(out)
    if not chain:
        raise RuntimeError("не вдалося отримати сертифікати від " + host)
    return chain

def trusted_store():
    ctx = ssl.create_default_context()
    certs = [x509.load_der_x509_certificate(d) for d in ctx.get_ca_certs(binary_form=True)]
    if not certs:                                              # Linux часто не підвантажує сховище до першого з'єднання
        paths = ssl.get_default_verify_paths()
        for f in (paths.cafile, paths.openssl_cafile):
            if f:
                try:
                    certs += parse_chain(open(f, encoding="utf-8", errors="ignore").read())
                    break
                except OSError:
                    pass
    try:
        import certifi
        certs += parse_chain(open(certifi.where(), encoding="utf-8").read())
    except Exception:
        pass
    return certs

def find_root(chain, trusted):
    """Корінь для ланцюжка: або останній (самопідписаний) сертифікат, або той із довірчого сховища, що видав останній."""
    last = chain[-1]
    if last.subject == last.issuer:
        return last
    for t in trusted:
        if t.subject == last.issuer:
            try:
                last.verify_directly_issued_by(t)              # справді підписав він, а не лише збігається ім'я
                return t
            except Exception:
                continue
    raise LookupError("корінь для «%s» не знайдено в довірчому сховищі" % last.issuer.rfc4514_string())

def to_pem(cert) -> str:
    return cert.public_bytes(serialization.Encoding.PEM).decode()

def c_define(name: str, pems) -> str:
    if not pems:
        return '#define TRUST_ROOTS_%s ""\n' % name
    lines = []
    for pem in pems:
        lines += ['  "%s\\n"' % l for l in pem.strip().splitlines()]
    return "#define TRUST_ROOTS_%s \\\n%s\n" % (name, " \\\n".join(lines))

def unique(pems):
    seen, out = set(), []
    for p in pems:
        if p not in seen:
            seen.add(p); out.append(p)
    return out

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--webhook", help="хост вашого сервера для вебхука (за бажанням)")
    args = ap.parse_args()
    groups = dict(GROUPS)
    groups["WEBHOOK"] = [args.webhook] if args.webhook else []
    trusted = trusted_store()
    out = ["#pragma once\n// Згенеровано tools/fetch_roots.py. Не редагуй вручну.\n"]
    for name, hosts in groups.items():
        pems = []
        for h in hosts:
            try:
                pems.append(to_pem(find_root(fetch_chain(h), trusted)))
                print("  %-45s ✓" % h, file=sys.stderr)
            except Exception as e:
                print("  %-45s ✗ %s" % (h, e), file=sys.stderr)
        out.append(c_define(name, unique(pems)))
    sys.stdout.write("\n".join(out))

if __name__ == "__main__":
    main()
