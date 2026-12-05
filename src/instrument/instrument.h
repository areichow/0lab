// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <memory>
#include "../model/polyphonic/project.h"

namespace instrument {

enum class ParameterId { Level = 1 };

struct Parameter {
    ParameterId id;
    const char* name;
    const char* unit;
    int minimum, maximum;
};

struct Descriptor {
    const char* id;
    const char* name;
    const LabPatch* patches;
    unsigned patch_count;
    const Parameter* parameters;
    unsigned parameter_count;
};

class Instrument {
public:
    virtual ~Instrument() = default;
    virtual const Descriptor& descriptor() const = 0;
    virtual bool prepare(unsigned sample_rate) = 0;
    virtual bool patch(int track, int id) = 0;
    virtual void note_on(int track, int pitch, int velocity) = 0;
    virtual void note_off(int track, int pitch) = 0;
    virtual void release(int track) = 0;
    virtual bool set(int track, ParameterId id, int value) = 0;
    virtual int get(int track, ParameterId id) const = 0;
    // Native engine quantum. The host adapts this mono S16 block to its period.
    virtual void render(int16_t (&mono)[PHRASE_BLOCK]) = 0;
};

std::unique_ptr<Instrument> make_amy();
}
