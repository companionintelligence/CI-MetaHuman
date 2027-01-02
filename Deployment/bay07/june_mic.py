#!/usr/bin/env python3
"""Single-visitor Pixel Streaming microphone companion, loopback only.

The game and this process share a fresh private MHLLM_TRANSCRIPT_DIR.
The bridge keeps JUNE_BRIDGE_TOKEN server-side. The browser receives
a separate, ephemeral capability for this player session.
"""
import argparse
import http.client
import io
import json
import os
from pathlib import Path
import secrets
import stat
import tempfile
import threading
import time
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from june_diagnostics import Reports

HERE = Path(__file__).resolve().parent
MAX_FRAMES = 15 * 16000
MAX_BYTES = 44 + MAX_FRAMES * 2


def inbox_for(value):
    root = Path(value)
    if not root.is_absolute() or not root.is_dir() or root.is_symlink():
        raise ValueError("MHLLM_TRANSCRIPT_DIR must point to an absolute private directory")
    info = root.stat()
    if info.st_uid != os.getuid() or stat.S_IMODE(info.st_mode) != 0o700:
        raise ValueError("Create a new owner-only inbox with mktemp -d")
    if os.path.lexists(root / "visitor.utf8"):
        raise ValueError("A turn is pending. Use a fresh inbox for each renderer")
    return root


def validate_wav(raw):
    if len(raw) > MAX_BYTES or len(raw) < 44:
        raise ValueError("Invalid audio size")
    with wave.open(io.BytesIO(raw), "rb") as w:
        if (w.getnchannels(), w.getsampwidth(), w.getframerate()) != (1, 2, 16000):
            raise ValueError("Expected mono PCM16 at 16 kHz")
        count = w.getnframes()
        if not (3200 <= count <= MAX_FRAMES) or len(w.readframes(count)) != count * 2:
            raise ValueError("Invalid or truncated recording")


def recognize(raw, port, bearer):
    # Direct loopback HTTP avoids environment proxies and redirects.
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
    try:
        conn.request("POST", "/transcribe", body=raw, headers={
            "Content-Type": "audio/wav", "Authorization": "Bearer " + bearer,
        })
        reply = conn.getresponse()
        if reply.status != 200:
            raise ValueError("Transcription rejected")
        body = reply.read(16385)
        if len(body) > 16384:
            raise ValueError("Response too large")
        data = json.loads(body)
        text = data.get("text") if isinstance(data, dict) else None
        if not isinstance(text, str):
            raise ValueError("Missing transcript")
        text = " ".join(text.split())
        if (not text or len(text) > 650 or len(text.encode()) > 2048 or "\0" in text
                or (text[0], text[-1]) in {("[", "]"), ("(", ")"), ("*", "*")}):
            raise ValueError("No usable speech")
        return text
    finally:
        conn.close()


def publish(inbox, text):
    # Linking publishes the fully closed UTF-8 file atomically, without
    # replacing a turn that Unreal has yet to consume.
    with tempfile.NamedTemporaryFile(dir=inbox, mode="w", encoding="utf-8", delete=False) as f:
        temp = Path(f.name)
        try:
            f.write(text)
            f.close()
            os.link(temp, inbox / "visitor.utf8")
        finally:
            temp.unlink(missing_ok=True)


class PlayerServer(ThreadingHTTPServer):
    def __init__(self, port, player_port, stt_port, inbox, bearer):
        self.inbox = inbox_for(inbox)
        if not bearer or not bearer.isascii() or any(not (32 < ord(c) < 127) for c in bearer):
            raise ValueError("Set JUNE_BRIDGE_TOKEN for the private speech worker")
        self.reports = Reports(os.environ.get("JUNE_OFFER_REPORTS", ""), os.environ.get("AVATAR_SENTRY_DSN", ""))
        self.bearer = bearer
        self.capability = secrets.token_urlsafe(32)
        self.stt_port = stt_port
        self.player = f"http://127.0.0.1:{player_port}"
        self.turn = threading.Lock()
        self.pending = None
        super().__init__(("127.0.0.1", port), PlayerHandler)
        self.host = f"127.0.0.1:{self.server_port}"
        self.url = "http://" + self.host

    def service_actions(self):
        # Drop abandoned results after the same deadline used by /commit.
        if self.turn.acquire(blocking=False):
            try:
                if self.pending and self.pending[1] <= time.monotonic():
                    self.pending = None
            finally:
                self.turn.release()


class PlayerHandler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # Never log audio, transcripts, or capabilities.

    def setup(self):
        super().setup()
        self.connection.settimeout(12)

    def reply(self, status, data=None, mime="application/json"):
        body = data if isinstance(data, bytes) else json.dumps(data or {}).encode()
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Permissions-Policy", "microphone=(self), camera=()")
        self.send_header("Content-Security-Policy",
                         "default-src 'none'; style-src 'self'; script-src 'self'; "
                         "connect-src 'self'; worker-src 'self'; frame-ancestors 'none'; "
                         "base-uri 'none'; form-action 'none'; frame-src " + self.server.player)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.headers.get("Host") != self.server.host:
            return self.reply(403)
        files = {
            "/": ("june_mic.html", "text/html; charset=utf-8"),
            "/mic.js": ("june_mic.js", "text/javascript"),
            "/mic.css": ("june_mic.css", "text/css"),
            "/capture.js": ("june_capture.js", "text/javascript"),
        }
        if self.path not in files:
            return self.reply(404)
        name, mime = files[self.path]
        data = (HERE / name).read_bytes()
        if self.path == "/":
            data = data.replace(b"PLAYER_ORIGIN", self.server.player.encode())
            data = data.replace(b"REPORTS_ENABLED", b"yes" if self.server.reports.available else b"no")
        self.reply(200, data, mime)

    def do_POST(self):
        s = self.server
        if (self.headers.get("Host") != s.host or self.headers.get("Origin") != s.url
                or not secrets.compare_digest(self.headers.get("X-June-Session", "").encode(),
                                              s.capability.encode())):
            return self.reply(403)
        if self.path not in ("/listen", "/commit", "/cancel", "/report"):
            return self.reply(404)
        if self.headers.get("Transfer-Encoding"):
            return self.reply(400)
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            return self.reply(400)
        if not 0 < size <= (MAX_BYTES if self.path == "/listen" else 100):
            return self.reply(413)
        raw = self.rfile.read(size)
        if len(raw) != size:
            return self.reply(400)
        if self.path == "/report":
            if self.headers.get_content_type() != "text/plain":
                return self.reply(415)
            return self.reply(s.reports.submit(raw))
        if not s.turn.acquire(blocking=False):
            return self.reply(409)
        try:
            if self.path == "/listen":
                if self.headers.get_content_type() != "audio/wav":
                    return self.reply(415)
                if os.path.lexists(s.inbox / "visitor.utf8"):
                    return self.reply(409)
                s.pending = None
                validate_wav(raw)
                text = recognize(raw, s.stt_port, s.bearer)
                # A second step prevents delivery if the visitor cancels or
                # navigates away during transcription.
                ticket = secrets.token_hex(16)
                s.pending = (ticket, time.monotonic() + 5, text)
                return self.reply(200, {"ticket": ticket})
            if not s.pending or raw != s.pending[0].encode():
                return self.reply(409)
            _, expiry, text = s.pending
            s.pending = None
            if self.path == "/cancel":
                return self.reply(200)
            if expiry < time.monotonic():
                return self.reply(409)
            publish(s.inbox, text)
            return self.reply(200, {"text": text})
        except FileExistsError:
            return self.reply(409)
        except (ValueError, wave.Error, EOFError):
            return self.reply(422)
        except (OSError, http.client.HTTPException):
            return self.reply(502)
        finally:
            s.turn.release()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--port", type=int, default=18092)
    ap.add_argument("--player-port", type=int, default=18090)
    ap.add_argument("--stt-port", type=int, default=15880)
    args = ap.parse_args()
    if len(set(vars(args).values())) < 3 or any(not 1 <= p <= 65535 for p in vars(args).values()):
        ap.error("Specify three different valid local ports")
    try:
        server = PlayerServer(args.port, args.player_port, args.stt_port,
                              os.environ.get("MHLLM_TRANSCRIPT_DIR", ""),
                              os.environ.get("JUNE_BRIDGE_TOKEN", ""))
    except (ValueError, OSError) as error:
        ap.error(str(error))
    with server:
        print("Private microphone link (valid for this session only)", flush=True)
        print(server.url + "/#" + server.capability, flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
