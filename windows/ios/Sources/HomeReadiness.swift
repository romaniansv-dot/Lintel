// SPDX-License-Identifier: GPL-2.0-or-later

/// A single source of truth for the home screen's next action and copy.
enum HomeNextAction: Equatable {
    case returnToWindows, viewPreparation, importDisk, continueSetup, setUpJIT, openWindows

    static func choose(running: Bool, unpacking: Bool, disk: Bool, firmware: Bool,
                       machineReady: Bool, jit: Bool) -> HomeNextAction {
        if running { return .returnToWindows }
        if unpacking { return .viewPreparation }
        if !disk { return .importDisk }
        if !firmware || !machineReady { return .continueSetup }
        if !jit { return .setUpJIT }
        return .openWindows
    }

    var title: String {
        switch self {
        case .returnToWindows: return "Return to Windows"
        case .viewPreparation: return "View disk preparation"
        case .importDisk: return "Import a Windows disk"
        case .continueSetup: return "Continue setup"
        case .setUpJIT: return "Set up JIT"
        case .openWindows: return "Open Windows"
        }
    }
    func detail(firmware: Bool) -> String {
        switch self {
        case .returnToWindows: return "Your session is running."
        case .viewPreparation: return "Your Windows disk is being prepared. Keep Lintel open."
        case .importDisk: return "Start with your prepared Windows .hvsparse or .img file."
        case .continueSetup:
            return firmware ? "Check your machine files before starting." : "Your disk is here. Add the missing firmware next."
        case .setUpJIT: return "Your files are here. Enable JIT to continue."
        case .openWindows: return "Files and JIT are ready. Windows boot has not been verified yet."
        }
    }
}
