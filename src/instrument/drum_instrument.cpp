// ZeroAcid adapters for 6W6, 8W8 and 9W9 by A Thousand Details.
// Modified ports. See third_party/schwung-*/NOTICE and LICENSE.
#include "instrument.h"
#include "pcm_voice.h"
#include "sd606_engine.h"
#include "w8_engine.h"
extern "C" {
#include "9w9_engine.h"
}
#include <array>
#include <cstdio>
#include <cstdlib>

#ifndef ZEROACID_W9_ASSETS
#define ZEROACID_W9_ASSETS "/usr/share/0lab/9w9"
#endif

namespace instrument {
namespace {

class Drum final : public Instrument {
public:
    explicit Drum(EngineId id) : descriptor_(*instrument_descriptor(id)) {}
    ~Drum() override {
        if (six_) sd606_destroy(six_);
        if (eight_) w8_destroy(eight_);
        if (nine_) w9_engine_free(nine_.get());
    }

    const Descriptor& descriptor() const override { return descriptor_; }

    bool prepare(unsigned rate) override {
        if (six_ || eight_ || nine_ || !rate) return false;
        switch (descriptor_.engine) {
        case ENGINE_6W6: return (six_ = sd606_create(rate)) != nullptr;
        case ENGINE_8W8: return (eight_ = w8_create(rate)) != nullptr;
        case ENGINE_9W9: {
            nine_ = std::make_unique<w9_engine_t>();
            const char* assets = std::getenv("ZEROACID_9W9_ASSETS");
            w9_engine_init(nine_.get(), rate, assets && *assets ? assets : ZEROACID_W9_ASSETS);
            for (unsigned i = 0; i < descriptor_.parameter_count; ++i) {
                const auto& control = descriptor_.parameters[i];
                if (control.native_control == MIX_NATIVE_LEVEL || control.native_control == MIX_NATIVE_PAN) continue;
                const auto* key = control.id;
                handles_[i] = w9_engine_control_handle(key);
                if (handles_[i] < 0 || !w9_engine_get_raw(nine_.get(), key, &factory_[i])) return false;
            }
            return nine_->sample_data[W9_SAMP_OHH] && nine_->sample_data[W9_SAMP_RC] &&
                   nine_->sample_data[W9_SAMP_CR] && nine_->sampler[W9_SAMP_CHH].buffer;
        }
        default: return false;
        }
    }

    bool patch(int, int id) override { return id == 0; }

    void note_on(int, int pitch, int velocity) override {
        const int index = instrument_voice(&descriptor_, pitch);
        if (index < 0) return;
        const int voice = descriptor_.voices[index].native_voice;
        if (six_) sd606_trigger(six_, voice, velocity);
        if (eight_) w8_trigger(eight_, voice, velocity);
        if (nine_) w9_engine_trigger(nine_.get(), static_cast<w9_trigger_t>(voice), velocity);
    }

    void note_off(int, int) override {} // One-shots use the kit's native choke behavior.

    void release(int) override {
        if (six_) {
            sd606_silence(six_);
            sd606_clear_tails(six_);
        }
        if (eight_) {
            w8_silence(eight_);
            w8_clear_tails(eight_);
        }
        if (nine_) {
            w9_engine_silence(nine_.get());
            w9_engine_clear_tails(nine_.get());
        }
    }

    bool set(unsigned slot, int value) override {
        if (slot >= descriptor_.parameter_count) return false;
        const auto& p = descriptor_.parameters[slot];
        if (value != -1 && (value < p.minimum || value > p.maximum)) return false;
        if (p.native_control == MIX_NATIVE_LEVEL || p.native_control == MIX_NATIVE_PAN) return false;
        if (six_) return sd606_set_control(six_, p.native_control, value == -1 ? p.initial : value);
        if (eight_) return w8_set_control(eight_, p.native_control, value == -1 ? p.initial : value);
        return nine_ && w9_engine_set_control(nine_.get(), handles_[slot],
                                             value == -1 ? factory_[slot] : value, value == -1);
    }

    void tempo(int bpm) override {
        char value[8];
        std::snprintf(value, sizeof value, "%d", bpm);
        if (six_) sd606_set_param(six_, "dly_bpm", value);
        if (eight_) w8_set_param(eight_, "dly_bpm", value);
        if (nine_) w9_engine_set_raw(nine_.get(), "dly_bpm", bpm);
    }

    void mute_lanes(uint32_t lanes) override {
        uint32_t mask = 0;
        for (unsigned i = 0; i < descriptor_.voice_count; ++i) {
            const auto& voice = descriptor_.voices[i];
            if (lanes & (1u << drum_lane(voice.note))) mask |= 1u << voice.native_voice;
        }
        if (six_) sd606_set_mutes(six_, mask);
        if (eight_) w8_set_mutes(eight_, mask);
        if (nine_) w9_engine_set_mutes(nine_.get(), mask);
    }

    void render(float* mono, unsigned frames) override {
        if (six_) sd606_render(six_, mono, frames);
        if (eight_) w8_render(eight_, mono, frames);
        if (nine_) w9_engine_render(nine_.get(), mono, frames);
    }

private:
    const Descriptor& descriptor_;
    sd606_engine_t* six_ = nullptr;
    w8_engine_t* eight_ = nullptr;
    std::unique_ptr<w9_engine_t> nine_;
    std::array<int, DRUM_CONTROLS> handles_{};
    std::array<float, DRUM_CONTROLS> factory_{};
};
}

std::unique_ptr<Instrument> make_drum(EngineId id) {
    if (id == ENGINE_PCM) return std::make_unique<PcmDrum>();
    const auto* d = instrument_descriptor(id);
    return d && d->kind == TRACK_DRUM ? std::make_unique<Drum>(id) : nullptr;
}
}
