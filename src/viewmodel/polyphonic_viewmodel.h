// SPDX-License-Identifier: MIT
#pragma once
#include "base_viewmodel.h"
#include "confirmation.h"
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace viewmodel {

enum class PolyCard { Edit, Live, Mix, Timing, Midi, Kit, Automation, Patterns, Song, Files, Count };

struct PolyView {
    LabPattern pattern{};
    std::array<LabTrack, LAB_TRACKS> tracks{};
    std::array<bool, LAB_TRACKS> activity{};
    std::array<uint8_t, LAB_TRACKS> order{};
    unsigned track_count = 0, oscillators = 0, voices = 0;
    int track_position = 0;
    float peak = 0;
    unsigned clipped_frames = 0;
    int sync_mode = 0;
    bool shared_input = false;
    std::string sync_output;
    bool track_overview = true;
    int base_value = 0, effective_value = 0, parameter_position = 0, parameter_count = 0;
    bool automatic = false, overridden = false, writing = false, encoder_view = false;
    int cc = -1, bank = 0, banks = 0;
    std::array<std::string, LAB_ENCODERS> encoders;
    std::array<std::string, LAB_PATTERNS> patterns;
    std::array<std::string, LAB_ENTRIES> entries;
    int bpm = 0, project_swing = 0, midi = 0, slot = 0, entry = 0, entry_count = 0, sounding_entry = -1;
    int position = -1, repeat = 0, repeats = 0;
    bool song = false, loop = false;
    std::string playing, queued, take;
    LabEditor editor{};
    const instrument::Descriptor* instrument = nullptr;
    PolyCard card = PolyCard::Edit;
    int field = 0, parameter = 0, scope = 0, playing_step = -1, armed = -1, recording = -1, swing = 50;
    bool dirty = false, naming = false, wav = false;
    std::string name, prompt, message;
};

class PolyphonicViewModel {
public:
    PolyphonicViewModel(BaseViewModel&, std::filesystem::path examples);
    void reset();
    void suspend();
    void resume();
    void browse_projects(int delta);
    PolyCard card() const { return card_; }
    bool naming() const { return file_ != File::None; }
    void discard_or(std::string action, std::function<void()>);
    bool confirming() const { return bool(confirmation_); }
    const Confirmation& confirmation() const { return confirmation_; }
    void confirm(bool accept) { confirmation_.finish(accept); }
    void clear_confirmation() { confirmation_ = {}; }
    void action(std::string_view action);
    void note(int input, int offset);
    void release(int input);
    void release_all();
    void name_key(char value);
    PolyView snapshot();

private:
    enum class File { None, SaveAs, Load, Create, Duplicate, Rename, NewSynth, NewDrum, NewMidi, DuplicateTrack, RenameTrack };
    void save(bool replace);
    void load(std::string_view demo, bool confirmed = false);
    bool confirm_edit(std::string_view key, std::string title, std::string target, std::string detail);
    void name_pattern();
    void name_track();
    void select_track(model::PolyphonicSession&, int slot);
    void patterns(model::PolyphonicSession&, std::string_view);
    void arrangement(model::PolyphonicSession&, std::string_view);
    void reset_cursor();
    void change_parameter(const LabProject&, int delta);
    void change_scope(const LabProject&);
    void adjust(model::PolyphonicSession&, int delta);
    bool dirty();

    BaseViewModel& app_;
    std::filesystem::path directory_, examples_;
    std::vector<std::string> open_names_;
    int open_index_ = -1;
    std::unique_ptr<LabProject> parked_;
    bool parked_dirty_ = false;
    LabEditor editor_{};
    PolyCard card_ = PolyCard::Edit;
    int parameter_ = 0, scope_ = 0, entry_ = 0;
    int edit_field_ = 0, mix_field_ = 0, time_field_ = 0, midi_field_ = 0;
    bool encoder_view_ = false, track_overview_ = true;
    uint32_t selected_id_ = 1;
    int copied_point_ = -1;
    unsigned saved_revision_ = 0;
    std::string name_, typed_, message_;
    Confirmation confirmation_;
    bool confirmed_ = false;
    File file_ = File::None;
    struct Held { int key = 0; uint32_t track = 0; int pitch = 0; };
    std::array<Held, 17> held_{};
};
}
