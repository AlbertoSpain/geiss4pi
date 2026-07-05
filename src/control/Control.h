#pragma once

#include "director/Director.h"
#include "geiss4pi/Types.h"
#include "scene/SceneState.h"
#include "ui/Overlay.h"

namespace geiss4pi {

// Normalizes SDL keyboard events into ControlAction (docs/controls.md) and
// applies them to the scene/director. Designed so MIDI/gamepad/OSC backends can
// emit the same ControlAction values later without touching call sites. While
// the overlay (menu/tutorial) is open, all keys are routed to it instead --
// live control is suspended, like a game's pause menu.
class ControlHandler {
public:
    ControlHandler(SceneState& scene, Director& director, Overlay& overlay);

    // Pumps pending SDL events. Returns false once the app should quit.
    bool pollEvents();

    bool hudVisible() const { return hudVisible_; }

private:
    void handleAction(ControlAction action);
    void handleOverlayKey(int sdlKeycode);

    SceneState& scene_;
    Director& director_;
    Overlay& overlay_;
    bool hudVisible_ = false; // off by default: no text during normal visualization (docs/vision.md)
    bool quitRequested_ = false;
};

} // namespace geiss4pi
