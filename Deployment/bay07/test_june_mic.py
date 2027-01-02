"""Loopback only. A synthetic source and stub recognizer exercise the private handoff."""
import io
import http.client
import json
from pathlib import Path
import tempfile
import threading
import unittest
import wave
from unittest.mock import patch

import june_mic


def make_audio(rate=16000):
    buf = io.BytesIO()
    with wave.open(buf, "wb") as f:
        f.setparams((1, 2, rate, rate, "NONE", ""))
        f.writeframes(b"\x80\x00" * rate)
    return buf.getvalue()


class PrivateInput(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.server = june_mic.PlayerServer(0, 18090, 15880, tmp.name, "test-only")
        thread = threading.Thread(target=self.server.serve_forever, args=(.01,), daemon=True)
        thread.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.target = self.root / "visitor.utf8"
        self.headers = {"Origin": self.server.url, "Content-Type": "audio/wav",
                        "X-June-Session": self.server.capability}

    def call(self, path, payload=None, headers=None):
        c = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=2)
        try:
            c.request("GET" if payload is None else "POST", path, payload, headers or self.headers)
            r = c.getresponse()
            return r.status, r.read()
        finally:
            c.close()

    def test_untrusted_request_and_assets(self):
        code, html = self.call("/")
        self.assertEqual(code, 200)
        self.assertIn(b"http://127.0.0.1:18090/", html)
        self.assertNotIn(b"test-only", html)
        self.assertNotIn(self.server.capability.encode(), html)
        for path in ("/mic.js", "/mic.css", "/capture.js"):
            self.assertEqual(self.call(path)[0], 200)
        self.assertEqual(self.call("/../june_mic.py")[0], 404)
        for key in ("Origin", "Host", "X-June-Session"):
            self.assertEqual(self.call("/listen", make_audio(), {**self.headers, key: "bad"})[0], 403)

    @patch("june_mic.recognize", return_value="How does café search work?")
    def test_requires_commit_once(self, recognize):
        audio = make_audio()
        code, body = self.call("/listen", audio)
        self.assertEqual(code, 200)
        recognize.assert_called_once_with(audio, 15880, "test-only")
        ticket = json.loads(body)["ticket"]
        self.assertFalse(self.target.exists())
        self.assertEqual(self.call("/commit", ticket)[0], 200)
        self.assertEqual(self.target.read_text(encoding="utf-8"), recognize.return_value)
        self.assertEqual(self.call("/listen", audio)[0], 409)
        self.target.unlink()
        self.assertEqual(self.call("/commit", ticket)[0], 409)
        self.assertFalse(self.target.exists())

    @patch("june_mic.recognize", return_value="What about a Mac?")
    def test_discard_expire_and_refuse_overwrite(self, _):
        ticket = json.loads(self.call("/listen", make_audio())[1])["ticket"]
        self.assertEqual(self.call("/cancel", ticket)[0], 200)
        self.assertEqual(self.call("/commit", ticket)[0], 409)
        ticket = json.loads(self.call("/listen", make_audio())[1])["ticket"]
        with patch("june_mic.time.monotonic", return_value=1e18):
            self.assertEqual(self.call("/commit", ticket)[0], 409)
        self.assertFalse(self.target.exists())
        ticket = json.loads(self.call("/listen", make_audio())[1])["ticket"]
        self.target.write_text("other")
        self.assertEqual(self.call("/commit", ticket)[0], 409)
        self.assertEqual(self.target.read_text(), "other")

    @patch("june_mic.recognize")
    def test_invalid_audio_and_worker_failure(self, recognize):
        for bad in [make_audio(48000), b"xxx", make_audio()[:-3]]:
            self.assertEqual(self.call("/listen", bad)[0], 422)
        self.assertEqual(self.call("/listen", b"", {**self.headers, "Content-Length": "500000"})[0], 413)
        recognize.assert_not_called()
        recognize.side_effect = TimeoutError()
        self.assertEqual(self.call("/listen", make_audio())[0], 502)
        self.assertFalse(self.target.exists())

    def test_directory_is_private_and_empty(self):
        self.root.chmod(0o755)
        with self.assertRaises(ValueError):
            june_mic.inbox_for(self.root)
        self.root.chmod(0o700)
        self.target.touch()
        with self.assertRaises(ValueError):
            june_mic.inbox_for(self.root)

    @patch("june_diagnostics.http.client.HTTPSConnection")
    def test_error_report_requires_opt_in_and_fixed_code(self, tls):
        fixture = "https://" + "a"*32 + "@o1.ingest.us.sentry.io/42"
        headers = {**self.headers, "Content-Type": "text/plain"}
        for enabled, address in [("", fixture), ("1", ""), ("1", fixture+"?url=x"),
                                 ("1", fixture.replace(".io/", ".io.bad/")), ("true", fixture)]:
            self.server.reports = june_mic.Reports(enabled, address)
            self.assertEqual(self.call("/report", "share:audio", headers)[0], 403)
            self.assertIn(b'data-available="no"', self.call("/")[1])
        self.server.reports = june_mic.Reports("1", fixture)
        html = self.call("/")[1]
        self.assertIn(b'data-available="yes" hidden', html)
        self.assertNotIn(fixture.encode(), html)
        for body in ["audio", "share:audio\n", "share:audio:words", "share:visitor"]:
            self.assertEqual(self.call("/report", body, headers)[0], 400)
        self.assertEqual(self.call("/report", "share:audio", self.headers)[0], 415)
        for header in ("Origin", "Host", "X-June-Session"):
            self.assertEqual(self.call("/report", "share:audio", {**headers, header: "wrong"})[0], 403)
        tls.assert_not_called()
        response = tls.return_value.getresponse.return_value
        response.status = 200
        response.getheader.return_value = None
        self.assertEqual(self.call("/report", "share:audio", headers)[0], 200)
        self.assertEqual(self.call("/report", "share:audio", headers)[0], 429)
        tls.assert_called_once_with("o1.ingest.us.sentry.io", timeout=4)
        call = tls.return_value.request.call_args
        self.assertEqual(call.kwargs["headers"], {"Content-Type": "application/x-sentry-envelope"})
        meta, item, event = map(json.loads, call.kwargs["body"].splitlines())
        self.assertEqual(meta, {"event_id": event["event_id"]})
        self.assertEqual(item, {"type": "event"})
        self.assertEqual(set(event), {"event_id","timestamp","message","level","platform"})
        self.assertEqual(event["message"], "avatar.unreal.audio")
        self.assertIsNone(self.server.pending)
        self.assertFalse(self.target.exists())

    @patch("june_diagnostics.http.client.HTTPSConnection")
    def test_no_retry_redirect_or_rate_limit_bypass(self, tls):
        address = "https://" + "b"*32 + "@o22.ingest.de.sentry.io/43"
        for status in (301, 429, 502):
            reports = june_mic.Reports("1", address)
            reply = tls.return_value.getresponse.return_value
            reply.status, reply.getheader.return_value = status, None
            self.assertEqual(reports.submit(b"share:handoff"), 502)
            self.assertEqual(reports.submit(b"share:handoff"), 429)
            if status == 429:
                self.assertEqual(reports.submit(b"share:audio"), 429)
        self.assertEqual(tls.call_count, 3)
