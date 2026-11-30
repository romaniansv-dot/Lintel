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
        case unsupported(String), exists(String), invalid(String), busy
        var errorDescription: String? {
            switch self {
            case .unsupported(let name): return "\(name) is not supported. Choose code.fd, vars.fd, windows11.img, or windows11.hvsparse. ISO and VHDX files must be provisioned on a Mac first."
            case .exists(let name): return "\(name) already exists. Nothing was overwritten. Manage backups and replacements in Files while Lintel is closed."
            case .invalid(let name): return "\(name) is not a valid-size regular file for this machine."
            case .busy: return "Wait for the current import to finish."
            }
        }
    }
    private var importing = false

    func importFiles(_ urls: [URL], moveFiles: Bool = false) throws -> Int {
        guard !importing else { throw ImportError.busy }
        importing = true
        defer { importing = false }
        let fm = FileManager.default
        try fm.createDirectory(at: MachineFiles.directory, withIntermediateDirectories: true)
        // Validate the complete selection before beginning a potentially large copy.
        var seen = Set<String>()
        for source in urls {
            let name = source.lastPathComponent
            guard MachineFiles.names.contains(name), seen.insert(name).inserted else { throw ImportError.unsupported(name) }
            guard !fm.fileExists(atPath: MachineFiles.directory.appendingPathComponent(name).path) else { throw ImportError.exists(name) }
        }
        var copied = 0
        for source in urls {
            let access = source.startAccessingSecurityScopedResource()
            defer { if access { source.stopAccessingSecurityScopedResource() } }
            let name = source.lastPathComponent
            let v = try source.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey, .isSymbolicLinkKey])
            let size = Int64(v.fileSize ?? 0)
            guard v.isRegularFile == true, v.isSymbolicLink != true else { throw ImportError.invalid(name) }
            if name.hasSuffix(".fd") {
                guard size >= 1_048_576 && size <= 67_108_864 else { throw ImportError.invalid(name) }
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
            let stage = MachineFiles.directory.appendingPathComponent(".import-\(UUID().uuidString)")
            defer { try? fm.removeItem(at: stage) }
            if moveFiles { try fm.moveItem(at: source, to: stage) }
            else { try fm.copyItem(at: source, to: stage) }
            // moveItem fails if the destination appeared during the copy.
            try fm.moveItem(at: stage, to: MachineFiles.directory.appendingPathComponent(name))
            copied += 1
        }
        return copied
    }
}
