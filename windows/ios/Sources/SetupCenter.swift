// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

struct DownloadsCenter: View {
    @ObservedObject var vm: VMViewModel
    @ObservedObject private var downloads = RuntimeDownloads.shared
    @State private var address = ""
    @State private var checksum = ""
    @State private var diskName = "windows11.hvsparse"
    @State private var confirmFirmware = false
    @State private var confirmDisk = false
    private var locked: Bool { downloads.isBusy || vm.isVMRunning || vm.isUnpacking }
    var body: some View {
        Form {
            Section {
                Label("Everything in its place.", systemImage: "arrow.down.circle").font(.title2.bold())
                Text("The emulator, graphics, audio, and networking libraries are built into Lintel. Download firmware here, then import or download your own prepared Windows ARM64 disk.")
            }
            Section("1 · ARM64 firmware") {
                ForEach(downloads.inventory.filter { $0.name.hasSuffix(".fd") }) { file in
                    LabeledContent(file.name, value: file.present ? file.detail : "Missing")
                }
                Button("Download missing firmware", systemImage: "arrow.down.to.line") { confirmFirmware = true }
                    .frame(minHeight: 44).disabled(locked)
                Text("Downloads about 1.6 MB from QEMU, verifies pinned source fingerprints and SHA-256, and expands code.fd and vars.fd. Up to 128 MB of storage is needed. Existing firmware and NVRAM are never replaced. This firmware pair still needs guest-boot validation on a physical device.")
                    .font(.footnote).foregroundStyle(.secondary)
                NavigationLink("Firmware licenses") { FirmwareLicenses() }
            }
            Section("2 · Windows disk") {
                Link("Get Windows 11 ARM64 from Microsoft", destination: URL(string: "https://www.microsoft.com/software-download/windows11arm64")!)
                Link("Prepare your Windows disk on a Mac", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/WINDOWS.md")!)
                Text("A Microsoft ISO is installation media, not a ready-to-run disk. Provision it first; then import through Manage machine files or download your prepared image below. Use a valid Windows license. Lintel does not supply or activate Windows.")
                    .font(.footnote).foregroundStyle(.secondary)
                Picker("Disk format", selection: $diskName) {
                    Text("Packed .hvsparse").tag("windows11.hvsparse")
                    Text("Raw .img").tag("windows11.img")
                }
                TextField("HTTPS URL of your prepared disk", text: $address)
                    .textContentType(.URL).keyboardType(.URL).textInputAutocapitalization(.never).autocorrectionDisabled()
                    .accessibilityLabel("Prepared Windows disk download URL")
                TextField("SHA-256 from the disk provider", text: $checksum)
                    .textInputAutocapitalization(.never).autocorrectionDisabled()
                    .accessibilityLabel("Expected disk SHA-256 checksum")
                Button("Download and verify disk", systemImage: "arrow.down.to.line") { confirmDisk = true }
                    .frame(minHeight: 44).disabled(locked || address.isEmpty || checksum.count != 64)
                Text("Only use a server and disk provider you trust. Downloading contacts that server and uses your connection, including cellular data. Large images can take hours. Downloads stream to storage, never overwrite files, and must pass the checksum. Keep Lintel in the foreground; interrupted transfers restart from the beginning.")
                    .font(.footnote).foregroundStyle(.secondary)
            }.disabled(locked)
            Section("Transfer") {
                if downloads.isBusy {
                    if let value = downloads.progress { ProgressView(value: value) }
                    else { ProgressView() }
                    Text(ByteCountFormatter.string(fromByteCount: downloads.receivedBytes, countStyle: .file)).font(.footnote.monospacedDigit())
                    Button("Cancel download", role: .destructive) { downloads.cancel() }.frame(minHeight: 44)
                }
                Text(downloads.status).font(.callout).textSelection(.enabled)
            }
            Section("3 · JIT acceleration") {
                NavigationLink { JITSetup(vm: vm) } label: {
                    Label(vm.isJITLive ? "JIT ready — execution verified" : "Set up JIT", systemImage: "bolt.fill")
                }
            }
        }
        .navigationTitle("Downloads & setup")
        .onAppear { downloads.refresh() }
        .confirmationDialog("Download QEMU ARM64 firmware?", isPresented: $confirmFirmware, titleVisibility: .visible) {
            Button("Download firmware") { downloads.installFirmware() }
        } message: { Text("Contacts raw.githubusercontent.com. Only missing code.fd and vars.fd will be installed. Firmware contains third-party open-source components; licenses are available above.") }
        .confirmationDialog("Download your Windows disk?", isPresented: $confirmDisk, titleVisibility: .visible) {
            Button("Download disk") { downloads.downloadDisk(address: address, filename: diskName, checksum: checksum) }
        } message: { Text("Source: \(URL(string: address)?.host ?? "invalid URL")\nDestination: \(diskName)\nOnly a checksum-verified file will be installed. This may use significant storage and cellular data.") }
    }
}

struct FirmwareLicenses: View {
    private var text: String {
        guard let file = Bundle.main.url(forResource: "EDK2-LICENSES", withExtension: "txt"),
              let text = try? String(contentsOf: file, encoding: .utf8) else { return "Firmware license file unavailable. See QEMU pc-bios/edk2-licenses.txt." }
        return text
    }
    var body: some View {
        ScrollView { Text(text).font(.footnote.monospaced()).textSelection(.enabled).padding(24).frame(maxWidth: 760, alignment: .leading) }
            .navigationTitle("Firmware licenses")
    }
}

struct JITSetup: View {
    @ObservedObject var vm: VMViewModel
    @AppStorage("lintel.jitMethod") private var method = "stikdebug"
    var body: some View {
        Form {
            Section {
                Label(vm.isJITLive ? "JIT is ready" : "Enable JIT to start Windows", systemImage: vm.isJITLive ? "checkmark.circle.fill" : "bolt.fill")
                    .font(.title2.bold()).foregroundStyle(vm.isJITLive ? Color.green : Color.primary)
                Text(vm.isJITLive ? "Lintel’s executable-code self-test passed in this app process." : "JIT lets Lintel run translated code. Pairing and activation use a compatible helper or debugger.")
                if vm.isWaitingForJIT { ProgressView("Waiting for JIT…") }
                if let error = vm.jitError { Text(error).foregroundStyle(.red).textSelection(.enabled) }
            }
            Section("1 · Choose a method") {
                Picker("Method", selection: $method) {
                    Text("StikDebug").tag("stikdebug")
                    Text("External debugger / LLDB").tag("debugger")
                }.disabled(vm.isJITLive || vm.isWaitingForJIT)
                if method == "stikdebug" {
                    Text(vm.stikDebugInstalled ? "StikDebug detected." : "Install StikDebug before activating JIT.")
                    if #available(iOS 27.0, *) {
                        NavigationLink("Pair on this iPhone or iPad") { StikDebugOnDevicePairing() }
                    } else {
                        Text("On-device pairing needs iOS or iPadOS 27 or later. Earlier versions use StikDebug’s computer pairing-file instructions.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                    Link("Download StikDebug", destination: URL(string: "https://github.com/StikDebug/StikDebug/releases/latest")!)
                    Link("StikDebug pairing instructions", destination: URL(string: "https://github.com/StikDebug/StikDebug/blob/main/PAIRING.md")!)
                    Link("LocalDevVPN", destination: URL(string: "https://apps.apple.com/app/localdevvpn/id6755608044")!)
                    Text("Pairing takes place in StikDebug, not Lintel. You may also need Developer Mode and its loopback VPN. Lintel never reads your pairing file.")
                        .font(.footnote).foregroundStyle(.secondary)
                    if ProcessInfo.processInfo.environment["LC_HOME_PATH"] != nil {
                        Text("Inside LiveContainer, enable ‘Use LiveContainer’s Bundle ID’ in its settings. Compatibility still needs device testing.").font(.footnote)
                    }
                } else {
                    Text("Attach a compatible debugger to this running Lintel process. On TXM devices, use Lintel’s bundled henge-jit.js or the documented Mac helper; plain attachment cannot prepare executable regions.")
                    Link("Mac JIT helper and instructions", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/DOWNLOADS-AND-JIT.md")!)
                }
            }
            Section("2 · Activate") {
                Button(vm.isWaitingForJIT ? "Waiting for JIT…" : vm.isJITLive ? "JIT verified" : "Enable JIT", systemImage: "bolt.fill") {
                    vm.enableSelectedJIT()
                }.frame(minHeight: 48).disabled(vm.isJITLive || vm.isWaitingForJIT || !vm.hasJITEntitlement)
                if !vm.hasJITEntitlement {
                    Text("This installation is missing get-task-allow. Back up your data and use a compatible development signing method to update it.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                if vm.isWaitingForJIT { Button("Stop waiting") { vm.stopWaitingForJIT() }.frame(minHeight: 44) }
                Button("Check again") { vm.onAppBecameActive() }.frame(minHeight: 44)
                Text("Return to Lintel after using the helper and wait for the self-test. Opening another app alone does not mean JIT is ready.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            Section {
                DisclosureGroup("Technical details") {
                    LabeledContent("Signing entitlement", value: vm.hasJITEntitlement ? "Present" : "Missing")
                    LabeledContent("TXM / SPTM", value: vm.txmStatus)
                    LabeledContent("Debugger", value: vm.isDebuggerAttached ? "Attached" : "Not attached")
                    LabeledContent("Executable-code self-test", value: vm.isJITLive ? "Passed" : "Not passed")
                    Text(vm.jitStatusText).font(.footnote).textSelection(.enabled)
                    Text("JIT usually lasts for this app process. iOS memory limits still apply. Lintel does not bypass signing, Developer Mode or pairing. StikDebug handoff and physical-device compatibility remain unverified.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
            }
        }
        .navigationTitle("JIT acceleration")
        .onAppear { vm.onAppBecameActive() }
    }
}

/// Pairing is performed by the separate StikDebug app; Lintel never reads its credentials.
struct StikDebugOnDevicePairing: View {
    @Environment(\.openURL) private var openURL
    @Environment(\.dismiss) private var dismiss
    @State private var openFailed = false

    var body: some View {
        Form {
            Section("Pair on this device") {
                Text("On iOS or iPadOS 27 or later, an up-to-date StikDebug can pair this device without a computer. Pairing happens in StikDebug, not inside Lintel.")
                Text("1. Install or update StikDebug, then open it.")
                Text("2. In StikDebug, open Settings → Pair a Device → Pair iPhone or iPad. Follow and approve the on-screen pairing steps.")
                Text("3. Set up its required loopback VPN, such as LocalDevVPN, and enable Developer Mode if needed.")
                Text("4. Return to Lintel, select StikDebug, and tap Enable JIT. Wait until Lintel shows its executable-code self-test passed.")
                Button("Open StikDebug", systemImage: "arrow.up.right.square") {
                    // The registered URL scheme opens StikDebug; its settings are selected by the user.
                    openURL(URL(string: "stikdebug://open")!) { accepted in
                        if !accepted { openFailed = true }
                    }
                }.frame(minHeight: 44)
                if openFailed {
                    Text("Could not open StikDebug. Install it or open it from the Home Screen, then follow the steps above.").foregroundStyle(.red)
                }
                Link("Download StikDebug", destination: URL(string: "https://github.com/StikDebug/StikDebug/releases/latest")!)
                Link("StikDebug pairing instructions", destination: URL(string: "https://github.com/StikDebug/StikDebug/blob/main/PAIRING.md")!)
                Link("LocalDevVPN", destination: URL(string: "https://apps.apple.com/app/localdevvpn/id6755608044")!)
            }
            Section("Privacy and compatibility") {
                Text("StikDebug stores its own pairing credentials. Never share your pairing file. Changing or resetting your passcode can invalidate it.")
                Text("Pairing alone does not enable JIT. Lintel must be signed with get-task-allow, and StikDebug and Lintel's JIT integration must work on your device. This flow has not yet been verified on physical hardware.")
                    .font(.footnote).foregroundStyle(.secondary)
                Button("Back to JIT setup") { dismiss() }.frame(minHeight: 44)
            }
        }.navigationTitle("On-device pairing")
    }
}

struct SetupCenterSheet: View {
    @ObservedObject var vm: VMViewModel
    @ObservedObject private var downloads = RuntimeDownloads.shared
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        NavigationStack {
            DownloadsCenter(vm: vm)
                .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } } }
        }
        .interactiveDismissDisabled(downloads.isBusy)
    }
}
