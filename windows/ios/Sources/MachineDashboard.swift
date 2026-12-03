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
        Host GPU: \(vm.graphicsDeviceName)
        Presentation: \(vm.graphicsStatusText)
        Graphics counters: \(vm.graphicsDetailText)
        Guest 3D: software framebuffer; no accelerated Windows GPU driver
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
                LabeledContent("GPU-completed frames", value: "\(vm.presentedFrames)")
            }
            Text("A packed disk saves transfer space, not the guest’s logical disk capacity. Leave room for unpacking. JIT does not remove iOS memory limits.")
                .font(.footnote).foregroundStyle(.secondary)
        }.font(.subheadline).padding(20).background(.background, in: RoundedRectangle(cornerRadius: 16))
    }
}

struct GraphicsPipelineCard: View {
    @ObservedObject var vm: VMViewModel

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Label("Graphics pipeline", systemImage: "display").font(.headline)
            Text(vm.graphicsDeviceName).font(.title3.weight(.semibold))
                .fixedSize(horizontal: false, vertical: true)
            Label(vm.graphicsStatusText, systemImage: "waveform.path")
                .font(.subheadline).fixedSize(horizontal: false, vertical: true)
            if vm.isVMRunning {
                Text(vm.graphicsDetailText).font(.footnote.monospacedDigit())
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Divider()
            Label("Windows 3D is still software rendered", systemImage: "info.circle")
                .font(.subheadline.weight(.medium))
            Text("Your Apple GPU handles framebuffer upload, scaling, and display through Metal. Direct3D acceleration requires a separate Windows ARM64 graphics driver and a virtual GPU backend; this build does not provide them.")
                .font(.footnote).foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(20)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.background, in: RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).stroke(.primary.opacity(0.08)))
    }
}
