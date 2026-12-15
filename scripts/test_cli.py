"""Exercise the source-only CLI with synthetic local data."""
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from mobile.data import pack
from scripts import build_apk, dependencies, signing


class CliTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.game = self.root / "PC game"
        self.game.mkdir()
        self.exe = self.game / "NFSHP2.exe"
        self.exe.write_bytes(b"synthetic")

    def test_reject_unrecognized_image_before_build(self):
        output = self.root / "Result.apk"
        proc = subprocess.run([ROOT / "build-apk", self.game, "-o", output], cwd=self.root,
                              capture_output=True, text=True, timeout=10)
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn(pack.IMAGE, proc.stderr)
        self.assertFalse(output.exists())
        self.assertEqual(list(self.game.iterdir()), [self.exe])

    def test_image_in_root_and_legacy_layout(self):
        with patch.object(pack, "IMAGE", hashlib.sha256(b"synthetic").hexdigest()):
            self.assertEqual(pack.select_image(self.game), "NFSHP2.exe")
            other = self.game / "crack/NFSHP2.exe"
            other.parent.mkdir()
            self.exe.rename(other)
            self.assertEqual(pack.select_image(self.game), "crack/NFSHP2.exe")
            other.unlink()
            alternate = self.root / "alternate"
            alternate.write_bytes(b"synthetic")
            other.symlink_to(alternate)
            with self.assertRaises(ValueError):
                pack.select_image(self.game)

    def test_installed_layout_rejects_extra_files(self):
        for prefix in (*pack.ALLOWED, pack.MUSIC):
            (self.game / prefix).mkdir(parents=True, exist_ok=True)
        digest = hashlib.sha256(b"NFSHP2.exe").hexdigest()
        with patch.object(pack, "LAYOUT", digest):
            self.assertEqual(len(pack.installed(self.game, self.exe.name)), 1)
            (self.game / "Cars/extra.ini").write_text("extra")
            with self.assertRaisesRegex(ValueError, "layout"):
                pack.installed(self.game, self.exe.name)

    def test_protect_input_and_existing_output(self):
        output = self.root / "Result.apk"
        output.write_bytes(b"keep")
        for path in (self.game / "new.apk", self.exe, output):
            with self.assertRaises(ValueError):
                build_apk.destination(path, self.game, False)
        self.assertEqual(build_apk.destination(output, self.game, True), output)
        self.assertEqual(output.read_bytes(), b"keep")

    def test_keep_incomplete_signing_directory(self):
        with self.assertRaises(ValueError):
            signing.prepare(self.game)
        self.assertEqual(list(self.game.iterdir()), [self.exe])

    def test_offline_never_fetches(self):
        with patch.object(dependencies, "fetch") as fetch:
            with self.assertRaisesRegex(ValueError, "Missing offline"):
                dependencies.ensure(self.root, True)
            fetch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
