#!/usr/bin/env python3
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
TOOL = ROOT / "build" / "grooviev1-native"
FONT = ROOT.parent / "mods" / "summercamp" / "assets" / "DejaVuSansMono-Bold.ttf"


class FontConversionTest(unittest.TestCase):
    def test_pixel_font(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "SPHINX.FNT"
            subprocess.run(
                [str(TOOL), "fnt-from-ttf", str(FONT), str(output), "--pixel-scale", "2"],
                check=True,
            )
            data = output.read_bytes()
            self.assertLessEqual(len(data), 0x2EE0)
            count = (struct.unpack_from("<H", data, 128)[0] - 128) // 2
            offsets = struct.unpack_from(f"<{count}H", data, 128)
            for char in b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789":
                index = data[char]
                self.assertGreater(index, 0)
                self.assertLess(index, count)
                start = offsets[index]
                end = offsets[index + 1] if index + 1 < count else len(data)
                width, leading = data[start:start + 2]
                pixels = data[start + 2:end - 1]
                self.assertEqual(data[end - 1], 255)
                self.assertEqual(width % 2, 0)
                self.assertEqual(len(pixels) % width, 0)
                self.assertLessEqual(leading + len(pixels) // width, 32)
                self.assertLessEqual(14 * (width + 1), 640)
                self.assertEqual(set(pixels) - {0, 0xE2}, set())
                for row in range(0, len(pixels) // width, 2):
                    a = pixels[row * width:(row + 1) * width]
                    b = pixels[(row + 1) * width:(row + 2) * width]
                    self.assertEqual(a, b)
                    self.assertTrue(all(a[x] == a[x + 1] for x in range(0, width, 2)))

    def test_invalid_pixel_scale(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "font.fnt"
            result = subprocess.run(
                [str(TOOL), "fnt-from-ttf", str(FONT), str(output), "--pixel-scale", "0"],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("--pixel-scale", result.stderr)
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
