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
    static const std::vector poly{P::Gate, P::Velocity, P::Micro, P::Probability, P::Pitch};
    static const std::vector drums{P::Gate, P::Velocity, P::Micro, P::Probability, P::Pitch};
    static const std::vector mono{P::Gate, P::Velocity, P::Micro, P::Probability, P::Pitch, P::Slide};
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
    char gate[16], gate_live[16], offset[12];
    const double gate_steps = double(step.duration) / LAB_STEP;
    std::snprintf(gate, sizeof gate, "%.1f", gate_steps);
    if (gate_steps >= 100.0) std::snprintf(gate_live, sizeof gate_live, "%.0f", gate_steps);
    else if (gate_steps >= 10.0) std::snprintf(gate_live, sizeof gate_live, "%.1f", gate_steps);
    else std::snprintf(gate_live, sizeof gate_live, "%.2f", gate_steps);
    std::snprintf(offset, sizeof offset, "+%d%%", step.micro_percent);
    const std::string pitch = pitch_name(seq.pitch);
    const int drum_row = seq.lane - seq.lane_first;
    const std::string drum_hit = (view.mode == model::SeqViewMode::Drum && drum_row >= 0 && drum_row < int(seq.drums.size()))
        ? seq.drums[drum_row].name : std::string{};

    seq.active_prop = property;
    seq.gate_text = gate_live;
    seq.vel_text = std::to_string(step.velocity);
    seq.micro_text = offset;
    seq.prob_text = std::to_string(step.probability) + "%";
    seq.pitch_text = view.mode == model::SeqViewMode::Drum ? drum_hit : pitch;
    seq.slide_text = step.duration > LAB_STEP ? "on" : "off";
    if (seq.input_quantize != model::InputQuantize::Off)
        seq.quant_text = std::string("QNT ") + model::input_quantize_label(seq.input_quantize);
    else if (seq.quantized)
        seq.quant_text = "QNT 1/16";
    else
        seq.quant_text.clear();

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
        case PropTarget::Probability: view.property = seq.prob_text; break;
        case PropTarget::Velocity: view.property = seq.vel_text; break;
        case PropTarget::Pitch: view.property = view.mode == model::SeqViewMode::Drum ?
            drum_hit.substr(0, 6) : pitch; break;
        case PropTarget::Micro: view.property = seq.micro_text; break;
        case PropTarget::Octave: view.property = std::to_string(seq.pitch / 12 - 1); break;
        case PropTarget::Slide: view.property = seq.slide_text; break;
        case PropTarget::Accent: view.property = step.velocity >= 100 ? "on" : "off"; break;
        default: view.property = seq.gate_text; break;
    }
}

} // namespace viewmodel
