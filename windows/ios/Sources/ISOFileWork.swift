// SPDX-License-Identifier: GPL-2.0-or-later
import CryptoKit
import Foundation

struct ISOSelection: Identifiable { let id = UUID(); let url: URL }
struct ISOPart: Codable { let name: String; let bytes: Int64; let sha256: String }
struct ISOManifest: Codable {
    let version: Int; let kind: String; let bytes: Int64; let sha256: String; let parts: [ISOPart]
    func validate(_ expected: String) throws {
        let maxPart: Int64 = expected == "iso" ? 67_108_864 : 268_435_456
        let maxTotal: Int64 = expected == "iso" ? 17_179_869_184 : 137_438_953_472
        guard version == 1, kind == expected, bytes >= 67_108_864, bytes <= maxTotal,
              validHash(sha256), !parts.isEmpty, parts.count <= 512 else { throw SetupFailure("Invalid conversion manifest.") }
        var sum: Int64 = 0
        for (i, p) in parts.enumerated() {
            guard p.name == String(format: "%@-%05d.part", expected, i), p.bytes > 0, p.bytes <= maxPart, validHash(p.sha256) else { throw SetupFailure("Invalid conversion part.") }
            sum += p.bytes
        }
        guard sum == bytes else { throw SetupFailure("Conversion size mismatch.") }
    }
}
func validHash(_ text: String) -> Bool { text.count == 64 && text.allSatisfy { $0.isASCII && $0.isHexDigit && !$0.isUppercase } }
func hex(_ digest: SHA256.Digest) -> String { digest.map { String(format: "%02x", $0) }.joined() }
struct PendingISO: Codable { let repository: String; let tag: String; let sha256: String }

enum ISOFileWork {
    static func hash(_ url: URL, validateISO: Bool = false) throws -> (Int64, String) {
        let v = try url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey])
        let size = Int64(v.fileSize ?? 0)
        guard v.isRegularFile == true, v.isSymbolicLink != true else { throw SetupFailure("Select a regular file, not a link or directory.") }
        let file = try FileHandle(forReadingFrom: url); defer { try? file.close() }
        if validateISO {
            guard url.pathExtension.lowercased() == "iso", size >= 67_108_864, size <= 17_179_869_184 else { throw SetupFailure("Select a Windows ARM64 ISO between 64 MiB and 16 GiB.") }
            try file.seek(toOffset: 32768)
            let descriptors = try file.read(upToCount: 65536) ?? Data()
            let signatures = ["CD001", "NSR02", "NSR03"].map { Data($0.utf8) }
            guard signatures.contains(where: { descriptors.range(of: $0) != nil }) else { throw SetupFailure("This file has no supported ISO/UDF media signature. It was not renamed or imported as Windows.") }
            try file.seek(toOffset: 0)
        }
        var digest = SHA256(); var count: Int64 = 0
        while let block = try file.read(upToCount: 8 * 1024 * 1024), !block.isEmpty {
            try Task.checkCancellation(); count += Int64(block.count)
            guard count <= size else { throw SetupFailure("Source file changed while reading.") }
            digest.update(data: block)
        }
        guard count == size else { throw SetupFailure("Source file changed while reading.") }
        return (size, hex(digest.finalize()))
    }
    static func part(_ source: URL, offset: Int64, bytes: Int64, destination: URL) throws -> String {
        let input = try FileHandle(forReadingFrom: source); defer { try? input.close() }
        guard FileManager.default.createFile(atPath: destination.path, contents: nil) else { throw SetupFailure("Cannot stage ISO part.") }
        let output = try FileHandle(forWritingTo: destination); defer { try? output.close() }
        try input.seek(toOffset: UInt64(offset)); var remaining = bytes; var digest = SHA256()
        while remaining > 0 {
            try Task.checkCancellation()
            let block = try input.read(upToCount: Int(min(8 * 1024 * 1024, remaining))) ?? Data()
            guard !block.isEmpty else { throw SetupFailure("ISO changed during upload.") }
            try output.write(contentsOf: block); digest.update(data: block); remaining -= Int64(block.count)
        }
        try output.synchronize(); return hex(digest.finalize())
    }
    static func append(_ source: URL, to output: URL, bytes: Int64, checksum: String) throws {
        let (size, digest) = try hash(source)
        guard size == bytes, digest == checksum else { throw SetupFailure("Downloaded disk part failed SHA-256 verification.") }
        let input = try FileHandle(forReadingFrom: source); defer { try? input.close() }
        let destination = try FileHandle(forWritingTo: output); defer { try? destination.close() }
        try destination.seekToEnd()
        while let block = try input.read(upToCount: 8 * 1024 * 1024), !block.isEmpty { try Task.checkCancellation(); try destination.write(contentsOf: block) }
        try destination.synchronize()
    }
}
final class ISORequestPolicy: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard let url = request.url, url.scheme == "https", let host = url.host,
              ["api.github.com", "uploads.github.com"].contains(host) || host.hasSuffix(".githubusercontent.com") else { completionHandler(nil); return }
        var safe = request
        if request.url?.host != task.originalRequest?.url?.host { safe.setValue(nil, forHTTPHeaderField: "Authorization") }
        completionHandler(safe)
    }
}