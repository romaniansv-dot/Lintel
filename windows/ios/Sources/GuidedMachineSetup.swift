// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UniformTypeIdentifiers

struct GuidedMachineSetup: View {
    @ObservedObject var vm: VMViewModel
    @Environment(\.dismiss) private var dismiss
    @ObservedObject private var downloads = RuntimeDownloads.shared
    @State private var entries = MachineFiles.inventory()
    @State private var picker = false
    @State private var selectedISO: ISOSelection?
    @State private var importing = false
    @State private var progress = 0.0
    @State private var importBytes = ""
    @State private var message = ""
    @State private var importTask: Task<Void, Never>?
    private let importer = MachineImporter()
    private var firmware: Bool { entries.filter { $0.name.hasSuffix(".fd") && $0.present }.count == 2 }
    private var disk: MachineFiles.Entry? { entries.first { !$0.name.hasSuffix(".fd") && $0.present } }
    private var count: Int { (firmware ? 1 : 0) + (disk != nil ? 1 : 0) + (vm.isJITLive ? 1 : 0) }
    private var locked: Bool { importing || downloads.isBusy || vm.isVMRunning || vm.isUnpacking }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    Text(count == 3 ? "Ready for your first boot." : "Let’s finish your PC.")
                        .font(.system(.largeTitle, design: .rounded, weight: .bold))
                        .fixedSize(horizontal: false, vertical: true)
                    Text("\(count) of 3 ready · Firmware + one Windows disk + JIT").foregroundStyle(.secondary)
                    ProgressView(value: Double(count), total: 3)
                    if disk == nil {
                        VStack(alignment: .leading, spacing: 12) {
                            Label("Only the Windows disk is missing", systemImage: "internaldrive").font(.headline)
                            Text("You do not need both .img and .hvsparse. They are two ways to transfer the same Windows disk. Your firmware and JIT are separate requirements.")
                            Button("Import Windows ISO or prepared disk", systemImage: "folder") { picker = true }
                                .buttonStyle(.borderedProminent).frame(minHeight: 44).disabled(locked)
                            NavigationLink("Get or prepare a Windows disk") { DiskPreparationOptions(vm: vm) }
                                .frame(minHeight: 44).disabled(locked)
                        }.padding(20).background(.blue.opacity(0.08), in: RoundedRectangle(cornerRadius: 16))
                    }
                    card("1 · Firmware", ready: firmware) {
                        ForEach(entries.filter { $0.name.hasSuffix(".fd") }) { file in
                            LabeledContent(file.name, value: file.present ? file.detail : "Missing").font(.subheadline.monospaced())
                        }
                        if firmware { Text("Already installed. Existing firmware and NVRAM will not be reset.").font(.footnote).foregroundStyle(.secondary) }
                        else { NavigationLink("Download missing firmware") { DownloadsCenter(vm: vm) }.frame(minHeight: 44) }
                    }
                    card("2 · Windows disk", ready: disk != nil) {
                        if let disk {
                            Label(disk.name, systemImage: "internaldrive.fill").font(.body.monospaced())
                            Text(disk.detail).foregroundStyle(.secondary)
                            Text("Disk found, not boot-verified. Windows setup and boot are checked when you launch.").font(.footnote).foregroundStyle(.secondary)
                        } else {
                            Text("One prepared disk is required. An ISO is installation media, not an installed PC.").foregroundStyle(.secondary)
                            NavigationLink("Choose a preparation route") { DiskPreparationOptions(vm: vm) }.frame(minHeight: 44)
                        }
                        Button("Import files", systemImage: "square.and.arrow.down") { picker = true }.frame(minHeight: 44).disabled(locked)
                    }
                    card("3 · JIT acceleration", ready: vm.isJITLive) {
                        Text(vm.isJITLive ? "Executable-code self-test passed in this process." : vm.jitStatusText).foregroundStyle(.secondary)
                        NavigationLink(vm.isJITLive ? "View JIT diagnostics" : "Set up JIT") { JITSetup(vm: vm) }.frame(minHeight: 44)
                    }
                    if importing {
                        ProgressView("Importing · \(Int(progress * 100))%", value: progress)
                        if !importBytes.isEmpty { Text(importBytes).font(.footnote).foregroundStyle(.secondary) }
                        Button("Cancel import", role: .destructive) { importTask?.cancel() }.frame(minHeight: 44)
                    }
                    if !message.isEmpty { Text(message).textSelection(.enabled) }
                    DeviceHealthCard(vm: vm)
                    Text("Keep Lintel open during imports. Importing copies the file and needs roughly its size in additional free storage; unpacking Windows later needs more. Completed files are kept. Existing files are never overwritten.").font(.footnote).foregroundStyle(.secondary)
                    ShareLink(item: MachineDiagnostics.report(vm: vm)) { Label("Share setup report", systemImage: "square.and.arrow.up").frame(minHeight: 44) }
                    if count == 3 { Button("Done — open the machine") { dismiss() }.buttonStyle(.borderedProminent).frame(minHeight: 44) }
                }.padding(24).frame(maxWidth: 760).frame(maxWidth: .infinity)
            }
            .background(Color(uiColor: .systemGroupedBackground))
            .navigationTitle("Set up Windows").navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("Done") { dismiss() }.disabled(importing) } }
            .interactiveDismissDisabled(importing)
            .onAppear { refresh() }
            .onChange(of: downloads.isBusy) { _, _ in refresh() }
            .sheet(item: $selectedISO, onDismiss: refresh) { item in ISOImportView(vm: vm, source: item.url) }
            .fileImporter(isPresented: $picker, allowedContentTypes: [.data], allowsMultipleSelection: true) { result in
                switch result {
                case .failure(let error): message = error.localizedDescription
                case .success(let urls):
                    if urls.count == 1, let file = urls.first, file.pathExtension.lowercased() == "iso" { selectedISO = ISOSelection(url: file); return }
                    if urls.contains(where: { $0.pathExtension.lowercased() == "iso" }) { message = "Import one ISO at a time, separately from prepared machine files."; return }
                    importing = true; vm.isImportingMachine = true; progress = 0; importBytes = ""; message = ""
                    importTask = Task {
                        defer { importing = false; vm.isImportingMachine = false; refresh() }
                        do {
                            let n = try await importer.importFiles(urls) { _, done, total in
                                Task { @MainActor in
                                    progress = total > 0 ? Double(done) / Double(total) : 0
                                    let copied = ByteCountFormatter.string(fromByteCount: done, countStyle: .file)
                                    let size = ByteCountFormatter.string(fromByteCount: total, countStyle: .file)
                                    importBytes = "Copied \(copied) of \(size)"
                                }
                            }
                            message = "Imported \(n) file(s). Supported disk filenames were normalized automatically."
                        } catch is CancellationError { message = "Import cancelled. Completed files are kept; incomplete output was removed." }
                        catch { message = error.localizedDescription }
                    }
                }
            }
        }
    }
    private func refresh() { entries = MachineFiles.inventory(); vm.syncFromBridge() }
    private func card<Content: View>(_ title: String, ready: Bool, @ViewBuilder content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack {
                Label(title, systemImage: ready ? "checkmark.circle.fill" : "circle.dashed").font(.headline)
                Spacer()
                Text(ready ? "Ready" : "Needed").font(.subheadline.bold()).foregroundStyle(ready ? Color.green : Color.orange)
            }
            content()
        }.padding(20).background(.background, in: RoundedRectangle(cornerRadius: 16))
    }
}

struct DiskPreparationOptions: View {
    @ObservedObject var vm: VMViewModel
    var body: some View {
        List {
            Section {
                Text("One disk. Three ways to get it.").font(.title2.bold())
                Text("The missing file is Windows itself—not another firmware download. You need one prepared .img OR .hvsparse disk, not both.")
            }
            Section("I already have a prepared disk") {
                Text("Go back and choose Import files. Any supported .img or .hvsparse filename is normalized after validation. Extract ZIP archives in Files first.")
                NavigationLink("Download a prepared disk by URL") { DownloadsCenter(vm: vm) }
            }
            Section("I only have Windows installation media") {
                NavigationLink("Import an ISO and convert automatically") { ISOImportView(vm: vm, source: nil) }
                NavigationLink { CloudWindowsPreparation() } label: { Label("Prepare from an ISO in private GitHub", systemImage: "cloud") }
                Text("Experimental offline preparation without a Mac. Requires a Microsoft ARM64 ISO URL + SHA-256, a private repository, a repository-scoped GitHub token entered only in the app, and sufficient runner storage/Actions allowance. Not yet tested end-to-end with real media.").font(.footnote).foregroundStyle(.secondary)
                Link("Get Windows 11 ARM64 from Microsoft", destination: URL(string: "https://www.microsoft.com/software-download/windows11arm64")!)
                Link("Mac disk preparation instructions", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/WINDOWS.md")!)
            }
            Section("What does not install Windows") {
                Text("Downloading firmware again, renaming an ISO, or creating an empty disk does not create an installed Windows PC. Your firmware and JIT state are kept. Use your own Windows license.")
            }
        }.navigationTitle("Get a Windows disk")
    }
}