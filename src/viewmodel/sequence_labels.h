// SPDX-License-Identifier: MIT
#pragma once

#include "track_view.h"

#include <cstdio>
#include <vector>

namespace viewmodel {

inline std::string pitch_name(int pitch) {
    return std::string(model::pitch_names[pitch % 12]) + std::to_string(pitch / 12 - 1);
}

inline const std::vector<model::PropTarget>& sequence_properties(model::SeqViewMode mode) {
    using P = model::PropTarget;
    static const std::vector poly{P::Gate, P::Velocity, P::Pitch, P::Micro, P::Probability};
    static const std::vector drums{P::Velocity, P::Pitch, P::Micro, P::Accent, P::Probability, P::Gate};
    static const std::vector mono{P::Pitch, P::Octave, P::Slide, P::Accent, P::Gate, P::Probability, P::Velocity};
    return mode == model::SeqViewMode::Drum ? drums : mode == model::SeqViewMode::Mono ? mono : poly;
}

inline const char* property_title(model::PropTarget target) {
    using P = model::PropTarget;
    switch (target) {
        case P::Gate: return "gate";
        case P::Velocity: return "velocity";
        case P::Pitch: return "pitch";
        case P::Micro: return "µ timing";
        case P::Probability: return "chance";
        case P::Slide: return "slide";
        case P::Accent: return "accent";
        case P::Octave: return "octave";
        default: return "";
    }
}

struct SequenceStepValues {
    uint32_t duration;
    int velocity, micro_percent;
    unsigned selected_index, note_count;
    int probability = 100;
};

// Only use data already copied out of the serialized model.
inline void format_sequence_step(TrackView& view, const SequenceStepValues& step, model::PropTarget property) {
    auto& seq = view.seq;
    char gate[16], offset[12];
    std::snprintf(gate, sizeof gate, "%.1f", double(step.duration) / LAB_STEP);
    std::snprintf(offset, sizeof offset, "+%d%%", step.micro_percent);
    const std::string pitch = pitch_name(seq.pitch);
    seq.inspector = "S" + std::string(seq.step < 9 ? "0" : "") + std::to_string(seq.step + 1) + " " + pitch;
    if (step.note_count > 1 && step.selected_index)
        seq.inspector += "(" + std::to_string(step.selected_index) + "/" + std::to_string(step.note_count) + ")";
    seq.inspector += " G:" + std::string(gate) + " V:" + std::to_string(step.velocity);
    seq.timing = std::string(offset) + (seq.input_quantize != model::InputQuantize::Off
        ? (" (Q" + std::string(model::input_quantize_label(seq.input_quantize)) + ")")
        : (seq.quantized ? " (Q16)" : " (FREE)"));

    using model::PropTarget;
    view.property_name = property_title(property);
    switch (property) {
        case PropTarget::Probability: view.property = std::to_string(step.probability) + "%"; break;
        case PropTarget::Velocity: view.property = std::to_string(step.velocity); break;
        case PropTarget::Pitch: view.property = view.mode == model::SeqViewMode::Drum ?
            seq.drums[seq.lane - seq.lane_first].name.substr(0, 6) : pitch; break;
        case PropTarget::Micro: view.property = offset; break;
        case PropTarget::Octave: view.property = std::to_string(seq.pitch / 12 - 1); break;
        case PropTarget::Slide: view.property = step.duration > LAB_STEP ? "on" : "off"; break;
        case PropTarget::Accent: view.property = step.velocity >= 100 ? "on" : "off"; break;
        default:
            std::snprintf(gate, sizeof gate, "%.2f", double(step.duration) / LAB_STEP);
            view.property = gate;
            break;
    }
}

} // namespace viewmodel
