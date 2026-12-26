"""Exercise the production relay and, on Linux, the real socket class outside Unreal."""

import base64
from io import BytesIO, StringIO
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

import live_feed as bridge


class FakeChannel:
    def __init__(self):
        self.sent = []

    def send(self, packet):
        self.sent.append(packet)
        return len(packet)

    def recv(self, _limit):
        return bridge.STATE.pack(1, 17, 100, 1234, 1, 1, 2)


class Relay(unittest.TestCase):
    def test_only_controls_or_complete_pcm(self):
        for invalid in [None, 1, [], {}, {"action": "quit"}, {"action": "start", "pcm": "AAA="},
                        {"file": "a"}, {"pcm": ""}, {"pcm": 34}, {"pcm": "JQ=="}, {"pcm": "AAA=!"},
                        {"pcm": base64.b64encode(bytes(480002)).decode()}]:
            with self.subTest(kind=type(invalid)):
                with self.assertRaises(ValueError):
                    bridge.packets(invalid)

    def test_one_reply_per_fragment_even_at_limit(self):
        pcm = b"\x12\x34" * 240000
        lines = b'{"action":"start"}\n{"pcm":"' + base64.b64encode(pcm) + b'"}\n{"action":"stop"}\n'
        output, peer = StringIO(), FakeChannel()
        bridge.relay(peer, BytesIO(lines), output, 70, 200)
        ready, *replies = output.getvalue().splitlines()
        self.assertEqual(ready, "READY")
        self.assertEqual([json.loads(x)["id"] for x in replies], [1, 2, 3])
        self.assertEqual(json.loads(replies[-1])["distance_mm"], 1234)
        self.assertEqual(peer.sent[0], b"\x01")
        self.assertEqual(peer.sent[-1], b"\x02")
        self.assertEqual(len(peer.sent), 10)
        self.assertTrue(all(3 <= len(x) <= 60001 and x[0] == 4 for x in peer.sent[1:-1]))
        self.assertEqual(b"".join(x[1:] for x in peer.sent[1:-1]), pcm)

    def test_invalid_room_never_opens_socket(self):
        for era in (0, 50, 100, "60"):
            with self.assertRaises(ValueError):
                bridge.connect(123, era)

    def test_malformed_json_and_overflow_never_forwarded(self):
        source = b'x\n' + b'x' * bridge.MAX_LINE + b'\n{"action":"start"}\n'
        output, peer = StringIO(), FakeChannel()
        bridge.relay(peer, BytesIO(source), output, 70, 20)
        self.assertEqual(peer.sent, [])
        self.assertEqual(output.getvalue().splitlines(), ["READY", '{"ok":false}', '{"ok":false}'])


CPP = shutil.which("clang++") or shutil.which("g++")


@unittest.skipUnless(sys.platform.startswith("linux") and CPP, "Requires Linux and C++ compiler")
class LocalVoice(unittest.TestCase):
    def test_abstract_socket_and_reconnect(self):
        private = Path(__file__).resolve().parents[2] / "Source/MetaHumanLocalLLM/Private"
        # The host fixture emulates only the game tick, not its animation or audio.
        harness = r"""
#include "JuneLocalVoice.h"
#include <cassert>
int main()
{
    using Msg = FJuneLocalVoice::EMessage;
    FJuneLocalVoice voice;
    assert(voice.Open());
    assert(!voice.Open());
    int errors = 0, room = 3;
    for (int i = 0; i < 5000; ++i)
    {
        auto event = voice.Poll();
        if (event == Msg::None) { usleep(1000); continue; }
        if (event == Msg::Disconnected) { ++errors; continue; }
        if (event == Msg::Room) room = voice.Room();
        if (event == Msg::Audio)
            assert(voice.Size() == 60000 && voice.Data()[59999] == 7);
        assert(voice.Reply(true, errors, event == Msg::Start, event == Msg::Audio, event == Msg::Stop, room, 2));
        if (event == Msg::Stop) return 0;
    }
    return 1;
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "MetaHumanLocalLLM-Linux-Shipping"
            subprocess.run([CPP, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-x", "c++", "-",
                            "-I", private, "-o", exe], input=harness, text=True, check=True)
            with subprocess.Popen([exe, "-JuneMuseum", "-MuseumLiveVoice", "-MuseumRoom=3"]) as game:
                try:
                    for bad in [b"\x03", b"\x04", b"\x04a", b"\x04" + bytes(60002), b"\x01ab"]:
                        peer, era, pid = bridge.connect(game.pid)
                        with peer:
                            self.assertEqual((era, pid), (90, game.pid))
                            peer.sendall(bad)
                            self.assertEqual(peer.recv(1), b"")
                    peer, selected, _ = bridge.connect(game.pid, 70)
                    self.assertEqual(selected, 70)
                    with peer:
                        peer.sendall(b"\x01")
                        self.assertEqual(bridge.state(peer)["poses"], 1)
                        peer.sendall(b"\x04" + bytes(59999) + b"\x07")
                        self.assertEqual(bridge.state(peer)["distance_mm"], 1)
                        peer.sendall(b"\x02")
                        last = bridge.state(peer)
                        self.assertEqual(last["jaw_frames"], 5)
                        self.assertTrue(last["hair_sim"])
                        self.assertEqual(last["hair"], "pony")
                        self.assertEqual(last["era"], 70)
                    self.assertEqual(game.wait(timeout=2), 0)
                finally:
                    if game.poll() is None:
                        game.terminate()
