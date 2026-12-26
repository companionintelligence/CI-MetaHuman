"""Disable optional development tools in a scratch project descriptor, preserving the source project."""
import json
from pathlib import Path
import sys


def stage(source, output):
    source, output = Path(source), Path(output)
    if source.resolve() == output.resolve():
        raise SystemExit("Use a separate staging project")
    data = json.loads(source.read_text())
    optional = {"EngineWire", "VibeUE", "VibeMetaHumans"}
    data["Plugins"] = [plugin for plugin in data["Plugins"] if plugin["Name"] not in optional]
    data["Plugins"].extend({"Name": name, "Enabled": False} for name in sorted(optional))
    output.write_text(json.dumps(data, indent=2) + "\n")


if __name__ == "__main__":
    stage(*sys.argv[1:])
