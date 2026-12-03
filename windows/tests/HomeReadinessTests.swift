// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

@main
struct HomeReadinessTests {
    static func main() {
        func choose(_ running: Bool = false, _ unpacking: Bool = false,
                    _ disk: Bool = true, _ firmware: Bool = true,
                    _ ready: Bool = true, _ jit: Bool = true) -> HomeNextAction {
            HomeNextAction.choose(running: running, unpacking: unpacking, disk: disk,
                                  firmware: firmware, machineReady: ready, jit: jit)
        }
        precondition(choose(true, true, false, false, false, false) == .returnToWindows)
        precondition(choose(false, true, false, false, false, false) == .viewPreparation)
        precondition(choose(false, false, false, false, false, false) == .importDisk)
        precondition(choose(false, false, true, false, false, false) == .continueSetup)
        precondition(choose(false, false, true, true, false, true) == .continueSetup)
        precondition(choose(false, false, true, true, true, false) == .setUpJIT)
        precondition(choose() == .openWindows)
        for bits in 0..<64 {
            let action = choose(bits & 1 != 0, bits & 2 != 0, bits & 4 != 0,
                                bits & 8 != 0, bits & 16 != 0, bits & 32 != 0)
            precondition(!action.title.isEmpty && !action.detail(firmware: bits & 8 != 0).isEmpty)
            if action == .openWindows {
                precondition(bits & 1 == 0 && bits & 2 == 0 && bits & 4 != 0 &&
                             bits & 8 != 0 && bits & 16 != 0 && bits & 32 != 0)
            }
        }
        print("PASS: home action routing and readiness combinations")
    }
}
