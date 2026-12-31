"""Local launcher checks without GPU access or a packaged build."""

from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import launch_portrait as portrait
from test_shipping_scope import CPP, MODULE


class Portrait(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.game = Path(root.name) / "Binaries/Linux/MetaHumanLocalLLM"
        self.game.parent.mkdir(parents=True)
        self.game.touch(mode=0o700)
        self.icd = patch.object(portrait, "ICD", self.game)
        self.icd.start()
        self.addCleanup(self.icd.stop)

    @patch.object(portrait.sys, "platform", "linux")
    @patch.object(portrait.subprocess, "run")
    def test_profile_is_local_only(self, run):
        run.return_value.stdout = f"{portrait.GPU}, 3800\n"
        run.return_value.returncode = 3
        self.assertEqual(portrait.run(self.game), 3)
        flags = run.call_args.args[0]
        for opt in ("-MuseumPortrait", "-DisableAsyncCompute", "-NoTextureStreaming"):
            self.assertIn(opt, flags)
        self.assertFalse(any("PixelStreaming" in str(s) for s in flags))
        self.assertNotIn("-SkipVulkanProfileCheck", flags)
        self.assertEqual(run.call_args.kwargs["env"]["MHLLM_MUSEUM_LIVE"], "0")

    @patch.object(portrait.sys, "platform", "linux")
    @patch.object(portrait.subprocess, "run")
    def test_wrong_gpu_or_build_cannot_launch(self, run):
        for gpu in ("other, 9000", f"{portrait.GPU}, 3799",
                    f"other, 5000\n{portrait.GPU}, 9000"):
            run.return_value.stdout = gpu
            with self.assertRaises(RuntimeError):
                portrait.run(self.game)
        self.assertEqual(run.call_count, 3)
        with self.assertRaises(RuntimeError):
            portrait.run(self.game.with_name("MetaHumanLocalLLM-Linux-Shipping"))

    @patch.object(portrait.os, "POSIX_FADV_WILLNEED", 3, create=True)
    @patch.object(portrait.os, "posix_fadvise", create=True)
    def test_hints_only_request_reads(self, advice):
        self.game.write_bytes(b"game")
        packs = self.game.parents[2] / "Content/Paks"
        packs.mkdir(parents=True)
        (packs / "MetaHumanLocalLLM-Linux.ucas").write_bytes(b"asset")
        advice.side_effect = [OSError(), None]
        portrait.hint_pages(self.game)
        self.assertEqual([call.args[1:] for call in advice.call_args_list],
                         [(0, 4, 3), (0, 5, 3)])

    @unittest.skipUnless(CPP, "requires the host C++ preprocessor")
    def test_camera_is_linux_development_only(self):
        source = (MODULE / "JuneMuseumSubsystem.cpp").read_text()
        section = source[source.index("void UJuneMuseumSubsystem::Inspect"):source.index("void UJuneMuseumSubsystem::Toggle")]
        for linux, shipping in ((1, 0), (1, 1), (0, 0)):
            result = subprocess.run([CPP, "-E", "-P", "-x", "c++", "-",
                                     f"-DPLATFORM_LINUX={linux}", f"-DUE_BUILD_SHIPPING={shipping}"],
                                    input=section, text=True, capture_output=True, check=True)
            self.assertEqual("MuseumPortrait" in result.stdout, bool(linux and not shipping))
