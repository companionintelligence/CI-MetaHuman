"""Disable optional development tools in a scratch project descriptor, preserving the source project."""
import json
from pathlib import Path


def stage(source, output, *, gallery=False):
    source, output = Path(source), Path(output)
    if source.resolve() == output.resolve():
        raise SystemExit("Use a separate staging project")
    data = json.loads(source.read_text())
    optional = {"EngineWire", "VibeUE", "VibeMetaHumans"}
    if gallery:
        # The operator is a Rocketbox mesh. Keep this descriptor aligned for
        # build AND cook so camera-calibration shader permutations agree.
        optional.update({"MoverTests", "MetaHuman", "MetaHumanCharacter", "MetaHumanCalibrationProcessing",
                         "MetaHumanCoreTech", "MetaHumanLiveLink", "MetaHumanGenerator", "MetaHumanCharacterUAF",
                         "MetaHumanCalibrationDiagnostics"})
    data["Plugins"] = [plugin for plugin in data["Plugins"] if plugin["Name"] not in optional]
    data["Plugins"].extend({"Name": name, "Enabled": False} for name in sorted(optional))
    output.write_text(json.dumps(data, indent=2) + "\n")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source")
    parser.add_argument("output")
    parser.add_argument("--gallery", action="store_true", help="stage the stand-alone Rocketbox museum")
    args = parser.parse_args()
    stage(args.source, args.output, gallery=args.gallery)
