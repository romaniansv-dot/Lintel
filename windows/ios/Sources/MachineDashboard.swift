// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

@MainActor
enum MachineDiagnostics {
    static func report(vm: VMViewModel) -> String {
        let files = MachineFiles.inventory().map { "\($0.name): \($0.present ? $0.detail : "not present")" }.joined(separator: "\n")
        return """
        Lintel setup report · \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "unknown")
        iOS: \(ProcessInfo.processInfo.operatingSystemVersionString)
        JIT: \(vm.jitStatusText)
        TXM: \(vm.txmStatus)
        get-task-allow: \(vm.hasJITEntitlement ? "present" : "missing")
        VM: \(vm.vmStatusText)
        Available process memory: \(vm.availableMemoryMB) MB
        Configured CPUs: \(UserDefaults.standard.integer(forKey: "lintel.cpus"))
        Configured RAM: \(UserDefaults.standard.integer(forKey: "lintel.ramMB")) MB
        Low Power Mode: \(ProcessInfo.processInfo.isLowPowerModeEnabled ? "on" : "off")
        \(files)
        File presence is not guest boot verification. No credentials or download URLs are included.
        """
    }
}

struct DeviceHealthCard: View {
    @ObservedObject var vm: VMViewModel
    private var freeStorage: String {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        let values = try? documents.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
        if let bytes = values?.volumeAvailableCapacityForImportantUsage { return ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }
        return "Unavailable"
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Label("Device check", systemImage: "gauge.with.dots.needle.50percent").font(.headline)
            LabeledContent("Free storage", value: freeStorage)
            LabeledContent("Process memory available", value: "\(vm.availableMemoryMB) MB")
            LabeledContent("Power mode", value: ProcessInfo.processInfo.isLowPowerModeEnabled ? "Low Power — may reduce speed" : "Normal")
            if vm.isVMRunning {
                LabeledContent("Display", value: "\(vm.fbWidth) × \(vm.fbHeight)")
                LabeledContent("Frames presented", value: "\(vm.presentedFrames)")
            }
            Text("A packed disk saves transfer space, not the guest’s logical disk capacity. Leave room for unpacking. JIT does not remove iOS memory limits.")
                .font(.footnote).foregroundStyle(.secondary)
        }.font(.subheadline).padding(20).background(.background, in: RoundedRectangle(cornerRadius: 16))
    }
}