// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UIKit
import Combine

@MainActor
final class ConverterSession: ObservableObject {
    // No emulator, guest execution, or JIT in this application.
    let isVMRunning = false
    let isUnpacking = false
    @Published var isImportingMachine = false {
        didSet { UIApplication.shared.isIdleTimerDisabled = isImportingMachine }
    }
    func transferFinished() { RuntimeDownloads.shared.refresh() }
}

@main
struct WindowsConverterApp: App {
    @StateObject private var session = ConverterSession()
    var body: some Scene {
        WindowGroup { ConverterHome(session: session) }
    }
}

struct ConverterHome: View {
    @ObservedObject var session: ConverterSession
    @ObservedObject private var downloads = RuntimeDownloads.shared
    @Environment(\.scenePhase) private var scenePhase
    @State private var showConverter = false
    @State private var confirmFirmware = false
    private var locked: Bool { session.isImportingMachine || downloads.isBusy }
    private var ready: [MachineFiles.Entry] { downloads.inventory.filter { $0.present } }
    var body: some View {
        NavigationStack {
            List {
                Section {
                    Label("Windows Converter", systemImage: "externaldrive.badge.icloud")
                        .font(.largeTitle.bold()).minimumScaleFactor(0.65).lineLimit(1)
                    Text("Your ISO in. Your Windows files out.").font(.title3)
                    Label("Cloud-backed · Experimental", systemImage: "exclamationmark.triangle")
                        .font(.callout.weight(.semibold)).foregroundStyle(.orange)
                    Text("This app does NOT prepare Windows on the iPad. It needs your private GitHub Windows conversion repository and token. It uploads your ISO only after you confirm. Installing this IPA does not remove that requirement.")
                        .font(.callout).foregroundStyle(.secondary)
                }
                Section("1 · Prepare Windows") {
                    Button { showConverter = true } label: {
                        Label("Choose ISO / resume conversion", systemImage: "opticaldisc").frame(minHeight: 44)
                    }.disabled(locked)
                    Text("Windows 11 ARM64 ISO only. Keep the app open. No JIT is needed by this converter; JIT is only needed later by the emulator.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("2 · Export to Files or Lintel") {
                    if ready.isEmpty {
                        ContentUnavailableView("No prepared files yet", systemImage: "externaldrive",
                            description: Text("After conversion, save windows11.hvsparse and any missing firmware to Files, then import them in Lintel."))
                    } else {
                        ForEach(ready) { item in
                            ShareLink(item: MachineFiles.directory.appendingPathComponent(item.name)) {
                                HStack {
                                    Label(item.name, systemImage: "square.and.arrow.up")
                                    Spacer()
                                    Text(item.detail).font(.caption).foregroundStyle(.secondary)
                                }.frame(minHeight: 44)
                            }.disabled(locked)
                        }
                        ShareLink(items: ready.map { MachineFiles.directory.appendingPathComponent($0.name) }) {
                            Label("Share all prepared files", systemImage: "square.and.arrow.up.on.square").frame(minHeight: 44)
                        }.disabled(locked)
                    }
                    Text("Use Share → Save to Files. Lintel needs code.fd, vars.fd and ONE Windows disk, not both disk formats. Preserve firmware already installed in Lintel. This app has its own separate Files folder; deleting this app deletes its unsaved files.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
                Section("Firmware and recovery") {
                    Button("Download only missing firmware", systemImage: "arrow.down.circle") { confirmFirmware = true }
                        .frame(minHeight: 44).disabled(locked)
                    if downloads.isBusy {
                        if let progress = downloads.progress { ProgressView(value: progress) } else { ProgressView() }
                        Button("Cancel firmware download", role: .destructive) { downloads.cancel() }
                    }
                    Text(downloads.status).font(.callout).textSelection(.enabled)
                    Button("Refresh exported files", systemImage: "arrow.clockwise") { downloads.refresh() }.disabled(locked)
                }
                Section("Before you begin") {
                    Text("Use official media and your own Windows license. The private runner needs at least 40 GB free after ISO upload; standard runners may be too small. GitHub Actions/storage/transfer charges can apply. Files are visible to readers of your private repository. Failed transfers may persist until you delete their private release.")
                    Text("A successful app build is not proof of Windows preparation or boot. No full real-media conversion, physical-iPad UI test, or Windows boot has been verified. This application is not an offline WIM/ESD-to-bootable-disk engine.").foregroundStyle(.secondary)
                    Link("Backend setup and limitations", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/ISO-IMPORT.md")!)
                }.font(.footnote)
            }
            .navigationTitle("Converter").navigationBarTitleDisplayMode(.inline)
            .onAppear { downloads.refresh() }
            .onChange(of: scenePhase) { _, phase in if phase == .active { downloads.refresh() } }
            .sheet(isPresented: $showConverter, onDismiss: { downloads.refresh() }) {
                ISOImportView(vm: session, source: nil)
                    .safeAreaInset(edge: .bottom) {
                        HStack {
                            Text("Return here to export the completed disk.").font(.footnote)
                            Spacer()
                            Button("Done") { showConverter = false }.disabled(locked)
                        }.padding().background(.regularMaterial)
                    }
            }
            .confirmationDialog("Download firmware from QEMU?", isPresented: $confirmFirmware, titleVisibility: .visible) {
                Button("Download and verify missing files") { downloads.installFirmware() }
            } message: {
                Text("Contacts the pinned QEMU source, verifies fingerprints and SHA-256, and expands up to 128 MB of firmware. Existing files are not overwritten. No ISO or Windows disk is downloaded by this button.")
            }
        }
    }
}
