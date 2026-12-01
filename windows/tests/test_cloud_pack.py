#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import importlib.util
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('pack_windows', ROOT/'scripts/pack_windows_disk.py')
module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)

class CloudPackTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(); self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name); self.disk = self.root/'source.img'; self.out = self.root/'windows11.hvsparse'
        self.size = 64*1024*1024
        with self.disk.open('wb') as f:
            f.truncate(self.size); f.seek(510); f.write(b'\x55\xaaEFI PART'); f.seek(3*1024*1024+42);f.write(b'ARM64 fixture')
    def test_roundtrip_with_actual_c_unpacker(self):
        digest = module.pack(self.disk,self.out,self.size)
        self.assertEqual(digest,hashlib.sha256(self.out.read_bytes()).hexdigest())
        tool=self.root/'unpack'
        subprocess.run(['cc','-D_GNU_SOURCE','-I'+str(ROOT/'host'),str(ROOT/'host/hvsparse.c'),str(ROOT/'tools/hvsparse_main.c'),'-o',str(tool)],check=True)
        restored=self.root/'restored.img'
        subprocess.run([str(tool),'unpack',str(self.out),str(restored)],check=True)
        self.assertEqual(hashlib.sha256(restored.read_bytes()).hexdigest(),hashlib.sha256(self.disk.read_bytes()).hexdigest())
    def test_bad_gpt(self):
        with self.disk.open('r+b') as f:f.seek(512);f.write(b'not aGPT')
        with self.assertRaises(ValueError):module.pack(self.disk,self.out,self.size)
        self.assertFalse(self.out.exists())
    def test_bad_mbr(self):
        with self.disk.open('r+b') as f:f.seek(510);f.write(b'XX')
        with self.assertRaises(ValueError):module.pack(self.disk,self.out,self.size)
    def test_existing_output_preserved(self):
        self.out.write_bytes(b'KEEP')
        with self.assertRaises(FileExistsError):module.pack(self.disk,self.out,self.size)
        self.assertEqual(self.out.read_bytes(),b'KEEP')
    def test_bad_logical_size(self):
        with self.assertRaises(ValueError):module.pack(self.disk,self.out,1)
    def test_source_size_mismatch(self):
        with self.assertRaises(ValueError):module.pack(self.disk,self.out,self.size+512)
    def test_symlink_source(self):
        link=self.root/'link.img';link.symlink_to(self.disk)
        with self.assertRaises(ValueError):module.pack(link,self.out,self.size)
    def test_record_bound(self):
        module.pack(self.disk,self.out,self.size)
        with self.out.open('rb') as f:
            self.assertEqual(f.read(8),b'HVSPARSE');self.assertEqual(struct.unpack('<Q',f.read(8))[0],self.size)
            last=0
            while True:
                offset,size=struct.unpack('<QQ',f.read(16))
                if size==0:
                    self.assertEqual(offset,0);self.assertEqual(f.read(),b'');break
                self.assertGreaterEqual(offset,last);self.assertLessEqual(size,8*1024*1024);last=offset+size;f.seek(size,1)

if __name__=='__main__':unittest.main(verbosity=2)