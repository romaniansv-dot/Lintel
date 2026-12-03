// SPDX-License-Identifier: GPL-2.0-or-later
import QuartzCore
import SwiftUI
import UIKit

/// Shared pointer state between the upper Windows 11 Metal screen and the lower Laptop Glass Trackpad.
@MainActor
final class PointerController {
    static let shared = PointerController()

    var cursorX: Double = 0.5
    var cursorY: Double = 0.5
    private(set) var heldButtons: UInt8 = 0
    private var activeClick: UInt8 = 0
    private var extraButtons: UInt8 = 0
    private var clickQueue: [(UInt8, Double?, Double?)] = []
    private var clickInProgress = false
    private var clickGeneration = 0

    private func report(wheel: Int8 = 0) {
        WinIOSBridge.shared.sendTabletNormalizedX(cursorX, y: cursorY, buttons: heldButtons | activeClick | extraButtons, wheel: wheel)
    }

    func reset() {
        clickGeneration += 1
        clickQueue.removeAll()
        clickInProgress = false
        activeClick = 0
        heldButtons = 0
        extraButtons = 0
        report()
    }

    private func enqueueClick(_ mask: UInt8, x: Double? = nil, y: Double? = nil) {
        guard clickQueue.count < 64 else { return }
        clickQueue.append((mask, x, y))
        startNextClick()
    }

    private func startNextClick() {
        guard !clickInProgress, !clickQueue.isEmpty else { return }
        clickInProgress = true
        let (mask, x, y) = clickQueue.removeFirst()
        if let x, let y { cursorX = x; cursorY = y; report() }
        let generation = clickGeneration
        if x == nil {
            beginClickPress(mask, generation: generation)
        } else {
            // A direct touch moves the pointer before pressing so Windows can hit-test it.
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.014) { [weak self] in
                self?.beginClickPress(mask, generation: generation)
            }
        }
    }

    private func beginClickPress(_ mask: UInt8, generation: Int) {
        guard clickGeneration == generation else { return }
        activeClick = mask
        report()
        // Keep press and release edges long enough for the guest to consume them.
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.055) { [weak self] in
            guard let self, self.clickGeneration == generation else { return }
            self.activeClick = 0
            self.report()
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.02) { [weak self] in
                guard let self, self.clickGeneration == generation else { return }
                self.clickInProgress = false
                self.startNextClick()
            }
        }
    }

    private var lastTapTime: CFTimeInterval = 0
    private var lastTapX: Double = 0.5
    private var lastTapY: Double = 0.5

    private init() {}

    func moveAbsolute(x: Double, y: Double, extraButtons: UInt8 = 0) {
        cursorX = min(1.0, max(0.0, x))
        cursorY = min(1.0, max(0.0, y))
        self.extraButtons = extraButtons
        report()
    }

    func moveRelative(dxPoints: CGFloat, dyPoints: CGFloat, padWidth: CGFloat, padHeight: CGFloat, extraButtons: UInt8 = 0) {
        // Natural laptop trackpad ballistics: fine pixel control at low speed, brisk traversal on flicks.
        let dist = hypot(Double(dxPoints), Double(dyPoints))
        let gain = min(2.35, 0.95 + dist * 0.055)
        let refW = Double(max(220.0, padWidth))
        let refH = Double(max(130.0, padHeight))
        let dx = (Double(dxPoints) / refW) * gain
        let dy = (Double(dyPoints) / refH) * gain
        cursorX = min(1.0, max(0.0, cursorX + dx))
        cursorY = min(1.0, max(0.0, cursorY + dy))
        self.extraButtons = extraButtons
        report()
    }

    func setHeldButton(_ mask: UInt8, down: Bool) {
        if down {
            heldButtons |= mask
        } else {
            heldButtons &= ~mask
        }
        report()
    }

    func scroll(steps: Int8) {
        guard steps != 0 else { return }
        report(wheel: steps)
    }

    /// Direct-touch tap on the Windows display with automatic double-click coordinate snapping
    /// and hover-before-press sequencing for Windows 11 XAML / Desktop icons.
    func directTapAt(x: Double, y: Double, buttonMask: UInt8) {
        let now = CACurrentMediaTime()
        let dist = hypot(x - lastTapX, y - lastTapY)
        if now - lastTapTime < 0.40 && dist < 0.045 {
            // Snap rapid second tap to the exact pixel of the first tap so Win32 double-clicks register 100% reliably!
            cursorX = lastTapX
            cursorY = lastTapY
        } else {
            cursorX = min(1.0, max(0.0, x))
            cursorY = min(1.0, max(0.0, y))
            lastTapX = cursorX
            lastTapY = cursorY
        }
        lastTapTime = now

        enqueueClick(buttonMask, x: cursorX, y: cursorY)
    }

    /// Trackpad tap-to-click at the current cursor position.
    func clickAtCurrent(buttonMask: UInt8) {
        enqueueClick(buttonMask)
    }
}

/// Public UIKit scene orientation helpers for the optional laptop layout.
@MainActor
enum SceneOrientationController {
    private static var currentPreferred: UIInterfaceOrientationMask = .portrait

    static func activeWindowScene() -> UIWindowScene? {
        UIApplication.shared.connectedScenes
            .compactMap { $0 as? UIWindowScene }
            .first { $0.activationState == .foregroundActive }
            ?? UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
    }

    /// When entering Laptop Mode on the unfolded iPhone Duo inner canvas (951x669 -> 669x951),
    /// rotate to Portrait so the physical hinge runs horizontally between the top screen and bottom keyboard deck.
    static func alignForLaptopPostureIfLandscape(size: CGSize) {
        guard size.width > size.height, max(size.width, size.height) > 780 else { return }
        guard let scene = activeWindowScene() else { return }
        currentPreferred = .portrait
        scene.requestGeometryUpdate(.iOS(interfaceOrientations: .portrait)) { _ in }
    }

    /// Cycles scene orientation 90°/180° even when system Orientation Lock is active.
    static func rotateDeckOrientation() {
        guard let scene = activeWindowScene() else { return }
        let next: UIInterfaceOrientationMask
        switch scene.interfaceOrientation {
        case .portrait:
            next = .portraitUpsideDown
        case .portraitUpsideDown:
            next = .landscapeRight
        case .landscapeRight:
            next = .landscapeLeft
        default:
            next = .portrait
        }
        currentPreferred = next
        scene.requestGeometryUpdate(.iOS(interfaceOrientations: next)) { _ in }
    }
}

