// SPDX-License-Identifier: MIT
// Headless shared UI event assertions; this does not exercise native key input.
#include "miniacid_display.h"
#include <cassert>
#include <cmath>
#include <chrono>
#include <thread>
#include <cstring>
#include <iostream>
#include <set>
class ProbeDisplay final : public IGfx {
public:
    void begin() override {}
    void clear(IGfxColor) override {}
    void drawPixel(int, int, IGfxColor) override {}
    void drawText(int, int, const char* text) override { if (text) labels.insert(text); }
    void drawImage(int, int, const uint16_t*, int, int) override {}
    void drawRect(int, int, int, int, IGfxColor) override {}
    void drawCircle(int, int, int, IGfxColor) override {}
    void drawKnobFace(int, int, int, IGfxColor, IGfxColor) override {}
    void fillRect(int x, int y, int w, int h, IGfxColor) override {
        if (x == 317 && w == 3 && y >= 24 && h > 0) ++segments;
    }
    void drawLine(int32_t, int32_t, int32_t, int32_t) override {}
    void setRotation(int) override {}
    void setTextColor(IGfxColor) override {}
    void setFont(GfxFont) override {}
    void startWrite() override {}
    void endWrite() override {}
    void flush() override {}
    int textWidth(const char* text) const override { return std::strlen(text) * 6; }
    int fontHeight() const override { return 9; }
    int width() const override { return 320; }
    int height() const override { return 170; }

    std::set<std::string> labels;
    int segments = 0;
};


static UIEvent key(char c, bool alt = false, bool repeat = false) {
    UIEvent e{}; e.event_type = MINIACID_KEY_DOWN; e.key = c; e.alt = alt; e.repeat = repeat; return e;
}
static UIEvent escape() { UIEvent e{}; e.event_type = MINIACID_KEY_DOWN; e.scancode = MINIACID_ESCAPE; return e; }
int main(int argc, char** argv) {
    assert(argc == 2);
    const bool playing = std::string(argv[1]) == "playing";
    ProbeDisplay gfx; MiniAcid engine(44100, nullptr); engine.init();
    MiniAcidDisplay display(gfx, engine); display.dismissSplash(); display.update();
    if (playing) { display.handleEvent(key(' ')); assert(engine.isPlaying()); }
    assert(std::string(display.hotkeyContext()) == "params");
    display.handleEvent(key('m', true));
    assert(std::string(display.hotkeyContext()) == "synth_output");
    float volume = engine.synthParameterBase(TB303ParamId::MainVolume, 0);
    display.handleEvent(key('z'));
    assert(engine.synthParameterBase(TB303ParamId::MainVolume, 0) < volume);
    std::cout << "modifier navigation and plain edit: pass\n";
    display.handleEvent(key('l', true));
    assert(std::string(display.hotkeyContext()) == "params");
    float cutoff = engine.synthParameterBase(TB303ParamId::Cutoff, 0);
    const float increment = 5.f * (2500.f - 60.f) / 128.f;
    for (int i = 0; i < 5; ++i) {
        display.handleEvent(key('d', false, i != 0));
        assert(std::fabs(engine.synthParameterBase(TB303ParamId::Cutoff, 0) - (cutoff + increment * (i + 1))) < .01f);
    }
    float after = engine.synthParameterBase(TB303ParamId::Cutoff, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    assert(engine.synthParameterBase(TB303ParamId::Cutoff, 0) == after);
    std::cout << "synthetic repeat adjustments: pass\n";
    bool muted = engine.is303Muted(0);
    display.handleEvent(key('1'));
    assert(engine.is303Muted(0) != muted);
    for (int i = 0; i < 8; ++i) { display.handleEvent(key('1', false, true)); assert(engine.is303Muted(0) != muted); }
    std::cout << "synthetic repeated one-shot events: pass\n";
    display.handleEvent(escape()); assert(display.hotkeyContext() == "dialog");
    display.handleEvent(escape()); assert(display.hotkeyContext() == "params");
    std::cout << "help open/close: pass\n";
    for (int i = 0; i < 4; ++i) display.handleEvent(key(']'));
    display.update(); assert(display.hotkeyContext() == "drums");
    bool cell = engine.patternKickSteps()[0];
    display.handleEvent(key('\n')); assert(engine.patternKickSteps()[0] != cell);
    display.handleEvent(key('\n')); assert(engine.patternKickSteps()[0] == cell);
    std::cout << "drum cell two transitions: pass\n";
    if (playing) engine.stop();
}
