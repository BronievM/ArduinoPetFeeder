#!/usr/bin/env python3
"""Приклад клієнта HTTP API (лише стандартна бібліотека): стан, нові події, подача.

    FEEDER=http://192.168.1.50:8080 FEEDER_TOKEN=<токен> python3 poll_status.py            # стан + нові події
    FEEDER=... FEEDER_TOKEN=<токен керування> python3 poll_status.py feed                   # погодувати
"""
import json, os, sys, urllib.request, urllib.error

BASE, TOKEN = os.environ.get("FEEDER", ""), os.environ.get("FEEDER_TOKEN", "")

def call(method, path):
    req = urllib.request.Request(BASE + path, method=method, headers={"Authorization": "Bearer " + TOKEN})
    try:
        with urllib.request.urlopen(req, timeout=8) as r:
            return r.status, json.load(r)
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")

if __name__ == "__main__":
    if not BASE or not TOKEN:
        sys.exit("Задай FEEDER і FEEDER_TOKEN")
    if len(sys.argv) > 1 and sys.argv[1] == "feed":
        print(*call("POST", "/api/v1/feed"))
    else:
        code, st = call("GET", "/api/v1/status")
        print(code, json.dumps(st, ensure_ascii=False, indent=2))
        code, ev = call("GET", "/api/v1/events?since=0&limit=10")
        for e in ev.get("events", []):
            print(e["id"], e["type"], e)
