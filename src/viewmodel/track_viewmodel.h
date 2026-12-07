// SPDX-License-Identifier: MIT
#pragma once
#include "base_viewmodel.h"
#include "polyphonic/track_file.h"
#include <string_view>

namespace viewmodel {
struct TrackView {
    std::string title, status;
    std::array<std::string, 7> rows;
    std::array<bool, 16> hits{};
    int cursor = -1, sounding = -1;
    bool grid = false;
};
class TrackViewModel {
public:
    explicit TrackViewModel(BaseViewModel&);
    bool open(bool blank = false);
    bool browsing() const { return browser_ != Browser::None; }
    bool mode();
    bool allow_discard();
    bool naming() const { return prompt_ != Prompt::None; }
    void name_key(int);
    void action(std::string_view, bool shift = false);
    bool accepts_note(int key) const { return page_ == model::TrackPage::Sequencer && (live_ || key != 'j'); }
    void note(int key, int offset);
    void release(int key);
    void release_all();
    TrackView snapshot();
private:
    enum class Browser { None, Add, Assign };
    enum class Prompt { None, Open, Save, Pattern, Duplicate, RenamePattern, RenameTrack, Synth, Drum, Midi, Sample };
    void install(LabProject&, model::TrackProject, std::string name, bool clean);
    void example(bool dense, bool blank = false, bool mc101 = false, bool sparse_long = false);
    void mixed_example();
    void browser_action(std::string_view, bool);
    void save(const std::string&, bool);
    void open_file(const std::string&);
    void select(const LabProject&, int slot);
    BaseViewModel& app_;
    std::filesystem::path folder_;
    model::TrackId selected_ = 1;
    model::TrackPage page_ = model::TrackPage::Sequencer;
    int step_ = 0, chain_ = 0, section_ = 0, parameter_ = 0, lane_ = 0, field_ = 0;
    int octave_ = 3, velocity_ = 95, length_ = LAB_STEP;
    bool live_ = false, help_ = false, confirm_ = false, type_confirm_ = false;
    unsigned saved_ = 0;
    Browser browser_ = Browser::None;
    int plugin_index_ = 0, detail_offset_ = 0;
    Prompt prompt_ = Prompt::None;
    std::string name_, typed_, status_;
    std::vector<model::TrackNote> clipboard_;
    struct Held { int key = 0, pitch = 0; model::TrackId track = 0; };
    std::array<Held, 17> held_{};
};
}
