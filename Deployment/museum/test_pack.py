"""Exercise museum source conversion and staging without Unreal Editor installed."""
from io import BytesIO
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest
import wave

from assemble import takes

from pack import DECADES, VERTEX, encode, pack
from stage_editor import stage


def triangle():
    return {
        "name": "triangle", "positions": [1, 2, 3, 1, 1, 3, 1, 2, 4],
        "normals": [1, 0, 0] * 3, "uvs": [0.25, 0.5] * 3,
        "colors": [0, 1, 0.5] * 3, "indices": [0, 1, 2], "unlit": True,
        "axis": [0, 0, 1], "pivot": [1, 1, 3], "texture": "",
        "kind": "spin", "drive": "tape", "transparent": False,
    }


class MuseumTest(unittest.TestCase):
    def setUp(self):
        root = TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.src = Path(root.name)
        self.out = self.src / "stage"
        rooms = []
        for name in DECADES:
            rooms.append({"id": name, "things": [{"at": [1, 2, 3], "use": {}}] * 4})
            self.write(name, triangle())
        (self.src / "museum.json").write_text(json.dumps({"rooms": rooms}))

    def write(self, name, mesh):
        path = self.src / f"{name}.json"
        path.write_text(json.dumps({"id": name, "meshes": [mesh]}))

    def test_client_layout(self):
        stream = BytesIO()
        encode(triangle(), stream)
        data = stream.getvalue()
        self.assertEqual(struct.unpack_from("<ii", data), (3, 3))
        self.assertEqual(VERTEX.size, 24)
        # Positions in cm relative to the reel pivot, linear RGBA then top-left UVs.
        self.assertEqual(VERTEX.unpack_from(data, 8), (0, 0, 100, 0, 255, 128, 255, .25, .5))
        self.assertEqual(struct.unpack("<iii", data[8+3*24:]), (0, 1, 2))

    def test_four_rooms(self):
        pack(self.src, self.out)
        rooms = json.loads((self.out / "museum.json").read_text())["rooms"]
        self.assertEqual([r["id"] for r in rooms], DECADES)
        for room in rooms:
            self.assertEqual(room["things"][0]["at"], [-300, 100, 200])
            self.assertEqual(room["display"][0]["pivot"], [-300, 100, 100])
            self.assertEqual(room["display"][0]["drive"], "tape")
            self.assertEqual((self.out / (room["id"] + ".bin")).stat().st_size, 92)

    def test_guest_pack(self):
        guests = self.src / "guests"
        guests.mkdir()
        for name in DECADES:
            guest = {**triangle(), "kind": "guest", "texture": name + "-guest-0.png", "drive": ""}
            (guests / guest["texture"]).write_bytes(b"guest-texture")
            (guests / (name + "-guest.json")).write_text(json.dumps([guest]))
        pack(self.src, self.out, guests)
        for room in json.loads((self.out / "museum.json").read_text())["rooms"]:
            station, visitor = room["display"]
            self.assertEqual(station["drive"], "tape")
            self.assertEqual(visitor["kind"], "guest")
            self.assertEqual((self.out / visitor["texture"]).read_bytes(), b"guest-texture")
        (guests / (DECADES[0] + "-guest.json")).write_text("[]")
        with self.assertRaises(ValueError):
            pack(self.src, self.out, guests)

    def test_gallery_does_not_pull_in_camera_calibration_plugins(self):
        source = Path(__file__).resolve().parents[2] / "MetaHumanLocalLLM.uproject"
        dest = self.src / "Gallery.uproject"
        stage(source, dest, gallery=True)
        plugins = {p["Name"]: p["Enabled"] for p in json.loads(dest.read_text())["Plugins"]}
        self.assertTrue(all(plugins[n] for n in ["HairStrands", "CICompanion", "PixelStreaming2", "NVCodecs"]))
        self.assertFalse(any(plugins[n] for n in ["EngineWire", "MetaHuman", "MetaHumanCalibrationProcessing"]))

    def test_bad_vertex_input(self):
        for bad in [{"indices": [0, 1, 3]}, {"indices": [2]}, {"colors": [0]},
                    {"positions": [float("inf")] * 9}, {"uvs": [0]}]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                encode({**triangle(), **bad}, BytesIO())

    def test_invalid_texture(self):
        self.write(DECADES[0], {**triangle(), "texture": "../private.png"})
        with self.assertRaises(ValueError):
            pack(self.src, self.out)

    def test_bad_order(self):
        (self.src / "museum.json").write_text('{"rooms": []}')
        with self.assertRaises(ValueError):
            pack(self.src, self.out)

    def test_capture_requires_four_aligned_voices(self):
        for t in (3000, 9000):
            (self.src / f"gallery-{t:08}.png").touch()
        for index in range(4):
            with self.assertRaises(ValueError):
                takes(self.src)
            path = self.src / f"voice-{index*1000+3500:08}-{index}.wav"
            with wave.open(str(path), "wb") as wav:
                wav.setparams((1, 2, 16000, 0, "NONE", ""))
                wav.writeframes(bytes(16000))
        frames, voices = takes(self.src)
        self.assertEqual(len(frames), 2)
        self.assertEqual([t for t, _, _ in voices], [3500, 4500, 5500, 6500])
        path.rename(self.src / "voice-00009500-3.wav")
        with self.assertRaises(ValueError):
            takes(self.src)

    def test_staging_does_not_alter_original(self):
        src, dest = self.src / "A.uproject", self.src / "B.uproject"
        raw = '{"Plugins":[{"Name":"EngineWire","Enabled":true},{"Name":"CICompanion","Enabled":true}]}'
        src.write_text(raw)
        with self.assertRaises(SystemExit):
            stage(src, src)
        stage(src, dest)
        self.assertEqual(raw, src.read_text())
        self.assertEqual([p["Name"] for p in json.loads(dest.read_text())["Plugins"] if p["Enabled"]],
                         ["CICompanion"])


if __name__ == "__main__":
    unittest.main()
