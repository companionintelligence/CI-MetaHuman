"""Offline checks for the Shipping supervisor. No game, GPU or SSH service needed."""

from contextlib import redirect_stderr
import io
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import MagicMock, patch

if os.name != "posix":
    raise unittest.SkipTest("The gallery launcher runs on Linux or macOS")

import launch_gallery as gallery

HERE = Path(__file__).resolve().parent


class Launch(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for exe in ("no-tcp-listeners", gallery.GAME):
            path = self.root / exe
            path.touch(mode=0o700)
        self.options = ["--era", "70", "--game", str(self.root / gallery.GAME),
                        "--state", str(self.root), "--streamer-port", "8888", "--viewer-port", "8090"]
        self.args = gallery.arguments(self.options)

    def test_runner_keeps_original_non_gallery_mode(self):
        script = HERE.parent / "bay07/run-june.sh"
        result = subprocess.run(["bash", script, "--gallery", "--help"], text=True, capture_output=True, check=True)
        self.assertIn("--viewer-port", result.stdout)
        result = subprocess.run(["bash", script, "sh", "-c", 'printf "%s" "$MHLLM_RESIDENT"'],
                                text=True, capture_output=True, check=True)
        self.assertEqual(result.stdout, "june")

    def test_reject_unsafe_inputs(self):
        for options in (["--via", "-o"], ["--via", "bad;cmd"], ["--via", "user@alias"],
                        ["--via", "private", "--state", "/tmp"], ["--via", "private", "--era", "99"],
                        [*self.options, "--viewer-port", "8888"], [*self.options, "--game", "name", "-extra"],
                        [*self.options, "--streamer-port", "0"], [*self.options, "--viewer-port", "65536"]):
            with self.subTest(options=options), self.assertRaises(SystemExit), redirect_stderr(io.StringIO()):
                gallery.arguments(["--era", "70", *options])

    @patch.object(gallery.subprocess, "Popen")
    def test_paired_start_precedes_browser_and_wait(self, popen):
        log = []
        child = MagicMock()
        child.wait.side_effect = lambda: log.append("wait") or 0
        popen.side_effect = lambda cmd, **kw: log.append(cmd) or child
        args = gallery.arguments(["--era", "60", "--via", "private", "--viewer-port", "8123"])
        self.assertEqual(gallery.paired(args), 0)
        remote, browser, wait = log
        self.assertEqual(remote[-3:], ["--", "private", 'exec "$HOME/.local/bin/june-gallery" --era 60'])
        for flag in ("StrictHostKeyChecking=yes", "ForwardAgent=no", "ClearAllForwardings=yes"):
            self.assertIn(flag, remote)
        self.assertEqual(browser[1], "http://127.0.0.1:8123/june-receiver.html?RequireCodec=H264&FastStart=1&VerifyMedia=1")
        self.assertEqual(wait, "wait")
        self.assertEqual(popen.call_args.kwargs["stdin"], subprocess.DEVNULL)
        child.terminate.assert_not_called()

    def test_portrait_selection(self):
        for choice in ("jack", "jane", "john", "sasha"):
            options = gallery.arguments([*self.options, "--portrait", choice])
            flags = gallery.command(options, self.root)
            self.assertIn("-MuseumPortrait=" + choice, flags)
            self.assertIn("-DisablePlugins=OpenXR,OpenXRHandTracking,OpenXREyeTracker", flags)
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            gallery.arguments(["--via", "private", "--era", "60", "--portrait", "../john"])
        with patch.object(gallery.subprocess, "Popen") as popen:
            gallery.paired(gallery.arguments(["--via", "private", "--era", "60", "--portrait", "jane"]))
            self.assertTrue(popen.call_args.args[0][-1].endswith("--era 60 --portrait jane"))

    def test_affinity_respects_container_and_unknown_cpus(self):
        with patch.object(gallery.os, "access", return_value=True), patch.object(
                gallery.os, "sched_getaffinity", create=True, return_value=set(range(3,24))), patch.object(
                Path, "read_text", return_value="0-10,14") as cpu_list:
            self.assertEqual(gallery.performance_prefix(), ["/usr/bin/taskset", "-c", "3,4,5,6,7,8,9,10,14"])
            cpu_list.return_value = "0-5"
            self.assertEqual(gallery.performance_prefix(), [])
            cpu_list.return_value = "0-31"
            self.assertEqual(gallery.performance_prefix(), [])
            cpu_list.side_effect = FileNotFoundError()
            self.assertEqual(gallery.performance_prefix(), [])

    def test_launch_configuration(self):
        with patch.dict(os.environ, {"SESSION_KEY": "omit"}):
            self.assertNotIn("SESSION_KEY", gallery.environment())
        for i, hair in enumerate(["bob", "pony", "waves", "pony"]):
            self.args.era = 60 + 10 * i
            flags = gallery.command(self.args, self.root)
            self.assertEqual(flags[:2], [self.root / "no-tcp-listeners", self.args.game])
            for arg in (f"-MuseumRoom={i}", f"-MuseumHair={hair}", "-MuseumLiveVoice", "-JuneMuseum",
                        "-PixelStreamingConnectionURL=ws://127.0.0.1:8888", "-MuseumStride", "-MuseumStageNVENC",
                        "-ResX=1920", "-ResY=1080", "-PixelStreamingWebRTCDisableReceiveAudio=true"):
                self.assertIn(arg, flags)
            self.assertNotIn("-MuseumHairStream", flags)

    @patch.object(gallery.sys, "platform", "linux")
    @patch.object(gallery.resource, "setrlimit")
    @patch.object(gallery, "free_vram")
    @patch.object(gallery, "session")
    def test_local_preflight_and_exclusive_lock(self, session, vram, limit):
        vram.return_value = 2189
        with self.assertRaisesRegex(RuntimeError, "2190"):
            gallery.local(self.args)
        self.root.chmod(0o755)
        with self.assertRaisesRegex(RuntimeError, "owner-only"):
            gallery.local(self.args)
        self.root.chmod(0o700)
        vram.return_value = 2190
        session.assert_not_called()
        def locked(args, saved):
            self.assertEqual(saved.parent, self.root)
            with self.assertRaises(BlockingIOError):
                gallery.local(args)
        session.side_effect = locked
        gallery.local(self.args)
        self.assertFalse(session.call_args.args[1].exists())
        limit.assert_called_once_with(gallery.resource.RLIMIT_CORE, (0, 0))

    @patch.object(gallery, "monitor")
    @patch.object(gallery.subprocess, "Popen")
    @patch.object(gallery.live_feed, "connect")
    @patch.object(gallery.live_feed, "relay")
    def test_bad_socket_stops_game_without_ready(self, relay, connect, popen, _monitor):
        game = MagicMock()
        game.poll.return_value = None
        game.wait.side_effect = [subprocess.TimeoutExpired("game", 6), 0]
        popen.side_effect = [game, MagicMock()]
        def failed(pid, era):
            self.assertEqual((pid, era), (game.pid, 70))
            self.assertEqual(popen.call_count, 2)  # Viewer already dispatched.
            raise ConnectionError()
        connect.side_effect = failed
        with self.assertRaises(ConnectionError):
            gallery.session(self.args, self.root)
        game.terminate.assert_called_once()
        game.kill.assert_called_once()
        relay.assert_not_called()

    @patch.object(gallery, "monitor")
    @patch.object(gallery.subprocess, "Popen")
    @patch.object(gallery.live_feed, "connect")
    @patch.object(gallery.live_feed, "relay")
    def test_ready_only_for_the_launched_binary(self, relay, connect, popen, _monitor):
        game = popen.return_value
        game.pid = 42
        game.poll.return_value = None
        channel = MagicMock()
        connect.return_value = channel, 70, game.pid
        with patch.object(Path, "samefile", return_value=False):
            with self.assertRaisesRegex(RuntimeError, "unverified game"):
                gallery.session(self.args, self.root / "wrong")
        relay.assert_not_called()
        with patch.object(Path, "samefile", return_value=True) as identity, redirect_stderr(io.StringIO()):
            gallery.session(self.args, self.root / "correct")
            identity.assert_called_once_with("/proc/42/exe")
        relay.assert_called_once_with(channel, sys.stdin.buffer, sys.stdout, 70, 42)
        self.assertEqual(game.terminate.call_count, 2)

    @patch.object(gallery.subprocess, "run")
    def test_require_unambiguous_gpu(self, run):
        for data in ("", "N/A", "3000\n4000", "-1"):
            run.return_value.stdout = data
            with self.assertRaises(RuntimeError):
                gallery.free_vram()
        run.return_value.stdout = "3584\n"
        self.assertEqual(gallery.free_vram(), 3584)

    @patch.object(gallery.os, "kill")
    @patch.object(gallery, "free_vram")
    def test_monitor_stops_only_its_supervisor(self, vram, kill):
        child, done = MagicMock(), MagicMock()
        child.poll.return_value = None
        done.wait.return_value = done.is_set.return_value = False
        for samples in ([191], [374] * 6 + [375] + [374] * 7, [OSError()]):
            vram.side_effect = samples
            gallery.monitor(child, done)
            kill.assert_called_once_with(os.getpid(), signal.SIGTERM)
            self.assertEqual(vram.call_count, len(samples))
            kill.reset_mock()
            vram.reset_mock()
        done.wait.return_value = done.is_set.return_value = True
        gallery.monitor(child, done)
        kill.assert_not_called()

    @unittest.skipUnless(sys.platform == "linux" and shutil.which("cc"), "Linux C compiler required")
    def test_launch_guard_denies_tcp_bind_or_refuses_execution(self):
        guard = self.root / "no-tcp-listeners"
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", HERE / "no-tcp-listeners.c", "-o", guard],
                       check=True)
        probe = """
import socket
with socket.socket() as s:
    try:
        s.bind(('127.0.0.1', 0))
    except PermissionError:
        print('denied')
    else:
        raise SystemExit(65)
"""
        result = subprocess.run([guard, sys.executable, "-c", probe], text=True, capture_output=True)
        if result.returncode == 1:
            self.assertIn("Cannot restrict inbound TCP", result.stderr)
            self.assertEqual(result.stdout, "")
        else:
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, "denied\n")
