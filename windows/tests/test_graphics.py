#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Execute the production C damage helper and RAMFB callback, without Apple SDKs.
Metal submission/lifetimes require the native compilation and device checklist.
"""
import ctypes as C
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
XR24 = 0x34325258
AR24 = 0x34325241

STUB = r'''
#ifndef TEST_MACHINE_H
#define TEST_MACHINE_H
#include <stddef.h>
#include <stdint.h>
typedef struct HvMachine { uint8_t *ram; size_t size; } HvMachine;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t bytes);
#endif
'''
HARNESS = r'''
#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "fb_display.h"
#include "fb_damage.h"
#include "fw_cfg.h"
static HvFwCfgWriteCb callback;
static void *context;
static HvMachine machine;
static HvFbDisplay *display;
void *hv_phys_ptr(HvMachine *m, uint64_t pa, uint64_t bytes) {
    if (pa > m->size || bytes > m->size - pa) return NULL;
    return m->ram + pa;
}
int hv_fw_cfg_add_writable_file(HvFwCfg *fc, const char *name, uint32_t size,
                                HvFwCfgWriteCb cb, void *opaque) {
    (void)fc; (void)name; (void)size; callback = cb; context = opaque; return 0;
}
void setup(void) {
    machine.size = 4 * 1024 * 1024;
    machine.ram = calloc(1, machine.size);
    display = hv_fb_display_create(&machine, (HvFwCfg *)1);
}
void cleanup(void) {
    pthread_mutex_destroy(&display->mu); free(display); free(machine.ram);
    display = NULL; callback = NULL;
}
int configure(const uint8_t *cfg, uint32_t len) {
    callback(context, cfg, len);
    const uint8_t *pixels;
    uint32_t w, h, stride;
    return hv_fb_display_get_frame(display, &pixels, &w, &h, &stride);
}
uint32_t current_width(void) { return display->width; }
int valid(uint32_t w, uint32_t h, uint32_t stride, uint32_t format) {
    return hv_fb_valid_layout(w, h, stride, format, NULL);
}
uint64_t snapshot(const uint8_t *src, size_t ss, uint8_t *staging, size_t ds,
                   uint8_t *previous, uint32_t w, uint32_t h, int force) {
    HvFbDamage d = hv_fb_snapshot_rows(src, ss, staging, ds, previous, w, h, force != 0);
    return ((uint64_t)d.first_row << 32) | d.row_count;
}
'''

class GraphicsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        folder = Path(cls.temp.name)
        (folder / 'machine.h').write_text(STUB)
        (folder / 'harness.c').write_text(HARNESS)
        compiler = os.environ.get('CC', shutil.which('cc') or 'gcc')
        library = folder / ('graphics.dylib' if os.uname().sysname == 'Darwin' else 'graphics.so')
        subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
                        '-shared', '-fPIC', '-pthread', '-I'+str(folder), '-I'+str(ROOT/'devices'),
                        str(folder/'harness.c'), str(ROOT/'devices/fb_display.c'),
                        '-o', str(library)], check=True)
        cls.lib = C.CDLL(str(library))
        cls.lib.valid.argtypes = [C.c_uint32] * 4
        cls.lib.valid.restype = C.c_int
        cls.lib.configure.argtypes = [C.c_void_p, C.c_uint32]
        cls.lib.configure.restype = C.c_int
        cls.lib.snapshot.argtypes = [C.c_void_p, C.c_size_t, C.c_void_p, C.c_size_t,
                                    C.c_void_p, C.c_uint32, C.c_uint32, C.c_int]
        cls.lib.snapshot.restype = C.c_uint64
        cls.lib.current_width.restype = C.c_uint32

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.lib.setup()
        self.addCleanup(self.lib.cleanup)

    def cfg(self, w=64, h=64, stride=256, fmt=XR24, addr=0, length=28):
        data = struct.pack('>QIIIII', addr, fmt, 0, w, h, stride)
        return self.lib.configure(data, length)

    def frames(self, w=65, h=67, padding=12):
        ss = w * 4 + padding
        ds = (w * 4 + 255) & ~255
        return (C.c_ubyte * (ss*h))(), (C.c_ubyte * (ds*h))(), (C.c_ubyte * (ds*h))(), ss, ds, w, h

    def snap(self, frame, force=False):
        src, dst, prev, ss, ds, w, h = frame
        value = self.lib.snapshot(src, ss, dst, ds, prev, w, h, int(force))
        return value >> 32, value & 0xffffffff

    def test_supported_pixel_formats(self):
        for fmt in (XR24, AR24):
            self.assertTrue(self.lib.valid(1920, 1080, 7680, fmt))

    def test_four_k_geometry(self):
        self.assertTrue(self.lib.valid(3840, 2160, 15360, XR24))

    def test_invalid_formats(self):
        for fmt in (0, 0x36314752, 0xffffffff):
            self.assertFalse(self.lib.valid(640, 480, 2560, fmt))
            self.assertEqual(self.cfg(fmt=fmt), -1)

    def test_short_stride_rejected(self):
        self.assertFalse(self.lib.valid(64, 64, 128, XR24))
        self.assertEqual(self.cfg(stride=128), -1)

    def test_bad_dimensions_and_oversized_stride(self):
        for w, h, stride in ((63,64,256),(64,63,256),(8193,64,40000),(64,8193,256),(64,64,65537)):
            self.assertFalse(self.lib.valid(w, h, stride, XR24))

    def test_actual_callback_accepts_scanout(self):
        self.assertEqual(self.cfg(w=128, stride=512), 0)
        self.assertEqual(self.lib.current_width(), 128)

    def test_zero_stride_default(self):
        self.assertEqual(self.cfg(stride=0), 0)

    def test_truncated_packet(self):
        self.assertEqual(self.cfg(length=27), -1)

    def test_mapping_checks_full_last_row_padding(self):
        # Visible bytes fit, but final row's padding crosses guest RAM's end.
        self.assertEqual(self.cfg(stride=512, addr=4*1024*1024-(63*512+256)), -1)

    def test_address_wrap_rejected(self):
        self.assertEqual(self.cfg(addr=0xfffffffffffffff0), -1)

    def test_invalid_packet_preserves_existing_scanout(self):
        self.assertEqual(self.cfg(w=128, stride=512), 0)
        self.assertEqual(self.cfg(fmt=0), 0)
        self.assertEqual(self.lib.current_width(), 128)

    def test_first_frame_then_static(self):
        frame = self.frames()
        self.assertEqual(self.snap(frame, force=True), (0, 67))
        self.assertEqual(self.snap(frame), (0, 0))

    def test_single_pixel_outside_old_sample_grid(self):
        frame = self.frames(w=1920, h=1080)
        self.snap(frame, force=True)
        frame[0][37*frame[3] + 613*4+1] = 1
        self.assertEqual(self.snap(frame), (37, 1))
        self.assertEqual(self.snap(frame), (0, 0))

    def test_odd_width_last_pixel_last_row(self):
        frame = self.frames()
        self.snap(frame, force=True)
        frame[0][66*frame[3]+64*4+3] = 255
        self.assertEqual(self.snap(frame), (66, 1))
        self.assertEqual(frame[1][66*frame[4]+64*4+3], 255)

    def test_padding_is_not_visible_damage(self):
        frame = self.frames()
        self.snap(frame, force=True)
        frame[0][65*4] = 231
        self.assertEqual(self.snap(frame), (0, 0))

    def test_two_regions_form_bounded_upload_span(self):
        frame = self.frames()
        self.snap(frame, force=True)
        frame[0][3*frame[3]] = 1
        frame[0][50*frame[3]+8] = 2
        self.assertEqual(self.snap(frame), (3, 48))

    def test_retry_forces_upload_of_unchanged_snapshot(self):
        frame = self.frames()
        self.snap(frame, force=True)
        self.assertEqual(self.snap(frame), (0, 0))
        self.assertEqual(self.snap(frame, force=True), (0, 67))

    def test_staging_is_independent_of_live_guest_writes(self):
        frame = self.frames()
        frame[0][0] = 12
        self.snap(frame, force=True)
        frame[0][0] = 99
        self.assertEqual(frame[1][0], 12)
        self.assertEqual(self.snap(frame), (0, 1))
        self.assertEqual(frame[1][0], 99)

if __name__ == '__main__':
    unittest.main()
