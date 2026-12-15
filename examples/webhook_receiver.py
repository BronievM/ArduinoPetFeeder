#!/usr/bin/env python3
"""Мінімальний приймач вебхука годівниці (лише стандартна бібліотека Python).

    FEEDER_SECRET=<секрет вебхука з Telegram: ⚙️ Меню → 🔌 API → 🔑 Токени> python3 webhook_receiver.py 8000

Перевіряє підпис X-Feeder-Signature = sha256=HMAC-SHA256(секрет, "<X-Feeder-Timestamp>.<тіло>") і свіжість часу
(захист від повторного надсилання перехопленого запиту). Подію обробляє функція handle() — сюди додавай свою
аналітику: запис у базу, Grafana, InfluxDB, Telegram-канал тощо.
"""
import hashlib, hmac, json, os, sys, time
from http.server import BaseHTTPRequestHandler, HTTPServer

SECRET = os.environ.get("FEEDER_SECRET", "").encode()
MAX_AGE = 300           # секунд; пристрій без годинника шле t=0 — такі події пропускаємо за часом, але підпис перевіряємо

def verify(secret: bytes, timestamp: str, body: bytes, signature: str, now=None, max_age=MAX_AGE) -> bool:
    expected = "sha256=" + hmac.new(secret, timestamp.encode() + b"." + body, hashlib.sha256).hexdigest()
    if not hmac.compare_digest(expected, signature or ""):
        return False
    try:
        age = abs((now or time.time()) - int(timestamp))
    except ValueError:
        return False
    return age <= max_age

def handle(event: dict):
    print(time.strftime("%H:%M:%S"), event.get("type"), json.dumps(event, ensure_ascii=False))

class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        ok = verify(SECRET, self.headers.get("X-Feeder-Timestamp", ""), body, self.headers.get("X-Feeder-Signature", ""))
        if not ok:
            self.send_response(401); self.end_headers(); return
        handle(json.loads(body))
        self.send_response(204); self.end_headers()
    def log_message(self, *a):
        pass

if __name__ == "__main__":
    if not SECRET:
        sys.exit("Задай FEEDER_SECRET")
    HTTPServer(("0.0.0.0", int(sys.argv[1]) if len(sys.argv) > 1 else 8000), Handler).serve_forever()
