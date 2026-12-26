#pragma once

#include "ui/TextRenderer.h"

#include <functional>
#include <string>
#include <vector>

namespace geiss4pi {

// A single navigable settings-menu row: either a cyclable option list
// (Left/Right changes `selected`, invoking `onChange`) or a plain action
// (Enter invokes `onConfirm`).
struct MenuItem {
    std::string label;
    std::vector<std::string> options; // empty => action-only item
    int selected = 0;
    std::function<void(int)> onChange;
    std::function<void()> onConfirm;
    // Optional live text on the right of an action row, polled every frame
    // while the menu is open (throttle anything expensive). Empty = nothing.
    std::function<std::string()> statusProvider;
};

// A single step of the first-boot setup wizard. Either a pure info screen
// (empty `options`; any key advances) or an interactive configuration step
// (Left/Right cycles `options`, invoking `onChange`; Enter/Space advances).
// Combining configuration and explanation into one linear wizard is the
// whole point -- see docs/vision.md and docs/controls.md#first-boot-setup-wizard.
struct SetupStep {
    std::string title;
    std::string body;
    std::vector<std::string> options; // empty => pure info step
    int selected = 0;
    std::function<void(int)> onChange;
    // Optional live status line, polled every rendered frame while the step
    // is showing (providers should cache/throttle anything expensive). Drawn
    // highlighted below the body; a leading UTF-8 checkmark renders green.
    // Used by the Pi's Bluetooth pairing step (docs/controls.md#first-boot-setup-wizard).
    std::function<std::string()> statusProvider;
};

enum class NavAction { Up, Down, Left, Right, Confirm, Cancel };

// Two *mutually exclusive, full-takeover* screens, never blended with the live
// visualizer:
//   - The setup wizard: a dedicated first-boot (or replay-from-menu) screen.
//     Modeled after RetroPie/EmulationStation's first-run configuration UI --
//     it owns the whole frame (its own background, no dimmed visuals showing
//     through) and only hands off to the visualizer once finished.
//   - The settings menu (Esc): a lighter-weight, in-session pause-style
//     overlay on top of the (dimmed) live visualizer.
// Rendered via TextRenderer; navigated with the same keyboard used for live
// control (see control/Control.h -- while either is open, ControlHandler
// routes all keys here instead of the scene).
class Overlay {
public:
    void setMenuItems(std::vector<MenuItem> items) { items_ = std::move(items); }
    void setSetupSteps(std::vector<SetupStep> steps) { setupSteps_ = std::move(steps); }

    void openMenu();
    void closeMenu();
    bool isMenuOpen() const { return menuOpen_; }

    void startSetup();
    bool isSetupActive() const { return setupStep_ >= 0; }

    bool isOpen() const { return menuOpen_ || isSetupActive(); }

    // Single entry point for all keyboard navigation while `isOpen()`; see
    // control/Control.cpp. Internally dispatches to whichever screen is active.
    void handleNav(NavAction action);

    // Full-takeover setup screen: caller must NOT render the live visualizer
    // this frame (docs/vision.md: no text/UI blended with normal visualization).
    void renderSetup(TextRenderer& text, int screenW, int screenH);

    // Lightweight pause-style menu, drawn on top of whatever the caller
    // already rendered this frame (the dimmed live visualizer).
    void renderMenu(TextRenderer& text, int screenW, int screenH);

private:
    void advanceSetup();

    std::vector<MenuItem> items_;
    int selection_ = 0;
    bool menuOpen_ = false;

    std::vector<SetupStep> setupSteps_;
    int setupStep_ = -1; // -1 == not active
};

} // namespace geiss4pi

