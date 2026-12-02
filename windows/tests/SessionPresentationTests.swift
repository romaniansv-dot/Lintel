// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
@main struct SessionPresentationTests {
    static func main() {
        var state = SessionPresentation()
        assert(!state.fullscreen && state.controlsVisible)
        state.setFullscreen(true)
        assert(state.fullscreen && !state.controlsVisible)
        state.toggleControls(); assert(state.controlsVisible)
        state.toggleControls(); assert(!state.controlsVisible)
        state.setFullscreen(false); assert(!state.fullscreen && state.controlsVisible)
        state.externalDisplayChanged(true, running: true)
        assert(state.displayConnected && state.fullscreen && !state.controlsVisible)
        state.externalDisplayChanged(false, running: true)
        assert(!state.displayConnected && !state.fullscreen && state.controlsVisible)
        state.externalDisplayChanged(true, running: false)
        assert(!state.fullscreen)
        state.sessionStarted(); assert(state.fullscreen)
        state.setFullscreen(true) // manual choice survives disconnect
        state.externalDisplayChanged(false, running: true); assert(state.fullscreen)
        state.sessionStopped(); assert(!state.fullscreen && state.controlsVisible)
        print("Session presentation tests passed")
    }
}
