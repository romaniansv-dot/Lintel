// SPDX-License-Identifier: GPL-2.0-or-later
import Combine
import Foundation
import SafariServices
import SwiftUI
import UIKit

struct IdentifiableURL: Identifiable {
    let id = UUID()
    let url: URL
}

struct SafariSheet: UIViewControllerRepresentable {
    let url: URL
    func makeUIViewController(context: Context) -> SFSafariViewController {
        let vc = SFSafariViewController(url: url)
        vc.preferredBarTintColor = UIColor(red: 0.045, green: 0.058, blue: 0.096, alpha: 1.0)
        vc.preferredControlTintColor = UIColor(red: 0.82, green: 0.90, blue: 1.0, alpha: 1.0)
        vc.dismissButtonStyle = .done
        return vc
    }
    func updateUIViewController(_ uiViewController: SFSafariViewController, context: Context) {}
}

enum PostureMode: String, CaseIterable {
    case auto = "Auto"
    case laptop = "Laptop"
    case fullScreen = "Studio"

    var iconName: String {
        switch self {
        case .auto: return "sparkles"
        case .laptop: return "laptopcomputer"
        case .fullScreen: return "ipad.landscape"
        }
    }
}

enum DeckLayout: String, CaseIterable {
    case split = "Split"
    case trackpad = "Trackpad"
    case keyboard = "Keyboard"

    var iconName: String {
        switch self {
        case .split: return "laptopcomputer"
        case .trackpad: return "rectangle.and.hand.point.up.left"
        case .keyboard: return "keyboard"
        }
    }

    var next: DeckLayout {
        switch self {
        case .split: return .trackpad
        case .trackpad: return .keyboard
        case .keyboard: return .split
        }
    }
}

@MainActor
final class VMViewModel: ObservableObject {
    @Published var isJITLive: Bool = false
    @Published var isDebuggerAttached: Bool = false
    @Published var isVMRunning: Bool = false
    @Published var isUnpacking: Bool = false
    @Published var unpackProgress: Double = 0
    @Published var jitStatusText: String = "Checking JIT..."
    @Published var vmStatusText: String = "Ready to set up"
    @Published var fbWidth: UInt32 = 0
    @Published var fbHeight: UInt32 = 0
    @Published var presentedFrames: UInt64 = 0
    @Published var graphicsDeviceName = "Checking Metal device"
    @Published var graphicsStatusText = "Waiting for a Windows session"
    @Published var graphicsDetailText = ""
    @Published var availableMemoryMB: UInt64 = 0

    @Published var usbKeyboardReady: Bool = false
    @Published var usbTabletReady: Bool = false
    @Published var usbEventsDelivered: UInt64 = 0

    // iOS 27.1 UIHinge state (0 = unknown, 1 = closed, 2 = partiallyOpen, 3 = fullyOpen)
    @Published var hingeStatusRaw: Int = 0
    @Published var hingeAngleDegrees: Double? = nil

    @Published var postureMode: PostureMode = .auto
    @Published var deckLayout: DeckLayout = .split
    @Published var controlBarVisible: Bool = true
    @Published var trackpadMode: Bool = false
    @Published var rightClickArmed: Bool = false
    @Published var systemKeyboardVisible: Bool = false
    @Published var activeSafariURL: IdentifiableURL? = nil
    @Published var useSafariForOAuth: Bool = WinIOSBridge.shared.useSafariForGuestLinks

    @Published var isImportingMachine = false { didSet { updateIdlePolicy() } }
    @Published var keepAwake = true
    func updateIdlePolicy() {
        UIApplication.shared.isIdleTimerDisabled = keepAwake && (isVMRunning || isUnpacking || isImportingMachine || RuntimeDownloads.shared.isBusy)
    }
    @Published var machineReady = false
    @Published var pendingGuestURL: IdentifiableURL? = nil
    @Published var configurationError: String? = nil
    @Published var txmStatus = "Unknown"
    @Published var hasJITEntitlement = false
    @Published var stikDebugInstalled = false
    @Published var isWaitingForJIT = false
    @Published var jitError: String?
    private var jitPollTask: Task<Void, Never>?
    private var oauthPollTimer: Timer? = nil

    init() {
        UserDefaults.standard.register(defaults: ["lintel.cpus": min(4, ProcessInfo.processInfo.activeProcessorCount), "lintel.ramMB": 4096])
        let bridge = WinIOSBridge.shared
        bridge.installTrapGuard()
        bridge.onStateChanged = { [weak self] in
            Task { @MainActor in
                self?.syncFromBridge()
            }
        }
        syncFromBridge()
        startOAuthPoller()
        Task { @MainActor [weak self] in
            self?.onAppBecameActive()
        }
    }

    private func startOAuthPoller() {
        oauthPollTimer?.invalidate()
        oauthPollTimer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            Task { @MainActor [weak self] in
                guard let self else { return }
                let b = WinIOSBridge.shared
                if b.takeGuestOAuthDone() {
                    if self.activeSafariURL != nil {
                        UINotificationFeedbackGenerator().notificationOccurred(.success)
                        self.activeSafariURL = nil
                    }
                }
                if let urlStr = b.takeGuestOpenURL(), let u = URL(string: urlStr) {
                    UIImpactFeedbackGenerator(style: .medium).impactOccurred()
                    if ["http", "https"].contains(u.scheme?.lowercased() ?? ""), u.host != nil {
                        self.pendingGuestURL = IdentifiableURL(url: u)
                    }
                }
            }
        }
    }

    func toggleOAuthBrowserMode() {
        useSafariForOAuth.toggle()
        WinIOSBridge.shared.useSafariForGuestLinks = useSafariForOAuth
        UIImpactFeedbackGenerator(style: .light).impactOccurred()
    }

    func isLaptopLayoutActive(for size: CGSize) -> Bool {
        switch postureMode {
        case .laptop:
            return true
        case .fullScreen:
            return false
        case .auto:
            // Auto follows the viewport, not a private or future hinge API.
            return size.width >= 600 && size.height > size.width * 1.1
        }
    }

    func updateHinge(statusRaw: Int, angleDegrees: Double?, viewportSize: CGSize) {
        let wasPartiallyOpen = (hingeStatusRaw == 2)
        hingeStatusRaw = statusRaw
        hingeAngleDegrees = angleDegrees
        if postureMode == .auto && statusRaw == 2 && !wasPartiallyOpen {
            UIImpactFeedbackGenerator(style: .soft).impactOccurred()
            SceneOrientationController.alignForLaptopPostureIfLandscape(size: viewportSize)
        }
    }

    func cyclePostureMode(viewportSize: CGSize) {
        UIImpactFeedbackGenerator(style: .light).impactOccurred()
        switch postureMode {
        case .auto:
            postureMode = .laptop
            SceneOrientationController.alignForLaptopPostureIfLandscape(size: viewportSize)
        case .laptop:
            postureMode = .fullScreen
        case .fullScreen:
            postureMode = .auto
        }
    }

    func launchGuestEdgeBrowser() {
        // Win+R -> "msedge" -> Enter
        WinIOSBridge.shared.sendKeyCombo(withModifiers: [NSNumber(value: 0xe3)], key: 0x15)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.42) {
            let msedgeHids: [UInt8] = [0x10, 0x16, 0x08, 0x07, 0x0a, 0x08, 0x28] // m s e d g e Enter
            for (idx, code) in msedgeHids.enumerated() {
                DispatchQueue.main.asyncAfter(deadline: .now() + Double(idx) * 0.045) {
                    WinIOSBridge.shared.tapKeyHid(code)
                }
            }
        }
    }

    func launchGuestAntigravity() {
        // Win+R -> "antigravity" -> Enter (registered in HKCU\...\App Paths\antigravity.exe)
        WinIOSBridge.shared.sendKeyCombo(withModifiers: [NSNumber(value: 0xe3)], key: 0x15)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.42) {
            // a n t i g r a v i t y Enter
            let agHids: [UInt8] = [0x04, 0x11, 0x17, 0x0c, 0x0a, 0x15, 0x04, 0x19, 0x0c, 0x17, 0x1c, 0x28]
            for (idx, code) in agHids.enumerated() {
                DispatchQueue.main.asyncAfter(deadline: .now() + Double(idx) * 0.040) {
                    WinIOSBridge.shared.tapKeyHid(code)
                }
            }
        }
    }

    func launchGuestPaint() {
        // Win+R -> "mspaint" -> Enter
        WinIOSBridge.shared.sendKeyCombo(withModifiers: [NSNumber(value: 0xe3)], key: 0x15)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.42) {
            // m s p a i n t Enter
            let paintHids: [UInt8] = [0x10, 0x16, 0x13, 0x04, 0x0c, 0x11, 0x17, 0x28]
            for (idx, code) in paintHids.enumerated() {
                DispatchQueue.main.asyncAfter(deadline: .now() + Double(idx) * 0.042) {
                    WinIOSBridge.shared.tapKeyHid(code)
                }
            }
        }
    }

    func syncFromBridge() {
        let b = WinIOSBridge.shared
        if #available(iOS 26.0, *) {
            let capability = lintel_txm_status()
            txmStatus = capability == 1 ? "Present" : capability == 0 ? "Absent" : "Unknown"
        } else { txmStatus = "Absent" }
        hasJITEntitlement = lintel_has_debug_entitlement() != 0
        stikDebugInstalled = UIApplication.shared.canOpenURL(URL(string: "stikdebug://enable-jit")!)
        isJITLive = b.isJITLive
        if isJITLive { jitError = nil; isWaitingForJIT = false }
        isDebuggerAttached = b.isDebuggerAttached
        isVMRunning = b.isVMRunning
        isUnpacking = b.isUnpacking
        unpackProgress = b.unpackProgress
        jitStatusText = b.jitStatusText
        vmStatusText = b.vmStatusText
        fbWidth = b.framebufferWidth
        fbHeight = b.framebufferHeight
        presentedFrames = b.presentedFrames
        graphicsDeviceName = b.graphicsDeviceName
        graphicsStatusText = b.graphicsStatusText
        graphicsDetailText = b.graphicsDetailText
        availableMemoryMB = b.availableMemoryMB
        usbKeyboardReady = b.usbKeyboardReady
        usbTabletReady = b.usbTabletReady
        usbEventsDelivered = b.usbEventsDelivered
        machineReady = b.hasProvisionedMachine()
        updateIdlePolicy()
    }

    func onAppBecameActive() {
        let b = WinIOSBridge.shared
        if !b.isJITLive && b.isDebuggerAttached {
            _ = b.tryAcquireJIT(true)
        }
        syncFromBridge()
    }

    func startOrRetry() {
        let bridge = WinIOSBridge.shared
        configurationError = nil
        guard !RuntimeDownloads.shared.isBusy, !isImportingMachine else {
            configurationError = "Wait for downloads and verification to finish first."
            return
        }
        guard bridge.isJITLive else {
            configurationError = "Enable JIT and wait for its executable-code self-test before starting Windows."
            return
        }
        guard bridge.hasProvisionedMachine() else {
            configurationError = "Download firmware and import or download a prepared Windows disk first."
            return
        }
        let defaults = UserDefaults.standard
        let cpus = defaults.integer(forKey: "lintel.cpus")
        let ram = defaults.integer(forKey: "lintel.ramMB")
        guard (1...min(4, ProcessInfo.processInfo.activeProcessorCount)).contains(cpus),
              (2048...8192).contains(ram), ram % 256 == 0,
              bridge.configureCPUCount(Int32(cpus), memoryMB: UInt64(ram)) else {
            configurationError = "Start unavailable. Check CPU and memory settings; after a previous VM creation, close and reopen Lintel."
            return
        }
        bridge.prepareAndStart(with: nil)
        syncFromBridge()
    }

    func stopWaitingForJIT() {
        jitPollTask?.cancel()
        jitPollTask = nil
        isWaitingForJIT = false
    }

    func enableSelectedJIT() {
        syncFromBridge()
        guard !isJITLive, !isWaitingForJIT else { return }
        guard hasJITEntitlement else {
            jitError = "This installed app lacks get-task-allow. Re-sign and reinstall using a compatible development signing method."
            return
        }
        jitError = nil
        if UserDefaults.standard.string(forKey: "lintel.jitMethod") == "debugger" {
            beginWaitingForJIT()
        } else { requestStikDebugJIT() }
    }

    private func beginWaitingForJIT() {
        stopWaitingForJIT()
        isWaitingForJIT = true
        jitPollTask = Task { [weak self] in
            // Active-time limit: opening the helper normally backgrounds this app.
            var activeTicks = 0
            while !Task.isCancelled && activeTicks < 120 {
                do { try await Task.sleep(nanoseconds: 500_000_000) }
                catch { return }
                guard let self else { return }
                guard UIApplication.shared.applicationState == .active else { continue }
                activeTicks += 1
                self.onAppBecameActive()
                if self.isJITLive { self.isWaitingForJIT = false; return }
            }
            guard !Task.isCancelled, let self else { return }
            self.isWaitingForJIT = false
            self.jitError = "JIT did not become ready. Check Developer Mode, signing, StikDebug pairing/VPN, and the matching Lintel script; then try again."
        }
    }

    func requestStikDebugJIT() {
        syncFromBridge()
        guard hasJITEntitlement else {
            jitError = "Missing get-task-allow. Reinstall with compatible signing."
            return
        }
        guard stikDebugInstalled else {
            jitError = "StikDebug is not installed or could not be opened. Use Downloads & setup → JIT acceleration for the official download and pairing guide."
            return
        }
        guard let bundleID = Bundle.main.bundleIdentifier else {
            jitError = "Could not determine this installation’s bundle ID."
            return
        }
        var request = URLComponents()
        request.scheme = "stikdebug"
        request.host = "enable-jit"
        request.queryItems = [URLQueryItem(name: "bundle-id", value: bundleID), URLQueryItem(name: "pid", value: String(getpid()))]
        guard txmStatus != "Unknown" else {
            jitError = "Could not determine TXM support. Use the external-debugger method with the documented matching script; do not guess the script type."
            return
        }
        if txmStatus == "Present" {
            guard let script = Bundle.main.url(forResource: "henge-jit", withExtension: "js"), let data = try? Data(contentsOf: script) else {
                jitError = "The matching Lintel JIT script is missing. Reinstall a complete build."
                return
            }
            request.queryItems?.append(URLQueryItem(name: "script-data", value: data.base64EncodedString()))
        }
        guard let url = request.url else { jitError = "Could not construct the StikDebug request."; return }
        beginWaitingForJIT()
        UIApplication.shared.open(url, options: [:]) { [weak self] accepted in
            Task { @MainActor in
                guard let self, !accepted else { return }
                self.stopWaitingForJIT()
                self.jitError = "iOS refused to open StikDebug. Install a compatible version and try again."
            }
        }
        // Accepted URL is deliberately NOT treated as successful JIT acquisition.
    }
}
