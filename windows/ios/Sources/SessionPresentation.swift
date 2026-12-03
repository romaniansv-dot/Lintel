// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

/// Presentation only; never changes the virtual disk or the Windows session.
struct SessionPresentation {
    private(set) var fullscreen = false
    private(set) var controlsVisible = true
    private(set) var displayConnected = false
    private var enteredForExternalDisplay = false

    mutating func setFullscreen(_ enabled: Bool) {
        fullscreen = enabled
        controlsVisible = !enabled
        enteredForExternalDisplay = false
    }
    mutating func toggleControls() {
        guard fullscreen else { return }
        controlsVisible.toggle()
    }
    mutating func revealControls() { controlsVisible = true }
    mutating func externalDisplayChanged(_ connected: Bool, running: Bool) {
        let justConnected = connected && !displayConnected
        let justDisconnected = !connected && displayConnected
        displayConnected = connected
        if justConnected && running && !fullscreen {
            fullscreen = true
            controlsVisible = false
            enteredForExternalDisplay = true
        } else if justDisconnected && enteredForExternalDisplay {
            fullscreen = false
            controlsVisible = true
            enteredForExternalDisplay = false
        }
    }
    mutating func sessionStarted() {
        if displayConnected && !fullscreen {
            fullscreen = true
            controlsVisible = false
            enteredForExternalDisplay = true
        }
    }
    mutating func sessionStopped() {
        fullscreen = false
        controlsVisible = true
        enteredForExternalDisplay = false
    }
}
