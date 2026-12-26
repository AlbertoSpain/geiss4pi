#include "control/Control.h"

#include <SDL.h>
#include <cstdio>

namespace geiss4pi {

namespace {
ControlAction mapKey(const SDL_Keysym& pressed) {
    switch (pressed.sym) {
        case SDLK_1: return ControlAction::SelectPreset1;
        case SDLK_2: return ControlAction::SelectPreset2;
        case SDLK_3: return ControlAction::SelectPreset3;
        case SDLK_4: return ControlAction::SelectPreset4;
        case SDLK_5: return ControlAction::SelectPreset5;
        case SDLK_6: return ControlAction::SelectPreset6;
        case SDLK_7: return ControlAction::SelectPreset7;
        case SDLK_8: return ControlAction::SelectPreset8;
        case SDLK_9: return ControlAction::SelectPreset9;
        case SDLK_0: return ControlAction::SelectPreset10;
        case SDLK_n: return ControlAction::NextPreset;
        case SDLK_p: return ControlAction::PrevPreset;
        case SDLK_SPACE: return ControlAction::RandomPreset;
        case SDLK_UP: return ControlAction::ZoomOut;
        case SDLK_DOWN: return ControlAction::ZoomIn;
        case SDLK_LEFT: return ControlAction::RotateLeft;
        case SDLK_RIGHT: return ControlAction::RotateRight;
        case SDLK_w: return ControlAction::FeedbackUp;
        case SDLK_s: return ControlAction::FeedbackDown;
        case SDLK_f: return ControlAction::Flash;
        case SDLK_c: return ControlAction::CyclePalette;
        case SDLK_v: return ControlAction::CycleWaveform;
        case SDLK_e: return ControlAction::CycleEffect;
        case SDLK_k: return ControlAction::CycleMirror;
        case SDLK_RIGHTBRACKET: return ControlAction::DensityUp;
        case SDLK_LEFTBRACKET: return ControlAction::DensityDown;
        case SDLK_a: return ControlAction::ToggleAutoDirector;
        case SDLK_r: return ControlAction::ResetOffsets;
        case SDLK_TAB: return ControlAction::ToggleHud;
        case SDLK_ESCAPE: return ControlAction::OpenMenu;
        // Needs Shift: a bare Q sits among the live controls, and one slip
        // mid-session used to drop the show to a login prompt.
        case SDLK_q: return (pressed.mod & KMOD_SHIFT) ? ControlAction::Quit : ControlAction::None;
        default: return ControlAction::None;
    }
}
} // namespace

ControlHandler::ControlHandler(SceneState& scene, Director& director, Overlay& overlay)
    : scene_(scene), director_(director), overlay_(overlay) {}

bool ControlHandler::pollEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) quitRequested_ = true;
        if (e.type == SDL_KEYDOWN && e.key.repeat == 0) {
            if (overlay_.isOpen()) {
                handleOverlayKey(e.key.keysym.sym);
            } else {
                handleAction(mapKey(e.key.keysym));
            }
        }
    }
    return !quitRequested_;
}

void ControlHandler::handleOverlayKey(int sdlKeycode) {
    switch (sdlKeycode) {
        case SDLK_UP: overlay_.handleNav(NavAction::Up); break;
        case SDLK_DOWN: overlay_.handleNav(NavAction::Down); break;
        case SDLK_LEFT: overlay_.handleNav(NavAction::Left); break;
        case SDLK_RIGHT: overlay_.handleNav(NavAction::Right); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SPACE: overlay_.handleNav(NavAction::Confirm); break;
        case SDLK_ESCAPE: overlay_.handleNav(NavAction::Cancel); break;
        default: break;
    }
}

void ControlHandler::handleAction(ControlAction action) {
    constexpr float kZoomStep = 0.01f;
    constexpr float kRotateStep = 0.01f;
    constexpr float kFeedbackStep = 0.01f;

    switch (action) {
        case ControlAction::SelectPreset1: scene_.selectPreset(0); break;
        case ControlAction::SelectPreset2: scene_.selectPreset(1); break;
        case ControlAction::SelectPreset3: scene_.selectPreset(2); break;
        case ControlAction::SelectPreset4: scene_.selectPreset(3); break;
        case ControlAction::SelectPreset5: scene_.selectPreset(4); break;
        case ControlAction::SelectPreset6: scene_.selectPreset(5); break;
        case ControlAction::SelectPreset7: scene_.selectPreset(6); break;
        case ControlAction::SelectPreset8: scene_.selectPreset(7); break;
        case ControlAction::SelectPreset9: scene_.selectPreset(8); break;
        case ControlAction::SelectPreset10: scene_.selectPreset(9); break;
        case ControlAction::NextPreset:
            scene_.selectPreset((scene_.activePresetIndex() + 1) % static_cast<int>(scene_.presetCount()));
            break;
        case ControlAction::PrevPreset:
            scene_.selectPreset((scene_.activePresetIndex() + static_cast<int>(scene_.presetCount()) - 1) %
                                static_cast<int>(scene_.presetCount()));
            break;
        case ControlAction::RandomPreset: scene_.selectRandomPreset(); break;
        case ControlAction::ZoomOut: scene_.addZoomOffset(-kZoomStep); break;
        case ControlAction::ZoomIn: scene_.addZoomOffset(kZoomStep); break;
        case ControlAction::RotateLeft: scene_.addRotateOffset(-kRotateStep); break;
        case ControlAction::RotateRight: scene_.addRotateOffset(kRotateStep); break;
        case ControlAction::FeedbackUp: scene_.addFeedbackOffset(kFeedbackStep); break;
        case ControlAction::FeedbackDown: scene_.addFeedbackOffset(-kFeedbackStep); break;
        case ControlAction::Flash: scene_.triggerFlash(); break;
        case ControlAction::CyclePalette: scene_.cyclePalette(); break;
        case ControlAction::CycleWaveform: scene_.cycleWaveformMode(); break;
        case ControlAction::CycleEffect: scene_.cycleEffect(); break;
        case ControlAction::CycleMirror: scene_.cycleMirror(); break;
        case ControlAction::DensityUp: scene_.addDensityOffset(0.05f); break;
        case ControlAction::DensityDown: scene_.addDensityOffset(-0.05f); break;
        case ControlAction::ToggleAutoDirector: director_.setEnabled(!director_.enabled()); break;
        case ControlAction::ResetOffsets: scene_.resetOffsets(); break;
        case ControlAction::ToggleHud: hudVisible_ = !hudVisible_; break;
        case ControlAction::OpenMenu: overlay_.openMenu(); break;
        case ControlAction::Quit: quitRequested_ = true; break;
        case ControlAction::None: break;
    }
}

} // namespace geiss4pi
