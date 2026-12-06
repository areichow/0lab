// SPDX-License-Identifier: MIT
#include "hotkeys.h"
#include "miniacid_display.h"
#include "pages/drum_sequencer_page.h"
#include "pages/pattern_edit_page.h"
#include "pages/tb303_params_page.h"

#include <cassert>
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

static void card(MultiPage& page, int delta) {
    UIEvent event{};
    event.event_type = MINIACID_APPLICATION_EVENT;
    event.app_event_type = delta > 0 ? MINIACID_APP_EVENT_MULTIPAGE_DOWN : MINIACID_APP_EVENT_MULTIPAGE_UP;
    assert(page.handleEvent(event));
}

static UIEvent key(char value = 0, int scan = MINIACID_NO_SCANCODE) {
    UIEvent event{};
    event.event_type = MINIACID_KEY_DOWN;
    event.key = value;
    event.scancode = static_cast<decltype(event.scancode)>(scan);
    return event;
}

int main() {
    ProbeDisplay gfx;
    AudioGuard guard;
    MiniAcid engine(44100, nullptr);
    engine.init();
    DrumSequencerPage drums(gfx, engine, guard);
    drums.setBoundaries(Rect{8, 24, 299, 123});
    const auto kits = engine.getAvailableDrumEngines();
    for (int kit = 0; kit < 8; ++kit) {
        engine.setDrumEngine(kits[kit]);
        drums.syncCards();
        drums.enter();
        assert(std::string(drums.inputContext()) == "drums");
        card(drums, -1);
        assert(std::string(drums.inputContext()) == "automation");
        const int count = drums.pageCount();
        std::vector<std::string> titles;
        for (int i = 0; i < count; ++i) {
            drums.draw(gfx);
            assert(drums.activePageIndex() == i);
            titles.push_back(drums.getTitle());
            card(drums, 1);
        }
        assert(drums.activePageIndex() == 0);
        for (int i = count - 1; i >= 0; --i) {
            card(drums, -1);
            assert(drums.activePageIndex() == i && drums.getTitle() == titles[i]);
        }
        assert(titles[2] == "ZEROACID DRUM BUS");
        assert(titles[3].find("Kit Master") != std::string::npos);
        const auto range = kitParameterRange(kit);
        for (int handle = range.first; handle < range.last; ++handle)
            assert(gfx.labels.count(kitParameters()[handle].control.label()));
        gfx.labels.clear();
        std::cout << kits[kit] << " card stops " << count << '\n';
    }

    engine.setDrumEngine("6W6");
    drums.syncCards();
    drums.enter();
    for (int i = 0; i < 5; ++i) card(drums, 1);
    assert(drums.getTitle() == "6W6 / Kick 1/2");
    app::Hotkeys system_defaults({});
    const char* system_names[] = {"global.system_mute", "global.system_volume_down", "global.system_volume_up",
                                  "global.system_brightness_down", "global.system_brightness_up"};
    const uint32_t system_codes[] = {platform::kKeyMute, platform::kKeyVolumeDown, platform::kKeyVolumeUp,
                                     platform::kKeyBrightnessDown, platform::kKeyBrightnessUp};
    for (int i = 0; i < 5; ++i) {
        assert(system_defaults.matches(system_names[i], platform::KeyboardEvent{system_codes[i]}));
        for (const auto& context : {"poly_edit", "poly_files", "poly_mix"}) {
            const auto help = system_defaults.poly_help(context, false);
            assert(std::any_of(help.begin(), help.end(), [&](const auto& item) { return item.action == system_names[i]; }));
        }
    }
    app::Hotkeys remapped({{"drum_settings.compression_up", "J"}, {"global.next_subpage", "Alt+N"}});
    assert(remapped.errors.empty());
    app::Hotkeys conflict(std::map<std::string, std::string>{{"drum_settings.compression_up", "Ctrl+Down"}});
    assert(!conflict.errors.empty());
    auto nextCard = platform::KeyboardEvent{'n'};
    nextCard.alt = true;
    assert(remapped.resolve("drums", nextCard) && nextCard.alt && nextCard.key == 'm');
    zero_keys::shortcut_label = [&](const std::string& name, const char* fallback) {
        return remapped.label(name, fallback);
    };
    const int handle = kitParameterHandle("6w6/kick/bd_decay");
    const float before = engine.kitParameterBase(handle);
    platform::KeyboardEvent effective{'j'};
    assert(remapped.resolve(drums.inputContext(), effective) && effective.key == 's');
    auto routed = key(static_cast<char>(effective.key));
    assert(drums.handleEvent(routed) && engine.kitParameterBase(handle) == before + 1);
    auto displaced = platform::KeyboardEvent{'s'};
    assert(!remapped.resolve(drums.inputContext(), displaced));
    drums.draw(gfx);
    assert(gfx.labels.count("J/X"));
    auto help = remapped.help(drums.inputContext());
    assert(std::any_of(help.begin(), help.end(), [](const auto& item) {
        return item.description == "Next card" && item.binding == "Ctrl+Down / Ctrl+N / Alt+N";
    }));
    engine.setDrumEngine("8W8");
    drums.syncCards();
    assert(drums.getTitle().find("8W8 / Kick") == 0);
    engine.setDrumEngine("808");
    drums.syncCards();
    assert(drums.getTitle() == "ZEROACID DRUM BUS");
    engine.setDrumEngine("6W6");
    assert(engine.kitParameterBase(handle) == before + 1);

    drums.enter();
    card(drums, -1);
    drums.draw(gfx);
    auto tab = key('\t');
    auto down = key(0, MINIACID_DOWN);
    auto up = key(0, MINIACID_UP);
    auto enter = key('\n');
    drums.handleEvent(tab);
    drums.handleEvent(tab);
    for (int i = 0; i < 4; ++i) drums.handleEvent(down);
    drums.handleEvent(tab);
    drums.handleEvent(down);
    drums.handleEvent(tab);
    for (int i = 0; i < 10; ++i) drums.handleEvent(up);
    assert(drums.handleEvent(enter));
    auto reverse = key('\t');
    reverse.shift = true;
    drums.handleEvent(reverse);
    assert(drums.handleEvent(enter));
    gfx.labels.clear();
    drums.draw(gfx);
    if (!engine.kitAutomationLane(handle) || !engine.kitAutomationLane(handle)->enabled) {
        for (const auto& label : gfx.labels) std::cerr << '[' << label << ']';
        std::cerr << '\n';
        for (size_t n = 0; n < kitParameters().size(); ++n)
            if (const auto* lane = engine.kitAutomationLane(n))
                std::cerr << kitParameters()[n].key << " nodes=" << int(lane->nodeCount)
                          << " enabled=" << lane->enabled << '\n';
    }
    assert(engine.kitAutomationLane(handle) && engine.kitAutomationLane(handle)->enabled);

    for (int voice = 0; voice < 2; ++voice) {
        PatternEditPage bass(gfx, engine, guard, voice);
        assert(std::string(bass.inputContext()) == "bass");
        card(bass, -1);
        assert(std::string(bass.inputContext()) == "automation");
        card(bass, 1);
        assert(std::string(bass.inputContext()) == "bass");
        SynthControlsPage synth(gfx, engine, guard, voice);
        card(synth, 1);
        assert(std::string(synth.inputContext()) == "synth_output");
        const auto volumeA = engine.synthParameterBase(TB303ParamId::MainVolume, 0);
        const auto volumeB = engine.synthParameterBase(TB303ParamId::MainVolume, 1);
        auto lower = key('z');
        assert(synth.handleEvent(lower));
        assert(engine.synthParameterBase(TB303ParamId::MainVolume, 0) ==
               volumeA - (voice == 0 ? 1.f / 128 : 0));
        assert(engine.synthParameterBase(TB303ParamId::MainVolume, 1) ==
               volumeB - (voice == 1 ? 1.f / 128 : 0));
        card(synth, -1);
        assert(std::string(synth.inputContext()) == "params");
    }

    MiniAcidDisplay display(gfx, engine);
    display.dismissSplash();
    for (int i = 0; i < 4; ++i) display.nextPage();
    engine.setDrumEngine("9W9");
    gfx.segments = 0;
    display.update();
    drums.syncCards();
    assert(gfx.segments == drums.pageCount());
}
