// SPDX-License-Identifier: MIT
#pragma once
#include "external_settings.h"
#include "midi_bytes.h"
#include "miniacid_engine.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>

namespace model {

using MidiMessage = MidiBytesMessage;

class MidiParser {
public:
    template<typename Handler>
    void byte(uint8_t value, Handler receive) {
        MidiMessage message;
        if (midi_bytes_feed(&parser_, value, &message)) receive(message);
    }
private:
    MidiBytesParser parser_{};
};

inline constexpr uint8_t synth_cc[] = {74, 71, 79, 75, 70, 72, 7, 91, 92};

inline void apply_synth_cc(MiniAcid& engine, int voice, unsigned cc, unsigned value) {
    const auto entry = std::find(std::begin(synth_cc), std::end(synth_cc), cc);
    if (entry == std::end(synth_cc)) return;
    const int index = entry - std::begin(synth_cc);
    if (index == 7) {
        if (engine.is303DelayEnabled(voice) != (value >= 64)) engine.toggleDelay303(voice);
    } else if (index == 8) {
        if (engine.is303DistortionEnabled(voice) != (value >= 64)) engine.toggleDistortion303(voice);
    } else {
        const auto id = static_cast<TB303ParamId>(index);
        const auto& parameter = engine.parameter303(id, voice);
        const float mapped = parameter.hasOptions()
            ? static_cast<float>(value * (parameter.optionCount() - 1) / 127.0f)
            : parameter.min() + value * (parameter.max() - parameter.min()) / 127.0f;
        engine.set303Parameter(id, mapped, voice);
    }
}

using SynthControls = std::array<std::array<uint8_t, 9>, 2>;
inline SynthControls synth_controls(MiniAcid& engine) {
    SynthControls result{};
    for (int voice = 0; voice < 2; ++voice) {
        for (int i = 0; i < 7; ++i) {
            const auto& parameter = engine.parameter303(static_cast<TB303ParamId>(i), voice);
            result[voice][i] = std::lround(parameter.normalized() * 127);
        }
        result[voice][7] = engine.is303DelayEnabled(voice) ? 127 : 0;
        result[voice][8] = engine.is303DistortionEnabled(voice) ? 127 : 0;
    }
    return result;
}

class MidiInput {
public:
    void receive(MiniAcid& engine, const ExternalSettings& settings, MidiMessage message) {
        const int channel = (message.status & 15) + 1;
        const int kind = message.status & 0xf0;
        const auto note = message.first;
        const auto velocity = message.second;
        for (int voice = 0; voice < 2; ++voice) {
            if (channel != settings.receive[voice]) continue;
            auto& held = voices_[voice];
            if (kind == 0xb0) {
                if (note == 120 || note == 123) {
                    held.count = 0;
                    engine.setExternal303Note(voice, -1, false, note == 120);
                } else {
                    apply_synth_cc(engine, voice, note, velocity);
                }
            }
            if (kind != 0x80 && kind != 0x90) continue;
            const bool on = kind == 0x90 && velocity;
            const int previous = held.count ? held.notes[held.count - 1] : -1;
            auto* end = held.notes.data() + held.count;
            auto* found = std::find(held.notes.data(), end, note);
            if (found != end) {
                std::move(found + 1, end, found);
                --held.count;
            }
            if (on) {
                held.velocity[note] = velocity;
                held.notes[held.count++] = note;
            }
            const int current = held.count ? held.notes[held.count - 1] : -1;
            if (current != previous || on)
                engine.setExternal303Note(voice, current, current >= 0 && held.velocity[current] >= 100);
        }
        for (int lane = 0; lane < 8; ++lane) {
            const auto& route = settings.drums[lane];
            if (channel != (route.receive ? route.receive : settings.receive[2])) continue;
            if (kind == 0x90 && velocity && note == route.receive_note)
                engine.triggerExternalDrumVelocity(lane, velocity);
            if (kind == 0xb0 && (note == 120 || note == 123)) engine.releaseExternalDrums();
        }
    }

    void panic(MiniAcid& engine) {
        for (int voice = 0; voice < 2; ++voice) {
            voices_[voice].count = 0;
            engine.setExternal303Note(voice, -1, false, true);
        }
        engine.releaseExternalDrums();
    }

private:
    struct Keys {
        std::array<uint8_t,128> notes{}, velocity{};
        int count = 0;
    };
    std::array<Keys,2> voices_;
};

}
