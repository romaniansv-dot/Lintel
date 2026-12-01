#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the real C transport and test it without Apple SDKs or guest images."""
import os
import errno
import sys
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class SparseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.build.name) / 'hvsparse'
        compiler = os.environ.get('CC', shutil.which('cc') or 'gcc')
        subprocess.run([compiler, '-D_GNU_SOURCE', '-std=c11', '-Wall', '-Wextra', '-Werror',
                        '-O2', '-I'+str(ROOT/'host'), str(ROOT/'host/hvsparse.c'),
                        str(ROOT/'tools/hvsparse_main.c'), '-o', str(cls.exe)], check=True)
    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
    def run_tool(self, op, source, destination, ok=True):
        p = subprocess.run([str(self.exe), op, str(source), str(destination)], capture_output=True, timeout=10)
        self.assertEqual(p.returncode == 0, ok, p.stderr.decode())
    def unpack_data(self, data, ok=False):
        source, dest = self.root/'packed', self.root/'raw'
        source.write_bytes(data)
        self.run_tool('unpack', source, dest, ok)
        if not ok: self.assertFalse(dest.exists(), 'Failed output must be removed')
        return dest
    def header(self, size=1024): return b'HVSPARSE'+struct.pack('<Q', size)
    def record(self, offset, data): return struct.pack('<QQ', offset, len(data))+data
    def test_round_trip_sparse(self):
        src, packed, dst = [self.root/n for n in ('source', 'packed', 'restored')]
        with src.open('wb') as f:
            f.truncate(17*1024*1024)
            f.seek(17); f.write(b'Windows ARM64')
            f.seek(16*1024*1024+53); f.write(bytes(range(256)))
        self.run_tool('pack', src, packed)
        self.run_tool('unpack', packed, dst)
        self.assertEqual(src.read_bytes(), dst.read_bytes())
        self.assertLess(packed.stat().st_size, src.stat().st_size)
    def test_all_holes(self):
        src, packed, dst = [self.root/n for n in ('source', 'packed', 'restored')]
        with src.open('wb') as f: f.truncate(1024*1024)
        self.run_tool('pack', src, packed)
        self.run_tool('unpack', packed, dst)
        self.assertEqual(dst.read_bytes(), bytes(1024*1024))
        self.assertEqual(packed.stat().st_size, 32)
    def test_converter_file_unpacks_with_real_native_unpacker(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location('packer', ROOT/'scripts/pack_windows_disk.py')
        packer = importlib.util.module_from_spec(spec); spec.loader.exec_module(packer)
        src, packed, dst = [self.root/n for n in ('gpt.img', 'win.hvsparse', 'unpacked.img')]
        with src.open('wb') as f:
            f.truncate(64*1024*1024)
            f.seek(510); f.write(b'\x55\xaaEFI PART')
            f.seek(31*1024*1024); f.write(b'Windows ARM64')
        packer.pack(src, packed, 64*1024*1024)
        self.run_tool('unpack', packed, dst)
        with src.open('rb') as a, dst.open('rb') as b:
            while True:
                x, y = a.read(1024*1024), b.read(1024*1024)
                self.assertEqual(x, y)
                if not x: break
    def test_unpack_reports_format_and_destination_failures(self):
        a, b = self.root/'src', self.root/'dst'
        a.write_bytes(self.header()+self.record(2,b'abc')) # no terminator
        p = subprocess.run([str(self.exe), 'unpack', str(a), str(b)], capture_output=True)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn(b'kind=2 errno=0', p.stderr)
        self.assertFalse(b.exists())
        a.write_bytes(self.header()+bytes(16)); b.write_bytes(b'keep')
        p = subprocess.run([str(self.exe), 'unpack', str(a), str(b)], capture_output=True)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn(b'kind=4', p.stderr)
        self.assertEqual(b.read_bytes(), b'keep')
    def test_missing_source_reports_source_open(self):
        p = subprocess.run([str(self.exe), 'unpack', str(self.root/'missing'), str(self.root/'raw')], capture_output=True)
        self.assertNotEqual(p.returncode, 0)
        self.assertIn(b'kind=1', p.stderr)

    @unittest.skipUnless(sys.platform.startswith('linux'), 'GNU linker fault injection')
    def test_unpack_reports_out_of_space_and_removes_partial_output(self):
        source = self.root/'packed'; source.write_bytes(self.header()+self.record(0,b'x')+bytes(16))
        for call, expected_kind in [('ftruncate', 5), ('pwrite', 6)]:
            wrapper = self.root/(call+'.c'); exe = self.root/(call+'-test'); dst = self.root/(call+'-out')
            if call == 'ftruncate':
                body = 'int __wrap_ftruncate(int fd, off_t n) { (void)fd; (void)n; errno=ENOSPC; return -1; }'
            else:
                body = 'ssize_t __wrap_pwrite(int fd, const void *b, size_t n, off_t o) { (void)fd; (void)b; (void)n; (void)o; errno=ENOSPC; return -1; }'
            wrapper.write_text('#include <errno.h>\n#include <unistd.h>\n#include <sys/types.h>\n'+body+'\n')
            compiler = os.environ.get('CC', shutil.which('cc') or 'gcc')
            subprocess.run([compiler, '-D_GNU_SOURCE', '-std=c11', '-I'+str(ROOT/'host'),
                            str(ROOT/'host/hvsparse.c'), str(ROOT/'tools/hvsparse_main.c'), str(wrapper),
                            '-Wl,--wrap='+call, '-o', str(exe)], check=True)
            result = subprocess.run([str(exe), 'unpack', str(source), str(dst)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(('kind=%d errno=%d' % (expected_kind, errno.ENOSPC)).encode(), result.stderr)
            self.assertFalse(dst.exists())
            self.assertTrue(source.exists())

    def test_sparse_unpack_skips_zero_blocks_and_handles_large_offsets(self):
        # The physical disk can be far smaller than its 64 GiB logical size.
        logical = 64 * 1024**3
        offset = logical - 3 * 1024 * 1024 + 17
        data = bytearray(1024 * 1024)
        data[0:3] = b'abc'; data[700000:700003] = b'xyz'
        source, dst = self.root/'packed-large', self.root/'large.img'
        source.write_bytes(self.header(logical)+self.record(offset, data)+bytes(16))
        self.run_tool('unpack', source, dst)
        self.assertEqual(dst.stat().st_size, logical)
        with dst.open('rb') as f:
            f.seek(offset - 1); self.assertEqual(f.read(len(data)+2), bytes(1)+data+bytes(1))
            f.seek(1024); self.assertEqual(f.read(4096), bytes(4096))
        # Linux CI uses sparse files; do not assume storage accounting on every OS.
        if sys.platform.startswith('linux'):
            self.assertLess(dst.stat().st_blocks * 512, len(data) // 4)
    def test_adjacent_unaligned_records_preserve_bytes(self):
        raw = self.unpack_data(self.header(16384) + self.record(1, b'A'+bytes(5000)) +
                               self.record(5002, b'B'+bytes(3000)) + bytes(16), True)
        expected = bytearray(16384); expected[1] = ord('A'); expected[5002] = ord('B')
        self.assertEqual(raw.read_bytes(), expected)

    def test_legacy_little_endian_record(self):
        raw = self.unpack_data(self.header(64)+self.record(8,b'abc')+bytes(16), True)
        self.assertEqual(raw.read_bytes(), bytes(8)+b'abc'+bytes(53))
    def test_existing_pack_destination(self):
        a,b=self.root/'a',self.root/'b'; a.write_bytes(b'input'); b.write_bytes(b'keep')
        self.run_tool('pack',a,b,False); self.assertEqual(b.read_bytes(),b'keep')
    def test_existing_unpack_destination(self):
        a,b=self.root/'a',self.root/'b'; a.write_bytes(self.header()+bytes(16)); b.write_bytes(b'keep')
        self.run_tool('unpack',a,b,False); self.assertEqual(b.read_bytes(),b'keep')
    def test_same_path(self):
        a=self.root/'a'; a.write_bytes(b'keep'); self.run_tool('pack',a,a,False); self.assertEqual(a.read_bytes(),b'keep')
    def test_symlink_destination(self):
        a,b,c=[self.root/n for n in ('a','b','c')]; a.write_bytes(b'data'); c.write_bytes(b'keep'); b.symlink_to(c)
        self.run_tool('pack',a,b,False); self.assertEqual(c.read_bytes(),b'keep')
    def test_symlink_source(self):
        a,b,c=[self.root/n for n in ('a','b','c')]; a.write_bytes(b'data'); b.symlink_to(a)
        self.run_tool('pack',b,c,False); self.assertFalse(c.exists())
    def test_missing_source_no_output(self):
        dst=self.root/'out'; self.run_tool('pack',self.root/'missing',dst,False); self.assertFalse(dst.exists())
    def test_empty_source(self):
        a=self.root/'a'; a.touch(); self.run_tool('pack',a,self.root/'b',False); self.assertFalse((self.root/'b').exists())
    def test_bad_magic(self): self.unpack_data(b'NOTIMAGE'+bytes(24))
    def test_truncated_header(self): self.unpack_data(b'HVSPARSE')
    def test_zero_size(self): self.unpack_data(self.header(0)+bytes(16))
    def test_size_limit(self): self.unpack_data(self.header((512<<30)+1)+bytes(16))
    def test_truncated_record(self): self.unpack_data(self.header()+bytes(8))
    def test_truncated_payload(self): self.unpack_data(self.header()+struct.pack('<QQ',0,4)+b'x')
    def test_offset_overflow(self): self.unpack_data(self.header()+self.record((1<<64)-2,b'abcd')+bytes(16))
    def test_out_of_bounds(self): self.unpack_data(self.header()+self.record(1023,b'ab')+bytes(16))
    def test_oversized_chunk(self): self.unpack_data(self.header(16<<20)+struct.pack('<QQ',0,(8<<20)+1))
    def test_overlapping_records(self): self.unpack_data(self.header()+self.record(2,b'abc')+self.record(3,b'd')+bytes(16))
    def test_out_of_order_records(self): self.unpack_data(self.header()+self.record(8,b'a')+self.record(0,b'b')+bytes(16))
    def test_bad_terminator(self): self.unpack_data(self.header()+struct.pack('<QQ',1,0))
    def test_trailing_garbage(self): self.unpack_data(self.header()+bytes(16)+b'x')
    def test_no_terminator(self): self.unpack_data(self.header()+self.record(0,b'x'))

if __name__ == '__main__': unittest.main(verbosity=2)
