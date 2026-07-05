#pragma once

#include "ui/TextRenderer.h"

#include <functional>
#include <string>
#include <vector>

namespace geiss4pi {

// A single navigable row: either a cyclable option list (Left/Right changes
// `selected`, invoking `onChange`) or a plain action (Enter invokes `onConfirm`).
struct MenuItem {
    std::string label;
    std::vector<std::string> options; // empty => action-only item
    int selected = 0;
    std::function<void(int)> onChange;
    std::function<void()> onConfirm;
};

// On-screen configuration menu + first-boot tutorial overlay (docs/controls.md
// #menu-mode, #first-boot-tutorial). Rendered via TextRenderer; navigated with
// the same keyboard used for live control (see control/Control.h -- while the
// overlay is open, ControlHandler routes all keys here instead of the scene).
class Overlay {
public:
    void setMenuItems(std::vector<MenuItem> items) { items_ = std::move(items); }

    void openMenu();
    void closeMenu();
    bool isMenuOpen() const { return menuOpen_; }

    void startTutorial();
    bool isTutorialActive() const { return tutorialStep_ >= 0; }
    void advanceTutorial(); // any key press during the tutorial calls this

    bool isOpen() const { return menuOpen_ || isTutorialActive(); }

    void moveSelection(int delta);
    void changeValue(int delta);
    void confirm();
    void close(); // Esc: closes menu or skips the tutorial

    void render(TextRenderer& text, int screenW, int screenH);

private:
    std::vector<MenuItem> items_;
    int selection_ = 0;
    bool menuOpen_ = false;

    int tutorialStep_ = -1; // -1 == not active
    static const std::vector<std::string>& tutorialSteps();
};

} // namespace geiss4pi
