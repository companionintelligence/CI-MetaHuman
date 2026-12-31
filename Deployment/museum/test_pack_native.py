"""Private-pack isolation and Linux packaging receipt tests. No model or GPU needed."""
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import pack_native as pack
import launch_native as launch


class PackTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.project = root / "game"
        (self.project / pack.MARKER.parent).mkdir(parents=True)
        (self.project / "MetaHumanLocalLLM.uproject").touch()
        self.model = root / "model.gguf"
        self.runtime = root / pack.RUNTIME
        self.model.write_bytes(b"fixture")
        self.runtime.write_bytes(b"\x7fELF\x02\x01" + bytes(10) + b"\x03\x00\x3e\x00")
        self.files = {
            "LIQUID-LICENSE": root / "license-liquid",
            "LLAMA-LICENSE": root / "LICENSE",
            "FLITE-COPYRIGHT": root / "usr/share/doc/libflite1/copyright",
        }
        self.flite = {name: root / "usr/lib/x86_64-linux-gnu" / name for name in pack.FLITE}
        for name, path in {**self.files, **self.flite}.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(name)
        self.args = (self.project, self.model, root / "license-liquid", root, root, self.runtime, pack.sha(self.runtime))

    def stage(self):
        hashes = lambda d: {k: hashlib.sha256(k.encode()).hexdigest() for k in d}
        with patch.multiple(pack, MODEL=hashlib.sha256(b"fixture").hexdigest(),
                            LICENSES=hashes(self.files), FLITE=hashes(self.flite)):
            return pack.stage(*self.args)

    def test_manifest_and_ubt_agree(self):
        manifest = self.stage()
        self.assertTrue((self.project / pack.MARKER).exists())
        self.assertEqual(len(manifest["sha256"]), 10)
        build = (Path(__file__).resolve().parents[2] / pack.MARKER.parent / "MetaHumanLocalLLM.Build.cs").read_text()
        for entry in [*manifest["sha256"], "Content/PocketNative/pack.json"]:
            self.assertIn('"' + entry + '"', build)
            self.assertTrue((self.project / entry).is_file())
        with self.assertRaises(ValueError):
            self.stage()

    def test_tampered_license_runtime_model_or_voice_fails_before_opt_in(self):
        for path in [self.model, self.runtime, *self.files.values(), *self.flite.values()]:
            with self.subTest(file=path.name):
                prior = path.read_bytes()
                path.write_bytes(prior + b"x")
                with self.assertRaises(ValueError):
                    self.stage()
                self.assertFalse((self.project / pack.MARKER).exists())
                self.assertFalse((self.project / pack.ASSETS).exists())
                path.write_bytes(prior)

    def test_external_destination_is_rejected(self):
        (self.project / "Content").symlink_to(self.project.parent, target_is_directory=True)
        with self.assertRaises(ValueError):
            self.stage()
        self.assertFalse((self.project / pack.MARKER).exists())

    def test_native_launch_is_standalone_and_honors_voice(self):
        manifest = self.stage()["sha256"]
        game = self.project / "Binaries/Linux/MetaHumanLocalLLM-Linux-Shipping"
        game.touch(mode=0o700)
        with patch.object(launch.sys, "platform", "linux"), patch.object(launch.subprocess, "run") as run, patch.multiple(
            launch, MODEL=manifest[str(pack.ASSETS / "model.gguf")],
            FLITE={key: manifest[str(pack.LIBS / key)] for key in pack.FLITE},
            LICENSES={key: manifest[str(pack.ASSETS / key)] for key in pack.LICENSES},
        ):
            launch.run(game, "rms", 3)
            args = run.call_args.args[0]
            self.assertIn("-PocketNative", args)
            self.assertIn("-PocketVoiceRMS", args)
            self.assertIn("-MuseumRoom=3", args)
            self.assertNotIn("-PocketAvatar", args)
            self.assertNotIn("-MuseumLiveVoice", args)
            for key in ("MHLLM_COMPANION", "MHLLM_MUSEUM_LIVE"):
                self.assertEqual(run.call_args.kwargs["env"][key], "0")
            (self.project / pack.LIBS / pack.RUNTIME).write_bytes(b"changed")
            with self.assertRaises(ValueError):
                launch.run(game, "slt", 0)
            run.assert_called_once()

    def test_wrong_runtime_architecture_fails_closed(self):
        self.runtime.write_bytes(b"not an ELF")
        with self.assertRaises(ValueError):
            pack.verify_runtime(self.runtime, pack.sha(self.runtime))


if __name__ == "__main__":
    unittest.main()
