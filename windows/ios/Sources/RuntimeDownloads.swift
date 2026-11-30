// SPDX-License-Identifier: GPL-2.0-or-later
import Combine
import CryptoKit
import Foundation

struct FirmwareAsset: Codable {
    let filename: String
    let url: URL
    let gitBlob: String
    let compressedBytes: Int64
    var sha256: String?
}

struct SetupFailure: LocalizedError {
    let message: String
    var errorDescription: String? { message }
    init(_ message: String) { self.message = message }
}

/// URLSession streams to disk, not RAM. Cancellation and redirects preserve HTTPS.
final class SetupTransfer: NSObject, URLSessionDownloadDelegate, @unchecked Sendable {
    private let lock = NSLock()
    private var continuation: CheckedContinuation<URL, Error>?
    private var session: URLSession?
    private var cancelled = false
    private let limit: Int64
    private let progress: @Sendable (Int64, Int64) -> Void
    init(limit: Int64, progress: @escaping @Sendable (Int64, Int64) -> Void) {
        self.limit = limit
        self.progress = progress
    }
    func fetch(_ url: URL) async throws -> URL {
        try await withTaskCancellationHandler {
            try await withCheckedThrowingContinuation { result in
                lock.lock()
                if cancelled { lock.unlock(); result.resume(throwing: CancellationError()); return }
                continuation = result
                let config = URLSessionConfiguration.ephemeral
                config.waitsForConnectivity = false
                config.timeoutIntervalForRequest = 60
                config.timeoutIntervalForResource = 24 * 3600
                config.httpCookieStorage = nil
                config.urlCredentialStorage = nil
                let queue = OperationQueue()
                queue.maxConcurrentOperationCount = 1
                let session = URLSession(configuration: config, delegate: self, delegateQueue: queue)
                self.session = session
                let task = session.downloadTask(with: url)
                lock.unlock()
                task.resume()
            }
        } onCancel: { self.cancel() }
    }
    private func finish(_ result: Result<URL, Error>) {
        lock.lock()
        let pending = continuation
        continuation = nil
        let active = session
        session = nil
        lock.unlock()
        if let pending { pending.resume(with: result) }
        else if case .success(let file) = result { try? FileManager.default.removeItem(at: file) }
        active?.invalidateAndCancel()
    }
    func cancel() {
        lock.lock(); cancelled = true; lock.unlock()
        finish(.failure(CancellationError()))
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard let url = request.url, url.scheme?.lowercased() == "https", url.user == nil, url.password == nil else {
            completionHandler(nil)
            finish(.failure(SetupFailure("Download redirected to an unsafe address.")))
            return
        }
        completionHandler(request)
    }
    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didWriteData bytesWritten: Int64, totalBytesWritten: Int64, totalBytesExpectedToWrite: Int64) {
        if totalBytesWritten > limit || totalBytesExpectedToWrite > limit {
            finish(.failure(SetupFailure("Download exceeds its size limit or available storage.")))
        } else { progress(totalBytesWritten, totalBytesExpectedToWrite) }
    }
    func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didFinishDownloadingTo location: URL) {
        do {
            guard let response = downloadTask.response as? HTTPURLResponse, (200...299).contains(response.statusCode) else {
                throw SetupFailure("Server refused the download (HTTP \((downloadTask.response as? HTTPURLResponse)?.statusCode ?? 0)).")
            }
            let values = try location.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey])
            guard values.isRegularFile == true, let count = values.fileSize, count > 0, Int64(count) <= limit else {
                throw SetupFailure("Downloaded file is empty, invalid, or too large.")
            }
            let staged = FileManager.default.temporaryDirectory.appendingPathComponent("lintel-download-\(UUID().uuidString)")
            try FileManager.default.moveItem(at: location, to: staged)
            finish(.success(staged))
        } catch { finish(.failure(error)) }
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        if let error { finish(.failure(error)) }
    }
}

@MainActor
final class RuntimeDownloads: ObservableObject {
    static let shared = RuntimeDownloads()
    @Published private(set) var isBusy = false { didSet { NotificationCenter.default.post(name: Notification.Name("LintelTransferChanged"), object: nil) } }
    @Published private(set) var status = "Nothing downloaded yet."
    @Published private(set) var progress: Double?
    @Published private(set) var receivedBytes: Int64 = 0
    @Published private(set) var inventory = MachineFiles.inventory()
    private var operation: Task<Void, Never>?
    private let importer = MachineImporter()
    private init() {}

    func refresh() { inventory = MachineFiles.inventory() }
    func cancel() { operation?.cancel(); status = "Cancelling…" }
    private func begin(_ body: @escaping () async throws -> Void) {
        guard !isBusy, !WinIOSBridge.shared.isVMRunning, !WinIOSBridge.shared.isUnpacking else {
            status = "Stop the machine and wait for current setup work first."
            return
        }
        isBusy = true; progress = nil; receivedBytes = 0
        operation = Task {
            defer { isBusy = false; operation = nil; refresh() }
            do { try await body(); status = "Finished. Existing machine files were preserved." }
            catch is CancellationError { status = "Cancelled. Completed files are kept; incomplete files were removed." }
            catch { status = error.localizedDescription }
        }
    }
    private func fetch(_ url: URL, limit: Int64) async throws -> URL {
        let transfer = SetupTransfer(limit: limit) { [weak self] bytes, expected in
            Task { @MainActor in
                self?.receivedBytes = bytes
                self?.progress = expected > 0 ? min(1, Double(bytes) / Double(expected)) : nil
            }
        }
        return try await transfer.fetch(url)
    }
    func installFirmware() {
        begin { [self] in
            guard let file = Bundle.main.url(forResource: "runtime-downloads", withExtension: "json") else {
                throw SetupFailure("Download catalog is missing. Reinstall a complete Lintel build.")
            }
            let assets = try JSONDecoder().decode([FirmwareAsset].self, from: Data(contentsOf: file))
            for asset in assets {
                try Task.checkCancellation()
                guard ["code.fd", "vars.fd"].contains(asset.filename), asset.url.scheme == "https",
                      asset.url.host == "raw.githubusercontent.com", asset.compressedBytes > 0,
                      asset.compressedBytes <= 4 * 1024 * 1024 else { throw SetupFailure("Invalid firmware catalog.") }
                if FileManager.default.fileExists(atPath: MachineFiles.directory.appendingPathComponent(asset.filename).path) { continue }
                status = "Downloading \(asset.filename) from QEMU…"
                progress = nil; receivedBytes = 0
                let packed = try await fetch(asset.url, limit: asset.compressedBytes)
                defer { try? FileManager.default.removeItem(at: packed) }
                let compressed = try Data(contentsOf: packed)
                var blob = Insecure.SHA1()
                blob.update(data: Data("blob \(compressed.count)\0".utf8))
                blob.update(data: compressed)
                guard Int64(compressed.count) == asset.compressedBytes,
                      blob.finalize().map({ String(format: "%02x", $0) }).joined() == asset.gitBlob else {
                    throw SetupFailure("Firmware source fingerprint does not match. Nothing was installed.")
                }
                guard let expected = asset.sha256, expected.count == 64,
                      SHA256.hash(data: compressed).map({ String(format: "%02x", $0) }).joined() == expected else {
                    throw SetupFailure("Firmware SHA-256 verification failed or build catalog was not prepared.")
                }
                status = "Verified \(asset.filename). Expanding firmware…"; progress = nil
                let staging = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
                try FileManager.default.createDirectory(at: staging, withIntermediateDirectories: true)
                defer { try? FileManager.default.removeItem(at: staging) }
                let expanded = staging.appendingPathComponent(asset.filename)
                let result = await Task.detached(priority: .utility) {
                    lintel_expand_bzip2(packed.path, expanded.path, 67_108_864)
                }.value
                guard result == 0 else { throw SetupFailure("Firmware expansion failed. No existing file was changed.") }
                try Task.checkCancellation()
                _ = try await importer.importFiles([expanded], moveFiles: true)
                refresh()
            }
        }
    }
    func downloadDisk(address: String, filename: String, checksum: String) {
        begin { [self] in
            let digest = checksum.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            guard ["windows11.img", "windows11.hvsparse"].contains(filename), digest.count == 64,
                  digest.allSatisfy({ $0.isHexDigit && $0.isASCII }),
                  let url = URL(string: address.trimmingCharacters(in: .whitespacesAndNewlines)),
                  url.scheme?.lowercased() == "https", url.host != nil, url.user == nil, url.password == nil else {
                throw SetupFailure("Enter an HTTPS disk URL and its 64-character SHA-256 checksum. ISO, ZIP, QCOW2, and VHDX are not supported.")
            }
            guard !FileManager.default.fileExists(atPath: MachineFiles.directory.appendingPathComponent(filename).path) else {
                throw SetupFailure("\(filename) already exists. Nothing was overwritten.")
            }
            let volume = try MachineFiles.directory.deletingLastPathComponent().deletingLastPathComponent()
                .resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
            let budget = min(Int64(549_755_813_888), (volume.volumeAvailableCapacityForImportantUsage ?? 0) - 1_073_741_824)
            guard budget >= 67_108_864 else { throw SetupFailure("Free more storage first. Lintel keeps at least 1 GB available.") }
            status = "Downloading \(filename)…"; progress = nil; receivedBytes = 0
            let downloaded = try await fetch(url, limit: budget)
            defer { try? FileManager.default.removeItem(at: downloaded) }
            status = "Verifying disk SHA-256…"; progress = nil
            let hashTask = Task.detached(priority: .utility) {
                let handle = try FileHandle(forReadingFrom: downloaded)
                defer { try? handle.close() }
                var hash = SHA256()
                while let data = try handle.read(upToCount: 4 * 1024 * 1024), !data.isEmpty {
                    try Task.checkCancellation()
                    hash.update(data: data)
                }
                return hash.finalize().map { String(format: "%02x", $0) }.joined()
            }
            let verified = try await withTaskCancellationHandler {
                try await hashTask.value
            } onCancel: { hashTask.cancel() }
            try Task.checkCancellation()
            guard verified == digest else { throw SetupFailure("Disk checksum mismatch. Download removed; existing files were preserved.") }
            let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            defer { try? FileManager.default.removeItem(at: folder) }
            let named = folder.appendingPathComponent(filename)
            try FileManager.default.moveItem(at: downloaded, to: named)
            _ = try await importer.importFiles([named], moveFiles: true)
        }
    }
}
