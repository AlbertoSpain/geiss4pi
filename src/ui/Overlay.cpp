#include "ui/Overlay.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace geiss4pi {

namespace {

// Greedy word-wrap against the real rasterized width (monospace, but
// measure() keeps this correct if the font ever changes).
std::vector<std::string> wrapLines(TextRenderer& text, const std::string& body, float maxW, FontSize size) {
    std::vector<std::string> lines;
    std::string current;
    size_t pos = 0;
    while (pos <= body.size()) {
        size_t next = body.find(' ', pos);
        std::string word = body.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        std::string candidate = current.empty() ? word : current + " " + word;
        int w = 0, h = 0;
        text.measure(candidate, w, h, size);
        if (static_cast<float>(w) > maxW && !current.empty()) {
            lines.push_back(current);
            current = word;
        } else {
            current = candidate;
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    if (!current.empty()) lines.push_back(current);
    return lines;
}

// Shared card chrome: soft drop shadow + rounded panel.
void drawCard(TextRenderer& text, float x, float y, float w, float h, float s, int screenW, int screenH) {
    text.drawRoundedRect(x, y + 10.f * s, w, h, 22.f * s, 30.f * s, 0.f, 0.f, 0.f, 0.45f, screenW, screenH);
    text.drawRoundedRect(x, y, w, h, 16.f * s, 1.5f, 0.10f, 0.11f, 0.16f, 1.f, screenW, screenH);
}

} // namespace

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

    // Layout designed at 720p and scaled to the actual display; font sizes
    // scale separately (fixed at TextRenderer::init from display height).
    float s = static_cast<float>(screenH) / 720.f;
    float sw = static_cast<float>(screenW);
    float sh = static_cast<float>(screenH);
    float lhS = static_cast<float>(text.lineHeight(FontSize::Small));
    float lhB = static_cast<float>(text.lineHeight(FontSize::Body));
    float lhT = static_cast<float>(text.lineHeight(FontSize::Title));

    // Full takeover: this is the ONLY thing rendered this frame (see
    // main.cpp) -- no live visualizer showing through, unlike the settings
    // menu. Deep navy-to-black gradient backdrop over the caller's clear.
    text.drawVerticalGradient(0.f, 0.f, sw, sh, 0.075f, 0.085f, 0.13f, 1.f, 0.02f, 0.025f, 0.045f, 1.f,
                              screenW, screenH);

    bool interactive = !step.options.empty();
    std::string status = step.statusProvider ? step.statusProvider() : std::string();
    float cardW = std::min(860.f * s, sw - 80.f * s);
    std::vector<std::string> bodyLines = wrapLines(text, step.body, cardW - 96.f * s, FontSize::Body);

    // Content-driven card height: header, title + underline, body lines,
    // optional status line, optional value pill, hint, progress dots.
    float pad = 34.f * s;
    float cardH = pad + lhS + 14.f * s + lhT + 10.f * s + 4.f * s + 22.f * s +
                  static_cast<float>(bodyLines.size()) * (lhB + 6.f * s) +
                  (status.empty() ? 0.f : lhB + 14.f * s) +
                  (interactive ? lhB + 18.f * s + 24.f * s : 0.f) + 30.f * s + lhS + 24.f * s + 8.f * s +
                  pad * 0.7f;
    float cardX = (sw - cardW) / 2.f;
    float cardY = (sh - cardH) / 2.f;
    float centerX = cardX + cardW / 2.f;

    drawCard(text, cardX, cardY, cardW, cardH, s, screenW, screenH);

    float y = cardY + pad;
    char headBuf[64];
    std::snprintf(headBuf, sizeof(headBuf), "GEISS4PI SETUP  \xC2\xB7  STEP %zu OF %zu", stepIdx + 1,
                  stepCount);
    text.drawCentered(headBuf, centerX, y, 0.55f, 0.60f, 0.72f, screenW, screenH, FontSize::Small);
    y += lhS + 14.f * s;

    text.drawCentered(step.title, centerX, y, 1.f, 1.f, 1.f, screenW, screenH, FontSize::Title);
    y += lhT + 10.f * s;
    text.drawRoundedRect(centerX - 32.f * s, y, 64.f * s, 4.f * s, 2.f * s, 1.f, 0.95f, 0.55f, 0.15f, 1.f,
                         screenW, screenH); // accent underline
    y += 4.f * s + 22.f * s;

    for (const std::string& line : bodyLines) {
        text.drawCentered(line, centerX, y, 0.82f, 0.84f, 0.90f, screenW, screenH, FontSize::Body);
        y += lhB + 6.f * s;
    }

    if (!status.empty()) {
        y += 8.f * s;
        // Green once it reports success (leading UTF-8 checkmark), warm
        // amber while still waiting.
        bool ok = status.compare(0, 3, "\xE2\x9C\x93") == 0;
        if (ok) {
            text.drawCentered(status, centerX, y, 0.45f, 0.90f, 0.55f, screenW, screenH, FontSize::Body);
        } else {
            text.drawCentered(status, centerX, y, 0.95f, 0.75f, 0.35f, screenW, screenH, FontSize::Body);
        }
        y += lhB + 6.f * s;
    }

    if (interactive) {
        y += 10.f * s;
        const std::string& value = step.options[static_cast<size_t>(step.selected)];
        int vw = 0, vh = 0;
        text.measure(value, vw, vh, FontSize::Body);
        float pillW = static_cast<float>(vw) + 56.f * s;
        float pillH = lhB + 18.f * s;
        text.drawRoundedRect(centerX - pillW / 2.f, y, pillW, pillH, pillH / 2.f, 1.5f, 0.16f, 0.19f,
                             0.28f, 1.f, screenW, screenH);
        float textY = y + (pillH - lhB) / 2.f;
        text.drawCentered(value, centerX, textY, 0.5f, 0.85f, 1.f, screenW, screenH, FontSize::Body);
        text.drawCentered("<", centerX - pillW / 2.f - 26.f * s, textY, 0.95f, 0.55f, 0.15f, screenW,
                          screenH, FontSize::Body);
        text.drawCentered(">", centerX + pillW / 2.f + 26.f * s, textY, 0.95f, 0.55f, 0.15f, screenW,
                          screenH, FontSize::Body);
    }

    // Footer, pinned to the card bottom: hint line + progress dots.
    float dotH = 8.f * s;
    float dotY = cardY + cardH - pad * 0.7f - dotH;
    float hintY = dotY - 24.f * s - lhS;
    text.drawCentered(interactive ? "Left/Right to change  \xC2\xB7  Enter to continue"
                                   : "Press any key to continue",
                      centerX, hintY, 0.50f, 0.52f, 0.60f, screenW, screenH, FontSize::Small);

    float dotW = 8.f * s, activeW = 22.f * s, gap = 10.f * s;
    float totalW = static_cast<float>(stepCount - 1) * (dotW + gap) + activeW;
    float dotX = centerX - totalW / 2.f;
    for (size_t i = 0; i < stepCount; ++i) {
        bool active = (i == stepIdx);
        float w = active ? activeW : dotW;
        if (active) {
            text.drawRoundedRect(dotX, dotY, w, dotH, dotH / 2.f, 1.f, 0.95f, 0.55f, 0.15f, 1.f, screenW,
                                 screenH);
        } else {
            text.drawRoundedRect(dotX, dotY, w, dotH, dotH / 2.f, 1.f, 0.35f, 0.37f, 0.45f, 1.f, screenW,
                                 screenH);
        }
        dotX += w + gap;
    }
}

void Overlay::renderMenu(TextRenderer& text, int screenW, int screenH) {
    if (!menuOpen_) return;

    float s = static_cast<float>(screenH) / 720.f;
    float sw = static_cast<float>(screenW);
    float sh = static_cast<float>(screenH);
    float lhS = static_cast<float>(text.lineHeight(FontSize::Small));
    float lhB = static_cast<float>(text.lineHeight(FontSize::Body));
    float lhT = static_cast<float>(text.lineHeight(FontSize::Title));

    // Pause-style overlay: dims whatever the caller already rendered this
    // frame (the live visualizer), unlike the full-takeover setup screen.
    text.drawRect(0.f, 0.f, sw, sh, 0.f, 0.f, 0.f, 0.55f, screenW, screenH);

    float pad = 28.f * s;
    float cardW = std::min(620.f * s, sw - 80.f * s);
    // Comfortable rows, tightened when the list wouldn't fit the screen.
    float chrome = pad + lhT + 8.f * s + 4.f * s + 20.f * s + 18.f * s + lhS + pad * 0.7f;
    float rowH = std::min(lhB + 20.f * s, (sh - 24.f * s - chrome) / static_cast<float>(items_.size()));
    float cardH = pad + lhT + 8.f * s + 4.f * s + 20.f * s + static_cast<float>(items_.size()) * rowH +
                  18.f * s + lhS + pad * 0.7f;
    float cardX = (sw - cardW) / 2.f;
    float cardY = (sh - cardH) / 2.f;
    float centerX = cardX + cardW / 2.f;

    drawCard(text, cardX, cardY, cardW, cardH, s, screenW, screenH);

    float y = cardY + pad;
    text.drawCentered("Settings", centerX, y, 1.f, 1.f, 1.f, screenW, screenH, FontSize::Title);
    y += lhT + 8.f * s;
    text.drawRoundedRect(centerX - 32.f * s, y, 64.f * s, 4.f * s, 2.f * s, 1.f, 0.4f, 0.7f, 0.95f, 1.f,
                         screenW, screenH); // accent underline
    y += 4.f * s + 20.f * s;

    for (size_t i = 0; i < items_.size(); ++i) {
        const MenuItem& item = items_[i];
        bool sel = (static_cast<int>(i) == selection_);
        float rowY = y + static_cast<float>(i) * rowH;
        float textY = rowY + (rowH - lhB) / 2.f;

        if (sel) {
            text.drawRoundedRect(cardX + 14.f * s, rowY, cardW - 28.f * s, rowH, 9.f * s, 1.5f, 0.4f,
                                 0.7f, 0.95f, 0.16f, screenW, screenH);
            text.drawRoundedRect(cardX + 14.f * s, rowY + rowH * 0.2f, 4.f * s, rowH * 0.6f, 2.f * s, 1.f,
                                 0.4f, 0.7f, 0.95f, 1.f, screenW, screenH); // accent notch
        }

        text.draw(item.label, cardX + 34.f * s, textY, sel ? 1.f : 0.72f, sel ? 1.f : 0.74f,
                  sel ? 1.f : 0.80f, screenW, screenH, FontSize::Body);

        if (item.statusProvider) {
            std::string status = item.statusProvider();
            int vw = 0, vh = 0;
            text.measure(status, vw, vh, FontSize::Body);
            if (!status.empty()) {
                text.draw(status, cardX + cardW - 34.f * s - static_cast<float>(vw), textY, 0.95f, 0.75f,
                          0.35f, screenW, screenH, FontSize::Body);
            }
        }

        if (!item.options.empty()) {
            // Value right-aligned; chevrons only on the selected row, hinting
            // that Left/Right cycles it (EmulationStation-style).
            std::string value = item.options[static_cast<size_t>(item.selected)];
            if (sel) value = "<  " + value + "  >";
            int vw = 0, vh = 0;
            text.measure(value, vw, vh, FontSize::Body);
            if (sel) {
                text.draw(value, cardX + cardW - 34.f * s - static_cast<float>(vw), textY, 0.55f, 0.85f,
                          1.f, screenW, screenH, FontSize::Body);
            } else {
                text.draw(value, cardX + cardW - 34.f * s - static_cast<float>(vw), textY, 0.58f, 0.60f,
                          0.70f, screenW, screenH, FontSize::Body);
            }
        }
    }

    text.drawCentered("Up/Down move \xC2\xB7 Left/Right change \xC2\xB7 Enter select \xC2\xB7 Esc close",
                      centerX, cardY + cardH - pad * 0.7f - lhS, 0.48f, 0.50f, 0.58f, screenW, screenH,
                      FontSize::Small);
}

} // namespace geiss4pi
