// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

struct Failure: Error { let message: String }
func check(_ value: Bool, _ message: String) throws { if !value { throw Failure(message: message) } }

@main
struct WindowsKeyboardCoreTests {
    static func main() throws {
        try check(WindowsKeyStroke.character("a") == WindowsKeyStroke(usage: 4, modifiers: []), "lowercase")
        try check(WindowsKeyStroke.character("A") == WindowsKeyStroke(usage: 4, modifiers: [0xe1]), "uppercase")
        try check(WindowsKeyStroke.character("!") == WindowsKeyStroke(usage: 0x1e, modifiers: [0xe1]), "shifted symbol")
        try check(WindowsKeyStroke.character("\n") == WindowsKeyStroke(usage: 0x28, modifiers: []), "enter")
        try check(WindowsKeyStroke.character("é") == nil, "unsupported Unicode is explicit")
        var events: [String] = []
        var scheduled: [() -> Void] = []
        let queue = WindowsKeyQueue(emit: { events.append("\($0):\($1)") }, schedule: { _, work in scheduled.append(work) })
        func next() { let f = scheduled.removeFirst(); f() }
        queue.enqueue(WindowsKeyStroke(usage: 0x06, modifiers: [0xe0, 0xe1]))
        queue.enqueue(WindowsKeyStroke(usage: 0x06, modifiers: []))
        try check(events == ["224:true", "225:true", "6:true"], "first key held with modifiers")
        next()
        try check(events.suffix(3) == ["6:false", "225:false", "224:false"], "release key before modifiers")
        next()
        try check(events.last == "6:true", "next repeated key pressed only after release")
        queue.reset()
        try check(events.last == "6:false", "reset releases active key")
        let count = events.count
        while !scheduled.isEmpty { next() }
        try check(events.count == count, "cancelled callbacks cannot send keys")
        queue.enqueue(WindowsKeyStroke(usage: 0x04, modifiers: [0xe1]))
        queue.reset()
        try check(events.suffix(2) == ["4:false", "225:false"], "reset releases modifier")
        while !scheduled.isEmpty { next() }
        queue.enqueue(WindowsKeyStroke(usage: 0x05, modifiers: []))
        next() // release occurred; inter-key gap is now pending
        let gapCount = events.count
        queue.reset()
        while !scheduled.isEmpty { next() }
        try check(events.count == gapCount, "reset during gap does not duplicate key-up")
        print("PASS: keyboard mapping, ordered modifiers, repeated keys and cancellation")
    }
}
