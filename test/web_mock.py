#!/usr/bin/env python3
"""Pretend board for the web page (main/web/index.html): the same API as main/web.cpp, files kept in a folder.
    python3 test/web_mock.py [port] [folder]      then open http://localhost:8766/
Used by test/web_test.py; also handy for working on the page without a board."""
import json, os, re, sys, time, urllib.parse, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8766
DIR = sys.argv[2] if len(sys.argv) > 2 else "/tmp/md_card"
os.makedirs(DIR, exist_ok=True)
UP = {}
DAMAGE_ONCE = {32768, 98304}                         # these pieces "arrive damaged" the first time (to test the resend)
state = {"v": 1, "launch": None, "launchAt": 0, "ssid": "AC9HP-shack", "source": "RigDeck's settings"}
GOOD = re.compile(r"^[A-Za-z0-9][A-Za-z0-9 ._()+-]*\.bin$", re.I)

def project_of(path):
    d = open(path, "rb").read(0x10400)
    base = 0x10000 if len(d) > 0x8002 and d[0x8000:0x8002] == b"\xaa\x50" else 0
    a = base + 32
    s = lambda o, n: d[a + o:a + o + n].split(b"\0")[0].decode("ascii", "replace")
    return s(48, 32), s(16, 32), (int.from_bytes(d[base + 12:base + 14], "little"))

def files():
    out = []
    for n in sorted(os.listdir(DIR), key=str.lower):
        if n.startswith((".", "_")) or not n.lower().endswith(".bin"): continue
        p = os.path.join(DIR, n)
        proj, ver, chip = project_of(p)
        title, desc = n[:-4], ""
        t = p[:-4] + ".txt"
        if os.path.exists(t):
            lines = open(t).read().splitlines()
            if lines: title = lines[0]; desc = "\n".join(lines[1:])
        out.append({"file": n, "onCard": True, "title": title, "desc": desc, "project": proj, "version": ver, "idf": "v6.1",
                    "built": "Dec 7 2026", "size": os.path.getsize(p), "appLen": 0, "merged": True, "slot": -1, "last": False,
                    "problem": "" if chip == 0x12 else "Built for ESP32-C6, not for this board's ESP32-P4.", "warning": ""})
    out.append({"file": "slot:1", "onCard": False, "title": "meshtastic", "desc": "", "project": "meshtastic", "version": "2.7.15",
                "idf": "v5.4", "built": "", "size": 0, "appLen": 0, "merged": False, "slot": 1, "last": False, "problem": "", "warning": ""})
    return out

def progress():
    if not state["launch"]: return {"launching": False, "phase": "idle", "percent": 0, "message": ""}
    pct = min(100, int((time.time() - state["launchAt"]) * 20))
    return {"launching": True, "phase": "copying", "percent": pct, "message": "Copying %s" % state["launch"]}

def wifi():
    return {"up": True, "apSsid": "MultiDeck-1A2B3C", "apPass": "ft8ft8ft8", "apIp": "192.168.4.1", "staSsid": state["ssid"],
            "staState": "connected" if state["ssid"] else "", "staIp": "192.168.1.57" if state["ssid"] else "", "staReason": "",
            "source": state["source"]}

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body, ctype="application/json"):
        b = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(b)))
        self.end_headers(); self.wfile.write(b)
    def q(self):
        return {k: v[0] for k, v in urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query).items()}
    def do_GET(self):
        p = urllib.parse.urlparse(self.path).path
        if p == "/": return self.send(200, open(os.path.join(ROOT, "main/web/index.html"), "rb").read(), "text/html")
        if p == "/fwcheck.js": return self.send(200, open(os.path.join(ROOT, "main/web/fwcheck.js"), "rb").read(), "text/javascript")
        if p == "/font.ttf": return self.send(200, open(os.path.join(ROOT, "logo/audiowide_call.ttf"), "rb").read(), "font/ttf")
        if p == "/log.txt": return self.send(200, b"MultiDeck 1.0.0: the last 1 kB of the board's log\n\nI (123) multideck: MultiDeck 1.0.0\n", "text/plain")
        if p == "/api/idlecolor": return self.send(200, {"color": state.get("idle", "2A8C8C")})
        if p == "/api/state": return self.send(200, {"v": state["v"], "progress": progress(), "wifi": wifi()})
        if p == "/api/status":
            st = os.statvfs(DIR)
            return self.send(200, {"version": "1.0.2", "built": "Dec 10 2026 21:40", "v": state["v"], "sd": {"ok": True, "info": "SD32G, 31.9 GB", "total": 31.9e9,
                    "free": st.f_bavail * st.f_frsize}, "dir": "/firmware", "progress": progress(), "wifi": wifi(),
                    "hint": "To come back here from any firmware: tap RESET, then straight away press and hold BOOT until MultiDeck appears.",
                    "files": files()})
        self.send(404, {"ok": False, "error": "not found"})
    def do_POST(self):
        p = urllib.parse.urlparse(self.path).path
        n = self.q().get("name", "")
        body = self.rfile.read(int(self.headers.get("Content-Length", 0) or 0))
        if p == "/api/piece":
            q = self.q(); off, total, crc = int(q["off"]), int(q["total"]), int(q["crc"])
            if not GOOD.match(n): return self.send(400, {"ok": False, "error": "Bad file name."})
            if off in DAMAGE_ONCE:
                DAMAGE_ONCE.discard(off); body = bytes([body[0] ^ 1]) + body[1:]
            if zlib.crc32(body) != crc: state["damaged"] = state.get("damaged", 0) + 1; return self.send(200, {"ok": False, "retry": True, "error": "damaged on the way"})
            if off == 0: UP[n] = bytearray()
            if off != len(UP.get(n, b"")): return self.send(409, {"ok": False, "error": "Pieces out of order."})
            UP[n] += body
            if len(UP[n]) < total: return self.send(200, {"ok": True})
            open(os.path.join(DIR, n), "wb").write(UP.pop(n)); state["v"] += 1
            return self.send(200, {"ok": True, "message": n + " is on the card." + (" (%d pieces had to be sent or written again.)" % state.get("damaged", 0) if state.get("damaged") else "")})
        if p == "/api/name":
            t = os.path.join(DIR, n[:-4] + ".txt")
            if body.strip(): open(t, "wb").write(body.strip() + b"\n")
            elif os.path.exists(t): os.remove(t)
            state["v"] += 1
            return self.send(200, {"ok": True, "message": "Saved."})
        if p == "/api/delete":
            try: os.remove(os.path.join(DIR, n))
            except FileNotFoundError: return self.send(404, {"ok": False, "error": n + " is not on the card."})
            state["v"] += 1
            return self.send(200, {"ok": True, "message": n + " deleted from the card."})
        if p == "/api/start":
            state["launch"], state["launchAt"] = n, time.time()
            return self.send(200, {"ok": True, "message": "Starting on the board."})
        if p == "/api/idlecolor":
            state["idle"] = self.q().get("c", "2A8C8C").upper()
            return self.send(200, {"ok": True, "message": "Saved." if self.q().get("do") == "save" else "Shown on the board."})
        if p == "/api/wifi":
            f = {k: v[0] for k, v in urllib.parse.parse_qs(body.decode()).items()}
            state["ssid"] = f.get("ssid", ""); state["source"] = "set on MultiDeck's web page"
            return self.send(200, {"ok": True, "message": "Joining \"%s\"." % state["ssid"] if state["ssid"] else "Hotspot only from now on."})
        self.send(404, {"ok": False, "error": "not found"})

if __name__ == "__main__":
    ThreadingHTTPServer(("", PORT), H).serve_forever()
