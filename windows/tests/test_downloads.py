#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute the actual bounded firmware expansion helper and catalog verifier."""
import bz2
import ctypes
import hashlib
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('catalog', ROOT/'scripts/prepare_download_catalog.py')
catalog = importlib.util.module_from_spec(spec)
spec.loader.exec_module(catalog)

class DownloadTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        library = Path(cls.build.name)/'downloads.so'
        subprocess.run([os.environ.get('CC','cc'),'-shared','-fPIC','-Wall','-Wextra','-Werror',str(ROOT/'ios/Sources/Native/lintel_downloads.c'),'-lbz2','-o',str(library)],check=True)
        cls.lib = ctypes.CDLL(str(library))
        cls.expand = cls.lib.lintel_expand_bzip2
        cls.expand.argtypes = [ctypes.c_char_p,ctypes.c_char_p,ctypes.c_uint64]
        cls.expand.restype = ctypes.c_int
        cls.data = b'FIRMWARE' * (1048576//8)
        cls.packed = bz2.compress(cls.data)
    @classmethod
    def tearDownClass(cls): cls.build.cleanup()
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.source = self.root/'firmware.bz2'
        self.target = self.root/'code.fd'
        self.source.write_bytes(self.packed)
    def tearDown(self): self.tmp.cleanup()
    def run_expand(self, limit=67108864):
        return self.expand(os.fsencode(self.source),os.fsencode(self.target),limit)
    def test_round_trip(self):
        self.assertEqual(self.run_expand(),0)
        self.assertEqual(self.target.read_bytes(),self.data)
    def test_exclusive_destination(self):
        self.target.write_bytes(b'keep')
        self.assertNotEqual(self.run_expand(),0)
        self.assertEqual(self.target.read_bytes(),b'keep')
    def test_symlink_destination(self):
        existing=self.root/'keep';existing.write_bytes(b'keep')
        self.target.symlink_to(existing)
        self.assertNotEqual(self.run_expand(),0)
        self.assertEqual(existing.read_bytes(),b'keep')
    def test_symlink_source(self):
        real=self.root/'real';self.source.rename(real);self.source.symlink_to(real)
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_size_bound(self):
        self.assertNotEqual(self.run_expand(1048575),0)
        self.assertFalse(self.target.exists())
    def test_exact_size_bound(self): self.assertEqual(self.run_expand(1048576),0)
    def test_truncated(self):
        self.source.write_bytes(self.packed[:-9])
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_garbage(self):
        self.source.write_bytes(b'<html>not firmware</html>')
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_trailing_bytes(self):
        self.source.write_bytes(self.packed+b'extra')
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_concatenated_streams(self):
        self.source.write_bytes(self.packed+self.packed)
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_too_small(self):
        self.source.write_bytes(bz2.compress(b'short'))
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def test_missing_source(self):
        self.source.unlink()
        self.assertNotEqual(self.run_expand(),0)
        self.assertFalse(self.target.exists())
    def asset(self, data=None):
        data=self.packed if data is None else data
        return {'filename':'code.fd','compressedBytes':len(data),'gitBlob':hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()}
    def test_catalog_pin_and_hash(self):
        digest,size=catalog.verify_asset(self.asset(),self.packed)
        self.assertEqual(digest,hashlib.sha256(self.packed).hexdigest())
        self.assertEqual(size,len(self.data))
    def test_catalog_bad_pin(self):
        asset=self.asset();asset['gitBlob']='0'*40
        with self.assertRaises(ValueError):catalog.verify_asset(asset,self.packed)
    def test_catalog_bad_size(self):
        asset=self.asset();asset['compressedBytes']+=1
        with self.assertRaises(ValueError):catalog.verify_asset(asset,self.packed)
    def test_catalog_trailing_stream(self):
        data=self.packed+self.packed
        with self.assertRaises(ValueError):catalog.verify_asset(self.asset(data),data)
    def test_catalog_bomb_bound(self):
        data=bz2.compress(b'\xff' * 67108865)
        with self.assertRaises(ValueError):catalog.verify_asset(self.asset(data),data)
    def test_nonapple_entitlement_unknown(self):
        self.assertEqual(self.lib.lintel_has_debug_entitlement(),0)
        self.assertEqual(self.lib.lintel_txm_status(),-1)

if __name__ == '__main__': unittest.main(verbosity=2)
