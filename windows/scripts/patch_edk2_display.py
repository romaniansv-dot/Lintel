#!/usr/bin/env python3
"""Patch the *pinned* upstream ArmVirt GOP, not a user's existing firmware.
The host provides opt/lintel/display: two big-endian u32 dimensions.
If absent/invalid, the upstream 800x600 mode is unchanged.
"""
import pathlib, sys
p = pathlib.Path(sys.argv[1]) / 'OvmfPkg/QemuRamfbDxe/QemuRamfb.c'
s = p.read_text()
def replace(old, new):
    global s
    if s.count(old) != 1:
        raise SystemExit(f'EDK2 source differs from pinned version: {old[:60]!r}')
    s = s.replace(old, new, 1)
replace('#include <Library/MemoryAllocationLib.h>', '#include <Library/MemoryAllocationLib.h>\n#include <Library/PcdLib.h>')
replace('''    1024, // HorizontalResolution
    768,  // VerticalResolution
  }
};''', '''    1024, // HorizontalResolution
    768,  // VerticalResolution
  },{
    0,    // Version: populated from opt/lintel/display before allocation
    1920, // HorizontalResolution
    1080, // VerticalResolution
  }
};''')
replace('''  UINTN                     FwCfgSize;
  UINTN                     Index;''','''  UINTN                     FwCfgSize;
  UINTN                     Index;
  FIRMWARE_CONFIG_ITEM      DisplayItem;
  UINTN                     DisplaySize;
  UINT32                    DisplayData[2];
  UINT32                    DisplayWidth;
  UINT32                    DisplayHeight;
  UINT32                    DefaultMode = 1;''')
replace('''  MaxFbSize = 0;
  for (Index''','''  // Lintel extension. Reject unreasonable sizes before framebuffer allocation.
  Status = QemuFwCfgFindFile ("opt/lintel/display", &DisplayItem, &DisplaySize);
  if (!EFI_ERROR (Status) && DisplaySize == sizeof (DisplayData)) {
    QemuFwCfgSelectItem (DisplayItem);
    QemuFwCfgReadBytes (sizeof (DisplayData), DisplayData);
    DisplayWidth = SwapBytes32 (DisplayData[0]);
    DisplayHeight = SwapBytes32 (DisplayData[1]);
    if (DisplayWidth >= 320 && DisplayWidth <= 4096 &&
        DisplayHeight >= 240 && DisplayHeight <= 2160 &&
        (UINT64)DisplayWidth * DisplayHeight <= 4194304) {
      mQemuRamfbModeInfo[3].HorizontalResolution = DisplayWidth;
      mQemuRamfbModeInfo[3].VerticalResolution = DisplayHeight;
      // GraphicsConsole otherwise changes this mode back to 800x600.
      Status = PcdSet32S (PcdVideoHorizontalResolution, DisplayWidth);
      if (EFI_ERROR (Status)) { return Status; }
      Status = PcdSet32S (PcdVideoVerticalResolution, DisplayHeight);
      if (EFI_ERROR (Status)) { return Status; }
      DefaultMode = 3;
    }
  }

  MaxFbSize = 0;
  for (Index''')
replace('''  // 800 x 600
  //
  QemuRamfbGraphicsOutputSetMode (&mQemuRamfbGraphicsOutput, 1);''','''  // Use requested device-shaped resolution, or upstream 800x600 fallback.
  //
  QemuRamfbGraphicsOutputSetMode (&mQemuRamfbGraphicsOutput, DefaultMode);''')
p.write_text(s)

# The graphics console consumes dynamic PCDs and otherwise resets the GOP mode.
inf = pathlib.Path(sys.argv[1]) / 'OvmfPkg/QemuRamfbDxe/QemuRamfbDxe.inf'
t = inf.read_text()
assert t.count('  MemoryAllocationLib\n') == 1
t = t.replace('  MemoryAllocationLib\n', '  MemoryAllocationLib\n  PcdLib\n', 1)
assert t.count('[Protocols]') == 1
t = t.replace('[Protocols]', '[Pcd]\n  gEfiMdeModulePkgTokenSpaceGuid.PcdVideoHorizontalResolution\n  gEfiMdeModulePkgTokenSpaceGuid.PcdVideoVerticalResolution\n\n[Protocols]', 1)
inf.write_text(t)
