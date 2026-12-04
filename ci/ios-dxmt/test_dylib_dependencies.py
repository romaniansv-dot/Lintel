import importlib.util
import pathlib
import unittest

spec = importlib.util.spec_from_file_location('dylib_check', pathlib.Path(__file__).with_name('check-dylib-dependencies.py'))
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

HEADER = '/Users/runner/work/Lintel/build/libdxmt-native.dylib:\n'
SYSTEM = '\t@rpath/libdxmt-native.dylib (compatibility version 0.0.0)\n\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0)\n'

class Dependencies(unittest.TestCase):
    def test_header_path_is_not_a_dependency(self):
        module.check(HEADER + SYSTEM)

    def test_host_dependencies_rejected(self):
        for path in ('/Users/runner/private.dylib', '/usr/local/lib/host.dylib', '/opt/homebrew/lib/host.dylib'):
            with self.subTest(path=path), self.assertRaises(ValueError):
                module.check(HEADER + SYSTEM + '\t' + path + ' (compatibility version 1.0.0)\n')

    def test_invalid_or_empty_input_rejected(self):
        for text in ('', HEADER, 'not an otool header\n' + SYSTEM):
            with self.subTest(text=text), self.assertRaises(ValueError):
                module.check(text)

if __name__ == '__main__':
    unittest.main()
