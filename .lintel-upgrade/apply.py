#!/usr/bin/env python3
from pathlib import Path
import plistlib
r = Path.cwd()
s = r/'windows/ios/Sources'
p=s/'LintelApp.swift'
t=p.read_text().replace('MachineSetup(vm: vm)', 'GuidedMachineSetup(vm: vm)')
t=t.replace('Text("Your PC.\\nA little more portable.")', 'Text(vm.machineReady ? "Your Windows workspace." : "Let’s finish your PC.")')
t=t.replace('                    machineCard', '                    machineCard\n                    DeviceHealthCard(vm: vm)', 1)
t=t.replace('readinessRow("Machine files", detail: vm.machineReady ? "Firmware, NVRAM, and disk found" : "Import your prepared Windows ARM64 machine", ready: vm.machineReady)', 'readinessRow("Windows disk", detail: vm.machineReady ? "Machine files found — boot not yet verified" : "Continue setup: one Windows disk is required, not both formats", ready: vm.machineReady)')
t=t.replace('Text("Lintel · Windows-first experimental rebuild")', 'Text("Lintel 0.3 · Guided machine setup")')
t=t.replace('                .onChange(of: phase) {', '                .onReceive(NotificationCenter.default.publisher(for: Notification.Name("LintelTransferChanged"))) { _ in vm.updateIdlePolicy() }\n                .onChange(of: phase) {', 1)
t=t.replace('if next == .background { WinIOSBridge.shared.flushDisks() }', 'if next == .background { WinIOSBridge.shared.flushDisks(); UIApplication.shared.isIdleTimerDisabled = false }', 1)
p.write_text(t)
p=s/'VMViewModel.swift'
t=p.read_text().replace('    @Published var machineReady = false', '''    @Published var isImportingMachine = false { didSet { updateIdlePolicy() } }
    @Published var keepAwake = true
    func updateIdlePolicy() {
        UIApplication.shared.isIdleTimerDisabled = keepAwake && (isVMRunning || isUnpacking || isImportingMachine || RuntimeDownloads.shared.isBusy)
    }
    @Published var machineReady = false''')
t=t.replace('        machineReady = b.hasProvisionedMachine()', '        machineReady = b.hasProvisionedMachine()\n        updateIdlePolicy()')
t=t.replace('guard !RuntimeDownloads.shared.isBusy else {', 'guard !RuntimeDownloads.shared.isBusy, !isImportingMachine else {')
p.write_text(t)
p=s/'RuntimeDownloads.swift'
t=p.read_text().replace('    @Published private(set) var isBusy = false', '    @Published private(set) var isBusy = false { didSet { NotificationCenter.default.post(name: Notification.Name("LintelTransferChanged"), object: nil) } }')
p.write_text(t)
p=s/'MachineFiles.swift'
t=p.read_text()
idx=t.index('actor MachineImporter {')
pre,body=t[:idx],t[idx:]
body=body.replace('MachineFiles.directory','directory')
body=body.replace('    private var importing = false', '''    private let directory: URL
    init(destination: URL = MachineFiles.directory) { directory = destination }
    private var importing = false
    static func destinationName(for source: URL) -> String? {
        let name = source.lastPathComponent.lowercased()
        if name == "code.fd" || name == "edk2-aarch64-code.fd" { return "code.fd" }
        if name == "vars.fd" || name == "edk2-arm-vars.fd" { return "vars.fd" }
        if source.pathExtension.lowercased() == "img" { return "windows11.img" }
        if source.pathExtension.lowercased() == "hvsparse" { return "windows11.hvsparse" }
        return nil
    }''')
body=body.replace('func importFiles(_ urls: [URL], moveFiles: Bool = false) throws -> Int {', 'func importFiles(_ urls: [URL], moveFiles: Bool = false, progress: (@Sendable (String, Int64, Int64) -> Void)? = nil) throws -> Int {')
body=body.replace('''            let name = source.lastPathComponent
            guard MachineFiles.names.contains(name), seen.insert(name).inserted else { throw ImportError.unsupported(name) }''', '''            guard let name = Self.destinationName(for: source), seen.insert(name).inserted else { throw ImportError.unsupported(source.lastPathComponent) }''')
body=body.replace('''            let name = source.lastPathComponent
            let v =''','''            try Task.checkCancellation()
            guard let name = Self.destinationName(for: source) else { throw ImportError.unsupported(source.lastPathComponent) }
            let v =''')
body=body.replace('''            else { try fm.copyItem(at: source, to: stage) }''', '''            else {
                let input = try FileHandle(forReadingFrom: source)
                defer { try? input.close() }
                guard fm.createFile(atPath: stage.path, contents: nil) else { throw ImportError.invalid(name) }
                let output = try FileHandle(forWritingTo: stage)
                defer { try? output.close() }
                var transferred: Int64 = 0
                while let chunk = try input.read(upToCount: 8 * 1024 * 1024), !chunk.isEmpty {
                    try Task.checkCancellation()
                    guard Int64(chunk.count) <= size - transferred else { throw ImportError.invalid(name) }
                    try output.write(contentsOf: chunk)
                    transferred += Int64(chunk.count)
                    progress?(name, transferred, size)
                }
                guard transferred == size else { throw ImportError.invalid(name) }
                try output.synchronize()
                try Task.checkCancellation()
            }''')
p.write_text(pre+body)
p=s/'Info.plist'
d=plistlib.loads(p.read_bytes())
d['CFBundleShortVersionString']='0.3.0'
d['CFBundleVersion']='3'
p.write_bytes(plistlib.dumps(d))
p=r/'windows/ios/project.yml'
p.write_text(p.read_text().replace('        CFBundleDisplayName: Lintel','        CFBundleDisplayName: Lintel\n        CFBundleShortVersionString: "0.3.0"\n        CFBundleVersion: "3"'))
p=r/'.github/workflows/build-henge.yml'
t=p.read_text().replace('on:\n  workflow_dispatch:', '''run-name: ${{ inputs.build_request_id && format('Windows disk {0}', inputs.build_request_id) || 'Lintel native IPA' }}
on:
  workflow_dispatch:
    inputs:
      windows_iso_url:
        description: 'Optional direct Microsoft ARM64 ISO URL for private disk preparation'
        required: false
        type: string
      windows_iso_sha256:
        description: 'ISO SHA-256'
        required: false
        type: string
      build_request_id:
        description: 'Disk assistant request ID'
        required: false
        type: string''',1)
t=t.replace('group: lintel-native-${{ github.ref }}','group: lintel-${{ inputs.build_request_id || github.ref }}')
t=t.replace('  build:\n    runs-on:', "  build:\n    if: ${{ github.event_name != 'workflow_dispatch' || inputs.windows_iso_url == '' }}\n    runs-on:",1)
t=t.replace('          python3 windows/scripts/prepare_download_catalog.py','''          xcrun swiftc -swift-version 5 -parse-as-library windows/ios/Sources/MachineFiles.swift windows/tests/MachineImportTests.swift -o "$RUNNER_TEMP/lintel-import-tests"
          "$RUNNER_TEMP/lintel-import-tests"
          python3 windows/scripts/prepare_download_catalog.py''',1)
t+='''
  windows-disk:
    if: ${{ github.event_name == 'workflow_dispatch' && inputs.windows_iso_url != '' }}
    runs-on: windows-latest
    timeout-minutes: 90
    steps:
      - name: Require a private repository
        shell: pwsh
        env:
          PRIVATE_REPOSITORY: ${{ github.event.repository.private }}
        run: |
          if ($env:PRIVATE_REPOSITORY -ne 'true') { throw 'Windows disk preparation requires a private repository.' }
      - uses: actions/checkout@v4
      - uses: actions/setup-python@v5
        with:
          python-version: '3.12'
      - name: Prepare ARM64 Windows disk
        shell: pwsh
        env:
          WINDOWS_ISO_URL: ${{ inputs.windows_iso_url }}
          WINDOWS_ISO_SHA256: ${{ inputs.windows_iso_sha256 }}
        run: |
          & ./windows/scripts/prepare_windows_cloud.ps1 -IsoUrl $env:WINDOWS_ISO_URL -IsoSHA256 $env:WINDOWS_ISO_SHA256
      - uses: actions/upload-artifact@v4
        with:
          name: Lintel-Windows-disk-${{ github.run_id }}
          path: windows/build/cloud-disk/
          compression-level: 0
          retention-days: 3
          if-no-files-found: error
'''
p.write_text(t)
p=r/'Makefile'
p.write_text(p.read_text().replace('python3 windows/tests/test_downloads.py','python3 windows/tests/test_downloads.py\n\tpython3 windows/tests/test_cloud_pack.py'))
print('Applied guided setup, normalized imports, streaming cancellation, and private disk preparation')