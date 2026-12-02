// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

/// One-shot modifiers shared by the iOS text keyboard and the Windows key deck.
@MainActor
final class WindowsKeyboardController: ObservableObject {
    @Published private(set) var modifiers: Set<UInt8> = []
    @Published var notice: String?
    private lazy var queue = WindowsKeyQueue { key, down in
        WinIOSBridge.shared.sendKeyHid(key, down: down)
    }
    private let order: [UInt8] = [0xe0, 0xe1, 0xe2, 0xe3]

    func toggle(_ modifier: UInt8) {
        if modifiers.contains(modifier) { modifiers.remove(modifier) }
        else { modifiers.insert(modifier) }
    }
    func clearModifiers() { modifiers.removeAll() }

    func key(_ usage: UInt8) {
        let selected = order.filter { modifiers.contains($0) }
        clearModifiers()
        submit(WindowsKeyStroke(usage: usage, modifiers: selected))
    }

    func shortcut(_ usage: UInt8, modifiers keys: [UInt8]) {
        clearModifiers()
        submit(WindowsKeyStroke(usage: usage, modifiers: keys))
    }

    func type(_ text: String) {
        notice = nil
        var unsupported = false
        for character in text {
            guard let mapped = WindowsKeyStroke.character(character) else { unsupported = true; continue }
            let combined = Set(mapped.modifiers).union(modifiers)
            let selected = order.filter { combined.contains($0) }
            clearModifiers()
            submit(WindowsKeyStroke(usage: mapped.usage, modifiers: selected))
        }
        if unsupported { notice = "Some characters cannot be typed as USB keys. Use a US English Windows keyboard layout; accents and emoji may not work." }
    }

    private func submit(_ stroke: WindowsKeyStroke) {
        if !queue.enqueue(stroke) { notice = "Typing queue is full. Wait for Windows to catch up and try again." }
    }
    func reset() { clearModifiers(); queue.reset(); notice = nil }
}

private struct WindowsKey: Identifiable {
    let label: String
    let usage: UInt8
    var weight: CGFloat = 1
    var id: String { "\(label)-\(usage)" }
}

/// A compact, scrollable keyboard sized for both iPhone and iPad. Modifiers are
/// one-shot; tap Ctrl, Shift, Alt or Win, then tap the desired key.
struct WindowsKeyboardPanel: View {
    @ObservedObject var keyboard: WindowsKeyboardController
    let close: () -> Void
    @State private var showFunctions = false

    private let rows: [[WindowsKey]] = [
        [WindowsKey(label:"1",usage:0x1e),WindowsKey(label:"2",usage:0x1f),WindowsKey(label:"3",usage:0x20),WindowsKey(label:"4",usage:0x21),WindowsKey(label:"5",usage:0x22),WindowsKey(label:"6",usage:0x23),WindowsKey(label:"7",usage:0x24),WindowsKey(label:"8",usage:0x25),WindowsKey(label:"9",usage:0x26),WindowsKey(label:"0",usage:0x27)],
        [WindowsKey(label:"Q",usage:0x14),WindowsKey(label:"W",usage:0x1a),WindowsKey(label:"E",usage:0x08),WindowsKey(label:"R",usage:0x15),WindowsKey(label:"T",usage:0x17),WindowsKey(label:"Y",usage:0x1c),WindowsKey(label:"U",usage:0x18),WindowsKey(label:"I",usage:0x0c),WindowsKey(label:"O",usage:0x12),WindowsKey(label:"P",usage:0x13)],
        [WindowsKey(label:"A",usage:0x04),WindowsKey(label:"S",usage:0x16),WindowsKey(label:"D",usage:0x07),WindowsKey(label:"F",usage:0x09),WindowsKey(label:"G",usage:0x0a),WindowsKey(label:"H",usage:0x0b),WindowsKey(label:"J",usage:0x0d),WindowsKey(label:"K",usage:0x0e),WindowsKey(label:"L",usage:0x0f)],
        [WindowsKey(label:"Z",usage:0x1d),WindowsKey(label:"X",usage:0x1b),WindowsKey(label:"C",usage:0x06),WindowsKey(label:"V",usage:0x19),WindowsKey(label:"B",usage:0x05),WindowsKey(label:"N",usage:0x11),WindowsKey(label:"M",usage:0x10),WindowsKey(label:",",usage:0x36),WindowsKey(label:".",usage:0x37),WindowsKey(label:"/",usage:0x38)],
        [WindowsKey(label:"Tab",usage:0x2b,weight:1.2),WindowsKey(label:"Space",usage:0x2c,weight:3.0),WindowsKey(label:"⌫",usage:0x2a,weight:1.2),WindowsKey(label:"Enter",usage:0x28,weight:1.5)]
    ]
    private let symbols: [[WindowsKey]] = [
        [WindowsKey(label:"` ~",usage:0x35),WindowsKey(label:"- _",usage:0x2d),WindowsKey(label:"= +",usage:0x2e),WindowsKey(label:"[ {",usage:0x2f),WindowsKey(label:"] }",usage:0x30),WindowsKey(label:"\\ |",usage:0x31)],
        [WindowsKey(label:"; :",usage:0x33),WindowsKey(label:"' \"",usage:0x34),WindowsKey(label:", <",usage:0x36),WindowsKey(label:". >",usage:0x37),WindowsKey(label:"/ ?",usage:0x38),WindowsKey(label:"Caps",usage:0x39)],
        [WindowsKey(label:"Esc",usage:0x29),WindowsKey(label:"Insert",usage:0x49),WindowsKey(label:"Delete",usage:0x4c),WindowsKey(label:"Home",usage:0x4a),WindowsKey(label:"End",usage:0x4d)],
        [WindowsKey(label:"PgUp",usage:0x4b),WindowsKey(label:"PgDn",usage:0x4e),WindowsKey(label:"←",usage:0x50),WindowsKey(label:"↑",usage:0x52),WindowsKey(label:"↓",usage:0x51),WindowsKey(label:"→",usage:0x4f)],
        (0..<12).map { WindowsKey(label:"F\($0 + 1)", usage:UInt8(0x3a + $0)) }
    ]

    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Text("Windows keyboard").font(.subheadline.bold())
                Spacer()
                Button(showFunctions ? "Letters" : "Symbols & F keys") { showFunctions.toggle() }
                    .font(.subheadline.weight(.semibold)).frame(minHeight: 40)
                Button(action: close) { Image(systemName: "keyboard.chevron.compact.down").frame(width: 44, height: 44) }
                    .accessibilityLabel("Hide Windows keyboard")
            }.padding(.horizontal, 12)
            KeyboardModifierBar(keyboard: keyboard)
            ScrollView(.vertical) {
                VStack(spacing: 4) {
                    ForEach(Array((showFunctions ? symbols : rows).enumerated()), id: \.offset) { entry in
                        let row = entry.element
                        if row.count > 10 {
                            ScrollView(.horizontal, showsIndicators: true) {
                                HStack(spacing: 4) { ForEach(row) { key in keyButton(key).frame(width: 46) } }
                            }
                        } else {
                            GeometryReader { geo in
                                let total = row.reduce(CGFloat.zero) { $0 + $1.weight }
                                let width = max(1, geo.size.width - CGFloat(max(0, row.count - 1)) * 4)
                                HStack(spacing: 4) {
                                    ForEach(row) { key in keyButton(key).frame(width: width * key.weight / total) }
                                }
                            }.frame(height: 42)
                        }
                    }
                    if let notice = keyboard.notice {
                        Text(notice).font(.footnote).foregroundStyle(.orange).frame(maxWidth: .infinity, alignment: .leading)
                    }
                    Text("Modifiers apply to the next key. Symbols use the Windows US keyboard layout; tap Shift for the second symbol.")
                        .font(.caption).foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading)
                }.padding(.horizontal, 8).padding(.bottom, 8)
            }
        }
        .background(.regularMaterial)
    }

    private func keyButton(_ key: WindowsKey) -> some View {
        Button { keyboard.key(key.usage) } label: {
            Text(key.label).font(.system(size: key.label.count > 3 ? 12 : 16, weight: .medium))
                .lineLimit(1).minimumScaleFactor(0.7)
                .frame(maxWidth: .infinity, minHeight: 42)
                .background(Color(uiColor: .tertiarySystemFill), in: RoundedRectangle(cornerRadius: 7))
        }.buttonStyle(.plain).accessibilityLabel(key.label == "⌫" ? "Backspace" : key.label)
    }
}

struct KeyboardModifierBar: View {
    @ObservedObject var keyboard: WindowsKeyboardController
    private let modifiers: [(String, UInt8)] = [("Ctrl",0xe0), ("Shift",0xe1), ("Alt",0xe2), ("Win",0xe3)]
    var body: some View {
        ScrollView(.horizontal, showsIndicators: true) {
            HStack(spacing: 6) {
                ForEach(modifiers.indices, id: \.self) { index in
                    let (label, hid) = modifiers[index]
                    Button { keyboard.toggle(hid) } label: {
                        Text(label).font(.subheadline.weight(.semibold)).frame(minWidth: 48, minHeight: 40)
                            .background(keyboard.modifiers.contains(hid) ? Color.blue : Color(uiColor: .tertiarySystemFill), in: RoundedRectangle(cornerRadius: 8))
                    }.buttonStyle(.plain).accessibilityLabel(label).accessibilityAddTraits(keyboard.modifiers.contains(hid) ? .isSelected : [])
                }
                Divider().frame(height: 25)
                quick("Esc", 0x29)
                quick("Tab", 0x2b)
                quick("←", 0x50)
                quick("↑", 0x52)
                quick("↓", 0x51)
                quick("→", 0x4f)
                Menu("Shortcuts") {
                    Button("Copy · Ctrl+C") { keyboard.shortcut(0x06, modifiers: [0xe0]) }
                    Button("Paste · Ctrl+V") { keyboard.shortcut(0x19, modifiers: [0xe0]) }
                    Button("Cut · Ctrl+X") { keyboard.shortcut(0x1b, modifiers: [0xe0]) }
                    Button("Select all · Ctrl+A") { keyboard.shortcut(0x04, modifiers: [0xe0]) }
                    Button("Undo · Ctrl+Z") { keyboard.shortcut(0x1d, modifiers: [0xe0]) }
                    Button("Switch apps · Alt+Tab") { keyboard.shortcut(0x2b, modifiers: [0xe2]) }
                    Button("Run · Win+R") { keyboard.shortcut(0x15, modifiers: [0xe3]) }
                    Button("File Explorer · Win+E") { keyboard.shortcut(0x08, modifiers: [0xe3]) }
                    Button("Task Manager · Ctrl+Shift+Esc") { keyboard.shortcut(0x29, modifiers: [0xe0, 0xe1]) }
                    Button("Ctrl+Alt+Delete") { keyboard.shortcut(0x4c, modifiers: [0xe0, 0xe2]) }
                }.font(.subheadline.weight(.semibold)).frame(minHeight: 40).padding(.horizontal, 8)
            }.padding(.horizontal, 8)
        }.padding(.bottom, 4)
    }
    private func quick(_ label: String, _ code: UInt8) -> some View {
        Button(label) { keyboard.key(code) }
            .font(.subheadline.weight(.medium)).frame(minWidth: 40, minHeight: 40)
            .background(Color(uiColor: .tertiarySystemFill), in: RoundedRectangle(cornerRadius: 8))
            .buttonStyle(.plain)
    }
}
