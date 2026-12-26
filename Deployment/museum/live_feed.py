#!/usr/bin/env python3
"""Pipe authorized 24 kHz speech into a local Linux Shipping museum over stdin."""

import argparse
import base64
import json
import os
from pathlib import Path
import socket
import struct
import sys
import time


STATE = struct.Struct("<7i")
ERAS = (60, 70, 80, 90)
GROOMS = ("stock", "bob", "pony", "waves")
MAX_LINE = 641000
CHUNK = 60000


def packets(message):
    """Accept one action or one nonempty s16le fragment, never a command/path."""
    if message == {"action": "start"}:
        return [b"\x01"]
    if message == {"action": "stop"}:
        return [b"\x02"]
    if not isinstance(message, dict) or set(message) != {"pcm"} or not isinstance(message["pcm"], str):
        raise ValueError()
    pcm = base64.b64decode(message["pcm"], validate=True)
    if not pcm or len(pcm) % 2 or len(pcm) > 480000:
        raise ValueError()
    return [b"\x04" + pcm[i:i + CHUNK] for i in range(0, len(pcm), CHUNK)]


def state(peer):
    data = peer.recv(STATE.size + 1)
    if len(data) != STATE.size:
        raise ConnectionError()
    accepted, jaw, poses, distance, hair, room, style = STATE.unpack(data)
    if not 0 <= room < len(ERAS) or not 0 <= style < len(GROOMS):
        raise ConnectionError()
    return {"ok": accepted == 1, "jaw_frames": jaw, "poses": poses,
            "distance_mm": distance, "hair_sim": hair == 1, "era": ERAS[room], "hair": GROOMS[style]}


def active_pid():
    # Optional supervisor layout. Never follow a session link outside our directory.
    root = Path(__file__).resolve().parent
    directory = (root / "active").resolve(strict=True)
    if directory.parent != root or directory.stat().st_uid != os.geteuid() or directory.stat().st_mode & 0o077:
        raise ValueError()
    marker = directory / "running"
    if marker.is_symlink() or not marker.is_file() or marker.stat().st_size > 12:
        raise ValueError()
    return int(marker.read_text())


def check_game(pid):
    if not 1 <= pid <= 2**31 - 1:
        raise ValueError()
    proc = Path("/proc") / str(pid)
    if proc.stat().st_uid != os.geteuid() or (proc / "exe").resolve().name != "MetaHumanLocalLLM-Linux-Shipping":
        raise ValueError()
    args = (proc / "cmdline").read_bytes().split(b"\0")
    if b"-JuneMuseum" not in args or b"-MuseumLiveVoice" not in args:
        raise ValueError()


def connect(pid, requested=None):
    if requested is not None and requested not in ERAS:
        raise ValueError()
    deadline = time.monotonic() + 8
    while True:
        peer = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        peer.settimeout(max(.05, deadline - time.monotonic()))
        try:
            target = pid if pid is not None else active_pid()
            check_game(target)
            peer.connect(b"\0june-voice-v2-%d" % target)
            actual, uid, _ = struct.unpack("3i", peer.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            if (actual, uid) != (target, os.geteuid()):
                raise ValueError()
            info = state(peer)
            if requested is not None and info["era"] != requested:
                peer.sendall(bytes([16 + ERAS.index(requested)]))
                info = state(peer)
            if not info["ok"] or (requested is not None and info["era"] != requested):
                raise ValueError()
            peer.settimeout(4)
            return peer, info["era"], target
        except (ValueError, OSError):
            peer.close()
            if time.monotonic() >= deadline:
                raise ConnectionError() from None
            time.sleep(.025)


def relay(peer, source, output, era, pid):
    print("READY", file=output, flush=True)
    index = 0
    while True:
        line = source.readline(MAX_LINE + 1)
        if not line:
            return
        if len(line) > MAX_LINE:
            print('{"ok":false}', file=output, flush=True)
            return
        try:
            chunks = packets(json.loads(line))
        except (ValueError, TypeError, RecursionError):
            print('{"ok":false}', file=output, flush=True)
            continue
        index += 1
        for chunk in chunks:
            if peer.send(chunk) != len(chunk):
                raise ConnectionError()
            result = state(peer)
            if not result["ok"]:
                break
        if result["era"] != era:
            raise ConnectionError()
        result.update(id=index, at_ms=time.time_ns() // 1000000, pid=pid)
        print(json.dumps(result), file=output, flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, help="Shipping game PID, defaults to ./active/running beside this script")
    parser.add_argument("--era", type=int, choices=ERAS, help="select a gallery before READY")
    args = parser.parse_args()
    try:
        endpoint, room, process = connect(args.pid, args.era)
        with endpoint:
            relay(endpoint, sys.stdin.buffer, sys.stdout, room, process)
    except OSError:
        sys.exit("June voice channel unavailable")
