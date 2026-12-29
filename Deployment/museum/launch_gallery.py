#!/usr/bin/env python3
"""Start June's Linux Shipping renderer and an optional private viewer in parallel."""

import argparse
import fcntl
import os
from pathlib import Path
import re
import resource
import signal
import subprocess
import sys
import tempfile
import threading
import time

import live_feed

GAME = "MetaHumanLocalLLM-Linux-Shipping"
STYLES = {60: "bob", 70: "pony", 80: "waves", 90: "pony"}
SETTINGS = """[/Script/Engine.GameUserSettings]
Version=5
FrameRateLimit=60.000000

[ScalabilityGroups]
sg.ResolutionQuality=100.000000
sg.ViewDistanceQuality=3
sg.AntiAliasingQuality=2
sg.ShadowQuality=0
sg.GlobalIlluminationQuality=0
sg.ReflectionQuality=0
sg.PostProcessQuality=1
sg.TextureQuality=3
sg.EffectsQuality=3
sg.FoliageQuality=0
sg.ShadingQuality=3
"""


def arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--game", type=Path, help="absolute path to the Linux Shipping executable")
    target.add_argument("--via", help="trusted SSH config alias with a preinstalled june-gallery wrapper")
    parser.add_argument("--era", type=int, choices=live_feed.ERAS, required=True)
    parser.add_argument("--portrait", choices=("jack", "jane", "john", "sasha"),
                        help="optional animated Gaussian guest beside the guide")
    parser.add_argument("--state", type=Path, help="owner-only launcher directory on Linux")
    parser.add_argument("--streamer-port", type=int, help="local signalling port for Unreal")
    parser.add_argument("--viewer-port", type=int, help="open the receiver on this local HTTP port")
    args = parser.parse_args(argv)
    for port in (args.streamer_port, args.viewer_port):
        if port is not None and not 1 <= port <= 65535:
            parser.error("invalid port")
    if args.via is not None:
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]{0,62}", args.via):
            parser.error("use a trusted SSH alias")
        if args.state is not None or args.streamer_port is not None:
            parser.error("configure game options on the renderer host")
    elif not args.state or not args.streamer_port or args.viewer_port == args.streamer_port:
        parser.error("provide --state and --streamer-port and use a separate viewer port")
    return args


def viewer(port):
    if port is None:
        return
    url = f"http://127.0.0.1:{port}/june-receiver.html?RequireCodec=H264&FastStart=1&VerifyMedia=1"
    # The browser may outlive the visit. Its stdio must never share the voice pipe.
    subprocess.Popen(["open" if sys.platform == "darwin" else "xdg-open", url],
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     start_new_session=True)


def stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=6)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def paired(args):
    # No remote paths, arbitrary flags, agent forwarding or new tunnels.
    command = f'exec "$HOME/.local/bin/june-gallery" --era {args.era}'
    if args.portrait:
        command += " --portrait " + args.portrait  # Exact choices from arguments().
    child = subprocess.Popen(["ssh", "-T", "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes",
                              "-o", "ForwardAgent=no", "-o", "ClearAllForwardings=yes", "-o",
                              "ConnectTimeout=8", "--", args.via, command])
    try:
        viewer(args.viewer_port)
        return child.wait()
    finally:
        stop(child)


def environment():
    keep = ("HOME", "USER", "PATH", "LANG", "XDG_RUNTIME_DIR", "XDG_CACHE_HOME",
            "VK_ICD_FILENAMES", "VK_DRIVER_FILES")
    child = {key: os.environ[key] for key in keep if key in os.environ}
    child.update(CUDA_MODULE_LOADING="LAZY", SDL_AUDIODRIVER="dummy", MHLLM_MUSEUM_LIVE="0",
                 MHLLM_COMPANION="0", MHLLM_OPENING_SHOT="0")
    return child


def free_vram():
    result = subprocess.run(["nvidia-smi", "--query-gpu=memory.free", "--format=csv,noheader,nounits"],
                            timeout=2, check=True, text=True, capture_output=True, env=environment())
    value = result.stdout.strip()
    if not re.fullmatch(r"[0-9]+", value):
        raise RuntimeError("expected a single visible NVIDIA GPU")
    return int(value)


def monitor(child, done):
    low = 0
    while not done.wait(.35):
        try:
            if child.poll() is not None:
                break
            free = free_vram()
            low = low + 1 if free < 375 else 0
            if free < 192 or low >= 7:
                break
        except (RuntimeError, OSError, subprocess.SubprocessError):
            break
    if not done.is_set():
        # Interrupt a blocked read in the main thread. Its finally stops our child.
        os.kill(os.getpid(), signal.SIGTERM)


def performance_prefix():
    # On hybrid x86 CPUs the kernel exposes P-core IDs separately. Restrict only
    # this process and its descendants, never expand the caller's affinity.
    try:
        taskset = Path("/usr/bin/taskset")
        if not os.access(taskset, os.X_OK) or not hasattr(os, "sched_getaffinity"):
            return []
        ids = set()
        for span in Path("/sys/devices/cpu_core/cpus").read_text().strip().split(","):
            first, _, last = span.partition("-")
            ids.update(range(int(first), int(last or first) + 1))
        allowed = os.sched_getaffinity(0)
        selected = ids.intersection(allowed)
        if 8 <= len(selected) < len(allowed):
            return [str(taskset), "-c", ",".join(map(str, sorted(selected)))]
    except (OSError, ValueError):
        pass
    return []


def command(args, saved):
    # Only the standalone, streamed gallery opts out of XR device discovery.
    prefix = performance_prefix() if args.portrait else []
    extra = [f"-MuseumPortrait={args.portrait}",
             "-DisablePlugins=OpenXR,OpenXRHandTracking,OpenXREyeTracker"] if args.portrait else []
    return prefix + [args.state / "no-tcp-listeners", args.game, "/Game/JuneMuseum/Gallery",
            "-JuneMuseum", "-MuseumLiveVoice", "-MuseumStride", "-MuseumStageNVENC",
            f"-MuseumHair={STYLES[args.era]}", f"-MuseumRoom={live_feed.ERAS.index(args.era)}",
            f"-UserDir={saved}", "-SaveToUserDir", "-RenderOffscreen", "-vulkan", "-sm6",
            "-NoHMD", "-noxr", "-AudioMixer", "-NoSplash", "-NoSteam", "-NoAnalytics", "-NoEOS",
            "-Windowed", "-ForceRes", "-ResX=1920", "-ResY=1080", "-DisableAllScreenMessages",
            "-NoVSync", "-unattended", "-NoCrashDialog",
            f"-PixelStreamingConnectionURL=ws://127.0.0.1:{args.streamer_port}",
            "-PixelStreamingUseMediaCapture=false", "-PixelStreamingEncoderCodec=H264",
            "-PixelStreamingWebRTCDisableReceiveAudio=true", "-PixelStreamingWebRTCFps=60",
            "-PixelStreamingWebRTCStartBitrate=12500000", "-PixelStreamingWebRTCMinBitrate=6000000",
            "-PixelStreamingWebRTCMaxBitrate=24000000"] + extra


def session(args, saved):
    config = saved / "Saved/Config/Linux/GameUserSettings.ini"
    config.parent.mkdir(parents=True)
    config.write_text(SETTINGS)
    done = threading.Event()
    started = time.monotonic()
    child = subprocess.Popen(command(args, saved), env=environment(), stdin=subprocess.DEVNULL,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        watcher = threading.Thread(target=monitor, args=(child, done), daemon=True)
        watcher.start()
        viewer(args.viewer_port)
        peer, era, pid = live_feed.connect(child.pid, args.era)
        with peer:
            if not args.game.samefile(f"/proc/{pid}/exe") or child.poll() is not None:
                raise RuntimeError("unverified game")
            elapsed = round((time.monotonic() - started) * 1000)
            print(f"Game launch to voice socket {elapsed} ms", file=sys.stderr, flush=True)
            live_feed.relay(peer, sys.stdin.buffer, sys.stdout, era, pid)
    finally:
        done.set()
        stop(child)


def local(args):
    if sys.platform != "linux" or args.game.name != GAME:
        raise RuntimeError("use the standard Linux Shipping executable")
    for path in (args.state, args.game, args.state / "no-tcp-listeners"):
        if not path.is_absolute() or path.is_symlink() or not os.access(path, os.X_OK):
            raise RuntimeError("provide absolute, executable paths without symlinks")
        if path != args.state and (not path.is_file() or path.stat().st_mode & 0o022):
            raise RuntimeError("unsafe executable permissions")
    fd = os.open(args.state, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        owner = os.fstat(fd)
        if owner.st_uid != os.geteuid() or owner.st_mode & 0o077:
            raise RuntimeError("use an owner-only state directory")
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if free_vram() < 2190:
            raise RuntimeError("need at least 2190 MiB free GPU memory")
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
        with tempfile.TemporaryDirectory(prefix="june-", dir=args.state) as saved:
            session(args, Path(saved))
    finally:
        os.close(fd)


def interrupt(*_):
    raise KeyboardInterrupt()


if __name__ == "__main__":
    os.umask(0o077)
    options = arguments(sys.argv[1:])
    for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
        signal.signal(sig, interrupt)
    try:
        sys.exit(paired(options) if options.via else local(options))
    except RuntimeError as error:
        sys.exit(str(error))
    except BlockingIOError:
        sys.exit("June gallery state is busy")
    except KeyboardInterrupt:
        sys.exit("June gallery stopped by operator, game exit or GPU guard")
    except (OSError, subprocess.SubprocessError):
        sys.exit("June gallery launch, GPU check or voice channel failed")
