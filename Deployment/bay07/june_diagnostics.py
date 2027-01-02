"""One report per explicit click. Never accept logs, URLs or exception text."""
import http.client
import json
import re
import secrets
import threading
import time

_TARGET = re.compile(r"https://([a-f0-9]{32})@(o[0-9]+\.ingest(?:\.(?:us|de))?\.sentry\.io)/([1-9][0-9]*)")
_CODES = {
    b"share:audio": "avatar.unreal.audio",
    b"share:handoff": "avatar.unreal.handoff",
}


class Reports:
    def __init__(self, enabled, address):
        self.target = _TARGET.fullmatch(address) if enabled == "1" and len(address) <= 200 else None
        self.lock = threading.Lock()
        self.attempts = set()
        self.limited = False

    @property
    def available(self):
        return self.target is not None

    def submit(self, choice):
        if not self.available:
            return 403
        if choice not in _CODES:
            return 400
        with self.lock:
            if self.limited or choice in self.attempts:
                return 429
            self.attempts.add(choice)
        key, host, project = self.target.groups()
        event_id = secrets.token_hex(16)
        event = dict(event_id=event_id, timestamp=int(time.time()), platform="python",
                     level="error", message=_CODES[choice])
        body = "\n".join((json.dumps({"event_id": event_id}), '{"type":"event"}', json.dumps(event), ""))
        # Only the server contacts the fixed HTTPS target. Never follow redirects or forward request headers.
        conn = http.client.HTTPSConnection(host, timeout=4)
        try:
            conn.request("POST", f"/api/{project}/envelope/?sentry_version=7&sentry_key={key}",
                         body=body.encode(), headers={"Content-Type": "application/x-sentry-envelope"})
            reply = conn.getresponse()
            if reply.status == 429 or reply.getheader("X-Sentry-Rate-Limits"):
                with self.lock:
                    self.limited = True
            return 200 if 200 <= reply.status < 300 else 502
        except (OSError, http.client.HTTPException):
            return 502
        finally:
            conn.close()
