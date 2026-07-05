#include "ui/Overlay.h"

#include <algorithm>
#include <cstdio>

namespace geiss4pi {

void Overlay::openMenu() {
    if (isSetupActive()) return;
    menuOpen_ = true;
    selection_ = 0;
}

void Overlay::closeMenu() { menuOpen_ = false; }

void Overlay::startSetup() {
    if (setupSteps_.empty()) return;
    setupStep_ = 0;
}

void Overlay::advanceSetup() {
    if (!isSetupActive()) return;
    setupStep_++;
    if (setupStep_ >= static_cast<int>(setupSteps_.size())) setupStep_ = -1;
}

void Overlay::handleNav(NavAction action) {
    if (isSetupActive()) {
        SetupStep& step = setupSteps_[static_cast<size_t>(setupStep_)];
        bool interactive = !step.options.empty();
        switch (action) {
            case NavAction::Left:
                if (interactive) {
                    int n = static_cast<int>(step.options.size());
                    step.selected = (step.selected - 1 + n) % n;
                    if (step.onChange) step.onChange(step.selected);
                } else {
                    advanceSetup();
                }
                return;
            case NavAction::Right:
                if (interactive) {
                    int n = static_cast<int>(step.options.size());
                    step.selected = (step.selected + 1) % n;
                    if (step.onChange) step.onChange(step.selected);
                } else {
                    advanceSetup();
                }
                return;
            case NavAction::Up:
            case NavAction::Down:
                if (!interactive) advanceSetup();
                return;
            case NavAction::Confirm:
                advanceSetup();
                return;
            case NavAction::Cancel:
                setupStep_ = -1; // skip the rest of setup
                return;
        }
        return;
    }

    if (!menuOpen_ || items_.empty()) return;
    switch (action) {
        case NavAction::Up:
            selection_ =
                (selection_ - 1 + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
            break;
        case NavAction::Down:
            selection_ = (selection_ + 1) % static_cast<int>(items_.size());
            break;
        case NavAction::Left:
        case NavAction::Right: {
            MenuItem& item = items_[selection_];
            if (item.options.empty()) break;
            int n = static_cast<int>(item.options.size());
            int delta = (action == NavAction::Right) ? 1 : -1;
            item.selected = (item.selected + delta + n) % n;
            if (item.onChange) item.onChange(item.selected);
            break;
        }
        case NavAction::Confirm: {
            MenuItem& item = items_[selection_];
            if (item.onConfirm) item.onConfirm();
            break;
        }
        case NavAction::Cancel:
            closeMenu();
            break;
    }
}

void Overlay::renderSetup(TextRenderer& text, int screenW, int screenH) {
    if (!isSetupActive()) return;
    const SetupStep& step = setupSteps_[static_cast<size_t>(setupStep_)];
    size_t stepIdx = static_cast<size_t>(setupStep_);
    size_t stepCount = setupSteps_.size();

    // Full takeover: this is the ONLY thing rendered this frame (see
    // main.cpp) -- no live visualizer showing through, unlike the settings
    // menu. Caller has already cleared the framebuffer to a flat background.
    float cardW = std::min(760.f, static_cast<float>(screenW) - 80.f);
    float cardH = 300.f;
    float cardX = (static_cast<float>(screenW) - cardW) / 2.f;
    float cardY = (static_cast<float>(screenH) - cardH) / 2.f;
    float centerX = cardX + cardW / 2.f;

    text.drawRect(cardX, cardY, cardW, cardH, 0.09f, 0.10f, 0.15f, 1.f, screenW, screenH);
    text.drawRect(cardX, cardY, cardW, 6.f, 0.95f, 0.55f, 0.15f, 1.f, screenW, screenH); // accent bar

    text.drawCentered("geiss4pi setup", centerX, cardY + 28.f, 1.f, 1.f, 1.f, screenW, screenH);
    char stepBuf[32];
    std::snprintf(stepBuf, sizeof(stepBuf), "Step %zu / %zu", stepIdx + 1, stepCount);
    text.drawCentered(stepBuf, centerX, cardY + 58.f, 0.6f, 0.65f, 0.75f, screenW, screenH);

    text.drawCentered(step.title, centerX, cardY + 100.f, 0.95f, 0.75f, 0.35f, screenW, screenH);
    text.drawCentered(step.body, centerX, cardY + 134.f, 0.95f, 0.95f, 0.95f, screenW, screenH);

    if (!step.options.empty()) {
        std::string optLine = "<  " + step.options[static_cast<size_t>(step.selected)] + "  >";
        text.drawCentered(optLine, centerX, cardY + 176.f, 0.4f, 0.85f, 1.f, screenW, screenH);
        text.drawCentered("Left/Right to change, Enter to continue", centerX, cardY + cardH - 56.f, 0.55f,
                          0.55f, 0.55f, screenW, screenH);
    } else {
        text.drawCentered("press any key to continue", centerX, cardY + cardH - 56.f, 0.55f, 0.55f, 0.55f,
                          screenW, screenH);
    }

    float dotSize = 8.f, gap = 8.f;
    float totalW = static_cast<float>(stepCount) * dotSize + static_cast<float>(stepCount - 1) * gap;
    float dotX = centerX - totalW / 2.f;
    float dotY = cardY + cardH - 26.f;
    for (size_t i = 0; i < stepCount; ++i) {
        bool active = (i == stepIdx);
        text.drawRect(dotX, dotY, dotSize, dotSize, active ? 0.95f : 0.3f, active ? 0.55f : 0.3f,
                      active ? 0.15f : 0.3f, 1.f, screenW, screenH);
        dotX += dotSize + gap;
    }
}

void Overlay::renderMenu(TextRenderer& text, int screenW, int screenH) {
    if (!menuOpen_) return;

    // Pause-style overlay: dims whatever the caller already rendered this
    // frame (the live visualizer), unlike the full-takeover setup screen.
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
