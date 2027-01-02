"""June 1.2 private source overlay. With no arguments, validate only."""
import argparse
import hashlib
import io
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
BASE = "8e39e4c92302bd8520da802a7dff6ef3e6be53ec"
# Exact filenames avoid pulling in project archives, test recordings, local
# environment files, licensed engine content or an operator's saved credentials.
FILES = """
LICENSE CREDITS.md NOTICE.md THIRD_PARTY.md LICENSES/GPL-3.0-or-later.txt
Config/DefaultGame.ini
Deployment/author_diorama.py Deployment/core2/run_author_m2.sh
Deployment/stage_layout.py Deployment/stage_layout.json
Deployment/patch_pixelstreaming_player.py Deployment/test_june_player.py
Deployment/kokoro-align/app.py Deployment/kokoro-align/test_app.py
Scripts/june_source.py Scripts/test_june_source.py
""".split()
FILES.extend("Deployment/bay07/" + name for name in """
NOTICE.txt README.md export_june.py june_capture.js june_mic.css june_mic.html
june_diagnostics.py june_mic.js june_mic.py run-june.sh test_june_mic.py test_june_reports.cjs verify_mic.cjs
""".split())
FILES.extend("Plugins/CICompanion/Source/CICompanion/" + name for name in """
Private/Avatar/CompanionFaceComponent.cpp Private/Avatar/CompanionRuntimeSubsystem.cpp
Private/Avatar/CompanionStagePath.cpp Private/Avatar/FaceProfile.cpp
Private/Tests/FaceProfileSpec.cpp Private/Tests/VisemePlannerSpec.cpp
Private/Voice/VisemePlanner.cpp Public/Avatar/CompanionFaceComponent.h
Public/Avatar/CompanionRuntimeSubsystem.h Public/Avatar/FaceProfile.h
""".split())


def source(root, name):
    if name not in FILES:
        raise ValueError("Outside June source list")
    path = root
    for component in name.split("/"):
        path = path / component
        if path.is_symlink():
            raise ValueError("Source link refused: " + name)
    data = path.read_bytes()
    if not data.strip() or b"\0" in data or data.startswith(b"version https://git-lfs.github.com/"):
        raise ValueError("Expected tracked text source: " + name)
    data.decode("utf-8")
    return data


def kit(root):
    files = {name: source(root, name) for name in sorted(FILES)}
    files["JUNE-REVIEW.txt"] = (
        "Companion Avatar June 1.2 private source overlay for CI-MetaHuman " + BASE +
        "\nApply to a separate clean checkout. See Deployment/bay07/README.md.\n"
        "No engine, character assets or binaries. Distribution remains on hold.\n"
    ).encode()
    files["SHA256SUMS"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in files.items()
    ).encode()
    out = io.BytesIO()
    with ZipFile(out, "w") as archive:
        for name, data in files.items():
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = (0o100755 if name.endswith(".sh") else 0o100644) << 16
            archive.writestr(entry, data, compress_type=ZIP_DEFLATED)
    return out.getvalue()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, help="Optional private review zip, must not exist")
    output = parser.parse_args().output
    payload = kit(ROOT)
    if output:
        if output.suffix != ".zip":
            parser.error("Expected .zip")
        with output.open("xb") as fp:
            fp.write(payload)
    print("June 1.2 source overlay", len(FILES), "files, SHA-256", hashlib.sha256(payload).hexdigest())
