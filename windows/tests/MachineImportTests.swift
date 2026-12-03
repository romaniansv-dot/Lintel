// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

struct TestFailure: Error { let message: String }
func check(_ condition: Bool, _ message: String) throws { if !condition { throw TestFailure(message: message) } }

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
        try check(MachineImporter.destinationName(for: URL(fileURLWithPath: "/anything/network-drivers.img")) == "network-drivers.img", "Driver image cannot replace the Windows disk")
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
        let drivers = try file("network-drivers.img", bytes: 16_777_216)
        let driverHandle = try FileHandle(forWritingTo: drivers)
        try driverHandle.seek(toOffset: 510)
        try driverHandle.write(contentsOf: Data([0x55, 0xaa])); try driverHandle.close()
        _ = try await importer.importFiles([drivers])
        try check(FileManager.default.fileExists(atPath: destination.appendingPathComponent("network-drivers.img").path), "Import driver disk separately")
        try check(FileManager.default.fileExists(atPath: destination.appendingPathComponent("windows11.img").path), "Windows disk preserved")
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
        // Exercise an actual packed-format import across many copy buffers.
        let packed = try file("large.hvsparse", bytes: 0)
        let writer = try FileHandle(forWritingTo: packed)
        func writeUInt64(_ value: UInt64) throws {
            var little = value.littleEndian
            try withUnsafeBytes(of: &little) { bytes in
                try writer.write(contentsOf: Data(bytes))
            }
        }
        try writer.write(contentsOf: Data("HVSPARSE".utf8))
        try writeUInt64(64 * 1024 * 1024)
        let payload = Data(repeating: 0xA5, count: 1024 * 1024)
        for index in 0..<32 {
            try writeUInt64(UInt64(index) * UInt64(payload.count))
            try writeUInt64(UInt64(payload.count))
            try writer.write(contentsOf: payload)
        }
        try writeUInt64(0); try writeUInt64(0); try writer.close()
        // Simulate an iPhone with insufficient space before copying a packed image.
        let noSpaceDestination = root.appendingPathComponent("no-space")
        let noSpaceImporter = MachineImporter(destination: noSpaceDestination, availableCapacity: { _ in 1 })
        do { _ = try await noSpaceImporter.importFiles([packed]); throw TestFailure(message: "Low storage was not rejected") }
        catch MachineImporter.ImportError.insufficientSpace(_, _) { }
        try check(FileManager.default.fileExists(atPath: packed.path), "Low-storage error preserves source")
        let noSpaceLeftovers = (try? FileManager.default.contentsOfDirectory(atPath: noSpaceDestination.path)) ?? []
        try check(noSpaceLeftovers.isEmpty, "Low-storage error creates no staging file")
        let full = NSError(domain: NSPOSIXErrorDomain, code: 28)
        let wrappedFull = NSError(domain: NSCocoaErrorDomain, code: NSFileWriteUnknownError, userInfo: [NSUnderlyingErrorKey: full])
        try check(MachineImporter.isOutOfSpace(full), "Recognize POSIX out-of-space")
        try check(MachineImporter.isOutOfSpace(wrappedFull), "Recognize wrapped out-of-space")
        try check(!MachineImporter.isOutOfSpace(NSError(domain: NSPOSIXErrorDomain, code: 13)), "Do not misclassify other errors")
        let packedDestination = root.appendingPathComponent("packed-machine")
        let packedImporter = MachineImporter(destination: packedDestination)
        let packedCount = try await packedImporter.importFiles([packed])
        let outputPath = packedDestination.appendingPathComponent("windows11.hvsparse").path
        try check(packedCount == 1, "Packed image imported")
        try check(FileManager.default.fileExists(atPath: packed.path), "Packed source preserved")
        try check(FileManager.default.contentsEqual(atPath: packed.path, andPath: outputPath), "Packed image copied byte-for-byte")
        print("PASS: Swift importer checks including large packed image, cancellation and no-clobber")
    }
}