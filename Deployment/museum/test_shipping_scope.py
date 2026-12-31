"""Build gates for Linux game NVENC and the private Shipping harness.

Use the host C++ preprocessor only for conditional compilation. This does
not validate UBT, CUDA, the Shipping ABI, or an actual encoder session.
"""

import json
from pathlib import Path
import re
import shutil
import subprocess
import unittest


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Source/MetaHumanLocalLLM"
MODULE = SOURCE / "Private"
CPP = shutil.which("clang++") or shutil.which("g++")


def preprocess(name, *, shipping=True, linux_game=True, private=False):
    defines = [
        f"-DUE_BUILD_SHIPPING={int(shipping)}",
        "-DWITH_DEV_AUTOMATION_TESTS=0",
    ]
    if linux_game:
        defines.append("-DJUNE_NVENC_STAGE=1")
    if private:
        defines.append("-DJUNE_MUSEUM_SHIPPING_QA=1")
    text = (MODULE / name).read_text()
    # Include the real diagnostics gate while isolating from the Unreal SDK.
    text = text.replace('#include "JuneProbe.h"', (MODULE / "JuneProbe.h").read_text())
    text = re.sub(r"^#(?:include|pragma) .*", "", text, flags=re.MULTILINE)
    return subprocess.run([CPP, "-E", "-P", "-x", "c++", *defines, "-"],
                          input=text, text=True, capture_output=True, check=True).stdout


@unittest.skipUnless(CPP, "requires the host C++ preprocessor")
class PocketScope(unittest.TestCase):
    def test_bridge_needs_desktop_gate_and_webcam_needs_linux(self):
        for shipping in (0, 1):
            for linux in (0, 1):
                for enabled in (0, 1):
                    with self.subTest(shipping=shipping, linux=linux, enabled=enabled):
                        for name, markers in (
                            ("JunePocket.cpp", ("Ask local", "Reset chat", "curl_easy_init", "Gallery still")),
                            ("JunePocket.h", ("class FJunePocket",)),
                            ("JuneMuseumSubsystem.cpp", ("FJunePocket::Open", "Pocket->Tick()", "Pocket->Close()")),
                        ):
                            source = re.sub(r"^#(?:include|pragma) .*", "", (MODULE / name).read_text(),
                                            flags=re.MULTILINE)
                            body = subprocess.run(
                                [CPP, "-E", "-P", "-x", "c++", "-", f"-DPLATFORM_LINUX={linux}",
                                 f"-DUE_BUILD_SHIPPING={shipping}", f"-DCI_POCKET_DESKTOP={enabled}"],
                                input=source, text=True, capture_output=True, check=True).stdout
                            available = bool(enabled and not shipping)
                            for marker in markers:
                                self.assertEqual(marker in body, available, marker)
                            if name == "JunePocket.cpp":
                                for marker in ("/dev/video0", "CameraStill", "PocketWebcam"):
                                    self.assertEqual(marker in body, bool(available and linux), marker)

    def test_optional_desktop_marker(self):
        rules = (SOURCE / "MetaHumanLocalLLM.Build.cs").read_text()
        for term in ("UnrealTargetPlatform.Mac", "UnrealTargetPlatform.Win64", "!Target.WindowsPlatform.bUseXCurl",
                     'Path.Combine(ModuleDirectory, "PocketDesktop.local")', "ExternalDependencies.Add(DesktopMarker)",
                     "bPocket = System.IO.File.Exists(DesktopMarker)", 'PrivateDefinitions.Add("CI_POCKET_DESKTOP=1")',
                     "bPocket && Target.Configuration != UnrealTargetConfiguration.Shipping && Target.Type != TargetType.Server"):
            self.assertIn(term, rules)
        self.assertIn("/Source/MetaHumanLocalLLM/PocketDesktop.local",
                      (ROOT / ".gitignore").read_text().splitlines())


class LinuxProjectScope(unittest.TestCase):
    def test_codec_plugins_match_game_target(self):
        project = json.loads((ROOT / "MetaHumanLocalLLM.uproject").read_text())
        for name in ("AVCodecsCore", "NVCodecs"):
            spec, = [p for p in project["Plugins"] if p["Name"] == name]
            self.assertTrue(spec["Enabled"])
            self.assertEqual(spec["PlatformAllowList"], ["Linux"])
            self.assertEqual(spec["TargetAllowList"], ["Game"])
            self.assertCountEqual(spec["TargetConfigurationAllowList"], ["Development", "Shipping"])

    def test_private_build_needs_a_local_marker(self):
        rules = (SOURCE / "MetaHumanLocalLLM.Build.cs").read_text()
        self.assertIn('Path.Combine(ModuleDirectory, "PrivateMuseumQA.local")', rules)
        self.assertIn('ExternalDependencies.Add(OptIn)', rules)
        self.assertRegex(rules, r'if \(System.IO.File.Exists\(OptIn\)\)\s+PrivateDefinitions.Add\("JUNE_MUSEUM_SHIPPING_QA=1"\)')
        self.assertIn('/Source/MetaHumanLocalLLM/PrivateMuseumQA.local',
                      (ROOT / ".gitignore").read_text().splitlines())
        self.assertFalse((SOURCE / "PrivateMuseumQA.local").exists(),
                         "Build private QA in a disposable staging copy only")


@unittest.skipUnless(CPP, "Requires clang++ or g++")
class CompiledScope(unittest.TestCase):
    def test_staging_requires_runtime_flag_and_linux_game_definition(self):
        path = preprocess('JuneNvenc.cpp')
        self.assertIn('TEXT("MuseumStageNVENC")', path)
        self.assertLess(path.index('TEXT("MuseumStageNVENC")'), path.index('API.nvEncRegisterResource = Register'))
        self.assertIn('CU_MEMORYTYPE_DEVICE', path)
        self.assertNotIn('API.nvEncRegisterResource', preprocess('JuneNvenc.cpp', linux_game=False))

    def test_standard_shipping_live_voice_requires_its_own_local_switch(self):
        path = preprocess('JuneMuseumSubsystem.cpp')
        self.assertIn('TEXT("JuneMuseum")', path)
        self.assertIn('Player->SetViewTarget(Camera.Get())', path)
        self.assertLess(path.index('TEXT("JuneMuseum")'), path.index('TEXT("MuseumLiveVoice")'))
        self.assertLess(path.index('TEXT("MuseumLiveVoice")'), path.index('MakeShared<FJuneStream>'))
        self.assertIn('S.Voice.Poll()', path)
        self.assertIn('Accepted = !S.bPlaying', path)
        self.assertIn('SwitchLiveRoom(S.Voice.Room())', path)
        self.assertNotIn('SwitchLiveRoom(', preprocess('JuneMuseumSubsystem.cpp', private=True))
        self.assertLess(path.index('Height < 80.'), path.index('++Evaluations'))
        self.assertLess(path.index('Speech = UGameplayStatics::SpawnSound2D'), path.index('S.Voice.Open()'))
        self.assertIn('S.bPlaying && S.Feed', path)
        self.assertIn('S.Wave->ResetAudio()', path)
        self.assertIn('S.Stride.Follow(Playing', path)
        self.assertIn('Stream->Stride.Pose', path)
        self.assertNotIn('S.Voice.Poll()', preprocess('JuneMuseumSubsystem.cpp', linux_game=False))
        self.assertNotIn('S.Voice.Poll()', preprocess('JuneMuseumSubsystem.cpp', private=True))
        self.assertNotIn('S.Voice.Poll()', preprocess('JuneMuseumSubsystem.cpp', shipping=False))
        self.assertNotIn('TEXT("MuseumHairStream")', path)
        self.assertNotIn('TEXT("%08d.bin")', path)
        self.assertNotIn('MHLLM_MUSEUM_LIVE', path)
        self.assertNotIn('JuneShipping', path)
        self.assertNotIn('->ProcessRequest()', path)
        self.assertNotIn('TEXT("JuneMuseum")', preprocess('JuneMuseumSubsystem.cpp', linux_game=False))

    def test_private_shipping_keeps_the_live_http_endpoint_disabled(self):
        path = preprocess('JuneMuseumSubsystem.cpp', private=True)
        self.assertIn('TEXT("MuseumHairStream")', path)
        self.assertIn('MakeShared<FJuneStream>', path)
        self.assertIn('TEXT("%08d.bin")', path)
        self.assertIn('JuneShipping', path)
        self.assertNotIn('MHLLM_MUSEUM_LIVE', path)
        self.assertNotIn('->ProcessRequest()', path)

    def test_development_still_supports_live_tour(self):
        path = preprocess('JuneMuseumSubsystem.cpp', shipping=False)
        self.assertIn('MHLLM_MUSEUM_LIVE', path)
        self.assertIn('->ProcessRequest()', path)
        self.assertIn('MakeShared<FJuneStream>', path)
        self.assertNotIn('JuneShipping', path)
