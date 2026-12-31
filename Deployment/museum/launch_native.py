#!/usr/bin/env python3
"""Start the Linux museum with June's in-process model and local voice."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

from pack_native import ASSETS, FLITE, LIBS, LICENSES, MODEL, RUNTIME, sha


def preflight(game):
    if (sys.platform != "linux" or game.name not in ("MetaHumanLocalLLM", "MetaHumanLocalLLM-Linux-Shipping")
            or not game.is_absolute() or game.parent.name != "Linux" or game.parent.parent.name != "Binaries"
            or not game.is_file() or not os.access(game, os.X_OK)):
        raise ValueError("Expected the absolute path to a packaged Linux game")
    root = game.parents[2]
    manifest = json.loads((root / ASSETS / "pack.json").read_text())
    expected = {ASSETS / "model.gguf": MODEL}
    expected.update({ASSETS / key: digest for key, digest in LICENSES.items()})
    expected.update({LIBS / key: digest for key, digest in FLITE.items()})
    # Receipt checks guard against partial deployment. The executable and
    # its libraries must still come from a trusted build.
    files = manifest.get("sha256", {})
    expected[LIBS / RUNTIME] = files.get(str(LIBS / RUNTIME))
    for path, digest in expected.items():
        if not digest or files.get(str(path)) != digest or sha(root / path) != digest:
            raise ValueError(f"Missing or damaged native asset {path.name}")


def run(game, voice, room):
    preflight(game)
    if voice not in ("slt", "rms") or room not in range(4):
        raise ValueError("Unsupported voice or room")
    args = [str(game), "/Game/JuneMuseum/Gallery", "-JuneMuseum", "-PocketNative", f"-MuseumRoom={room}",
            "-vulkan", "-sm6", "-Windowed", "-ResX=1600", "-ResY=900", "-NoHMD", "-NoAnalytics",
            "-DisablePython"]
    if voice == "rms":
        args.append("-PocketVoiceRMS")
    env = dict(os.environ, MHLLM_MUSEUM_LIVE="0", MHLLM_COMPANION="0", MHLLM_OPENING_SHOT="0")
    return subprocess.run(args, env=env).returncode


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--room", choices=range(4), type=int, default=0)
    parser.add_argument("--voice", choices=("slt", "rms"), default="slt")
    args = parser.parse_args()
    try:
        sys.exit(run(args.game, args.voice, args.room))
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(str(exc))
