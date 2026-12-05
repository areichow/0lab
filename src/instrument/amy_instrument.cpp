// SPDX-License-Identifier: MIT
#include "instrument.h"
#include "amy_catalog.h"
#include <array>
#include "amy_driver.h"

namespace instrument {
namespace {
constexpr Parameter parameters[] = {{ParameterId::Level, "Level", "%", 0, 100}};

class Amy final : public Instrument {
public:
    ~Amy() override {
        if (prepared_) amy_driver_stop();
    }

    const Descriptor& descriptor() const override {
        static const Descriptor info{"amy", "AMY", lab_patches, lab_patch_count, parameters, 1};
        return info;
    }

    bool prepare(unsigned sample_rate) override {
        if (prepared_ || sample_rate != 44100) return false;
        amy_driver_start();
        prepared_ = true;
        return true;
    }

    bool patch(int track, int id) override {
        const auto* candidate = lab_patch(id);
        if (!candidate || !valid_track(track)) return false;
        unsigned oscs = amy_patch_oscs(id) * LAB_VOICES;
        for (int t = 0; t < LAB_TRACKS; ++t)
            if (t != track && patches_[t]) oscs += amy_patch_oscs(patches_[t]->id) * LAB_VOICES;
        if (oscs > LAB_OSCS) return false;
        amy_driver_patch(track, id);
        patches_[track] = candidate;
        return true;
    }

    void note_on(int track, int pitch, int velocity) override {
        if (!valid_track(track) || pitch < 0 || pitch > 127 || velocity < 0 || velocity > 127) return;
        amy_driver_note(track, pitch, velocity);
    }

    void note_off(int track, int pitch) override { note_on(track, pitch, 0); }

    void release(int track) override {
        if (!valid_track(track)) return;
        amy_driver_release(track);
    }

    bool set(int track, ParameterId id, int value) override {
        if (!valid_track(track) || id != ParameterId::Level || value < 0 || value > 100) return false;
        amy_driver_level(track, value);
        levels_[track] = value;
        return true;
    }

    int get(int track, ParameterId id) const override {
        return valid_track(track) && id == ParameterId::Level ? levels_[track] : 0;
    }

    void render(int16_t (&mono)[PHRASE_BLOCK]) override {
        const auto* samples = amy_driver_render();
        for (unsigned i = 0; i < PHRASE_BLOCK; ++i)
            mono[i] = (static_cast<int>(samples[2*i]) + samples[2*i+1]) / 2;
    }

private:
    static bool valid_track(int track) { return track >= 0 && track < LAB_TRACKS; }
    bool prepared_ = false;
    std::array<const LabPatch*, LAB_TRACKS> patches_{};
    std::array<int, LAB_TRACKS> levels_{100, 100};
};
}
std::unique_ptr<Instrument> make_amy() { return std::make_unique<Amy>(); }
}
