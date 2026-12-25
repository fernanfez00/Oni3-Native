"""d3dx_effect.c (D3DXCreateEffect / ID3DXEffect) against the real Oni3 FX blob and a mock device."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXE = ROOT / "inputs" / "Oni3.exe"
FX_OFFSET, FX_SIZE = 0x311A30, 0xC1A0      # tools/oni3_fx_parse.py


@unittest.skipUnless(EXE.is_file(), "inputs/Oni3.exe is not present")
@unittest.skipUnless(shutil.which("gcc") or shutil.which("cc"), "no host C compiler")
class D3dxEffectTest(unittest.TestCase):
    def test_effect_against_mock_device(self):
        cc = shutil.which("gcc") or shutil.which("cc")
        with tempfile.TemporaryDirectory() as tmp:
            blob = Path(tmp) / "fx.bin"
            blob.write_bytes(EXE.read_bytes()[FX_OFFSET:FX_OFFSET + FX_SIZE])
            exe = Path(tmp) / "harness"
            build = subprocess.run(
                [cc, "-std=gnu11", "-O1", "-fsanitize=address,undefined", "-w", "-I", str(ROOT / "android/host"),
                 "-o", str(exe), str(ROOT / "tests/d3dx_effect_harness.c"), "-lm"],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe), str(blob)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("all passed", run.stdout)


if __name__ == "__main__":
    unittest.main()
