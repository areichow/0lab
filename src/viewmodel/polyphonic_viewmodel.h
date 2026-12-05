// SPDX-License-Identifier: MIT
#pragma once
#include "base_viewmodel.h"
#include <array>
#include <filesystem>
#include <string>
#include <string_view>

namespace viewmodel {

enum class PolyCard { Edit, Live, Mix, Timing, Midi, Kit, Automation, Files, Count };

struct PolyView {
    LabProject project{};
    LabEditor editor{};
    const instrument::Descriptor* instrument = nullptr;
    PolyCard card = PolyCard::Edit;
    int field = 0, parameter = 0, scope = 0, playing_step = -1, armed = -1, recording = -1, swing = 50;
    bool dirty = false, naming = false, wav = false;
    std::string name, prompt, message;
};

class PolyphonicViewModel {
public:
    explicit PolyphonicViewModel(BaseViewModel&);
    void reset();
    PolyCard card() const { return card_; }
    bool naming() const { return file_ != File::None; }
    bool allow_discard(std::string_view action);
    void clear_confirmation() { confirm_.clear(); }
    void action(std::string_view action);
    void note(int input, int offset);
    void release(int input);
    void release_all();
    void name_key(char value);
    PolyView snapshot();

private:
    enum class File { None, SaveAs, Load };
    void save(bool replace);
    void load(bool demo);
    void change_parameter(const InstrumentDescriptor&, int delta);
    void change_scope(const InstrumentDescriptor&);
    void adjust(model::PolyphonicSession&, int delta);
    bool dirty();

    BaseViewModel& app_;
    std::filesystem::path directory_;
    LabEditor editor_{};
    PolyCard card_ = PolyCard::Edit;
    int parameter_ = 0, scope_ = 0;
    int edit_field_ = 0, mix_field_ = 0, time_field_ = 0;
    unsigned saved_revision_ = 0;
    std::string name_, typed_, message_, confirm_;
    File file_ = File::None;
    struct Held { int key = 0, track = 0, pitch = 0; };
    std::array<Held, 17> held_{};
};
}
