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
    @Environment(\.scenePhase) private var phase
    @State private var setup = false
    @State private var settings = false
    @State private var downloadCenter = false
    @State private var jitSetup = false
    @State private var session = false
    @State private var entries = MachineFiles.inventory()
    @ObservedObject private var downloads = RuntimeDownloads.shared

    private var hasFirmware: Bool { entries.filter { $0.name.hasSuffix(".fd") && $0.present }.count == 2 }
    private var hasDisk: Bool { entries.contains { !$0.name.hasSuffix(".fd") && $0.present } }
    private var completeSteps: Int { (hasDisk ? 1 : 0) + (hasFirmware ? 1 : 0) + (vm.isJITLive ? 1 : 0) }
    private var machineBusy: Bool { vm.isImportingMachine || downloads.isBusy }
    private var destination: HomeNextAction {
        HomeNextAction.choose(running: vm.isVMRunning, unpacking: vm.isUnpacking, disk: hasDisk,
                              firmware: hasFirmware, machineReady: vm.machineReady, jit: vm.isJITLive)
    }
    private func refresh() { entries = MachineFiles.inventory(); vm.syncFromBridge() }
    private func performNextAction() {
        switch destination {
        case .returnToWindows, .viewPreparation, .openWindows: session = true
        case .importDisk, .continueSetup: setup = true
        case .setUpJIT: jitSetup = true
        }
    }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 22) {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("YOUR WORKSPACE").font(.caption.bold()).tracking(1.4).foregroundStyle(.secondary)
                        Text("Windows, in Lintel.").font(.system(.largeTitle, design: .rounded, weight: .bold))
                            .fixedSize(horizontal: false, vertical: true)
                        Text("An experimental Windows ARM64 emulator.").foregroundStyle(.secondary)
                    }.padding(.top, 4)

                    machineCard

                    VStack(alignment: .leading, spacing: 12) {
                        HStack {
                            VStack(alignment: .leading, spacing: 3) {
                                Text("Your setup").font(.title3.bold())
                                Text("One step at a time.").font(.subheadline).foregroundStyle(.secondary)
                            }
                            Spacer()
                            Text("\(completeSteps) / 3").font(.subheadline.monospacedDigit().bold()).foregroundStyle(.secondary)
                        }
                        ProgressView(value: Double(completeSteps), total: 3)
                            .accessibilityLabel("Setup progress").accessibilityValue("\(completeSteps) of 3 steps ready")
                        setupRow(icon: "internaldrive", title: "Windows disk", detail: hasDisk ? "Disk found · boot not verified" : "Import one .hvsparse or .img", ready: hasDisk) { setup = true }
                            .disabled(vm.isVMRunning || vm.isUnpacking || machineBusy)
                        setupRow(icon: "cpu", title: "Firmware", detail: hasFirmware ? "Both firmware files found" : "Download the missing files", ready: hasFirmware) { setup = true }
                            .disabled(vm.isVMRunning || vm.isUnpacking || machineBusy)
                        setupRow(icon: "bolt.fill", title: "JIT acceleration", detail: vm.isJITLive ? "Execution self-test passed" : "Pair and enable before starting", ready: vm.isJITLive) { jitSetup = true }
                    }
                    .padding(20).lintelGlass(radius: 22)

                    HStack(spacing: 12) {
                        Button { downloadCenter = true } label: {
                            Label("Downloads", systemImage: "arrow.down.circle")
                                .font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity, minHeight: 48)
                        }.buttonStyle(.bordered)
                        Button { settings = true } label: {
                            Label("Settings", systemImage: "slider.horizontal.3")
                                .font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity, minHeight: 48)
                        }.buttonStyle(.bordered)
                    }
                    DisclosureGroup("Device details") { DeviceHealthCard(vm: vm).padding(.top, 8) }
                        .font(.subheadline.weight(.medium))
                    Text("Windows is not included. Compatibility and boot depend on your device and have not been verified for this build.")
                        .font(.footnote).foregroundStyle(.secondary)
                    Text("Built on WindowsiOS, Henge, and Husk · GPL-2.0-or-later")
                        .font(.caption).foregroundStyle(.secondary)
                }.padding(.horizontal, 20).padding(.vertical, 20).frame(maxWidth: 760).frame(maxWidth: .infinity)
            }
            .background(Color(uiColor: .systemGroupedBackground))
            .navigationTitle("Lintel").navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button { settings = true } label: { Image(systemName: "gearshape").frame(minWidth: 44, minHeight: 44) }
                        .accessibilityLabel("Settings")
                }
            }
            .onAppear { refresh() }
            .onChange(of: phase) { _, value in if value == .active { refresh() } }
            .sheet(isPresented: $setup, onDismiss: refresh) { GuidedMachineSetup(vm: vm) }
            .sheet(isPresented: $settings, onDismiss: refresh) { LintelSettings(vm: vm) }
            .sheet(isPresented: $downloadCenter, onDismiss: refresh) { SetupCenterSheet(vm: vm) }
            .sheet(isPresented: $jitSetup, onDismiss: refresh) {
                NavigationStack {
                    JITSetup(vm: vm)
                        .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { jitSetup = false } } }
                }
            }
            .fullScreenCover(isPresented: $session, onDismiss: refresh) { LintelSession(vm: vm) }
        }
    }

    private var machineCard: some View {
        VStack(alignment: .leading, spacing: 18) {
            HStack(alignment: .top, spacing: 14) {
                Image(systemName: "desktopcomputer")
                    .font(.system(size: 28, weight: .medium)).foregroundStyle(.white)
                    .frame(width: 58, height: 58)
                    .background(.white.opacity(0.13), in: RoundedRectangle(cornerRadius: 16))
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 5) {
                    Text("WINDOWS ARM64").font(.caption.bold()).tracking(1).foregroundStyle(.white.opacity(0.8))
                    Text("Windows 11").font(.title2.bold()).foregroundStyle(.white)
                    Text(vm.isVMRunning ? "Session running" : vm.isUnpacking ? "Preparing disk" : "Personal machine")
                        .font(.subheadline).foregroundStyle(.white.opacity(0.8))
                }
                Spacer(minLength: 0)
            }
            Text(destination.detail(firmware: hasFirmware)).font(.subheadline).foregroundStyle(.white.opacity(0.94))
                .fixedSize(horizontal: false, vertical: true)
            if vm.isUnpacking {
                ProgressView(value: vm.unpackProgress).tint(.white)
                    .accessibilityLabel("Disk preparation")
            }
            Button(action: performNextAction) {
                Label(destination.title, systemImage: vm.isVMRunning ? "arrow.up.right" : "arrow.right")
                    .font(.headline).frame(maxWidth: .infinity, minHeight: 48)
            }
            .buttonStyle(.borderedProminent).tint(Color(red: 0.12, green: 0.40, blue: 0.90))
            .disabled(machineBusy && !vm.isVMRunning && !vm.isUnpacking)
            if let error = vm.configurationError {
                Text(error).font(.footnote).foregroundStyle(.white).textSelection(.enabled)
            } else if !vm.isVMRunning && !vm.isUnpacking && vm.vmStatusText != "Ready to set up" {
                Text(vm.vmStatusText).font(.footnote).foregroundStyle(.white).textSelection(.enabled)
            }
        }
        .padding(22)
        .background(LinearGradient(colors: [Color(red: 0.08, green: 0.16, blue: 0.34), Color(red: 0.12, green: 0.27, blue: 0.52)], startPoint: .topLeading, endPoint: .bottomTrailing), in: RoundedRectangle(cornerRadius: 24))
    }

    private func setupRow(icon: String, title: String, detail: String, ready: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 12) {
                Image(systemName: icon).font(.body.weight(.semibold)).foregroundStyle(.blue)
                    .frame(width: 42, height: 42).background(Color.blue.opacity(0.10), in: RoundedRectangle(cornerRadius: 12))
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 3) {
                    Text(title).font(.subheadline.bold()).foregroundStyle(.primary)
                    Text(detail).font(.footnote).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }
                Spacer(minLength: 4)
                Image(systemName: ready ? "checkmark.circle.fill" : "chevron.right")
                    .foregroundStyle(ready ? Color.green : Color.secondary).accessibilityHidden(true)
            }.frame(maxWidth: .infinity, minHeight: 54, alignment: .leading).contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityHint(ready ? "Ready. Double tap for details." : "Double tap to set up.")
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
    @AppStorage("lintel.sharpDisplay") private var sharpDisplay = true
    @AppStorage("lintel.screenAwareDisplay") private var screenAwareDisplay = false
    @State private var displayFirmwarePicker = false
    @State private var displayFirmwareMessage: String?
    @State private var importingDisplayFirmware = false
    @AppStorage("lintel.microphone") private var microphone = false
    @AppStorage("lintel.networkDisabled") private var networkDisabled = false
    @State private var driverPicker = false
    @State private var importingDriver = false
    @State private var driverMessage: String?
    private let driverImporter = MachineImporter()
    private var maxMemory: Int { max(2048, Int(ProcessInfo.processInfo.physicalMemory >> 20) / 256 * 256) }
    private var driverPresent: Bool { FileManager.default.fileExists(atPath: MachineFiles.directory.appendingPathComponent("network-drivers.img").path) }
    private var displayFirmwarePresent: Bool { FileManager.default.fileExists(atPath: MachineFiles.directory.appendingPathComponent("code-display.fd").path) }
    private var locked: Bool { vm.isVMRunning || vm.isUnpacking }
    var body: some View {
        NavigationStack {
            Form {
                Section("Machine") {
                    Stepper("CPU cores: \(cpus)", value: $cpus, in: 1...8)
                    Text("Up to 8 virtual cores. More cores can increase heat or slow the device; 4 is a good starting point.").font(.footnote).foregroundStyle(.secondary)
                    Stepper("Memory: \(ramMB) MB", value: $ramMB, in: 2048...maxMemory, step: 256)
                    Button("Use maximum memory") { ramMB = maxMemory }
                    Text("Maximum tries all detected physical memory, but iOS and Lintel also need RAM. iOS may close the app or it may run slower under pressure. Allocation can fall back to less. Set memory before enabling JIT; reopen Lintel to change the reserved pool. 4 GB or more is recommended for Windows 11.")
                        .font(.footnote).foregroundStyle(.secondary)
                }.disabled(locked)
                Section("Display") {
                    Button(displayFirmwarePresent ? "Display firmware imported" : "Import display firmware…") { displayFirmwarePicker = true }
                        .disabled(locked || importingDisplayFirmware || displayFirmwarePresent)
            .fileImporter(isPresented: $displayFirmwarePicker, allowedContentTypes: [.data]) { result in
                switch result {
                case .failure(let error): displayFirmwareMessage = error.localizedDescription
                case .success(let url):
                    guard url.lastPathComponent.lowercased() == "code-display.fd" else {
                        displayFirmwareMessage = "Choose the experimental file named code-display.fd. Your existing firmware was not changed."
                        return
                    }
                    importingDisplayFirmware = true; vm.isImportingMachine = true
                    Task {
                        defer { importingDisplayFirmware = false; vm.isImportingMachine = false }
                        do {
                            _ = try await driverImporter.importFiles([url])
                            displayFirmwareMessage = "Imported. Enable Screen-matched Windows, choose your orientation, then reopen Lintel before starting."
                        } catch { displayFirmwareMessage = error.localizedDescription }
                    }
                }
            }
                    Toggle("Screen-matched Windows (experimental)", isOn: $screenAwareDisplay)
                        .disabled(locked || !displayFirmwarePresent)
                    Text("Uses separate experimental firmware and a copy of your firmware settings. Set your device orientation before starting Windows. Higher resolution may be slower and Windows compatibility is not yet verified. Turn this off to return to your original firmware; back up your Windows disk first.")
                        .font(.footnote).foregroundStyle(.secondary)
                    if let displayFirmwareMessage { Text(displayFirmwareMessage).font(.footnote).textSelection(.enabled) }
                    Toggle("Sharp display scaling", isOn: $sharpDisplay)
                    Text("Makes enlarged pixels sharper; it does not change Windows resolution. In Windows, check Settings → System → Display for available resolutions.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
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
                    Text("Windows uses your iPhone or iPad connection through virtual Ethernet, not a Wi-Fi network list. It needs the Windows ARM64 VirtIO NetKVM driver.").font(.footnote).foregroundStyle(.secondary)
                    Button(driverPresent ? "Network driver disk imported" : "Import network driver disk") { driverPicker = true }
                        .disabled(vm.isUnpacking || importingDriver || driverPresent)
                    if let driverMessage { Text(driverMessage).font(.footnote).textSelection(.enabled) }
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
                    Text("Lintel \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "unknown") · Guided machine setup")
                    Text("WindowsiOS by Ammaar Reshi; Henge and Husk by Leviidev; upstream contributors. GPL-2.0-or-later. See THIRD_PARTY_NOTICES.md for full notices.").font(.footnote)
                }
            }
            .navigationTitle("Settings")
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() }.disabled(importingDriver || importingDisplayFirmware) } }
            .interactiveDismissDisabled(importingDriver || importingDisplayFirmware)
            .fileImporter(isPresented: $driverPicker, allowedContentTypes: [.data]) { result in
                switch result {
                case .failure(let error): driverMessage = error.localizedDescription
                case .success(let url):
                    guard url.lastPathComponent.lowercased() == "network-drivers.img" else {
                        driverMessage = "Choose the file named network-drivers.img. Your Windows disk was not changed."
                        return
                    }
                    importingDriver = true; vm.isImportingMachine = true
                    Task {
                        defer { importingDriver = false; vm.isImportingMachine = false }
                        do {
                            _ = try await driverImporter.importFiles([url])
                            driverMessage = "Driver disk saved. Shut down Windows, close and reopen Lintel, then start Windows and install the ARM64 NetKVM driver from the new disk."
                        } catch { driverMessage = error.localizedDescription }
                    }
                }
            }
        }
    }
}

struct LintelSession: View {
    @ObservedObject var vm: VMViewModel
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var scenePhase
    @StateObject private var keyboard = WindowsKeyboardController()
    @State private var showWindowsKeyboard = false
    @State private var presentation = SessionPresentation()
    @AppStorage("lintel.fillDisplay") private var fillDisplay = true
    @AppStorage("lintel.screenAwareDisplay") private var screenAwareDisplay = false
    @State private var sharePicker = false
    @State private var shareBusy = false
    @State private var shareMessage = ""
    @State private var showShareMessage = false
    private let sharedFileImporter = SharedFileImporter()
    @State private var confirmStop = false
    @State private var showSetup = false
    @State private var showJIT = false
    @State private var showSettings = false
    var body: some View {
        GeometryReader { geometry in
            let laptop = vm.isLaptopLayoutActive(for: geometry.size)
            VStack(spacing: 0) {
                if !presentation.fullscreen {
                HStack {
                    Button { dismiss() } label: { Image(systemName: "chevron.down").frame(width: 44, height: 44) }
                        .accessibilityLabel("Back to library; keep session running")
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Windows 11").font(.headline)
                        Text(vm.isVMRunning ? vm.vmStatusText : "Lintel session")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                    Spacer()
                    controlsMenu(viewportSize: geometry.size)
                }.padding(.horizontal, 12).lintelGlass(radius: 16)
                }

                ZStack {
                    Color.black
                    MetalDisplayView(fillScreen: presentation.fullscreen && fillDisplay && !screenAwareDisplay, trackpadMode: $vm.trackpadMode, rightClickArmed: $vm.rightClickArmed,
                                     keyboardVisible: $vm.systemKeyboardVisible,
                                     onThreeFingerTap: { presentation.toggleControls() },
                                     onTextInput: { keyboard.type($0) },
                                     onDeleteInput: { keyboard.key(0x2a) })
                    if vm.isVMRunning && presentation.fullscreen && presentation.controlsVisible {
                        fullscreenControls(viewportSize: geometry.size, insets: geometry.safeAreaInsets)
                    }
                    if vm.isVMRunning && presentation.fullscreen && !presentation.controlsVisible {
                        VStack {
                            HStack {
                                Spacer()
                                Button { presentation.revealControls() } label: {
                                    Image(systemName: "ellipsis").font(.headline).frame(width: 44, height: 44)
                                }
                                .lintelGlass(radius: 22)
                                .accessibilityLabel("Show session controls")
                                .accessibilityHint("You can also tap the display with three fingers.")
                            }
                            Spacer()
                        }.padding(.horizontal, 12).padding(.top, geometry.size.height > geometry.size.width ? 44 : 12).padding(.bottom, 12)
                    }
                    if !vm.isVMRunning {
                        ScrollView {
                            VStack(spacing: 16) {
                                Image(systemName: "desktopcomputer").font(.system(size: 40)).foregroundStyle(.blue)
                                Text(vm.isUnpacking ? "Preparing your disk" : (vm.configurationError != nil ? "Check your setup" : "Windows 11"))
                                    .font(.title2.bold()).multilineTextAlignment(.center)
                                Text(vm.vmStatusText).font(.callout).multilineTextAlignment(.center).textSelection(.enabled)
                                if let error = vm.configurationError { Text(error).font(.callout).foregroundStyle(.orange) }
                                if vm.isUnpacking {
                                    ProgressView("Preparing disk…", value: vm.unpackProgress)
                                    Text("Keep Lintel open while the disk is prepared.").font(.footnote).foregroundStyle(.secondary)
                                } else {
                                    Button("Start Windows", systemImage: "play.fill") { vm.startOrRetry() }
                                        .buttonStyle(.borderedProminent).controlSize(.large).disabled(!vm.machineReady || !vm.isJITLive || RuntimeDownloads.shared.isBusy)
                                    if !vm.isJITLive {
                                        Button(vm.isWaitingForJIT ? "Waiting for JIT…" : "Enable JIT") { vm.enableSelectedJIT() }.disabled(vm.isWaitingForJIT).frame(minHeight: 44)
                                        Button("JIT and pairing help", systemImage: "bolt") { showJIT = true }.frame(minHeight: 44)
                                    }
                                    Button("Review Windows files", systemImage: "folder") { showSetup = true }.frame(minHeight: 44)
                                    Button("Memory & settings", systemImage: "slider.horizontal.3") { showSettings = true }.frame(minHeight: 44)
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

                if vm.isVMRunning {
                    if showWindowsKeyboard {
                        WindowsKeyboardPanel(keyboard: keyboard) { showWindowsKeyboard = false; keyboard.clearModifiers() }
                            .frame(height: min(360, max(190, geometry.size.height * 0.48)))
                    } else if vm.systemKeyboardVisible {
                        VStack(spacing: 0) {
                            KeyboardModifierBar(keyboard: keyboard)
                            if let notice = keyboard.notice {
                                Text(notice).font(.caption).foregroundStyle(.orange).padding(.horizontal, 8)
                            }
                        }.background(.bar)
                    } else if laptop && geometry.size.width >= 600 && !presentation.fullscreen {
                        LaptopDeckView(vm: vm).frame(height: min(360, geometry.size.height * 0.44))
                    }
                    if !presentation.fullscreen {
                    ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 8) {
                        Button("Esc") { keyboard.key(0x29) }.frame(minWidth: 38, minHeight: 44)
                        Button { toggleNativeKeyboard() } label: { Label("iOS", systemImage: "keyboard") }
                            .frame(minHeight: 44).accessibilityLabel("Toggle iOS keyboard")
                        Button { toggleWindowsKeyboard() } label: { Label("Keys", systemImage: "keyboard") }
                            .frame(minHeight: 44).accessibilityLabel("Toggle Windows keyboard")
                        Spacer(minLength: 0)
                        Button(vm.trackpadMode ? "Trackpad" : "Touch") { vm.trackpadMode.toggle() }.frame(minHeight: 44)
                        if presentation.fullscreen {
                            Button("Hide") { presentation.toggleControls() }.frame(minHeight: 44)
                                .accessibilityLabel("Hide session controls")
                        }
                    }.font(.subheadline).frame(minWidth: max(0, geometry.size.width - 24)).padding(.horizontal, 12)
                    }.lintelGlass(radius: 16)
                    }
                }
            }
            .onAppear {
                WinIOSBridge.shared.updateScreenSize(UIScreen.main.bounds.size, scale: UIScreen.main.scale)
                refreshExternalDisplay()
            }
            .onChange(of: geometry.size) { _, _ in WinIOSBridge.shared.updateScreenSize(UIScreen.main.bounds.size, scale: UIScreen.main.scale) }
        }
        .ignoresSafeArea(presentation.fullscreen ? .container : [], edges: .all)
        .statusBarHidden(presentation.fullscreen)
        .preferredColorScheme(.dark)
        .onDisappear { keyboard.reset(); PointerController.shared.reset(); vm.systemKeyboardVisible = false }
        .onChange(of: vm.isVMRunning) { _, running in
            if running {
                presentation.sessionStarted()
                if screenAwareDisplay { presentation.setFullscreen(true) }
            }
            else { keyboard.reset(); showWindowsKeyboard = false; vm.systemKeyboardVisible = false; presentation.sessionStopped() }
        }
        .onReceive(NotificationCenter.default.publisher(for: UIScreen.didConnectNotification)) { _ in refreshExternalDisplay() }
        .onReceive(NotificationCenter.default.publisher(for: UIScreen.didDisconnectNotification)) { _ in refreshExternalDisplay() }
        .onChange(of: scenePhase) { _, phase in
            if phase != .active { keyboard.reset(); PointerController.shared.reset(); vm.systemKeyboardVisible = false }
        }
        .onReceive(NotificationCenter.default.publisher(for: UIResponder.keyboardDidHideNotification)) { _ in
            vm.systemKeyboardVisible = false
        }
        .confirmationDialog("Force stop Windows? Unsaved work may be lost.", isPresented: $confirmStop, titleVisibility: .visible) {
            Button("Force stop", role: .destructive) { WinIOSBridge.shared.stopVM() }
        }
        .alert(item: $vm.pendingGuestURL) { item in
            Alert(title: Text("Open a Windows link in Safari?"), message: Text(item.url.absoluteString),
                  primaryButton: .default(Text("Open")) { vm.activeSafariURL = item }, secondaryButton: .cancel())
        }
        .fileImporter(isPresented: $sharePicker, allowedContentTypes: [.data], allowsMultipleSelection: true) { result in
            switch result {
            case .failure(let error): shareMessage = error.localizedDescription; showShareMessage = true
            case .success(let urls):
                guard !urls.isEmpty else { return }
                shareBusy = true
                Task {
                    do {
                        let links = try await sharedFileImporter.importFiles(urls)
                        shareMessage = "Files copied to Lintel’s Shared folder. Once Windows networking and NetKVM work, open each address in a Windows browser:\n\n" + links.joined(separator: "\n")
                    } catch {
                        shareMessage = "Import failed: \(error.localizedDescription)\nSome earlier files may already have been copied. Existing files were not replaced."
                    }
                    shareBusy = false; showShareMessage = true
                }
            }
        }
        .alert("Windows files", isPresented: $showShareMessage) { Button("OK", role: .cancel) {} } message: { Text(shareMessage) }
        .sheet(item: $vm.activeSafariURL) { item in SafariSheet(url: item.url) }
        .sheet(isPresented: $showSetup, onDismiss: vm.syncFromBridge) { GuidedMachineSetup(vm: vm) }
        .sheet(isPresented: $showSettings, onDismiss: vm.syncFromBridge) { LintelSettings(vm: vm) }
        .sheet(isPresented: $showJIT, onDismiss: vm.syncFromBridge) {
            NavigationStack {
                JITSetup(vm: vm)
                    .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { showJIT = false } } }
            }
        }
    }
    private func controlsMenu(viewportSize: CGSize) -> some View {
Menu {
                        Button(presentation.fullscreen ? "Exit fullscreen" : "Enter fullscreen", systemImage: presentation.fullscreen ? "arrow.down.right.and.arrow.up.left" : "arrow.up.left.and.arrow.down.right") {
                            presentation.setFullscreen(!presentation.fullscreen)
                        }.disabled(!vm.isVMRunning)
                        if presentation.fullscreen {
                            Button(fillDisplay ? "Show whole desktop (Fit)" : "Fill screen (crops edges)", systemImage: "aspectratio") { fillDisplay.toggle() }.disabled(screenAwareDisplay)
                        }
                        Button("Import files for Windows…", systemImage: "square.and.arrow.down") { sharePicker = true }.disabled(shareBusy)
                        Button("Network driver & settings", systemImage: "gearshape") { showSettings = true }
                        if presentation.displayConnected {
                            Label("External display detected", systemImage: "tv")
                        }
                        Button("Switch layout", systemImage: "laptopcomputer") { vm.cyclePostureMode(viewportSize: viewportSize) }
                        Button(vm.trackpadMode ? "Use direct touch" : "Use trackpad", systemImage: "hand.draw") { vm.trackpadMode.toggle() }
                        Button(vm.systemKeyboardVisible ? "Hide iOS keyboard" : "Show iOS keyboard", systemImage: "keyboard") { toggleNativeKeyboard() }.disabled(!vm.isVMRunning)
                        Button(showWindowsKeyboard ? "Hide Windows keyboard" : "Show Windows keyboard", systemImage: "keyboard") { toggleWindowsKeyboard() }.disabled(!vm.isVMRunning)
                        Button("Windows key") { WinIOSBridge.shared.sendWindowsKey() }.disabled(!vm.isVMRunning)
                        Button("Ctrl–Alt–Delete") { WinIOSBridge.shared.sendCtrlAltDel() }.disabled(!vm.isVMRunning)
                        Button("Request shutdown", systemImage: "power") { WinIOSBridge.shared.pressPowerButton() }.disabled(!vm.isVMRunning)
                        Button("Force stop…", role: .destructive) { confirmStop = true }.disabled(!vm.isVMRunning)
                    } label: { Image(systemName: "ellipsis.circle").frame(width: 44, height: 44) }
                        .accessibilityLabel("Session controls")
    }

    // Controls float over the guest instead of resizing its display in fullscreen.
    private func fullscreenControls(viewportSize: CGSize, insets: EdgeInsets) -> some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                Button { dismiss() } label: {
                    Image(systemName: "chevron.down").frame(width: 44, height: 44)
                }.accessibilityLabel("Back to library; keep session running")
                VStack(alignment: .leading, spacing: 2) {
                    Text("Windows 11").font(.headline)
                    Text(screenAwareDisplay ? "Screen-matched · full desktop" : (fillDisplay ? "Fill · edges cropped" : "Fit · full desktop"))
                        .font(.caption).foregroundStyle(.secondary)
                }
                Spacer(minLength: 0)
                Button { presentation.setFullscreen(false) } label: {
                    Image(systemName: "arrow.down.right.and.arrow.up.left").frame(width: 44, height: 44)
                }.accessibilityLabel("Exit fullscreen")
                controlsMenu(viewportSize: viewportSize)
            }
            .padding(.horizontal, 8).lintelGlass(radius: 24)
            Spacer(minLength: 0)
            if !showWindowsKeyboard && !vm.systemKeyboardVisible {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 16) {
                        Button("Esc") { keyboard.key(0x29) }
                        Button { WinIOSBridge.shared.sendWindowsKey() } label: { Label("Windows", systemImage: "square.grid.2x2") }
                        Button { toggleNativeKeyboard() } label: { Label("Type", systemImage: "keyboard") }
                        Button { toggleWindowsKeyboard() } label: { Label("Keys", systemImage: "keyboard") }
                        Button { vm.trackpadMode.toggle() } label: { Label(vm.trackpadMode ? "Trackpad" : "Touch", systemImage: "hand.draw") }
                        Button { fillDisplay.toggle() } label: { Label(fillDisplay ? "Fit" : "Fill", systemImage: "aspectratio") }
                            .disabled(screenAwareDisplay)
                            .accessibilityHint(fillDisplay ? "Show the entire Windows desktop with borders." : "Fill the screen without stretching; some edges are cropped.")
                        Button { presentation.toggleControls() } label: { Label("Hide", systemImage: "eye.slash") }
                    }.font(.subheadline.weight(.medium))
                        .buttonStyle(.plain)
                        .frame(minHeight: 48).padding(.horizontal, 16)
                }.lintelGlass(radius: 24)
            }
        }
        .padding(.leading, max(12, insets.leading))
        .padding(.trailing, max(12, insets.trailing))
        .padding(.top, max(12, insets.top))
        .padding(.bottom, max(12, insets.bottom))
    }

    private func refreshExternalDisplay() {
        let connected = UIScreen.screens.contains { $0 != UIScreen.main }
        presentation.externalDisplayChanged(connected, running: vm.isVMRunning)
    }
    private func toggleNativeKeyboard() {
        showWindowsKeyboard = false
        keyboard.clearModifiers()
        vm.systemKeyboardVisible.toggle()
    }
    private func toggleWindowsKeyboard() {
        vm.systemKeyboardVisible = false
        keyboard.clearModifiers()
        showWindowsKeyboard.toggle()
    }
}
