#!/usr/bin/env python3
"""Open June in a local Linux Development window using the RTX 4080 Laptop profile."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import threading

ICD = Path("/usr/share/vulkan/icd.d/nvidia_icd.json")
GPU = "NVIDIA GeForce RTX 4080 Laptop GPU"
FLAGS = (
    "/Game/JuneMuseum/Gallery", "-JuneMuseum", "-MuseumPortrait", "-MuseumRoom=0",
    "-MuseumHair=waves", "-vulkan", "-sm6", "-NoHMD", "-noxr", "-Windowed",
    "-ResX=1600", "-ResY=800", "-NoSplash", "-NoTextureStreaming", "-noraytracing",
    "-DisableAsyncCompute",
    "-ini:Engine:[SystemSettings]:r.PSOPrecaching=0,[SystemSettings]:r.Vulkan.RayTracing=0",
)


def preflight(game):
    if sys.platform != "linux" or not ICD.is_file():
        raise RuntimeError("This profile requires Linux and the NVIDIA Vulkan driver")
    if (game.name != "MetaHumanLocalLLM" or not game.is_absolute() or
            game.parent.name != "Linux" or game.parent.parent.name != "Binaries" or
            not game.is_file() or not os.access(game, os.X_OK)):
        raise RuntimeError("Provide an absolute path to the packaged Linux Development executable")
    result = subprocess.run(["nvidia-smi", "--query-gpu=name,memory.free",
                             "--format=csv,noheader,nounits"], check=True, timeout=3,
                            capture_output=True, text=True)
    card, _, free = result.stdout.strip().rpartition(",")
    if card.strip() != GPU or not free.strip().isdigit() or int(free) < 3800:
        raise RuntimeError("Use one RTX 4080 Laptop GPU with at least 3800 MiB free")


def hint_pages(game):
    """Bounded, best-effort read-ahead for this package. No cache eviction."""
    packs = game.parents[2] / "Content" / "Paks"
    budget = 640 * 1024 * 1024
    for path in (game, packs / "MetaHumanLocalLLM-Linux.ucas",
                 packs / "MetaHumanLocalLLM-Linux.pak"):
        try:
            if not path.is_file() or path.is_symlink():
                continue
            with path.open("rb") as handle:
                size = min(os.fstat(handle.fileno()).st_size, budget)
                for pos in range(0, size, 512 * 1024):
                    os.posix_fadvise(handle.fileno(), pos, min(512 * 1024, size - pos),
                                     os.POSIX_FADV_WILLNEED)
                budget -= size
                if not budget:
                    return
        except OSError:
            continue


def run(game):
    preflight(game)
    env = dict(os.environ, VK_DRIVER_FILES=str(ICD), VK_ICD_FILENAMES=str(ICD),
               MHLLM_MUSEUM_LIVE="0", MHLLM_COMPANION="0", MHLLM_OPENING_SHOT="0")
    if hasattr(os, "posix_fadvise") and hasattr(os, "POSIX_FADV_WILLNEED"):
        threading.Thread(target=hint_pages, args=(game,), daemon=True).start()
    return subprocess.run([game, *FLAGS], env=env).returncode


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--game", type=Path, required=True)
    try:
        sys.exit(run(parser.parse_args().game))
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(str(exc))
