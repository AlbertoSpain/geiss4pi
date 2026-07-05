#include "ui/Overlay.h"

#include <algorithm>
#include <cstdio>

namespace geiss4pi {

const std::vector<std::string>& Overlay::tutorialSteps() {
    static const std::vector<std::string> steps = {
        "Welcome to geiss4pi!",
        "Music playing anywhere on this device drives the visuals.",
        "Press 1-9 to jump to a preset, or Space for a random one.",
        "Arrow keys bias zoom/rotation; W/S adjust the trail length.",
        "F flashes, C cycles palettes, E cycles effect types, K toggles the mirror.",
        "[ and ] change how much is on screen (density).",
        "Press A to toggle the automatic director on/off.",
        "Press Esc any time to open the settings menu. Tab toggles this HUD.",
        "That's it -- press any key to start!",
    };
    return steps;
}

void Overlay::openMenu() {
    if (isTutorialActive()) return;
    menuOpen_ = true;
    selection_ = 0;
}

void Overlay::closeMenu() { menuOpen_ = false; }

void Overlay::startTutorial() { tutorialStep_ = 0; }

void Overlay::advanceTutorial() {
    if (!isTutorialActive()) return;
    tutorialStep_++;
    if (tutorialStep_ >= static_cast<int>(tutorialSteps().size())) tutorialStep_ = -1;
}

void Overlay::moveSelection(int delta) {
    if (!menuOpen_ || items_.empty()) return;
    selection_ = (selection_ + delta + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
}

void Overlay::changeValue(int delta) {
    if (!menuOpen_ || items_.empty()) return;
    MenuItem& item = items_[selection_];
    if (item.options.empty()) return;
    int n = static_cast<int>(item.options.size());
    item.selected = (item.selected + delta + n) % n;
    if (item.onChange) item.onChange(item.selected);
}

void Overlay::confirm() {
    if (isTutorialActive()) {
        advanceTutorial();
        return;
    }
    if (!menuOpen_ || items_.empty()) return;
    MenuItem& item = items_[selection_];
    if (item.onConfirm) item.onConfirm();
}

void Overlay::close() {
    if (isTutorialActive()) {
        tutorialStep_ = -1;
        return;
    }
    closeMenu();
}

void Overlay::render(TextRenderer& text, int screenW, int screenH) {
    if (isTutorialActive()) {
        const auto& steps = tutorialSteps();
        size_t stepIdx = static_cast<size_t>(tutorialStep_);
        const std::string& line = steps[stepIdx];

        // Heavily dim the live visualizer behind it so this reads as a
        // distinct graphical "setup wizard" screen, not text-over-visuals
        // (docs/vision.md: no text during normal visualization).
        text.drawRect(0.f, 0.f, static_cast<float>(screenW), static_cast<float>(screenH), 0.f, 0.f, 0.f,
                      0.8f, screenW, screenH);

        float cardW = std::min(760.f, static_cast<float>(screenW) - 80.f);
        float cardH = 280.f;
        float cardX = (static_cast<float>(screenW) - cardW) / 2.f;
        float cardY = (static_cast<float>(screenH) - cardH) / 2.f;
        float centerX = cardX + cardW / 2.f;

        text.drawRect(cardX, cardY, cardW, cardH, 0.09f, 0.10f, 0.15f, 0.97f, screenW, screenH);
        text.drawRect(cardX, cardY, cardW, 6.f, 0.95f, 0.55f, 0.15f, 1.f, screenW, screenH); // accent bar

        text.drawCentered("geiss4pi setup", centerX, cardY + 28.f, 1.f, 1.f, 1.f, screenW, screenH);
        char stepBuf[32];
        std::snprintf(stepBuf, sizeof(stepBuf), "Step %zu / %zu", stepIdx + 1, steps.size());
        text.drawCentered(stepBuf, centerX, cardY + 58.f, 0.6f, 0.65f, 0.75f, screenW, screenH);
        text.drawCentered(line, centerX, cardY + cardH / 2.f - 10.f, 0.95f, 0.95f, 0.95f, screenW, screenH);
        text.drawCentered("press any key to continue", centerX, cardY + cardH - 56.f, 0.55f, 0.55f, 0.55f,
                          screenW, screenH);

        float dotSize = 8.f, gap = 8.f;
        float totalW = static_cast<float>(steps.size()) * dotSize + static_cast<float>(steps.size() - 1) * gap;
        float dotX = centerX - totalW / 2.f;
        float dotY = cardY + cardH - 26.f;
        for (size_t i = 0; i < steps.size(); ++i) {
            bool active = (i == stepIdx);
            text.drawRect(dotX, dotY, dotSize, dotSize, active ? 0.95f : 0.3f, active ? 0.55f : 0.3f,
                          active ? 0.15f : 0.3f, 1.f, screenW, screenH);
            dotX += dotSize + gap;
        }
        return;
    }

    if (!menuOpen_) return;

    text.drawRect(0.f, 0.f, static_cast<float>(screenW), static_cast<float>(screenH), 0.f, 0.f, 0.f, 0.6f,
                  screenW, screenH);

    float cardW = std::min(520.f, static_cast<float>(screenW) - 80.f);
    float cardH = 76.f + static_cast<float>(items_.size()) * 34.f;
    float cardX = (static_cast<float>(screenW) - cardW) / 2.f;
    float cardY = (static_cast<float>(screenH) - cardH) / 2.f;
    float centerX = cardX + cardW / 2.f;

    text.drawRect(cardX, cardY, cardW, cardH, 0.09f, 0.10f, 0.15f, 0.97f, screenW, screenH);
    text.drawRect(cardX, cardY, cardW, 6.f, 0.4f, 0.7f, 0.95f, 1.f, screenW, screenH); // accent bar
    text.drawCentered("geiss4pi settings", centerX, cardY + 22.f, 1.f, 1.f, 1.f, screenW, screenH);

    for (size_t i = 0; i < items_.size(); ++i) {
        const MenuItem& item = items_[i];
        std::string line = item.options.empty()
                                ? item.label
                                : item.label + ":  " + item.options[static_cast<size_t>(item.selected)];
        bool sel = (static_cast<int>(i) == selection_);
        float y = cardY + 58.f + static_cast<float>(i) * 34.f;
        if (sel) {
            text.drawRect(cardX + 20.f, y - 4.f, cardW - 40.f, 28.f, 0.4f, 0.7f, 0.95f, 0.18f, screenW,
                          screenH);
        }
        text.draw((sel ? "> " : "  ") + line, cardX + 28.f, y, sel ? 1.f : 0.75f, sel ? 1.f : 0.75f,
                  sel ? 1.f : 0.75f, screenW, screenH);
    }

    text.drawCentered("Esc to close", centerX, cardY + cardH - 22.f, 0.5f, 0.5f, 0.5f, screenW, screenH);
}

} // namespace geiss4pi
