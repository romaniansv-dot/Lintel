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
    @State private var importName = ""
    @State private var importID: UUID?
    @State private var message = ""
    @State private var importTask: Task<Void, Never>?
    private let importer = MachineImporter()
    private var firmware: Bool { entries.filter { $0.name.hasSuffix(".fd") && $0.present }.count == 2 }
    private var disk: MachineFiles.Entry? { entries.first { !$0.name.hasSuffix(".fd") && $0.present } }
    private var hasBothDisks: Bool { entries.filter { !$0.name.hasSuffix(".fd") && $0.present }.count == 2 }
    private var availableStorage: String {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        guard let values = try? documents.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]),
              let bytes = values.volumeAvailableCapacityForImportantUsage else { return "Unavailable" }
        return ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
    }
    private var count: Int { (firmware ? 1 : 0) + (disk != nil ? 1 : 0) + (vm.isJITLive ? 1 : 0) }
    private var locked: Bool { importing || downloads.isBusy || vm.isVMRunning || vm.isUnpacking }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(count == 3 && vm.machineReady ? "Setup checks complete." : "Let’s set up Windows.")
                            .font(.system(.largeTitle, design: .rounded, weight: .bold))
                            .fixedSize(horizontal: false, vertical: true)
                        Text("\(count) of 3 steps ready · Your existing files are kept.").foregroundStyle(.secondary)
                        ProgressView(value: Double(count), total: 3)
                            .accessibilityLabel("Setup progress").accessibilityValue("\(count) of 3 steps ready")
                    }
                    if !message.isEmpty {
                        Text(message).font(.subheadline).textSelection(.enabled)
                            .frame(maxWidth: .infinity, alignment: .leading).padding(16)
                            .background(Color(uiColor: .secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 16))
                    }
                    card("1", "Windows disk", icon: "internaldrive", ready: disk != nil) {
                        if let disk {
                            Label(disk.name, systemImage: "doc.fill").font(.subheadline.monospaced())
                            Text("\(disk.detail) · File found, but Windows boot is not verified.").font(.footnote).foregroundStyle(.secondary)
                            if hasBothDisks {
                                Label("Both formats are present. Lintel uses windows11.img; the packed file is kept.", systemImage: "info.circle")
                                    .font(.footnote).foregroundStyle(.secondary)
                            }
                            Button("Import other machine files", systemImage: "folder") { picker = true }
                                .frame(minHeight: 44).disabled(locked)
                        } else {
                            Text("Choose your prepared .hvsparse or .img file. You only need one disk format.")
                                .font(.subheadline).foregroundStyle(.secondary)
                            Button("Choose file from Files", systemImage: "folder") { picker = true }
                                .buttonStyle(.borderedProminent).frame(minHeight: 48).disabled(locked)
                            NavigationLink("I need to prepare a disk") { DiskPreparationOptions(vm: vm) }
                                .frame(minHeight: 44).disabled(locked)
                            Text("An ISO is installation media; it must be prepared before Windows can start.")
                                .font(.footnote).foregroundStyle(.secondary)
                        }
                    }
                    card("2", "Firmware", icon: "cpu", ready: firmware) {
                        ForEach(entries.filter { $0.name.hasSuffix(".fd") }) { file in
                            LabeledContent(file.name, value: file.present ? file.detail : "Missing").font(.subheadline.monospaced())
                        }
                        if firmware {
                            Text("Existing firmware and NVRAM will not be reset.").font(.footnote).foregroundStyle(.secondary)
                        } else {
                            NavigationLink("Download missing firmware") { DownloadsCenter(vm: vm) }
                                .frame(minHeight: 44).disabled(locked)
                        }
                    }
                    card("3", "JIT acceleration", icon: "bolt.fill", ready: vm.isJITLive) {
                        Text(vm.isJITLive ? "Executable-code self-test passed in this app process." : "JIT must be enabled before Windows can start.")
                            .font(.subheadline).foregroundStyle(.secondary)
                        NavigationLink(vm.isJITLive ? "View JIT details" : "Set up JIT and pairing") { JITSetup(vm: vm) }
                            .frame(minHeight: 44).disabled(locked)
                    }
                    LabeledContent("Estimated available storage", value: availableStorage).font(.subheadline)
                    Text("Importing makes a copy and needs approximately the file’s size in additional storage. Preparing the disk later needs more. Your original and existing machine files are not overwritten.")
                        .font(.footnote).foregroundStyle(.secondary)
                    DisclosureGroup("Device details and support") {
                        VStack(alignment: .leading, spacing: 8) {
                            DeviceHealthCard(vm: vm)
                            ShareLink(item: MachineDiagnostics.report(vm: vm)) {
                                Label("Share setup report", systemImage: "square.and.arrow.up").frame(minHeight: 44)
                            }
                            Text("Review the report before sharing device and runtime details.").font(.footnote).foregroundStyle(.secondary)
                        }.padding(.top, 10)
                    }
                    if count == 3 && !vm.machineReady {
                        Text("Files were detected, but the machine is not ready. Check the disk and firmware files.")
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                    if count == 3 && vm.machineReady {
                        Text("These checks do not guarantee that Windows will boot.").font(.footnote).foregroundStyle(.secondary)
                        Button("Done — return home") { dismiss() }.buttonStyle(.borderedProminent).frame(minHeight: 48)
                    }
                }.padding(20).frame(maxWidth: 760).frame(maxWidth: .infinity)
            }
            .background(Color(uiColor: .systemGroupedBackground))
            .safeAreaInset(edge: .bottom, spacing: 0) {
                if importing { importStatus }
            }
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
                    let currentImport = UUID()
                    importID = currentImport
                    importing = true; vm.isImportingMachine = true; progress = 0; importBytes = ""; importName = ""; message = ""
                    importTask = Task {
                        defer { importID = nil; importTask = nil; importing = false; vm.isImportingMachine = false; refresh() }
                        do {
                            let n = try await importer.importFiles(urls) { name, done, total in
                                Task { @MainActor in
                                    guard importID == currentImport else { return }
                                    importName = name
                                    progress = total > 0 ? min(1, max(0, Double(done) / Double(total))) : 0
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
    private var importStatus: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(alignment: .firstTextBaseline) {
                Text(progress >= 1 ? "Finishing this file…" : "Importing…").font(.subheadline.bold())
                Spacer(minLength: 8)
                Text("\(Int(progress * 100))%").font(.subheadline.monospacedDigit().bold())
            }
            ProgressView(value: progress).accessibilityLabel("Import progress")
            if !importName.isEmpty { Text(importName).font(.footnote.monospaced()).lineLimit(1) }
            if !importBytes.isEmpty { Text(importBytes).font(.footnote.monospacedDigit()).foregroundStyle(.secondary) }
            HStack {
                Text("Keep Lintel open.").font(.footnote).foregroundStyle(.secondary)
                Spacer()
                Button("Cancel", role: .destructive) { importTask?.cancel() }.frame(minHeight: 44)
            }
        }.padding(.horizontal, 20).padding(.top, 12).padding(.bottom, 4)
            .frame(maxWidth: .infinity, alignment: .leading).background(.regularMaterial)
    }
    private func refresh() { entries = MachineFiles.inventory(); vm.syncFromBridge() }
    private func card<Content: View>(_ number: String, _ title: String, icon: String, ready: Bool, @ViewBuilder content: () -> Content) -> some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 12) {
                Image(systemName: icon).font(.body.weight(.semibold)).foregroundStyle(.blue)
                    .frame(width: 42, height: 42).background(Color.blue.opacity(0.1), in: RoundedRectangle(cornerRadius: 12))
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 2) {
                    Text("STEP \(number)").font(.caption.bold()).foregroundStyle(.secondary)
                    Text(title).font(.headline)
                }
                Spacer(minLength: 4)
                Text(ready ? "Ready" : "Needed").font(.caption.bold())
                    .foregroundStyle(ready ? Color.green : Color.orange)
            }
            content()
        }.padding(20).frame(maxWidth: .infinity, alignment: .leading)
            .background(Color(uiColor: .secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 20))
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
                Text("Experimental cloud preparation without a Mac. Requires a Microsoft ARM64 ISO URL + SHA-256, a private repository, a repository-scoped GitHub token entered only in the app, and sufficient runner storage/Actions allowance. Not yet tested end-to-end with real media.").font(.footnote).foregroundStyle(.secondary)
                Link("Get Windows 11 ARM64 from Microsoft", destination: URL(string: "https://www.microsoft.com/software-download/windows11arm64")!)
                Link("Mac disk preparation instructions", destination: URL(string: "https://github.com/romaniansv-dot/Lintel/blob/remake/windows-first/docs/WINDOWS.md")!)
            }
            Section("What does not install Windows") {
                Text("Downloading firmware again, renaming an ISO, or creating an empty disk does not create an installed Windows PC. Your firmware and JIT state are kept. Use your own Windows license.")
            }
        }.navigationTitle("Get a Windows disk")
    }
}