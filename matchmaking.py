"""
RR2 (Rec Room 2) — Matchmaking & Authentication service
Simple HTTP API (stdlib only): accounts (persisted to accounts.json),
discovery for the patch, login tokens and room queue placement.

Run:  python matchmaking.py          (http://localhost:5000)
"""

import hashlib
import hmac
import json
import os
import secrets
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = 5000
ROOM_SIZE = 8  # players per Rec Room 2 room instance

# Secret used to sign session tokens. In production, load from env/config.
TOKEN_SECRET = os.environ.get("RR2_TOKEN_SECRET", "dev-only-secret-change-me")

ACCOUNTS_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "accounts.json")
ACCOUNTS: dict = {}          # username -> {"salt": hex, "hash": hex, "created": ts}
# Players currently waiting to be placed into a room
WAITING: list = []
QUEUE_LOCK = threading.Lock()

# URLs handed out by discovery. The patch redirects the game's discovery
# requests here, and the game uses these to reach the local RR2 servers.
SELF_ORIGIN = os.environ.get("RR2_MATCHMAKING_ORIGIN", f"http://localhost:{PORT}")
DISCOVERY_RESPONSE = {
    "ApiUrl": SELF_ORIGIN,
    "AuthUrl": SELF_ORIGIN,
    "NotificationUrl": SELF_ORIGIN,
    "ImageUrls": [SELF_ORIGIN],
    "WebsocketUrl": os.environ.get("RR2_GATEWAY_URL", "ws://localhost:8080"),
    "Ticket": "",
}


def hash_password(password: str, salt: bytes) -> str:
    return hashlib.pbkdf2_hmac("sha256", password.encode(), salt, 100_000).hex()


def load_accounts() -> None:
    global ACCOUNTS
    if os.path.exists(ACCOUNTS_FILE):
        try:
            with open(ACCOUNTS_FILE, "r", encoding="utf-8") as f:
                ACCOUNTS = json.load(f)
            print(f"[accounts] loaded {len(ACCOUNTS)} account(s) from {ACCOUNTS_FILE}")
        except Exception as exc:
            print(f"[accounts] could not read {ACCOUNTS_FILE}: {exc}")
            ACCOUNTS = {}


def save_accounts() -> None:
    tmp = ACCOUNTS_FILE + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(ACCOUNTS, f, indent=2)
    os.replace(tmp, ACCOUNTS_FILE)


def issue_token(username: str) -> str:
    payload = json.dumps({"user": username, "iat": int(time.time())})
    sig = hmac.new(TOKEN_SECRET.encode(), payload.encode(), hashlib.sha256).hexdigest()
    return f"{payload}|{sig}"


def verify_token(token: str) -> dict | None:
    try:
        payload, sig = token.rsplit("|", 1)
        expected = hmac.new(TOKEN_SECRET.encode(), payload.encode(), hashlib.sha256).hexdigest()
        if not hmac.compare_digest(sig, expected):
            return None
        data = json.loads(payload)
        lifetime = 3600 * 12
        if time.time() - data["iat"] > lifetime:
            return None  # expired
        return data
    except Exception:
        return None


class Handler(BaseHTTPRequestHandler):
    def _json(self, code: int, body):
        data = json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _body(self) -> dict:
        length = int(self.headers.get("Content-Length", 0))
        if length == 0:
            return {}
        try:
            return json.loads(self.rfile.read(length))
        except Exception:
            return {}

    # ---- discovery: the patch redirects the game here ----
    def do_GET(self):
        path = self.path.split("?")[0]
        if "discovery" in path.lower():
            return self._json(200, DISCOVERY_RESPONSE)
        if path == "/health":
            return self._json(200, {"ok": True, "accounts": len(ACCOUNTS)})
        # Catch-all: the game may call API endpoints we have not implemented
        # yet. Answer with an empty JSON object instead of a hard failure so
        # the game stays up, and LOG the path so we can implement it next.
        print(f"[api:unimplemented] GET {self.path}")
        return self._json(200, {})

    # ---- Rec Room 2 accounts + room matchmaking ----
    def do_POST(self):
        path = self.path.split("?")[0]
        if path not in ("/register", "/login", "/queue", "/verify"):
            print(f"[api:unimplemented] POST {self.path}")
            return self._json(200, {})
        if self.path == "/register":
            body = self._body()
            user, password = body.get("username"), body.get("password")
            if not user or not password or len(password) < 6:
                return self._json(400, {"error": "username and password (6+ chars) required"})
            with QUEUE_LOCK:
                if user in ACCOUNTS:
                    return self._json(409, {"error": "username taken"})
                salt = secrets.token_bytes(16)
                ACCOUNTS[user] = {
                    "salt": salt.hex(),
                    "hash": hash_password(password, salt),
                    "created": int(time.time()),
                }
                save_accounts()
            print(f"[accounts] registered '{user}' (total {len(ACCOUNTS)})")
            return self._json(201, {"ok": True})

        if self.path == "/login":
            body = self._body()
            user, password = body.get("username"), body.get("password")
            acct = ACCOUNTS.get(user or "")
            salt = bytes.fromhex(acct["salt"]) if acct else b""
            if not acct or not hmac.compare_digest(
                acct["hash"], hash_password(password or "", salt)
            ):
                return self._json(401, {"error": "invalid credentials"})
            return self._json(200, {"token": issue_token(user)})

        # ---- room matchmaking ----
        if self.path == "/queue":
            token = (self.headers.get("Authorization") or "").removeprefix("Bearer ")
            session = verify_token(token)
            if not session:
                return self._json(401, {"error": "invalid or expired token"})
            with QUEUE_LOCK:
                WAITING.append(session["user"])
                if len(WAITING) >= ROOM_SIZE:
                    placed = WAITING[:ROOM_SIZE]
                    del WAITING[:ROOM_SIZE]
                else:
                    placed = None
            if placed:
                room_id = f"room_{secrets.token_hex(4)}"
                print(f"[rooms] opened {room_id} for: {', '.join(placed)}")
                return self._json(200, {"placed": True, "room_id": room_id, "players": placed})
            return self._json(200, {"placed": False, "waiting": len(WAITING)})

        if path == "/verify":
            token = (self.headers.get("Authorization") or "").removeprefix("Bearer ")
            session = verify_token(token)
            if not session:
                return self._json(401, {"error": "invalid or expired token"})
            return self._json(200, {"user": session["user"]})

        print(f"[api:unimplemented] POST {self.path}")
        return self._json(200, {})

    def log_message(self, fmt, *args):  # quieter logs
        print(f"[http] {self.address_string()} {fmt % args}")


if __name__ == "__main__":
    load_accounts()
    print(f"RR2 Matchmaking service listening on {SELF_ORIGIN}")
    print(f"[discovery] hands out: {DISCOVERY_RESPONSE['WebsocketUrl']} / {SELF_ORIGIN}")
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
