// SPDX-License-Identifier: MIT
#include "instrument.h"
#include "amy_catalog.h"
#include <array>
#include "amy_driver.h"
#include "../model/polyphonic/project.h"

namespace instrument {
namespace {
class Amy final : public Instrument {
public:
    ~Amy() override {
        if (prepared_) amy_driver_stop();
    }

    const Descriptor& descriptor() const override {
        return *amy_descriptor();
    }

    bool prepare(unsigned sample_rate) override {
        if (prepared_ || sample_rate != 44100) return false;
        amy_driver_start();
        prepared_ = true;
        return true;
    }

    bool patch(int track, int id) override { return allocate(track, id, LAB_DEFAULT_AMY_VOICES); }

    bool can_allocate(int track, int id, int voices) const override {
        if (!valid_track(track) || !lab_voice_count_valid(voices) || !lab_patch(id)) return false;
        unsigned oscs = amy_patch_oscs(id) * voices, total = voices;
        for (int t = 0; t < LAB_TRACKS; ++t) {
            if (t == track || !allocated_[t]) continue;
            oscs += amy_patch_oscs(patches_[t]) * voices_[t];
            total += voices_[t];
        }
        return oscs <= LAB_OSCS && total <= LAB_MAX_VOICES && amy_driver_can_allocate(track, id, voices);
    }

    bool allocate(int track, int id, int voices) override {
        if (!can_allocate(track, id, voices) || !amy_driver_patch(track, id, voices)) return false;
        patches_[track] = id;
        allocated_[track] = true;
        voices_[track] = voices;
        return true;
    }

    void unallocate(int track) override {
        if (!valid_track(track) || !allocated_[track]) return;
        amy_driver_unallocate(track);
        patches_[track] = voices_[track] = 0;
        allocated_[track] = false;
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

    void level(int track, int value) override {
        if (valid_track(track)) amy_driver_level(track, value);
    }

    void parameter(int track, int index, int value) override {
        if (!valid_track(track) || !allocated_[track] || !amy_parameter_available(patches_[track], index)) return;
        const auto& control = descriptor().parameters[index];
        if (value == (index < AMY_LEGACY_PARAMS ? -1 : AMY_UNSET_EDIT) ||
            (value >= control.minimum && value <= control.maximum))
            amy_driver_parameter(track, index, value);
    }

    void render(float* mono, unsigned frames) override {
        const auto* samples = amy_driver_render();
        for (unsigned i = 0; i < frames; ++i)
            mono[i] = (static_cast<int>(samples[2*i]) + samples[2*i+1]) / 65536.0f;
    }

    void render_stereo(float* left, float* right, unsigned frames) override {
        const auto* samples = amy_driver_render();
        for (unsigned i = 0; i < frames; ++i) {
            left[i] = samples[2*i] / 32768.0f;
            right[i] = samples[2*i+1] / 32768.0f;
        }
    }

private:
    static bool valid_track(int track) { return track >= 0 && track < LAB_TRACKS; }
    bool prepared_ = false;
    std::array<int, LAB_TRACKS> patches_{}, voices_{};
    std::array<bool, LAB_TRACKS> allocated_{};
};
}
std::unique_ptr<Instrument> make_amy() { return std::make_unique<Amy>(); }
}
