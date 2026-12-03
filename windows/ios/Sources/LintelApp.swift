// SPDX-License-Identifier: GPL-2.0-or-later
import AVFAudio
import SwiftUI
import UniformTypeIdentifiers
import UIKit

@main
struct LintelApp: App {
    @StateObject private var vm = VMViewModel()
    @Environment(\.scenePhase) private var phase
    var body: some Scene {
        WindowGroup {
            LintelHome(vm: vm)
                .tint(.blue)
                .onReceive(NotificationCenter.default.publisher(for: Notification.Name("LintelTransferChanged"))) { _ in vm.updateIdlePolicy() }
                .onChange(of: phase) { _, next in
                    if next == .active { vm.onAppBecameActive() }
                    if next == .background { WinIOSBridge.shared.flushDisks(); UIApplication.shared.isIdleTimerDisabled = false }
                }
        }
    }
}

struct LintelHome: View {
    @ObservedObject var vm: VMViewModel
    @State private var setup = false
    @State private var settings = false
    @State private var downloadCenter = false
    @State private var session = false

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 24) {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(vm.machineReady ? "Your Windows workspace." : "Let’s finish your PC.")
                            .font(.system(.largeTitle, design: .rounded, weight: .bold))
                            .fixedSize(horizontal: false, vertical: true)
                        Text("A Windows workspace, powered by an experimental ARM64 emulator.")
                            .foregroundStyle(.secondary)
                    }
                    .padding(.top, 12)
                    machineCard
                    GraphicsPipelineCard(vm: vm)
                    DeviceHealthCard(vm: vm)
                    Button { downloadCenter = true } label: {
                        Label("Downloads & JIT setup", systemImage: "arrow.down.circle.fill")
                            .font(.headline).frame(maxWidth: .infinity, minHeight: 44)
                    }.buttonStyle(.bordered)
                    VStack(alignment: .leading, spacing: 16) {
                        Label("Before you start", systemImage: "checklist").font(.headline)
                        readinessRow("Windows disk", detail: vm.machineReady ? "Machine files found — boot not yet verified" : "Continue setup: one Windows disk is required, not both formats", ready: vm.machineReady)
                        readinessRow("JIT access", detail: vm.isJITLive ? "Executable mapping available" : "Enable JIT with a compatible debugger", ready: vm.isJITLive)
                        Text("Windows and firmware are not included. Device compatibility, boot time, and performance are not yet verified for this Lintel build.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                    .padding(20).background(.background, in: RoundedRectangle(cornerRadius: 16))
                    HStack(spacing: 12) {
                        Image(systemName: "hand.raised").foregroundStyle(.secondary)
                        Text("Machine files stay on this device unless you share them. Downloads contact their source servers; Safari handoff and microphone sharing are off by default.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                    Text("Built on WindowsiOS, Henge, and Husk. GPL-2.0-or-later.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                .padding(24).frame(maxWidth: 760)
                .frame(maxWidth: .infinity)
            }
            .background(Color(uiColor: .systemGroupedBackground))
            .navigationTitle("Lintel")
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button { settings = true } label: { Image(systemName: "gearshape").frame(minWidth: 44, minHeight: 44) }
                        .accessibilityLabel("Settings")
                }
            }
            .sheet(isPresented: $setup, onDismiss: vm.syncFromBridge) { GuidedMachineSetup(vm: vm) }
            .sheet(isPresented: $settings) { LintelSettings(vm: vm) }
            .sheet(isPresented: $downloadCenter, onDismiss: vm.syncFromBridge) { SetupCenterSheet(vm: vm) }
            .fullScreenCover(isPresented: $session) { LintelSession(vm: vm) }
        }
    }

    private var machineCard: some View {
        VStack(alignment: .leading, spacing: 20) {
            HStack(alignment: .top, spacing: 16) {
                Image(systemName: "desktopcomputer")
                    .font(.system(size: 32)).foregroundStyle(.blue)
                    .frame(width: 64, height: 64)
                    .background(.blue.opacity(0.09), in: RoundedRectangle(cornerRadius: 12))
                VStack(alignment: .leading, spacing: 4) {
                    Text("Windows 11").font(.title2.bold())
                    Text("ARM64 · UEFI · NVMe").font(.subheadline).foregroundStyle(.secondary)
                    Label(vm.isVMRunning ? "Session running" : vm.machineReady ? "Machine imported" : "Setup needed",
                          systemImage: vm.isVMRunning ? "circle.fill" : "circle")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Spacer(minLength: 0)
            }
            if vm.isUnpacking {
                ProgressView("Preparing disk…", value: vm.unpackProgress)
            }
            Text(vm.vmStatusText).font(.footnote).foregroundStyle(.secondary).textSelection(.enabled)
            if let error = vm.configurationError { Text(error).font(.footnote).foregroundStyle(.red) }
            Button {
                if vm.machineReady {
                    session = true
                } else { setup = true }
            } label: {
                Label(vm.isVMRunning ? "Return to Windows" : vm.machineReady ? "Open machine" : "Set up Windows",
                      systemImage: vm.isVMRunning ? "arrow.up.right" : vm.machineReady ? "play.fill" : "plus")
                    .font(.headline).frame(maxWidth: .infinity, minHeight: 44)
            }
            .buttonStyle(.borderedProminent)
            Button("Manage machine files") { setup = true }
                .frame(maxWidth: .infinity, minHeight: 44)
                .disabled(vm.isVMRunning || vm.isUnpacking)
        }
        .padding(24).background(.background, in: RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).stroke(.primary.opacity(0.08)))
    }

    private func readinessRow(_ title: String, detail: String, ready: Bool) -> some View {
        HStack(alignment: .top, spacing: 12) {
            Image(systemName: ready ? "checkmark.circle.fill" : "circle.dashed")
                .foregroundStyle(ready ? Color.green : Color.secondary)
                .accessibilityLabel(ready ? "Ready" : "Not ready")
            VStack(alignment: .leading, spacing: 4) {
                Text(title).font(.subheadline.bold())
                Text(detail).font(.footnote).foregroundStyle(.secondary)
            }
        }
    }
}

struct MachineSetup: View {
    @ObservedObject var vm: VMViewModel
    @Environment(\.dismiss) private var dismiss
    @State private var importer = false
    @State private var busy = false
    @State private var message: String?
    @State private var entries = MachineFiles.inventory()
    private let fileImporter = MachineImporter()
    @ObservedObject private var downloads = RuntimeDownloads.shared

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Text("Bring your own Windows ARM64 machine").font(.title2.bold())
                    Text("Provision a raw Windows 11 ARM64 disk on an Apple Silicon Mac, then import these files. An ISO alone is not a bootable machine in this app.")
                }
                Section("Documents / Machines / Win11") {
                    ForEach(entries) { entry in
                        HStack {
                            Image(systemName: entry.present ? "checkmark.circle.fill" : "doc")
                                .foregroundStyle(entry.present ? Color.green : Color.secondary)
                            VStack(alignment: .leading) {
                                Text(entry.name).font(.body.monospaced())
                                Text(entry.detail).font(.footnote).foregroundStyle(.secondary)
                            }
                        }
                    }
                    Text("Choose either windows11.img or windows11.hvsparse. If both exist, Lintel uses the raw disk and never overwrites it.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section {
                    Button { importer = true } label: {
                        Label("Import machine files", systemImage: "square.and.arrow.down")
                            .frame(minHeight: 44)
                    }.disabled(busy || downloads.isBusy || vm.isVMRunning || vm.isUnpacking)
                    if busy { ProgressView("Copying files. Keep Lintel open…") }
                    if let message { Text(message).font(.footnote).textSelection(.enabled) }
                    Text("Imports copy files and can take several minutes. Existing files are never replaced. A failed multi-file import may leave earlier files imported; the list refreshes so you can select only the missing files.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("Downloads & JIT") {
                    NavigationLink { DownloadsCenter(vm: vm) } label: { Label("Download firmware or your prepared disk", systemImage: "arrow.down.circle") }
                    NavigationLink { JITSetup(vm: vm) } label: { Label("JIT acceleration", systemImage: "bolt.fill") }
                }
                Section("Firmware and licensing") {
                    Text("code.fd: EDK2 ARM64 firmware. vars.fd: its writable NVRAM store. Obtain Windows from Microsoft and use a valid license. Firmware downloads are available in Downloads & setup and run only after confirmation. Windows is obtained separately from Microsoft.")
                    Link("Build and provisioning guide", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/WINDOWS.md")!)
                }
            }
            .navigationTitle("Set up Windows")
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() }.disabled(busy) } }
            .interactiveDismissDisabled(busy)
            .onChange(of: downloads.isBusy) { _, _ in entries = MachineFiles.inventory(); vm.syncFromBridge() }
            .fileImporter(isPresented: $importer, allowedContentTypes: [.data], allowsMultipleSelection: true) { result in
                switch result {
                case .failure(let error): message = error.localizedDescription
                case .success(let urls):
                    busy = true
                    message = nil
                    Task {
                        do { let count = try await fileImporter.importFiles(urls); message = "Imported \(count) file(s)." }
                        catch { message = error.localizedDescription }
                        busy = false
                        entries = MachineFiles.inventory()
                        vm.syncFromBridge()
                    }
                }
            }
        }
    }
}

struct LintelSettings: View {
    @ObservedObject var vm: VMViewModel
    @Environment(\.dismiss) private var dismiss
    @AppStorage("lintel.cpus") private var cpus = min(4, ProcessInfo.processInfo.activeProcessorCount)
    @AppStorage("lintel.ramMB") private var ramMB = 4096
    @AppStorage("lintel.microphone") private var microphone = false
    @AppStorage("lintel.networkDisabled") private var networkDisabled = false
    private var locked: Bool { vm.isVMRunning || vm.isUnpacking }
    var body: some View {
        NavigationStack {
            Form {
                Section("Machine") {
                    Stepper("CPU cores: \(cpus)", value: $cpus, in: 1...min(4, ProcessInfo.processInfo.activeProcessorCount))
                    Stepper("Memory: \(ramMB) MB", value: $ramMB, in: 2048...8192, step: 256)
                    Text("4 GB is a starting point, not a compatibility guarantee. Lintel refuses to start when the requested memory exceeds its available budget. More RAM can cause iOS to terminate the app.")
                        .font(.footnote).foregroundStyle(.secondary)
                }.disabled(locked)
                Section("Guest access") {
                    Toggle("Microphone sharing", isOn: $microphone).disabled(locked)
                        .onChange(of: microphone) { _, enabled in
                            if enabled {
                                AVAudioApplication.requestRecordPermission { granted in
                                    DispatchQueue.main.async { microphone = granted }
                                }
                            }
                        }
                    Toggle("Network disabled", isOn: $networkDisabled).disabled(locked)
                    Toggle("Offer Safari handoff", isOn: Binding(get: { vm.useSafariForOAuth }, set: { value in
                        vm.useSafariForOAuth = value
                        WinIOSBridge.shared.useSafariForGuestLinks = value
                    }))
                    Text("Safari requests require confirmation. Enabling handoff also permits guest-requested loopback port forwarding for OAuth. The shared folder is Documents/Shared; put only files you intend Windows to access there.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("Setup & acceleration") {
                    NavigationLink { DownloadsCenter(vm: vm) } label: { Label("Downloads & setup", systemImage: "arrow.down.circle") }
                    NavigationLink { JITSetup(vm: vm) } label: { Label("JIT acceleration", systemImage: "bolt.fill") }
                }
                Section("Graphics") {
                    LabeledContent("Host GPU", value: vm.graphicsDeviceName)
                    Text(vm.graphicsStatusText).font(.subheadline)
                    Text(vm.graphicsDetailText).font(.footnote).foregroundStyle(.secondary)
                    Text("Metal accelerates upload, scaling, and presentation of the Windows framebuffer. Windows Direct3D/OpenGL rendering is not hardware accelerated. No GPU passthrough or accelerated guest driver is installed.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("Diagnostics") {
                    Text(vm.jitStatusText).font(.footnote).textSelection(.enabled)
                    Text(vm.vmStatusText).font(.footnote).textSelection(.enabled)
                    Text("Available process memory: \(vm.availableMemoryMB) MB").font(.footnote)
                    ShareLink(item: MachineFiles.directory.deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("boot_status.txt")) {
                        Label("Share boot diagnostics", systemImage: "square.and.arrow.up")
                    }
                    Text("Diagnostics may contain device and runtime details. Review before sharing.").font(.footnote).foregroundStyle(.secondary)
                }
                Section("About") {
                    Text("Lintel 0.3 · Guided machine setup")
                    Text("WindowsiOS by Ammaar Reshi; Henge and Husk by Leviidev; upstream contributors. GPL-2.0-or-later. See THIRD_PARTY_NOTICES.md for full notices.").font(.footnote)
                }
            }
            .navigationTitle("Settings")
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() } } }
        }
    }
}

struct LintelSession: View {
    @ObservedObject var vm: VMViewModel
    @Environment(\.dismiss) private var dismiss
    @State private var confirmStop = false
    var body: some View {
        GeometryReader { geometry in
            let laptop = vm.isLaptopLayoutActive(for: geometry.size)
            VStack(spacing: 0) {
                HStack {
                    Button { dismiss() } label: { Image(systemName: "chevron.down").frame(width: 44, height: 44) }
                        .accessibilityLabel("Back to library; keep session running")
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Windows 11").font(.headline)
                        Text(vm.isVMRunning ? "\(vm.fbWidth) × \(vm.fbHeight) · ARM64" : "Lintel session")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                    Spacer()
                    Menu {
                        Button("Switch layout", systemImage: "laptopcomputer") { vm.cyclePostureMode(viewportSize: geometry.size) }
                        Button(vm.trackpadMode ? "Use direct touch" : "Use trackpad", systemImage: "hand.draw") { vm.trackpadMode.toggle() }
                        Button("Show keyboard", systemImage: "keyboard") { vm.systemKeyboardVisible.toggle() }
                        Button("Windows key") { WinIOSBridge.shared.sendWindowsKey() }
                        Button("Ctrl–Alt–Delete") { WinIOSBridge.shared.sendCtrlAltDel() }
                        Button("Request shutdown", systemImage: "power") { WinIOSBridge.shared.pressPowerButton() }
                        Button("Force stop…", role: .destructive) { confirmStop = true }
                    } label: { Image(systemName: "ellipsis.circle").frame(width: 44, height: 44) }
                        .accessibilityLabel("Session controls")
                }.padding(.horizontal, 12).background(.bar)

                ZStack {
                    Color.black
                    MetalDisplayView(trackpadMode: $vm.trackpadMode, rightClickArmed: $vm.rightClickArmed,
                                     keyboardVisible: $vm.systemKeyboardVisible,
                                     onThreeFingerTap: { vm.controlBarVisible.toggle() })
                    if !vm.isVMRunning {
                        ScrollView {
                            VStack(spacing: 16) {
                                Image(systemName: "desktopcomputer").font(.system(size: 40)).foregroundStyle(.blue)
                                Text("Ready when you are.").font(.title2.bold())
                                Text(vm.vmStatusText).font(.callout).multilineTextAlignment(.center).textSelection(.enabled)
                                if let error = vm.configurationError { Text(error).font(.callout).foregroundStyle(.orange) }
                                if vm.isUnpacking {
                                    ProgressView(value: vm.unpackProgress)
                                } else {
                                    Button("Start Windows", systemImage: "play.fill") { vm.startOrRetry() }
                                        .buttonStyle(.borderedProminent).controlSize(.large).disabled(!vm.machineReady || !vm.isJITLive || RuntimeDownloads.shared.isBusy)
                                    if !vm.isJITLive {
                                        Button(vm.isWaitingForJIT ? "Waiting for JIT…" : "Enable JIT") { vm.enableSelectedJIT() }.disabled(vm.isWaitingForJIT).frame(minHeight: 44)
                                    }
                                }
                                Text(vm.jitStatusText).font(.footnote).textSelection(.enabled)
                                if let error = vm.jitError { Text(error).font(.footnote).foregroundStyle(.orange) }
                                Text("One VM session per app launch. After shutdown or a failed VM creation, close and reopen Lintel.")
                                    .font(.footnote).foregroundStyle(.secondary).multilineTextAlignment(.center)
                            }.padding(24).frame(maxWidth: 500).frame(maxWidth: .infinity)
                        }
                        .frame(maxHeight: .infinity).background(Color(uiColor: .secondarySystemBackground))
                    }
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)

                if laptop && geometry.size.width >= 600 && vm.isVMRunning {
                    LaptopDeckView(vm: vm).frame(height: min(360, geometry.size.height * 0.44))
                } else if vm.isVMRunning {
                    HStack(spacing: 16) {
                        Button("Esc") { WinIOSBridge.shared.sendEscape() }
                        Button { vm.systemKeyboardVisible.toggle() } label: { Image(systemName: "keyboard").frame(minWidth: 44) }.accessibilityLabel("Keyboard")
                        Button { WinIOSBridge.shared.sendWindowsKey() } label: { Image(systemName: "square.grid.2x2").frame(minWidth: 44) }.accessibilityLabel("Windows key")
                        Spacer(minLength: 0)
                        Button(vm.trackpadMode ? "Trackpad" : "Touch") { vm.trackpadMode.toggle() }
                    }.font(.subheadline).frame(minHeight: 44).padding(.horizontal, 20).background(.bar)
                }
            }
            .onAppear { WinIOSBridge.shared.updateScreenSize(geometry.size, scale: UIScreen.main.scale) }
            .onChange(of: geometry.size) { _, size in WinIOSBridge.shared.updateScreenSize(size, scale: UIScreen.main.scale) }
        }
        .preferredColorScheme(.dark)
        .confirmationDialog("Force stop Windows? Unsaved work may be lost.", isPresented: $confirmStop, titleVisibility: .visible) {
            Button("Force stop", role: .destructive) { WinIOSBridge.shared.stopVM() }
        }
        .alert(item: $vm.pendingGuestURL) { item in
            Alert(title: Text("Open a Windows link in Safari?"), message: Text(item.url.absoluteString),
                  primaryButton: .default(Text("Open")) { vm.activeSafariURL = item }, secondaryButton: .cancel())
        }
        .sheet(item: $vm.activeSafariURL) { item in SafariSheet(url: item.url) }
    }
}
