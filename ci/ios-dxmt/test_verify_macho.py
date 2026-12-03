import importlib.util
import pathlib
import struct
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('verify', pathlib.Path(__file__).with_name('verify-macho.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def image(cpu=0x0100000C, platform=2, minimum=0x100000, signed=False):
    commands = struct.pack('<6I', 0x32, 24, platform, minimum, 0x1A0000, 0)
    if signed:
        commands += struct.pack('<4I', 0x1D, 16, 0, 0)
    return struct.pack('<8I', 0xFEEDFACF, cpu, 0, 6, 1 + signed, len(commands), 0, 0) + commands


class Verification(unittest.TestCase):
    def check(self, data):
        with tempfile.TemporaryDirectory() as tmp:
            path = pathlib.Path(tmp, 'lib.dylib')
            path.write_bytes(data)
            module.verify(path)

    def test_device(self):
        self.check(image())

    def test_reject_macos(self):
        with self.assertRaises(ValueError):
            self.check(image(platform=1))

    def test_reject_simulator(self):
        with self.assertRaises(ValueError):
            self.check(image(platform=7))

    def test_reject_intel(self):
        with self.assertRaises(ValueError):
            self.check(image(cpu=0x01000007))

    def test_reject_wrong_minimum(self):
        with self.assertRaises(ValueError):
            self.check(image(minimum=0x110000))

    def test_reject_signed(self):
        with self.assertRaises(ValueError):
            self.check(image(signed=True))

    def test_reject_truncated(self):
        with self.assertRaises(ValueError):
            self.check(image()[:-1])


if __name__ == '__main__':
    unittest.main()
