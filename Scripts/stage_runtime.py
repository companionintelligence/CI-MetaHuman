"""Prepare a clean Linux cook or headless test tree without optional editor tools."""
import argparse
import json
import shutil
from pathlib import Path


def stage(destination: Path, content: Path) -> None:
    root = Path(__file__).resolve().parents[1]
    destination = destination.resolve()
    content = content.resolve(strict=True)
    if destination.is_relative_to(root) or destination.is_relative_to(content):
        raise ValueError("Use a new directory outside the checkout and the authored content")
    if not (content / "AUTHOR_RESULT.txt").is_file():
        raise ValueError("Supply authored Content with its AUTHOR_RESULT.txt")
    destination.mkdir(parents=True, exist_ok=False)
    descriptor = root / "MetaHumanLocalLLM.uproject"
    project = json.loads(descriptor.read_text(encoding="utf-8"))
    # These two authoring tools are explicitly enabled in the editor project.
    # EngineWire is auto-discovered, so only copy the runtime plugin below.
    project["Plugins"] = [
        p for p in project["Plugins"] if p["Name"] not in {"VibeUE", "VibeMetaHumans"}
    ]
    (destination / descriptor.name).write_text(json.dumps(project, indent=2) + "\n", encoding="utf-8")
    for name in ("Source", "Config", "Plugins/CICompanion"):
        shutil.copytree(root / name, destination / name,
                        ignore=shutil.ignore_patterns("Binaries", "Intermediate", "Saved", ".DS_Store"))
    shutil.copytree(content, destination / "Content")
    shutil.copytree(root / "Content/Fonts", destination / "Content/Fonts", dirs_exist_ok=True)
    for name in ("LICENSE", "NOTICE.md", "CREDITS.md", ".dockerignore", "Deployment/Dockerfile"):
        (destination / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(root / name, destination / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--content", required=True, type=Path, help="Authored Content directory")
    args = parser.parse_args()
    stage(args.destination, args.content)
