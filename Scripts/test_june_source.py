"""Source-only kit safety and reproducibility."""
import hashlib
import io
from pathlib import Path
import tempfile
import unittest
from zipfile import ZipFile

from june_source import FILES, ROOT, kit, source


class SourceOnly(unittest.TestCase):
    def test_review_zip(self):
        data = kit(ROOT)
        self.assertEqual(data, kit(ROOT))
        with ZipFile(io.BytesIO(data)) as z:
            self.assertCountEqual(z.namelist(), FILES + ["SHA256SUMS", "JUNE-REVIEW.txt"])
            hashes = z.read("SHA256SUMS").decode().splitlines()
            self.assertEqual(len(hashes), len(FILES) + 1)
            for line in hashes:
                digest, path = line.split("  ", 1)
                self.assertEqual(hashlib.sha256(z.read(path)).hexdigest(), digest)
            self.assertIn("Deployment/bay07/NOTICE.txt", z.namelist())
            self.assertIn("LICENSE", z.namelist())

    def test_disallowed_inputs(self):
        with tempfile.TemporaryDirectory() as root:
            base = Path(root)
            for path in ("../LICENSE", "Saved/private.wav", ".env", "Binaries/app.exe"):
                with self.assertRaises(ValueError):
                    source(base, path)
            f = base / "LICENSE"
            for data in (b"", b"MZ\0exe", b"version https://git-lfs.github.com/spec/v1"):
                f.write_bytes(data)
                with self.assertRaises(ValueError):
                    source(base, "LICENSE")
            f.unlink()
            f.symlink_to(ROOT / "LICENSE")
            with self.assertRaises(ValueError):
                source(base, "LICENSE")
