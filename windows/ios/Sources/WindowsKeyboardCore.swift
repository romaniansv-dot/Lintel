// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

/// USB keyboard usage and modifiers for one ordered press-and-release.
struct WindowsKeyStroke: Equatable {
    let usage: UInt8
    let modifiers: [UInt8]

    static func character(_ ch: Character) -> WindowsKeyStroke? {
        var result: (UInt8, Bool)?
        if let ascii = ch.asciiValue {
            switch ascii {
            case 97...122: result = (0x04 + ascii - 97, false)
            case 65...90: result = (0x04 + ascii - 65, true)
            case 49...57: result = (0x1e + ascii - 49, false)
            case 48: result = (0x27, false)
            case 10, 13: result = (0x28, false)
            case 9: result = (0x2b, false)
            case 32: result = (0x2c, false)
            default: break
            }
        }
        if result == nil {
            let symbols: [Character: (UInt8, Bool)] = [
                "!": (0x1e, true), "@": (0x1f, true), "#": (0x20, true), "$": (0x21, true),
                "%": (0x22, true), "^": (0x23, true), "&": (0x24, true), "*": (0x25, true),
                "(": (0x26, true), ")": (0x27, true), "-": (0x2d, false), "_": (0x2d, true),
                "=": (0x2e, false), "+": (0x2e, true), "[": (0x2f, false), "{": (0x2f, true),
                "]": (0x30, false), "}": (0x30, true), "\\": (0x31, false), "|": (0x31, true),
                ";": (0x33, false), ":": (0x33, true), "'": (0x34, false), "\"": (0x34, true),
                "`": (0x35, false), "~": (0x35, true), ",": (0x36, false), "<": (0x36, true),
                ".": (0x37, false), ">": (0x37, true), "/": (0x38, false), "?": (0x38, true),
            ]
            result = symbols[ch]
        }
        guard let (usage, shifted) = result else { return nil }
        return WindowsKeyStroke(usage: usage, modifiers: shifted ? [0xe1] : [])
    }
}

/// Main-thread queue: hold modifiers until after the key is released and never
/// overlap consecutive software keystrokes. Injected scheduler enables tests.
final class WindowsKeyQueue {
    typealias Emit = (UInt8, Bool) -> Void
    typealias Schedule = (TimeInterval, @escaping () -> Void) -> Void
    private let emit: Emit
    private let schedule: Schedule
    private var pending: [WindowsKeyStroke] = []
    private var current: WindowsKeyStroke?
    private var isPressed = false
    private var generation = 0
    private let maxPending = 4096

    init(emit: @escaping Emit, schedule: @escaping Schedule = { delay, work in
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: work)
    }) {
        self.emit = emit
        self.schedule = schedule
    }

    @discardableResult
    func enqueue(_ stroke: WindowsKeyStroke) -> Bool {
        guard pending.count < maxPending else { return false }
        pending.append(stroke)
        if current == nil { startNext() }
        return true
    }

    private func startNext() {
        guard current == nil, !pending.isEmpty else { return }
        let stroke = pending.removeFirst()
        current = stroke
        isPressed = true
        let token = generation
        stroke.modifiers.forEach { emit($0, true) }
        emit(stroke.usage, true)
        schedule(0.05) { [weak self] in
            guard let self, self.generation == token, self.current != nil else { return }
            self.emit(stroke.usage, false)
            stroke.modifiers.reversed().forEach { self.emit($0, false) }
            self.isPressed = false
            // Keep current set during the gap so a new enqueue can't skip the gap.
            self.schedule(0.01) { [weak self] in
                guard let self, self.generation == token else { return }
                self.current = nil
                self.startNext()
            }
        }
    }

    /// Cancels delayed work and releases any key and modifiers still held.
    func reset() {
        generation += 1
        pending.removeAll()
        if isPressed, let stroke = current {
            emit(stroke.usage, false)
            stroke.modifiers.reversed().forEach { emit($0, false) }
        }
        isPressed = false
        current = nil
    }
}
