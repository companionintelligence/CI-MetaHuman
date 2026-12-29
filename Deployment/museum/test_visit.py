"""Local contracts for the standard Shipping museum. No Unreal SDK or network required."""
import json
import shutil
import subprocess
import tempfile
import unittest
from io import BytesIO, StringIO
from pathlib import Path

import live_feed as feed


class Peer:
    def __init__(self, *fields):
        self.fields = fields

    def send(self, buf):
        self.buf = buf
        return len(buf)

    def recv(self, limit):
        return feed.RECEIPT.pack(*self.fields)


class Museum(unittest.TestCase):
    def test_bound_era_and_identities(self):
        for room, (guest, target, _) in enumerate(feed.CAST):
            era = feed.ERAS[room]
            msg = dict(museum='show', visit=5, revision=3, request=2, turn=7, guest=guest, target=target)
            self.assertEqual(feed.VISIT.unpack(feed.visit_packet(msg, era)), (32, 2, room, 0, 5, 3, 2, 7))
            for extra in [dict(guest=""), dict(request=0), dict(request=True), dict(visit=-1),
                          dict(actor="June"), dict(turn=2**31), dict(target="hand"), dict(position=[1, 2, 3])]:
                with self.assertRaises(ValueError):
                    feed.visit_packet({**msg, **extra}, era)
            with self.assertRaises(ValueError):
                feed.visit_packet(msg, feed.ERAS[(room+1) % 4])

    def test_no_guest_speech_before_witnessing(self):
        for room, (guest, _, label) in enumerate(feed.CAST):
            peer = Peer(room, 1, 2, 1, 0, 8, 8, 5, 1, 0, 0, 0)
            self.assertIsNone(feed.receipt(peer, feed.ERAS[room])['line'])
            seen = Peer(room, 1, 3, 1, 1, 0, 9, 6, 2, 0, 2, 1)
            out = StringIO()
            feed.relay(seen, BytesIO(b'{"museum":"result","visit":1,"request":9}\n'), out, feed.ERAS[room], 9)
            response = json.loads(out.getvalue().splitlines()[1])
            self.assertEqual(response["speaker"], guest)
            self.assertEqual(response["witnesses"], [guest])
            self.assertIn(label, response["line"])
            self.assertEqual(response["status"], "completed")
            with self.assertRaises(ConnectionError):
                feed.receipt(Peer(room, 1, 3, 1, 1, 0, 8, 5, 2, 0, 2, 0), feed.ERAS[room])

    def test_unknown_input_is_not_forwarded(self):
        peer = Peer()
        out = StringIO()
        feed.relay(peer, BytesIO(b'{"museum":"show"}\n{"museum":"observe","pcm":"AA=="}\n'), out, 60, 4)
        self.assertEqual(out.getvalue(), 'READY\n{"ok":false}\n{"ok":false}\n')
        self.assertFalse(hasattr(peer, 'buf'))

    @unittest.skipUnless(shutil.which("c++"), "requires a C++17 compiler")
    def test_visit_contract(self):
        private = Path(__file__).resolve().parents[2] / "Source/MetaHumanLocalLLM/Private"
        with tempfile.TemporaryDirectory() as tmp:
            binary = str(Path(tmp) / "contract")
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(private),
                            str(Path(__file__).with_name("visit_test.cpp")), "-o", binary], check=True)
            subprocess.run([binary], check=True)
