// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

struct TestFailure: Error { let message: String }
func check(_ condition: Bool, _ message: String) throws { if !condition { throw TestFailure(message: message) } }

final class ProgressRecorder: @unchecked Sendable {
    private let lock = NSLock()
    private var samples: [(Int64, Int64)] = []
    func record(_ done: Int64, _ total: Int64) {
        lock.lock(); defer { lock.unlock() }
        samples.append((done, total))
    }
    func snapshot() -> [(Int64, Int64)] {
        lock.lock(); defer { lock.unlock() }
        return samples
    }
}

@main
struct MachineImportTests {
    static func main() async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        func file(_ name: String, bytes: UInt64) throws -> URL {
            let url = root.appendingPathComponent(name)
            FileManager.default.createFile(atPath: url.path, contents: nil)
            let h = try FileHandle(forWritingTo: url); try h.truncate(atOffset: bytes);try h.close();return url
        }
        let destination = root.appendingPathComponent("machine", isDirectory: true)
        let importer = MachineImporter(destination: destination)
        try check(MachineImporter.destinationName(for: URL(fileURLWithPath: "/anything/My PC.IMG")) == "windows11.img", "Normalize IMG filename")
        try check(MachineImporter.destinationName(for: URL(fileURLWithPath: "/anything/test.hvsparse")) == "windows11.hvsparse", "Normalize packed filename")
        try check(MachineImporter.destinationName(for: URL(fileURLWithPath: "/anything/edk2-arm-vars.fd")) == "vars.fd", "Recognize firmware alias")
        try check(MachineImporter.destinationName(for: URL(fileURLWithPath: "/anything/Windows.iso")) == nil, "Do not rename ISO into a Windows disk")
        let disk = try file("My PC.IMG", bytes: 67108864)
        let count = try await importer.importFiles([disk])
        try check(count == 1 && FileManager.default.fileExists(atPath: destination.appendingPathComponent("windows11.img").path), "Import into canonical filename")
        try check(FileManager.default.fileExists(atPath: disk.path), "Preserve original import")
        do { _ = try await importer.importFiles([disk]); throw TestFailure(message: "Existing disk replaced") }
        catch is MachineImporter.ImportError { }
        let firmware = try file("edk2-aarch64-code.fd", bytes: 1048576)
        _ = try await importer.importFiles([firmware], moveFiles: true)
        try check(!FileManager.default.fileExists(atPath: firmware.path), "Move internal staged download without a second copy")
        try check(FileManager.default.fileExists(atPath: destination.appendingPathComponent("code.fd").path), "Install firmware alias")
        let duplicateA = try file("first.img", bytes: 67108864)
        let duplicateB = try file("second.img", bytes: 67108864)
        let duplicateImporter = MachineImporter(destination: root.appendingPathComponent("duplicates"))
        do { _ = try await duplicateImporter.importFiles([duplicateA, duplicateB]); throw TestFailure(message: "Duplicate normalized names accepted") }
        catch is MachineImporter.ImportError { }
        let cancelDestination = root.appendingPathComponent("cancelled")
        let cancelledImporter = MachineImporter(destination: cancelDestination)
        let task = Task {
            try await cancelledImporter.importFiles([duplicateA]) { _, _, _ in
                withUnsafeCurrentTask { current in current?.cancel() }
            }
        }
        do { _ = try await task.value; throw TestFailure(message: "Cancellation was ignored") }
        catch is CancellationError { }
        try check(!FileManager.default.fileExists(atPath: cancelDestination.appendingPathComponent("windows11.img").path), "No cancelled output published")
        let leftovers = (try? FileManager.default.contentsOfDirectory(atPath: cancelDestination.path)) ?? []
        try check(leftovers.isEmpty, "Partial staging output removed")
        // Generate a valid 128 MiB packed image without holding it all in memory.
        let packed = try file("large.hvsparse", bytes: 0)
        let packedHandle = try FileHandle(forWritingTo: packed)
        func writeLE(_ value: UInt64) throws {
            var little = value.littleEndian
            try withUnsafeBytes(of: &little) { try packedHandle.write(contentsOf: Data($0)) }
        }
        try packedHandle.write(contentsOf: Data("HVSPARSE".utf8))
        try writeLE(256 * 1024 * 1024)
        let payload = Data(repeating: 0xA5, count: 1024 * 1024)
        for index in 0..<128 {
            try writeLE(UInt64(index) * UInt64(payload.count))
            try writeLE(UInt64(payload.count))
            try packedHandle.write(contentsOf: payload)
        }
        try writeLE(0); try writeLE(0)
        try packedHandle.close()
        let packedDestination = root.appendingPathComponent("packed-machine")
        let packedImporter = MachineImporter(destination: packedDestination)
        let recorder = ProgressRecorder()
        _ = try await packedImporter.importFiles([packed]) { _, done, total in recorder.record(done, total) }
        let copiedPacked = packedDestination.appendingPathComponent("windows11.hvsparse")
        try check(FileManager.default.contentsEqual(atPath: packed.path, andPath: copiedPacked.path), "Large packed file copied byte-for-byte and source preserved")
        let samples = recorder.snapshot()
        let expectedBytes = Int64(16 + 128 * (16 + 1024 * 1024) + 16)
        try check(samples.first?.0 ?? 0 > 0, "Progress begins during copy")
        try check(samples.last?.0 == expectedBytes && samples.last?.1 == expectedBytes, "Progress reaches the actual packed file size")
        try check(zip(samples, samples.dropFirst()).allSatisfy { $0.0.0 < $0.1.0 }, "Progress increases monotonically")
        print("PASS: Swift importer behavior including large packed image, no-clobber, cancellation and cleanup")
    }
}