"""Stage the optional Linux on-device Pocket guide in a disposable UE project.

No network, package management, implicit license acceptance, or model conversion.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import tempfile


MODEL = "1093f1331319199bbcacdbd7ecc9aa6e5678db6b55073948d0f508be90c8ab68"
MODEL_REPOSITORY = "LiquidAI/LFM2.5-VL-450M-GGUF"
MODEL_REVISION = "1abed04b6fe71314d8c446a1371c03d7c332266d"
LLAMA_REVISION = "1579b02545274244eb159d204218d8dfab37baf0"
LICENSES = {
    "LIQUID-LICENSE": "61d7e939a05911c765b7e98ffaa1ab5ca6c0174a65350766c25cb10197d19fc8",
    "LLAMA-LICENSE": "94f29bbed6a22c35b992c5c6ebf0e7c92f13b836b90f36f461c9cf2f0f1d010d",
    "FLITE-COPYRIGHT": "77d13a5e6cbe7277b4721033f9ad15707241c2832baa8c74ec823c9ee5ebf71c",
}
# Debian bookworm libflite1_2.2-5_amd64.deb. Stage just the selected voices.
FLITE = {
    "libflite.so.1": "35bec492db716f26ad12de26e1fe6bfd2519972a9f735d7205f732edd72a101d",
    "libflite_cmu_us_rms.so.1": "cde623e852070bf3a34aa43dee7951fb6c24538bde0642cae586cd7b77807e19",
    "libflite_cmu_us_slt.so.1": "eade61da04628c79737acdd7924e656bfce0b4ede63d593ea1b936897c131334",
    "libflite_cmulex.so.1": "c956f8c4e2076152dd1b761444947787d9a46f7dd69b46b6cae9004a78854ce0",
    "libflite_usenglish.so.1": "045dbfd35918b4a597d85823832dbfbfdf5fda13414ae8a4c73d6d4170bad20f",
}
ASSETS = Path("Content/PocketNative")
LIBS = Path("Binaries/Linux/PocketNative")
MARKER = Path("Source/MetaHumanLocalLLM/PocketNative.local")
RUNTIME = "libpocket_native.so"


def sha(path):
    result = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            result.update(block)
    return result.hexdigest()


def copy_checked(src, dest, expected):
    shutil.copy2(src, dest)
    actual = sha(dest)
    if actual != expected:
        raise ValueError(f"Unexpected SHA-256 for {dest.name}")
    return actual


def verify_runtime(path, digest):
    with path.open("rb") as binary:
        head = binary.read(20)
    if head[:6] != b"\x7fELF\x02\x01" or head[16:20] != b"\x03\x00\x3e\x00":
        raise ValueError("Pocket runtime must be a Linux x86-64 shared object")
    if sha(path) != digest:
        raise ValueError("Runtime differs from the supplied build receipt")


def stage(project, model, license_file, llama, flite, runtime, runtime_sha):
    if not (project / "MetaHumanLocalLLM.uproject").is_file() or not (project / MARKER.parent).is_dir():
        raise ValueError("Expected a private Unreal project copy")
    for output in (ASSETS, LIBS, MARKER):
        target = project / output
        if target.exists() or target.resolve() != project.resolve() / output:
            raise ValueError(f"Will not replace or follow existing path {output}")
    verify_runtime(runtime, runtime_sha)
    sources = {
        ASSETS / "model.gguf": (model, MODEL),
        ASSETS / "LIQUID-LICENSE": (license_file, LICENSES["LIQUID-LICENSE"]),
        ASSETS / "LLAMA-LICENSE": (llama / "LICENSE", LICENSES["LLAMA-LICENSE"]),
        ASSETS / "FLITE-COPYRIGHT": (flite / "usr/share/doc/libflite1/copyright", LICENSES["FLITE-COPYRIGHT"]),
        LIBS / RUNTIME: (runtime, runtime_sha),
    }
    for name, digest in FLITE.items():
        sources[LIBS / name] = (flite / "usr/lib/x86_64-linux-gnu" / name, digest)
    with tempfile.TemporaryDirectory(dir=project, prefix=".native-stage-") as temp:
        tmp = Path(temp)
        for directory in (ASSETS, LIBS):
            (tmp / directory).mkdir(parents=True)
        files = {str(dest): copy_checked(src, tmp / dest, digest) for dest, (src, digest) in sources.items()}
        manifest = {
            "model": MODEL_REPOSITORY, "revision": MODEL_REVISION, "llama": LLAMA_REVISION,
            "speech": "Debian libflite1 2.2-5 amd64 (US SLT, RMS)", "sha256": files,
        }
        (tmp / ASSETS / "pack.json").write_text(json.dumps(manifest, indent=2) + "\n")
        for directory in (ASSETS, LIBS):
            (project / directory.parent).mkdir(parents=True, exist_ok=True)
            (tmp / directory).rename(project / directory)
    # No Shipping opt-in until every file has been copied and checked.
    (project / MARKER).touch(exist_ok=False)
    return manifest


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("project", "model", "license-file", "llama", "flite", "runtime"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--runtime-sha", required=True)
    print(json.dumps(stage(**vars(parser.parse_args())), indent=2))
