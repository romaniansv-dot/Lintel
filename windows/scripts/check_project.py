#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Source/configuration invariants; not a substitute for Xcode or device tests."""
import ast
import json
from pathlib import Path
import plistlib
import subprocess
import sys
import yaml

ROOT = Path(__file__).resolve().parents[2]
W = ROOT / 'windows'
checks = 0

def require(test, message):
    global checks
    if not test: raise SystemExit('FAIL: '+message)
    checks += 1

project = yaml.safe_load((W/'ios/project.yml').read_text())
require(project['name'] == 'Lintel', 'Wrong Xcode project name')
require(list(project['targets']) == ['Lintel'], 'Only Windows app target should be selected')
target = project['targets']['Lintel']
settings = target['settings']['base']
require(settings['PRODUCT_BUNDLE_IDENTIFIER'] == 'app.lintel.windows', 'Bundle ID mismatch')
for forbidden in ['DEVELOPMENT_TEAM','PROVISIONING_PROFILE_SPECIFIER','CODE_SIGN_IDENTITY']:
    require(forbidden not in settings and forbidden not in project['settings']['base'], 'Personal signing configuration: '+forbidden)
for source in target['sources']:
    require((W/'ios'/source['path']).exists(), 'Missing Xcode source '+source['path'])
require('Henge' not in json.dumps(target['sources']), 'Legacy Mac app is linked')
info = plistlib.loads((W/'ios/Sources/Info.plist').read_bytes())
require(info['CFBundleDisplayName'] == 'Lintel', 'Display name mismatch')
require('UIBackgroundModes' not in info, 'No unrequested background audio entitlement')
for file in W.rglob('*.plist'):
    plistlib.loads(file.read_bytes()); checks += 1
for file in W.rglob('*.entitlements'):
    plistlib.loads(file.read_bytes()); checks += 1
swift = '\n'.join(p.read_text() for p in (W/'ios/Sources').rglob('*.swift'))
require(swift.count('@main') == 1, 'Expected exactly one app entry point')
require('UIHingeInteraction' not in swift, 'Future/private hinge API dependency')
require(not (W/'ios/Sources/HingeSensorView.swift').exists(), 'Old hinge observer remains')
require('bridge.configureCPUCount' in swift, 'Settings are not passed into runtime')
require('UInt64(ram)' in swift and 'ProcessInfo.processInfo.physicalMemory' in swift and 'ram % 256 == 0' in swift, 'Unvalidated persisted RAM conversion')
vm = (W/'ios/Sources/VMViewModel.swift').read_text()
active = vm.split('func onAppBecameActive()')[1].split('func startOrRetry()')[0]
require('prepareAndStart' not in active, 'Guest must not auto-start on app activation')
bridge = (W/'ios/Sources/Native/winios_bridge.m').read_text()
require('link(tmpDst.fileSystemRepresentation, dst.fileSystemRepresentation)' in bridge, 'Unpack publication must refuse replacement')
require('unlink(dst.fileSystemRepresentation)' not in bridge, 'Never delete a user disk before unpacking')
require('unlink(src.fileSystemRepresentation)' not in bridge, 'Keep imported sparse source')
require('LINTEL_DEBUG_SCREENSHOT' in bridge and 'uptime <= 240' not in bridge, 'No automatic guest screenshots')
require('_configuredCPUs = _requestedCPUs' in bridge, 'CPU preference is ignored')
require('uint64_t ramMB = _requestedRamMB' in bridge, 'RAM preference is ignored')
require('winios_ram_for_start(ramMB, budgetMB)' in bridge, 'RAM must fit its backing mapping')
require('network-drivers.img' in bridge and 'copyItemAtPath:driverPath toPath:driverWorkPath' in bridge and '.disk1 = driverWorkPath ?' in bridge and '.disk1_writable = driverWorkPath ? 1 : 0' in bridge, 'Use a separate disposable writable copy of the imported driver image')
require('BOOL safariDefault = [ud boolForKey:@"lintel.safariOAuth"]' in bridge, 'Safari handoff should default off')
require('LINTEL_ALLOW_MICROPHONE' in (W/'host/audio_mac.c').read_text(), 'Audio capture consent missing')
provision = (W/'scripts/provision_windows_arm64.py').read_text()
require('<AutoLogon>' not in provision and '<LocalAccount' not in provision, 'No preconfigured admin account')
require('Refusing to replace' in provision, 'Provisioner must preserve existing machine files')
require(not (W/'scripts/optimize_windows_lite.py').exists(), 'Do not include security-stripping optimizer')
for script in (W/'scripts').glob('*.py'):
    ast.parse(script.read_text()); checks += 1
for script in (W/'scripts').glob('*.sh'):
    subprocess.run(['bash','-n',str(script)],check=True); checks += 1
require((ROOT/'LICENSE').exists() and (W/'LICENSE').exists(), 'GPL license missing')
require((W/'THIRD_PARTY_NOTICES.md').exists(), 'Upstream notices missing')
provenance = json.loads((ROOT/'docs/windows-upstream.json').read_text())
require(provenance['commit'] == '0071d6975287fd720b9046dfd3bd80b6f2aa765e', 'Upstream pin changed')
require('$(MAKE) -C windows' in (ROOT/'Makefile').read_text(), 'Root build must select Windows')
for workflow in (ROOT/'.github/workflows').glob('*.yml'):
    yaml.safe_load(workflow.read_text()); checks += 1
downloads = (W/'ios/Sources/RuntimeDownloads.swift').read_text()
setup = (W/'ios/Sources/SetupCenter.swift').read_text()
require('expected = asset.sha256' in downloads and 'asset.gitBlob' in downloads, 'Firmware must verify SHA-256 and source pin')
require('url.scheme?.lowercased() == "https"' in downloads, 'Disk downloads must require HTTPS')
require('withTaskCancellationHandler' in downloads, 'Downloads must be cancellable')
require('guard bridge.isJITLive else' in vm, 'VM launch must require actual JIT readiness')
require('request.scheme = "stikdebug"' in vm and 'stikjit://' not in vm, 'Use documented StikDebug URL scheme')
require('base64EncodedString()' in vm and 'URLComponents()' in vm, 'JIT custom-script encoding mismatch')
require('lintel_has_debug_entitlement()' in vm, 'Check installed get-task-allow')
require('txmStatus != "Unknown"' in vm, 'Unknown TXM must not be treated as absent')
require('LSApplicationQueriesSchemes' in info and 'stikdebug' in info['LSApplicationQueriesSchemes'], 'StikDebug discovery scheme missing')
require('-lbz2' in settings['OTHER_LDFLAGS'], 'Native decompressor library not linked')
require(any(d.get('sdk') == 'Security.framework' for d in target['dependencies']), 'Security entitlement checker not linked')
require((W/'ios/Sources/Resources/EDK2-LICENSES.txt').stat().st_size > 40000, 'Complete firmware licenses missing')
require('microsoft.com/software-download/windows11arm64' in setup, 'Official Windows source missing')
print(f'PASS: {checks} source/configuration checks (this command does not execute native iOS or device boot tests)')
