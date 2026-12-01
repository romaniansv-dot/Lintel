// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import SwiftUI
import UniformTypeIdentifiers

@MainActor
final class ISOConverter: ObservableObject {
    @Published private(set) var busy = false
    @Published private(set) var status = "Select your Windows 11 ARM64 ISO."
    @Published private(set) var progress: Double?
    @Published private(set) var transferURL: URL?
    @Published private(set) var runURL: URL?
    @Published private(set) var hasPending = UserDefaults.standard.data(forKey: "lintel.pendingISO") != nil
    private var operation: Task<Void, Never>?
    private let session = URLSession(configuration: .ephemeral, delegate: ISORequestPolicy(), delegateQueue: nil)
    private let importer = MachineImporter()
    private let key = "lintel.pendingISO"
    private func background<T: Sendable>(_ work: @escaping @Sendable () throws -> T) async throws -> T {
        let task = Task.detached(priority: .utility, operation: work)
        return try await withTaskCancellationHandler(operation: { try await task.value }, onCancel: { task.cancel() })
    }
    private func request(_ path: String, repo: String, token: String, method: String = "GET", body: [String: Any]? = nil, binary: Bool = false) throws -> URLRequest {
        guard let url = URL(string: "https://api.github.com/repos/" + repo + path), url.host == "api.github.com" else { throw SetupFailure("Invalid GitHub request.") }
        var r = URLRequest(url: url); r.httpMethod = method; r.timeoutInterval = 120
        r.setValue("Bearer " + token, forHTTPHeaderField: "Authorization")
        r.setValue(binary ? "application/octet-stream" : "application/vnd.github+json", forHTTPHeaderField: "Accept")
        r.setValue("2022-11-28", forHTTPHeaderField: "X-GitHub-Api-Version")
        if let body { r.httpBody = try JSONSerialization.data(withJSONObject: body); r.setValue("application/json", forHTTPHeaderField: "Content-Type") }
        return r
    }
    private func checked(_ response: URLResponse) throws {
        guard let code = (response as? HTTPURLResponse)?.statusCode, (200...299).contains(code) else { throw SetupFailure("GitHub HTTP \((response as? HTTPURLResponse)?.statusCode ?? 0). Check private repository access and Contents/Actions read-write token permissions. Credentials are not included in this message.") }
    }
    private func json(_ path: String, repo: String, token: String, method: String = "GET", body: [String: Any]? = nil) async throws -> Any {
        let (data, response) = try await session.data(for: request(path, repo: repo, token: token, method: method, body: body))
        try checked(response); guard data.count <= 1024 * 1024 else { throw SetupFailure("Oversized GitHub metadata.") }
        if data.isEmpty { return [:] }; return try JSONSerialization.jsonObject(with: data)
    }
    private func assets(_ release: Int, repo: String, token: String) async throws -> [[String: Any]] {
        var all: [[String: Any]] = []
        for page in 1...11 {
            guard let batch = try await json("/releases/\(release)/assets?per_page=100&page=\(page)", repo: repo, token: token) as? [[String: Any]] else { throw SetupFailure("Invalid asset listing.") }
            all += batch; if batch.count < 100 { return all }
        }
        throw SetupFailure("Too many transfer parts.")
    }
    private func upload(_ path: URL, name: String, release: Int, repo: String, token: String) async throws {
        let size = try path.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 0
        guard size > 0, size <= 67_108_864 else { throw SetupFailure("Invalid ISO upload part.") }
        let url = URL(string: "https://uploads.github.com/repos/\(repo)/releases/\(release)/assets?name=\(name)")!
        var request = URLRequest(url: url); request.httpMethod = "POST"; request.timeoutInterval = 600
        request.setValue("Bearer " + token, forHTTPHeaderField: "Authorization"); request.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
        let (_, response) = try await session.upload(for: request, fromFile: path); try checked(response)
    }
    private func download(_ asset: [String: Any], limit: Int64, repo: String, token: String) async throws -> URL {
        guard let id = asset["id"] as? Int, let bytes = asset["size"] as? Int64, bytes > 0, bytes <= limit else { throw SetupFailure("Invalid release asset size.") }
        let (file, response) = try await session.download(for: request("/releases/assets/\(id)", repo: repo, token: token, binary: true))
        do {
            try checked(response)
            let actual = try file.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 0
            guard Int64(actual) == bytes else { throw SetupFailure("Downloaded release asset size mismatch.") }
            return file
        } catch { try? FileManager.default.removeItem(at: file); throw error }
    }
    func cancel() { operation?.cancel(); status = "Cancelling locally. A dispatched GitHub job continues; its private release may retain files until you delete it." }
    func start(source: URL?, repository: String, token: String, vm: VMViewModel, resume: Bool = false) {
        guard !busy, !vm.isVMRunning, !vm.isUnpacking, !vm.isImportingMachine, !RuntimeDownloads.shared.isBusy else { status = "Stop the VM and wait for other imports/downloads first."; return }
        let repo = repository.trimmingCharacters(in: .whitespacesAndNewlines)
        let parts = repo.split(separator: "/", omittingEmptySubsequences: false)
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")
        guard parts.count == 2, parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." && String($0).rangeOfCharacter(from: allowed.inverted) == nil }), !token.isEmpty else { status = "Enter a private owner/repository and scoped token."; return }
        busy = true; vm.isImportingMachine = true; progress = nil
        operation = Task {
            defer { busy = false; vm.isImportingMachine = false; vm.syncFromBridge(); RuntimeDownloads.shared.refresh(); operation = nil }
            let scratch = FileManager.default.temporaryDirectory.appendingPathComponent("iso-" + UUID().uuidString, isDirectory: true)
            let access = source?.startAccessingSecurityScopedResource() ?? false
            defer { if access { source?.stopAccessingSecurityScopedResource() }; try? FileManager.default.removeItem(at: scratch) }
            do {
                guard !MachineFiles.inventory().contains(where: { !$0.name.hasSuffix(".fd") && $0.present }) else { throw SetupFailure("A Windows disk is already installed. Nothing was overwritten. Back it up/manage it in Files before preparing a replacement.") }
                guard let metadata = try await json("", repo: repo, token: token) as? [String: Any], metadata["private"] as? Bool == true else { throw SetupFailure("ISO conversion requires a PRIVATE copy of Lintel containing remake/windows-first and the updated build workflow. The current public repository is not a safe upload destination.") }
                try FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)
                let pending: PendingISO
                if resume {
                    guard let stored = UserDefaults.standard.data(forKey: key), let value = try? JSONDecoder().decode(PendingISO.self, from: stored), value.repository == repo else { throw SetupFailure("No pending conversion for this repository. Select your ISO to begin.") }
                    pending = value
                } else {
                    guard let source else { throw SetupFailure("Select a Windows ARM64 ISO first.") }
                    status = "Validating ISO/UDF media and computing SHA-256 on this device…"
                    let (total, digest) = try await background { try ISOFileWork.hash(source, validateISO: true) }
                    pending = PendingISO(repository: repo, tag: "lintel-iso-" + UUID().uuidString.lowercased(), sha256: digest)
                    guard let release = try await json("/releases", repo: repo, token: token, method: "POST", body: ["tag_name": pending.tag, "target_commitish": "remake/windows-first", "name": "Private Lintel ISO conversion", "prerelease": true, "body": "Private temporary ISO/disk parts. Delete this release after importing. This is not an activated or boot-verified Windows image."]) as? [String: Any], let id = release["id"] as? Int else { throw SetupFailure("Could not create private transfer release.") }
                    UserDefaults.standard.set(try JSONEncoder().encode(pending), forKey: key); hasPending = true
                    transferURL = URL(string: "https://github.com/\(repo)/releases/tag/\(pending.tag)")
                    var uploaded: [ISOPart] = []; var offset: Int64 = 0
                    while offset < total {
                        try Task.checkCancellation(); let count = min(67_108_864, total - offset)
                        let name = String(format: "iso-%05d.part", uploaded.count); let piece = scratch.appendingPathComponent(name); let start = offset
                        status = "Uploading ISO privately · part \(uploaded.count + 1) of \((total + 67_108_863) / 67_108_864)…"
                        let checksum = try await background { try ISOFileWork.part(source, offset: start, bytes: count, destination: piece) }
                        try await upload(piece, name: name, release: id, repo: repo, token: token)
                        try FileManager.default.removeItem(at: piece)
                        uploaded.append(ISOPart(name: name, bytes: count, sha256: checksum)); offset += count; progress = Double(offset) / Double(total)
                    }
                    let manifest = ISOManifest(version: 1, kind: "iso", bytes: total, sha256: digest, parts: uploaded); try manifest.validate("iso")
                    let file = scratch.appendingPathComponent("iso.json"); try JSONEncoder().encode(manifest).write(to: file)
                    try await upload(file, name: "iso.json", release: id, repo: repo, token: token)
                }
                transferURL = URL(string: "https://github.com/\(repo)/releases/tag/\(pending.tag)")
                guard let release = try await json("/releases/tags/\(pending.tag)", repo: repo, token: token) as? [String: Any], let releaseID = release["id"] as? Int else { throw SetupFailure("Private transfer release not found.") }
                var list = try await assets(releaseID, repo: repo, token: token)
                if !list.contains(where: { $0["name"] as? String == "disk.json" }) {
                    guard list.contains(where: { $0["name"] as? String == "iso.json" }) else { throw SetupFailure("ISO upload was incomplete. Delete this private transfer release, then select the ISO again. No conversion was dispatched.") }
                    var run = try await findRun(pending.tag, repo: repo, token: token)
                    if run == nil {
                        status = "Starting automatic private Windows preparation…"; progress = nil
                        _ = try await json("/actions/workflows/build-henge.yml/dispatches", repo: repo, token: token, method: "POST", body: ["ref": "remake/windows-first", "inputs": ["iso_release_tag": pending.tag, "windows_iso_sha256": pending.sha256, "build_request_id": pending.tag]])
                        for _ in 0..<24 { try await Task.sleep(nanoseconds: 5_000_000_000); run = try await findRun(pending.tag, repo: repo, token: token); if run != nil { break } }
                    }
                    guard let run, let id = run["id"] as? Int else { throw SetupFailure("Workflow dispatched but not visible yet. Use Resume conversion; do not upload the ISO again.") }
                    runURL = URL(string: "https://github.com/\(repo)/actions/runs/\(id)")
                    var complete = false
                    for _ in 0..<360 {
                        try Task.checkCancellation()
                        guard let value = try await json("/actions/runs/\(id)", repo: repo, token: token) as? [String: Any] else { throw SetupFailure("Invalid workflow response.") }
                        status = "Preparing Windows in GitHub · \(value["status"] as? String ?? "working"). The runner checks ARM64 architecture, applies Windows, and prepares UEFI boot files."
                        if value["status"] as? String == "completed" {
                            guard value["conclusion"] as? String == "success" else { throw SetupFailure("Windows preparation failed. Open the run for the actual ISO/architecture/storage/DISM error. Existing device files were not replaced.") }
                            complete = true; break
                        }
                        try await Task.sleep(nanoseconds: 15_000_000_000)
                    }
                    guard complete else { throw SetupFailure("Watching timed out. The cloud job may continue; use Resume conversion later.") }
                    list = try await assets(releaseID, repo: repo, token: token)
                }
                guard let entry = list.first(where: { $0["name"] as? String == "disk.json" }) else { throw SetupFailure("No completed disk manifest was published.") }
                let manifestFile = try await download(entry, limit: 524288, repo: repo, token: token); defer { try? FileManager.default.removeItem(at: manifestFile) }
                let manifest = try JSONDecoder().decode(ISOManifest.self, from: Data(contentsOf: manifestFile)); try manifest.validate("disk")
                let volume = try scratch.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
                if let free = volume.volumeAvailableCapacityForImportantUsage, free < manifest.bytes + 268_435_456 { throw SetupFailure("Not enough device storage for the prepared disk and one download part. Free space and use Resume conversion.") }
                let packed = scratch.appendingPathComponent("windows11.hvsparse")
                guard FileManager.default.createFile(atPath: packed.path, contents: nil) else { throw SetupFailure("Cannot stage prepared Windows disk.") }
                var received: Int64 = 0
                for part in manifest.parts {
                    try Task.checkCancellation(); status = "Downloading and verifying prepared Windows disk…"; progress = Double(received) / Double(manifest.bytes)
                    guard let asset = list.first(where: { $0["name"] as? String == part.name }), asset["size"] as? Int64 == part.bytes else { throw SetupFailure("Missing or wrong-size disk part.") }
                    let downloaded = try await download(asset, limit: part.bytes, repo: repo, token: token)
                    do { try await background { try ISOFileWork.append(downloaded, to: packed, bytes: part.bytes, checksum: part.sha256) }; try? FileManager.default.removeItem(at: downloaded) }
                    catch { try? FileManager.default.removeItem(at: downloaded); throw error }
                    received += part.bytes
                }
                status = "Verifying complete Windows disk SHA-256…"; progress = nil
                let (size, digest) = try await background { try ISOFileWork.hash(packed) }
                guard size == manifest.bytes, digest == manifest.sha256 else { throw SetupFailure("Complete prepared disk checksum mismatch. Nothing was installed.") }
                _ = try await importer.importFiles([packed], moveFiles: true)
                status = "Windows disk imported. Installing only missing firmware…"
                RuntimeDownloads.shared.installFirmware()
                while RuntimeDownloads.shared.isBusy { try await Task.sleep(nanoseconds: 300_000_000) }
                let firmware = MachineFiles.inventory().filter { $0.name.hasSuffix(".fd") && $0.present }.count == 2
                UserDefaults.standard.removeObject(forKey: key); hasPending = false; progress = 1
                do { _ = try await json("/releases/\(releaseID)", repo: repo, token: token, method: "DELETE"); transferURL = nil }
                catch { status = "Disk imported. Delete the private transfer release using its link. " + (firmware ? "Firmware ready." : RuntimeDownloads.shared.status); return }
                status = firmware ? "Windows disk and firmware are ready for launch checks. Enable JIT if needed, then launch. Actual Windows boot and activation are not verified." : "Windows disk imported. Firmware still needs attention: " + RuntimeDownloads.shared.status
            } catch is CancellationError { status = "Stopped locally. Completed device files are kept. A dispatched cloud job continues; use Resume conversion or delete its private release." }
            catch { status = error.localizedDescription }
        }
    }
    private func findRun(_ tag: String, repo: String, token: String) async throws -> [String: Any]? {
        guard let result = try await json("/actions/workflows/build-henge.yml/runs?event=workflow_dispatch&branch=remake%2Fwindows-first&per_page=50", repo: repo, token: token) as? [String: Any] else { return nil }
        return (result["workflow_runs"] as? [[String: Any]])?.first { ($0["display_title"] as? String)?.contains(tag) == true }
    }
}

struct ISOImportView: View {
    @ObservedObject var vm: VMViewModel
    let source: URL?
    @StateObject private var converter = ISOConverter()
    @State private var selected: URL?
    @State private var picker = false
    @State private var repository = ""
    @State private var token = ""
    @State private var confirm = false
    @State private var resume = false
    var body: some View {
        NavigationStack {
            Form {
                Section {
                    Text("ISO → Windows machine").font(.title2.bold())
                    Text("Pick your ISO once. Lintel uploads it privately, prepares the Windows ARM64 disk on a Windows runner, downloads and verifies it, imports it, and installs missing firmware. No manual image renaming or ZIP extraction.")
                    Text("Experimental cloud conversion—not on-device or offline. Real-media conversion and Windows boot have not been verified. Requires your Windows license, a private copy of Lintel with the updated workflow, at least 40 GB free runner storage, and sufficient Actions usage. JIT remains a separate device permission.").font(.footnote).foregroundStyle(.secondary)
                }
                Section("Windows 11 ARM64 ISO") {
                    if let selected { Text(selected.lastPathComponent).lineLimit(2) }
                    Button(selected == nil ? "Select ISO from Files" : "Choose a different ISO") { picker = true }.disabled(converter.busy)
                    Text("ARM64 is required. The runner rejects x64 images. Your original ISO and existing machine files are not overwritten.").font(.footnote).foregroundStyle(.secondary)
                }
                Section("Private conversion repository") {
                    TextField("owner/private-repository", text: $repository).textInputAutocapitalization(.never).autocorrectionDisabled()
                    SecureField("Repository-scoped GitHub token", text: $token).textInputAutocapitalization(.never).autocorrectionDisabled()
                    Text("Token requires Contents read/write for private transfer assets and Actions read/write. Enter it here, never in chat. It is held only in memory. This is not the public Lintel repository.").font(.footnote).foregroundStyle(.secondary)
                    Button("Convert ISO automatically") { resume = false; confirm = true }.disabled(selected == nil || token.isEmpty || repository.isEmpty)
                    if converter.hasPending { Button("Resume conversion / download") { resume = true; confirm = true }.disabled(token.isEmpty || repository.isEmpty) }
                }.disabled(converter.busy)
                Section("Progress") {
                    if converter.busy { if let progress = converter.progress { ProgressView(value: progress) } else { ProgressView() } }
                    Text(converter.status).textSelection(.enabled)
                    if let url = converter.runURL { Link("Open conversion run", destination: url) }
                    if let url = converter.transferURL { Link("Manage / delete private transfer files", destination: url) }
                    if converter.busy { Button("Stop on this device", role: .destructive) { converter.cancel() } }
                }
                Section("Privacy and recovery") {
                    Text("Your ISO and prepared disk are uploaded to a PRIVATE GitHub release accessible to that repository’s readers. Successful preparation removes ISO parts; successful device import deletes the release. Failed/cancelled transfers can remain indefinitely: use its link to delete them. The token is not stored. GitHub minutes, storage and transfer limits apply.")
                    Text("Keep Lintel open during uploads/downloads. If suspended or interrupted after upload, re-enter your token and use Resume. An incomplete upload must be deleted and restarted. Existing pending recovery information is replaced when starting a different conversion; delete old transfer files first.").font(.footnote).foregroundStyle(.secondary)
                }
            }.navigationTitle("Import Windows ISO").navigationBarTitleDisplayMode(.inline)
                .onAppear { selected = selected ?? source }
                .onDisappear { token = "" }
                .interactiveDismissDisabled(converter.busy)
                .fileImporter(isPresented: $picker, allowedContentTypes: [UTType(filenameExtension: "iso") ?? .data]) { result in
                    switch result { case .success(let url): selected = url; case .failure: break }
                }
                .confirmationDialog("Upload ISO to your private conversion repository?", isPresented: $confirm, titleVisibility: .visible) {
                    Button(resume ? "Resume private conversion" : "Upload and convert privately") {
                        converter.start(source: selected, repository: repository, token: token, vm: vm, resume: resume); token = ""
                    }
                } message: {
                    Text("The selected ISO and resulting Windows disk leave this device for the private repository you entered. Its readers can access them. GitHub Actions usage may cost money. Missing firmware is downloaded from the pinned QEMU source. Failed/cancelled uploads require cleanup. Windows activation and boot are not guaranteed.")
                }
        }
    }
}