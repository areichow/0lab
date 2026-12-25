// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <memory>
#include "catalog.h"
#include "pcm.h"
#include "../model/polyphonic/musical_time.h"

namespace instrument {

using Descriptor = InstrumentDescriptor;

class Instrument {
public:
    virtual ~Instrument() = default;
    virtual const Descriptor& descriptor() const = 0;
    virtual bool prepare(unsigned sample_rate) = 0;
    virtual bool patch(int track, int id) = 0;
    virtual bool can_allocate(int, int, int) const { return true; }
    virtual bool allocate(int track, int id, int) { return patch(track, id); }
    virtual void unallocate(int track) { release(track); }
    virtual void note_on(int track, int pitch, int velocity) = 0;
    virtual void note_off(int track, int pitch) = 0;
    virtual void release(int track) = 0;
    virtual void level(int, int) {}
    virtual void parameter(int, int, int) {}
    virtual bool set(unsigned, int) { return false; } // -1 restores the exact factory setting.
    virtual void samples(const PcmKit*) {}
    virtual void tempo(int) {}
    virtual void mute_lanes(uint32_t) {}
    virtual void render(float* mono, unsigned frames) = 0;
    virtual void render_stereo(float* left, float* right, unsigned frames) {
        render(left, frames);
        for (unsigned i = 0; i < frames; ++i) right[i] = left[i];
    }
};

std::unique_ptr<Instrument> make_amy();
std::unique_ptr<Instrument> make_drum(EngineId);
}
