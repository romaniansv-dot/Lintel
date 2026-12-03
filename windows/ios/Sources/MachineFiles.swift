// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

/// One explicit, app-owned Windows machine. Imported files never replace existing data.
enum MachineFiles {
    static var directory: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Machines/Win11", isDirectory: true)
    }
    static let names = ["code.fd", "vars.fd", "windows11.img", "windows11.hvsparse"]

    struct Entry: Identifiable {
        let name: String
        let bytes: Int64?
        var id: String { name }
        var present: Bool { bytes != nil }
        var detail: String {
            bytes.map { ByteCountFormatter.string(fromByteCount: $0, countStyle: .file) } ?? "Not imported"
        }
    }
    static func inventory() -> [Entry] {
        names.map { name in
            let url = directory.appendingPathComponent(name)
            let values = try? url.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey])
            if let values, values.isRegularFile == true, let size = values.fileSize {
                return Entry(name: name, bytes: Int64(size))
            }
            return Entry(name: name, bytes: nil)
        }
    }
}

actor MachineImporter {
    enum ImportError: LocalizedError {
        case unsupported(String), exists(String), invalid(String), insufficientSpace(String, Int64), busy
        var errorDescription: String? {
            switch self {
            case .unsupported(let name): return "\(name) is not supported. Choose code.fd, vars.fd, windows11.img, or windows11.hvsparse. ISO and VHDX files must be provisioned on a Mac first."
            case .exists(let name): return "\(name) already exists. Nothing was overwritten. Manage backups and replacements in Files while Lintel is closed."
            case .invalid(let name): return "\(name) is not a valid-size regular file for this machine."
            case .insufficientSpace(let name, let size):
                let needed = ByteCountFormatter.string(fromByteCount: size, countStyle: .file)
                return "Not enough device storage to import \(name). The copy needs about \(needed) of additional free space. Free space and try again; the original file was not changed. More space is also needed later to unpack Windows."
            case .busy: return "Wait for the current import to finish."
            }
        }
    }
    private let directory: URL
    private let availableCapacity: @Sendable (URL) -> Int64?
    init(destination: URL = MachineFiles.directory,
         availableCapacity: @escaping @Sendable (URL) -> Int64? = { url in
             try? url.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage
         }) {
        directory = destination
        self.availableCapacity = availableCapacity
    }
    static func isOutOfSpace(_ error: Error) -> Bool {
        var current: NSError? = error as NSError
        // Foundation may wrap an underlying POSIX ENOSPC in a Cocoa error.
        for _ in 0..<4 {
            guard let value = current else { return false }
            if (value.domain == NSCocoaErrorDomain && value.code == NSFileWriteOutOfSpaceError) ||
               (value.domain == NSPOSIXErrorDomain && value.code == 28) { return true }
            current = value.userInfo[NSUnderlyingErrorKey] as? NSError
        }
        return false
    }
    private var importing = false
    static func destinationName(for source: URL) -> String? {
        let name = source.lastPathComponent.lowercased()
        if name == "code-display.fd" { return "code-display.fd" }
        if name == "code.fd" || name == "edk2-aarch64-code.fd" { return "code.fd" }
        if name == "vars.fd" || name == "edk2-arm-vars.fd" { return "vars.fd" }
        if name == "network-drivers.img" { return "network-drivers.img" }
        if source.pathExtension.lowercased() == "img" { return "windows11.img" }
        if source.pathExtension.lowercased() == "hvsparse" { return "windows11.hvsparse" }
        return nil
    }

    func importFiles(_ urls: [URL], moveFiles: Bool = false, progress: (@Sendable (String, Int64, Int64) -> Void)? = nil) throws -> Int {
        guard !importing else { throw ImportError.busy }
        importing = true
        defer { importing = false }
        let fm = FileManager.default
        try fm.createDirectory(at: directory, withIntermediateDirectories: true)
        // Validate the complete selection before beginning a potentially large copy.
        var seen = Set<String>()
        for source in urls {
            guard let name = Self.destinationName(for: source), seen.insert(name).inserted else { throw ImportError.unsupported(source.lastPathComponent) }
            guard !fm.fileExists(atPath: directory.appendingPathComponent(name).path) else { throw ImportError.exists(name) }
        }
        var copied = 0
        for source in urls {
            let access = source.startAccessingSecurityScopedResource()
            defer { if access { source.stopAccessingSecurityScopedResource() } }
            try Task.checkCancellation()
            guard let name = Self.destinationName(for: source) else { throw ImportError.unsupported(source.lastPathComponent) }
            let v = try source.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey, .isSymbolicLinkKey])
            let size = Int64(v.fileSize ?? 0)
            guard v.isRegularFile == true, v.isSymbolicLink != true else { throw ImportError.invalid(name) }
            if name.hasSuffix(".fd") {
                guard size >= 1_048_576 && size <= 67_108_864 else { throw ImportError.invalid(name) }
            } else if name == "network-drivers.img" {
                guard size >= 16_777_216 && size <= 268_435_456 else { throw ImportError.invalid(name) }
                let handle = try FileHandle(forReadingFrom: source)
                defer { try? handle.close() }
                try handle.seek(toOffset: 510)
                guard try handle.read(upToCount: 2) == Data([0x55, 0xaa]) else { throw ImportError.invalid(name) }
            } else if name.hasSuffix(".img") {
                guard size >= 67_108_864 && size <= 549_755_813_888 else { throw ImportError.invalid(name) }
                let handle = try FileHandle(forReadingFrom: source)
                defer { try? handle.close() }
                let prefix = try handle.read(upToCount: 8) ?? Data()
                guard !prefix.starts(with: [0x50, 0x4b, 0x03, 0x04]),
                      !prefix.starts(with: [0x51, 0x46, 0x49, 0xfb]),
                      prefix != Data("vhdxfile".utf8) else { throw ImportError.unsupported(name) }
                try handle.seek(toOffset: 32769)
                if try handle.read(upToCount: 5) == Data("CD001".utf8) { throw ImportError.unsupported(name) }
            } else {
                let h = try FileHandle(forReadingFrom: source)
                defer { try? h.close() }
                let header = try h.read(upToCount: 16) ?? Data()
                guard header.count == 16, header.prefix(8) == Data("HVSPARSE".utf8) else { throw ImportError.invalid(name) }
                let logical = header.dropFirst(8).enumerated().reduce(UInt64(0)) { $0 | UInt64($1.element) << ($1.offset * 8) }
                guard logical >= 67_108_864 && logical <= 549_755_813_888 else { throw ImportError.invalid(name) }
            }
            // Internal downloads are already staged in our container. Publish directly:
            // if this fails, never delete the only copy via staging cleanup.
            if moveFiles {
                try Task.checkCancellation()
                try fm.moveItem(at: source, to: directory.appendingPathComponent(name))
                copied += 1
                continue
            }
            if let free = availableCapacity(directory), free >= 0, size > free {
                throw ImportError.insufficientSpace(name, size)
            }
            let stage = directory.appendingPathComponent(".import-\(UUID().uuidString)")
            defer { try? fm.removeItem(at: stage) }
            do {
                let input = try FileHandle(forReadingFrom: source)
                defer { try? input.close() }
                guard fm.createFile(atPath: stage.path, contents: nil) else { throw ImportError.invalid(name) }
                let output = try FileHandle(forWritingTo: stage)
                defer { try? output.close() }
                var transferred: Int64 = 0
                // Keep temporary Foundation buffers bounded for multi-gigabyte images.
                // A long-running Swift task need not drain an outer autorelease pool.
                var lastReport: TimeInterval = 0
                while true {
                    try Task.checkCancellation()
                    let count: Int = try autoreleasepool {
                        let chunk = try input.read(upToCount: 1024 * 1024) ?? Data()
                        guard !chunk.isEmpty else { return 0 }
                        guard Int64(chunk.count) <= size - transferred else { throw ImportError.invalid(name) }
                        try output.write(contentsOf: chunk)
                        return chunk.count
                    }
                    guard count > 0 else { break }
                    transferred += Int64(count)
                    // Avoid enqueuing a UI task for every small copy operation.
                    let now = ProcessInfo.processInfo.systemUptime
                    if lastReport == 0 || transferred == size || now - lastReport >= 0.25 {
                        progress?(name, transferred, size)
                        lastReport = now
                    }
                }
                guard transferred == size else { throw ImportError.invalid(name) }
                try output.synchronize()
                try Task.checkCancellation()
            } catch {
                if Self.isOutOfSpace(error) { throw ImportError.insufficientSpace(name, size) }
                throw error
            }
            // moveItem fails if the destination appeared during the copy.
            try fm.moveItem(at: stage, to: directory.appendingPathComponent(name))
            copied += 1
        }
        return copied
    }
}

/// Stages files separately from the VM disk. The guest can fetch them once its network works.
actor SharedFileImporter {
    enum ShareError: LocalizedError {
        case invalid(String), exists(String)
        var errorDescription: String? {
            switch self {
            case .invalid(let n): return "\(n) is not a regular file that can be shared."
            case .exists(let n): return "\(n) already exists in Shared; it was not replaced."
            }
        }
    }
    private let directory: URL
    init(destination: URL = MachineFiles.directory.deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("Shared", isDirectory: true)) {
        directory = destination
    }
    func importFiles(_ urls: [URL]) throws -> [String] {
        let fm = FileManager.default
        try fm.createDirectory(at: directory, withIntermediateDirectories: true)
        var links: [String] = []
        for source in urls {
            let access = source.startAccessingSecurityScopedResource()
            defer { if access { source.stopAccessingSecurityScopedResource() } }
            let name = source.lastPathComponent
            let props = try source.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
            guard props.isRegularFile == true, props.isSymbolicLink != true, !name.isEmpty,
                  name != ".", name != "..", !name.hasPrefix(".henge") else { throw ShareError.invalid(name) }
            let target = directory.appendingPathComponent(name)
            guard !fm.fileExists(atPath: target.path) else { throw ShareError.exists(name) }
            let stage = directory.appendingPathComponent(".henge-put-\(UUID().uuidString)")
            defer { try? fm.removeItem(at: stage) }
            try Task.checkCancellation()
            try fm.copyItem(at: source, to: stage)
            try Task.checkCancellation()
            try fm.moveItem(at: stage, to: target) // never overwrite a previous file
            var allowed = CharacterSet.urlPathAllowed
            allowed.remove(charactersIn: "/?#")
            guard let encoded = name.addingPercentEncoding(withAllowedCharacters: allowed) else { throw ShareError.invalid(name) }
            links.append("http://10.0.2.4/" + encoded)
        }
        return links
    }
}
