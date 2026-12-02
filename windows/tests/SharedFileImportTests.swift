import Foundation

@main struct SharedFileImportTests {
    static func main() async throws {
        let fm = FileManager.default
        let base = fm.temporaryDirectory.appendingPathComponent("lintel-share-test-\(UUID().uuidString)")
        defer { try? fm.removeItem(at: base) }
        let sourceDir = base.appendingPathComponent("source")
        let targetDir = base.appendingPathComponent("shared")
        try fm.createDirectory(at: sourceDir, withIntermediateDirectories: true)
        let source = sourceDir.appendingPathComponent("driver file.inf")
        let data = Data("not a real driver".utf8)
        try data.write(to: source)
        let importer = SharedFileImporter(destination: targetDir)
        let links = try await importer.importFiles([source])
        precondition(links == ["http://10.0.2.4/driver%20file.inf"])
        let imported = try Data(contentsOf: targetDir.appendingPathComponent("driver file.inf"))
        precondition(imported == data)
        do { _ = try await importer.importFiles([source]); fatalError("duplicate accepted") }
        catch SharedFileImporter.ShareError.exists(_) { }
        let original = try Data(contentsOf: source)
        precondition(original == data)
        let stillImported = try Data(contentsOf: targetDir.appendingPathComponent("driver file.inf"))
        precondition(stillImported == data)
        print("Shared file import tests passed")
    }
}
