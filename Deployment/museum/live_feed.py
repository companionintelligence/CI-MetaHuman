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


# A room has exactly one guide, one invited guest and one interactive machine.
# Bind the names on the trusted producer. Only numbers cross the process boundary.
CAST = (("Alma", "tape", "tape drive"), ("Vern", "altair", "Altair"),
        ("Des", "amiga", "Amiga"), ("Pia", "imac", "iMac"))
VISIT = struct.Struct("<4B4i")
RECEIPT = struct.Struct("<12i")
OPS = ("observe", "invite", "show", "ask", "dismiss", "stop", "result")
OUTCOMES = ("unknown", "approaching", "completed", "cancelled", "refused", "failed")
REASONS = ("none", "stale", "busy", "absent", "unavailable", "blocked", "changed", "conflict", "interrupted")


def number(value):
    if type(value) is not int or not 0 < value < 2**31:
        raise ValueError()
    return value


def visit_packet(message, era):
    if not isinstance(message, dict) or era not in ERAS:
        raise ValueError()
    op = OPS.index(message["museum"])
    room = ERAS.index(era)
    if op == 0 and len(message) == 1:
        return VISIT.pack(32, op, room, 0, 0, 0, 0, 0)
    if op == 6 and set(message) == {"museum", "visit", "request"}:
        return VISIT.pack(32, op, room, 0, number(message["visit"]), 0, number(message["request"]), 0)
    keys = {"museum", "visit", "revision", "turn", "request", "guest", "target"}
    if op in (0, 6) or set(message) != keys or (message["guest"], message["target"]) != CAST[room][:2]:
        raise ValueError()
    return VISIT.pack(32, op, room, 0, *(number(message[k]) for k in ("visit", "revision", "request", "turn")))


def receipt(peer, era):
    data = peer.recv(RECEIPT.size + 1)
    if len(data) != RECEIPT.size:
        raise ConnectionError()
    room, visit, rev, invited, active, pending, request, turn, outcome, why, fact, witness = RECEIPT.unpack(data)
    if (room != ERAS.index(era) or not 0 < outcome < len(OUTCOMES) or not 0 <= why < len(REASONS)
            or not 0 <= fact <= 4 or min(visit, rev) < 1 or min(request, turn, pending) < 0
            or any(x not in (0, 1) for x in (invited, active, witness))
            or (outcome != 2 and (fact or witness)) or (fact == 2 and not witness)):
        raise ConnectionError()
    guest, target, label = CAST[room]
    lines = (None, f"{guest}, take a look. I started the {label}.", f"I saw it. June started the {label}.",
             "I didn’t see a demonstration here.", f"The {label} is already running.")
    return dict(ok=outcome in (1, 2), era=era, visit=visit, revision=rev, invited=bool(invited),
                running=bool(active), pending=pending, request=request, turn=turn, actor="June", guest=guest,
                target=target, status=OUTCOMES[outcome], reason=REASONS[why], witnesses=[guest] if witness else [],
                speaker=guest if fact in (2, 3) else "June" if fact else None, line=lines[fact])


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
            message = json.loads(line)
            museum = isinstance(message, dict) and "museum" in message
            chunks = [visit_packet(message, era)] if museum else packets(message)
        except (ValueError, TypeError, RecursionError):
            print('{"ok":false}', file=output, flush=True)
            continue
        index += 1
        for chunk in chunks:
            if peer.send(chunk) != len(chunk):
                raise ConnectionError()
            result = receipt(peer, era) if museum else state(peer)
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
