// SPDX-License-Identifier: MIT
#include "track_viewmodel.h"
#include "data_home.h"
#include "polyphonic/project_file.h"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace viewmodel {
using namespace model;
namespace {
const char* page_name(TrackPage page) {
    switch (page) {
        case TrackPage::Sequencer: return "Steps";
        case TrackPage::Automation: return "Automation";
        case TrackPage::Patterns: return "Patterns";
        case TrackPage::Chain: return "Chain";
        case TrackPage::Instrument: return "Instrument";
        case TrackPage::Routing: return "Routing";
        case TrackPage::Plugin: return "Plugin";
        case TrackPage::Song: return "Song";
        case TrackPage::Files: return "Files";
    }
    return "";
}
int wrap(int value, int count) { return (value % count + count) % count; }
const char* assignment_name(SectionMode mode) {
    switch (mode) {
        case SectionMode::Stop: return "Stop";
        case SectionMode::Pattern: return "Restart pattern";
        case SectionMode::Chain: return "Restart chain";
        case SectionMode::Continue: return "Continue";
    }
    return "";
}
}

TrackViewModel::TrackViewModel(BaseViewModel& app) : app_(app), folder_(data_home() / "tracks") {}
bool TrackViewModel::mode() {
    bool result = false;
    app_.with_polyphonic([&](auto& s) { result = s.track_mode(); });
    return result;
}
bool TrackViewModel::open() {
    example(false);
    return mode();
}
bool TrackViewModel::allow_discard() {
    bool dirty = false;
    app_.with_polyphonic([&](auto& s) {
        dirty = s.seq.revision != saved_ || s.track_transport.taking() || s.track_transport.pending_take();
    });
    if (!dirty || confirm_) return true;
    confirm_ = true;
    status_ = "Unsaved changes. Repeat to discard";
    return false;
}
void TrackViewModel::select(const LabProject& p, int slot) {
    selected_ = p.tracks[slot].id;
    step_ = chain_ = parameter_ = lane_ = field_ = 0;
    if (page_ == TrackPage::Instrument || page_ == TrackPage::Routing || page_ == TrackPage::Plugin)
        page_ = track_type(p.tracks[slot]) == TrackType::Midi ? TrackPage::Routing : TrackPage::Instrument;
}
void TrackViewModel::install(LabProject& settings, TrackProject p, std::string name, bool clean) {
    release_all();
    if (!app_.install_track_project(settings, std::move(p))) { status_ = "Cannot prepare track project"; return; }
    selected_ = settings.tracks[settings.order[0]].id;
    page_ = TrackPage::Sequencer;
    step_ = chain_ = section_ = parameter_ = lane_ = field_ = 0;
    live_ = help_ = confirm_ = false;
    name_ = std::move(name);
    app_.with_polyphonic([&](auto& s) { saved_ = s.seq.revision - !clean; });
    status_ = name_.empty() ? "Track project ready" : "Opened " + name_;
    std::fprintf(stderr, "Tracks %s\n", status_.c_str());
}
void TrackViewModel::example(bool dense, bool blank, bool mc101, bool sparse_long) {
    LabProject settings{};
    TrackProject project;
    if (blank) {
        lab_project_init(&settings);
        project = track_project_blank(settings);
    } else project = track_project_example(settings, dense, sparse_long);
    if (mc101) {
        const uint8_t input[] = {63, 73, 68, 75, 72, 70, 82, 84};
        for (unsigned i = 0; i < std::size(input); ++i) project.parts[LAB_DRUM].drum_input[i] = input[i] + 1;
        const int lead = lab_track_add(&settings, ENGINE_AMY, "MC Lead", -1);
        if (lead >= 0) {
            settings.tracks[lead].channel = 3;
            project.add(lead, settings.tracks[lead]);
        }
    }
    install(settings, std::move(project), {}, true);
}

void TrackViewModel::save(const std::string& name, bool replace) {
    LabProject settings{};
    TrackProject project;
    unsigned revision = 0;
    app_.with_polyphonic([&](auto& s) {
        s.track_transport.commit_take(*s.tracks);
        if (s.track_transport.take_published()) ++s.seq.revision;
        settings = s.seq.project;
        project = *s.tracks;
        revision = s.seq.revision;
    });
    std::error_code error;
    std::filesystem::create_directories(folder_, error);
    if (error || !lab_file_name(name.c_str())) { status_ = "Invalid save name or folder"; return; }
    if (auto problem = track_file_save(folder_ / (name + ".ztrack"), settings, project, replace)) {
        status_ = problem;
        return;
    }
    name_ = name;
    saved_ = revision;
    prompt_ = Prompt::None;
    status_ = "Saved " + name;
    std::fprintf(stderr, "Tracks %s\n", status_.c_str());
}
void TrackViewModel::open_file(const std::string& name) {
    if (!lab_file_name(name.c_str())) { status_ = "Invalid project name"; return; }
    LabProject settings{};
    TrackProject project;
    if (const char* error = track_file_load(folder_ / (name + ".ztrack"), settings, project)) status_ = error;
    else { prompt_ = Prompt::None; install(settings, std::move(project), name, true); }
}
void TrackViewModel::name_key(int key) {
    if (key == 27) { prompt_ = Prompt::None; return; }
    if (key == '\b') { if (!typed_.empty()) typed_.pop_back(); return; }
    if (key != '\n') {
        if (key > 0 && key < 128 && typed_.size() < 12 &&
            (std::isalnum(key) || key == ' ' || key == '_' || key == '-'))
            typed_ += static_cast<char>(key);
        return;
    }
    if (prompt_ == Prompt::Open || prompt_ == Prompt::Save) {
        for (auto& c : typed_) c = std::toupper(static_cast<unsigned char>(c));
        if (prompt_ == Prompt::Save) save(typed_, typed_ == name_);
        else open_file(typed_);
        return;
    }
    if (!track_name_valid(typed_)) { status_ = "Enter a valid name"; return; }
    app_.with_polyphonic([&](auto& s) {
        if (s.playing() || s.track_transport.taking()) { status_ = "Stop before editing"; return; }
        auto& p = *s.tracks;
        auto* part = p.find(selected_);
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (!part || slot < 0) return;
        if (prompt_ == Prompt::Pattern || prompt_ == Prompt::Duplicate) {
            if (!p.create(selected_, typed_, 16, prompt_ == Prompt::Duplicate ? part->selected : 0)) {
                status_ = "Pattern bank full";
                return;
            }
            step_ = 0;
        } else if (prompt_ == Prompt::RenamePattern) {
            p.rename(selected_, part->selected, typed_);
        } else if (prompt_ == Prompt::RenameTrack) {
            s.rename_track(selected_, typed_);
        } else {
            const EngineId engine = prompt_ == Prompt::Drum ? ENGINE_6W6 : prompt_ == Prompt::Midi ? ENGINE_MIDI : ENGINE_AMY;
            const int added = s.add_track(engine, typed_.c_str());
            if (added < 0) { status_ = "Track or instrument budget exceeded"; return; }
            select(s.seq.project, added);
        }
        ++s.seq.revision;
        prompt_ = Prompt::None;
    });
}

void TrackViewModel::action(std::string_view key, bool shift) {
    if (key == "help") { help_ = !help_; return; }
    if (help_) return;
    if (key == "files") { page_ = TrackPage::Files; return; }
    if (key == "automation") { page_ = TrackPage::Automation; return; }
    if (key == "sequencer") { page_ = TrackPage::Sequencer; return; }
    if (key == "song") { page_ = TrackPage::Song; return; }
    if (key == "save") {
        if (name_.empty()) { prompt_ = Prompt::Save; typed_.clear(); } else save(name_, true);
        return;
    }
    if (key == "play") { app_.toggle_playback(); return; }
    if (page_ == TrackPage::Files) {
        if (key == "3") { if (allow_discard()) { typed_.clear(); prompt_ = Prompt::Open; } return; }
        if (key == "2") { typed_.clear(); prompt_ = Prompt::Save; return; }
        if (key == "g" || key == "d" || key == "n" || key == "i" || key == "l") {
            if (allow_discard()) example(key == "d", key == "n", key == "i", key == "l");
            return;
        }
    }
    if (key == "enter" && page_ == TrackPage::Song) {
        if (!app_.start_polyphonic_entry(section_)) status_ = "Stop and enable Song mode";
        return;
    }
    confirm_ = false;
    if (key != "x") type_confirm_ = false;
    app_.with_polyphonic([&](auto& s) {
        auto& settings = s.seq.project;
        auto& p = *s.tracks;
        int slot = lab_track_find(&settings, selected_);
        if (slot < 0) { slot = settings.order[0]; select(settings, slot); }
        auto& track = settings.tracks[slot];
        auto& part = p.parts[slot];
        auto& pattern = *part.find(part.selected);
        const int delta = key == "8" ? 1 : key == "7" ? -1 : 0;
        const int direction = key == "d" ? 1 : key == "a" ? -1 : 0;
        auto dirty = [&] { ++s.seq.revision; };
        auto prompt = [&](Prompt next, std::string name = {}) { prompt_ = next; typed_ = std::move(name); };
        const bool editing = !s.playing() && !s.track_transport.taking();
        if (key == "next_track" || key == "prev_track" || key == "next_bank" || key == "prev_bank" ||
            key == "1" || key == "2" || key == "6") {
            int position = lab_track_position(&settings, slot);
            if (key == "next_track" || key == "prev_track")
                position = wrap(position + (key == "next_track" ? 1 : -1), settings.track_count);
            else if (key == "next_bank" || key == "prev_bank") {
                const int bank = wrap(position / 8 + (key == "next_bank" ? 1 : -1), (settings.track_count + 7) / 8);
                position = std::min(bank * 8 + position % 8, int(settings.track_count) - 1);
            } else position = key == "1" ? 0 : key == "2" ? 1 : 2;
            if (position < settings.track_count) select(settings, settings.order[position]);
            return;
        }
        if (key == "up_page" || key == "down_page") {
            const auto pages = track_pages(part);
            const int index = int(std::find(pages.begin(), pages.end(), page_) - pages.begin());
            page_ = pages[wrap(index + (key == "up_page" ? -1 : 1), pages.size())];
            field_ = 0;
            return;
        }
        if (key == "tempo_up" || key == "tempo_down") {
            lab_tempo(&s.seq, lab_clamp(settings.bpm + (key == "tempo_up" ? 1 : -1) * (shift ? 10 : 1), 40, 240));
            return;
        }
        if (key == "5") {
            if (p.song && !s.track_transport.taking()) { status_ = "Use Pattern mode for a replacement take"; return; }
            if (s.track_transport.arm(p, slot, part.selected))
                status_ = s.track_transport.taking() ? "Armed until pattern boundary" : "Take cancelled";
            return;
        }
        if (key == "9") { s.panic(); return; }
        if (key == "mute" || key == "solo") {
            if (key == "mute") track.mute ^= 1; else track.solo ^= 1;
            for (int t = 0; t < LAB_TRACKS; ++t)
                if (!lab_sequence_audible(&settings, t)) s.track_transport.silence(p, t);
            dirty();
            return;
        }
        if (page_ == TrackPage::Sequencer || page_ == TrackPage::Automation) {
            if (direction || key == "s" || key == "home" || key == "end" || key == "jump_back" || key == "jump_forward") {
                const int move = key == "s" ? (shift ? -16 : 16) : key == "jump_back" ? -128 :
                    key == "jump_forward" ? 128 : key == "home" ? -1024 : key == "end" ? 1024 : direction;
                step_ = lab_clamp(step_ + move, 0, pattern.steps - 1);
                return;
            }
            if (page_ == TrackPage::Sequencer) {
                if (key == "enter") { live_ = !live_; return; }
                if (key == "3" || key == "4") { octave_ = lab_clamp(octave_ + (key == "3" ? -1 : 1), 0, 8); return; }
                if (key == "f") { field_ = (field_ + 1) % 2; return; }
                if (delta) {
                    if (field_) length_ = lab_clamp(length_ + delta * LAB_STEP / 4, LAB_STEP / 4, LAB_BAR);
                    else velocity_ = lab_clamp(velocity_ + delta * 4, 1, 127);
                    return;
                }
                if (key == "h") {
                    clipboard_.clear();
                    const unsigned first = unsigned(step_ / 16) * LAB_BAR;
                    for (auto n : pattern.notes) if (n.start >= first && n.start < first + LAB_BAR) {
                        n.start -= first;
                        clipboard_.push_back(n);
                    }
                    status_ = "Copied bar";
                    return;
                }
                if (!editing) { status_ = "Stop before editing notes"; return; }
                if (key == "j") {
                    auto candidate = pattern;
                    if (candidate.paste_bar(step_ / 16, clipboard_) &&
                        candidate.notes.size() <= p.content_room() + pattern.notes.size()) { pattern = std::move(candidate); dirty(); }
                    else status_ = "Paste exceeds note capacity";
                } else if (key == "backspace") {
                    pattern.notes.erase(std::remove_if(pattern.notes.begin(), pattern.notes.end(),
                        [&](auto n) { return n.start / LAB_STEP == unsigned(step_); }), pattern.notes.end());
                    pattern.prepare(); dirty();
                } else if (key == "rotate_back" || key == "rotate_forward") {
                    pattern.rotate(key == "rotate_back" ? -1 : 1); dirty();
                }
            } else {
                const auto& d = s.descriptor(slot);
                if (key == "g" || key == "f") {
                    for (unsigned i = 0; i < d.parameter_count; ++i) {
                        parameter_ = wrap(parameter_ + (shift ? -1 : 1), d.parameter_count);
                        if (lab_parameter_available(&settings, slot, parameter_) && d.parameters[parameter_].automatable) break;
                    }
                    return;
                }
                if (!editing) { status_ = "Stop before editing points"; return; }
                if (key == "h" || key == "backspace" || delta) {
                    const auto& param = d.parameters[parameter_];
                    if (!lab_parameter_available(&settings, slot, parameter_) || !param.automatable) return;
                    int value = param.initial;
                    bool existing = false;
                    for (auto point : pattern.points) if (point.step == step_ && point.parameter == parameter_) {
                        value = point.value;
                        existing = true;
                    }
                    if (!existing && !p.content_room()) { status_ = "Project content capacity reached"; return; }
                    if (pattern.point(step_, parameter_, key == "backspace" ? -1 :
                        lab_clamp(value + delta, param.minimum, param.maximum))) dirty();
                }
            }
            return;
        }
        if (page_ == TrackPage::Patterns) {
            if (direction) {
                const auto pos = std::find_if(part.patterns.begin(), part.patterns.end(), [&](const auto& v) { return v.id == part.selected; });
                part.selected = part.patterns[wrap(int(pos - part.patterns.begin()) + direction, part.patterns.size())].id;
                step_ = 0;
                return;
            }
            if (key == "enter" || key == "x") {
                if (s.playing()) {
                    if (!s.track_transport.queue(p, slot, key == "enter" ? part.selected : 0)) status_ = "No active pattern";
                } else if (key == "enter") { part.launch = part.selected; part.use_chain = false; dirty(); }
                return;
            }
            if (!editing) { status_ = "Stop before editing patterns"; return; }
            if (key == "n") prompt(Prompt::Pattern);
            else if (key == "j") prompt(Prompt::Duplicate);
            else if (key == "r") prompt(Prompt::RenamePattern, pattern.name);
            else if (key == "k" || key == "l") { if (p.move(selected_, pattern.id, key == "k" ? -1 : 1)) dirty(); }
            else if (key == "backspace") {
                if (p.remove(selected_, pattern.id)) { step_ = 0; dirty(); }
                else status_ = "Keep one pattern; remove references first";
            } else if (delta || key == "b") {
                const int size = key == "b" ? step_ + 1 : lab_clamp(pattern.steps + delta * (shift ? 16 : 1), 1, track_steps_max);
                if (pattern.resize(size, key == "b")) { step_ = std::min(step_, size - 1); dirty(); }
                else status_ = "Trim would remove notes or points";
            }
            return;
        }
        if (page_ == TrackPage::Chain) {
            if (!part.chain.empty() && direction) chain_ = wrap(chain_ + direction, part.chain.size());
            if (direction) return;
            if (!editing) { status_ = "Stop before editing chains"; return; }
            chain_ = std::min(chain_, std::max(0, int(part.chain.size()) - 1));
            if (key == "h") {
                if (p.chain_entry(selected_, part.chain.size(), {part.selected, 1})) { chain_ = part.chain.size() - 1; dirty(); }
                return;
            }
            if (part.chain.empty()) { status_ = "H adds the selected pattern"; return; }
            auto& entry = part.chain[chain_];
            if (delta) { entry.repeats = lab_clamp(entry.repeats + delta, 1, LAB_REPEATS); dirty(); }
            else if (key == "g") { entry.pattern = part.selected; dirty(); }
            else if (key == "enter") { part.use_chain = !part.use_chain; dirty(); }
            else if (key == "k" || key == "l") {
                const int next = chain_ + (key == "k" ? -1 : 1);
                if (next >= 0 && next < int(part.chain.size())) { std::swap(entry, part.chain[next]); chain_ = next; dirty(); }
            } else if (key == "backspace") {
                if (part.chain.size() == 1 && std::any_of(p.sections.begin(), p.sections.end(), [&](const auto& section) {
                    return std::any_of(section.assignments.begin(), section.assignments.end(), [&](auto a) {
                        return a.track == selected_ && a.mode == SectionMode::Chain;
                    });
                })) { status_ = "Song still uses this chain"; return; }
                part.chain.erase(part.chain.begin() + chain_);
                chain_ = std::max(0, chain_ - 1);
                if (part.chain.empty()) part.use_chain = false;
                dirty();
            }
            return;
        }
        if (!editing) { status_ = "Stop before editing settings"; return; }
        if (page_ == TrackPage::Song) {
            if (key == "p") { p.song = !p.song; dirty(); }
            else if (key == "y") { p.loop = !p.loop; dirty(); }
            else if (key == "h" && p.sections.size() < LAB_ENTRIES) {
                p.sections.push_back({"Section " + std::to_string(p.sections.size() + 1), 64, 1, {}});
                section_ = p.sections.size() - 1;
                dirty();
            } else if (!p.sections.empty()) {
                if (direction) section_ = wrap(section_ + direction, p.sections.size());
                auto& section = p.sections[section_];
                if (key == "f") field_ = !field_;
                if (delta) {
                    if (field_) section.repeats = lab_clamp(section.repeats + delta, 1, LAB_REPEATS);
                    else section.steps = lab_clamp(section.steps + delta * (shift ? 16 : 1), 1, track_steps_max);
                    dirty();
                }
                if (key == "g") {
                    auto mode = SectionMode::Stop;
                    for (const auto& a : section.assignments) if (a.track == selected_) mode = a.mode;
                    mode = static_cast<SectionMode>((int(mode) + 1) % 4);
                    if (mode == SectionMode::Chain && part.chain.empty()) mode = SectionMode::Continue;
                    if (p.section_assignment(section_, {selected_, mode, part.selected})) dirty();
                }
                if (key == "b" && p.section_assignment(section_, {selected_, SectionMode::Pattern, part.selected})) dirty();
                if (key == "backspace") {
                    p.sections.erase(p.sections.begin() + section_);
                    section_ = std::max(0, section_ - 1);
                    dirty();
                }
            }
            return;
        }
        if (page_ != TrackPage::Instrument && page_ != TrackPage::Routing && page_ != TrackPage::Plugin) return;
        if (key == "n") prompt(Prompt::Synth);
        else if (key == "d") prompt(Prompt::Drum);
        else if (key == "m") prompt(Prompt::Midi);
        else if (key == "r") prompt(Prompt::RenameTrack, track.name);
        else if (key == "k" || key == "l") { s.move_track(selected_, key == "k" ? -1 : 1); }
        else if (key == "backspace") {
            const int position = lab_track_position(&settings, slot);
            if (s.delete_track(slot)) select(settings, settings.order[std::min(position, int(settings.track_count) - 1)]);
        } else if (key == "v" && track.kind != TRACK_DRUM) {
            s.set_voice_mode(selected_, part.voice == VoiceMode::Mono ? VoiceMode::Poly : VoiceMode::Mono);
        } else if (key == "x") {
            const auto next = part.engine.type == TrackType::Synth ? ENGINE_6W6 :
                    part.engine.type == TrackType::Drums ? ENGINE_MIDI : ENGINE_AMY;
            if (s.change_track_type(slot, next, type_confirm_ && shift)) {
                field_ = 0;
                page_ = next == ENGINE_MIDI ? TrackPage::Routing : TrackPage::Instrument;
                status_ = "Track type changed";
            } else {
                type_confirm_ = true;
                status_ = "Shift+X discards incompatible data";
            }
        } else if (key == "f") field_ = (field_ + 1) % (track.engine == ENGINE_MIDI ? 9 : 5);
        else if (delta) {
            if (track.engine == ENGINE_MIDI) {
                if (field_ == 0) { s.track_transport.release_track_source(p, slot, TrackTransport::Midi); track.channel = wrap(track.channel - 1 + delta, 16) + 1; dirty(); }
                else if (field_ == 1) s.change_output(slot, track.output, wrap(track.send_channel - 1 + delta, 16) + 1, false);
                else if (field_ == 2) {
                    auto ports = app_.external_status().midi_ports;
                    ports.insert(ports.begin(), "");
                    const auto pos = std::find(ports.begin(), ports.end(), track.output);
                    s.change_output(slot, ports[wrap(int(pos - ports.begin()) + delta, ports.size())].c_str(), track.send_channel, false);
                } else if (field_ == 3) s.change_program(slot, track.program + delta);
                else if (field_ == 4) {
                    const int mode = wrap(settings.sync_mode + delta, 3);
                    if (!mode || track.output[0]) {
                        settings.sync_mode = mode;
                        std::snprintf(settings.sync_output, LAB_MIDI_PORT, "%s", mode ? track.output : "");
                        dirty();
                    } else status_ = "Select an output first";
                } else s.change_output_cc(slot, field_ - 5, delta);
            } else if (field_ == 0) { track.channel = wrap(track.channel - 1 + delta, 16) + 1; dirty(); }
            else if (field_ == 1) lab_level(&s.seq, slot, lab_clamp(track.level + delta * 5, 0, 100));
            else if (field_ == 2) { track.pan = lab_clamp(track.pan + delta * 5, -50, 50); dirty(); }
            else if (track.engine == ENGINE_AMY && field_ == 3) {
                if (!lab_change_voices(&s.seq, slot, lab_clamp(delta > 0 ? track.voices * 2 : track.voices / 2, 1, 8)))
                    status_ = "Voice or oscillator budget exceeded";
            } else if (track.engine == ENGINE_AMY && field_ == 4) {
                const auto& d = s.descriptor(slot);
                const auto* patch = std::find_if(d.patches, d.patches + d.patch_count, [&](auto v) { return v.id == track.patch; });
                if (!lab_change_patch(&s.seq, slot, d.patches[wrap(int(patch - d.patches) + delta, d.patch_count)].id))
                    status_ = "Voice or oscillator budget exceeded";
            }
        }
    });
}

void TrackViewModel::note(int key, int offset) {
    if (page_ != TrackPage::Sequencer || help_) return;
    app_.with_polyphonic([&](auto& s) {
        const int slot = lab_track_find(&s.seq.project, selected_);
        if (slot < 0) return;
        const auto& d = s.descriptor(slot);
        if (d.kind == TRACK_DRUM && unsigned(offset) >= d.voice_count) return;
        const int pitch = d.kind == TRACK_DRUM ? d.voices[offset].note : 12 * (octave_ + 1) + offset;
        if (pitch > 127) return;
        if (live_) {
            const auto h = std::find_if(held_.begin(), held_.end(), [](auto v) { return !v.key; });
            if (h == held_.end()) return;
            *h = {key, pitch, selected_};
            s.keys_for_track(selected_, pitch, velocity_);
        } else if (!s.playing() && !s.track_transport.taking()) {
            auto& part = s.tracks->parts[slot];
            auto& pattern = *part.find(part.selected);
            if (!s.tracks->content_room() && std::none_of(pattern.notes.begin(), pattern.notes.end(), [&](auto n) {
                return n.pitch == pitch && n.start / LAB_STEP == unsigned(step_);
            })) { status_ = "Project content capacity reached"; return; }
            if (pattern.toggle(step_, pitch, velocity_, d.kind == TRACK_DRUM ? 1 : length_)) ++s.seq.revision;
            else status_ = "Note capacity reached";
        }
    });
}
void TrackViewModel::release(int key) {
    for (auto& h : held_) if (h.key == key) {
        app_.with_polyphonic([&](auto& s) { s.keys_for_track(h.track, h.pitch, 0); });
        h = {};
    }
}
void TrackViewModel::release_all() {
    held_ = {};
    app_.with_polyphonic([](auto& s) { s.release_keyboard(); });
}

TrackView TrackViewModel::snapshot() {
    TrackView v;
    v.status = status_;
    app_.with_polyphonic([&](auto& s) {
        if (!s.tracks) return;
        s.track_transport.commit_take(*s.tracks);
        if (s.track_transport.take_published()) {
            ++s.seq.revision;
            status_ = v.status = "Take committed";
        }
        const auto& p = *s.tracks;
        const auto& settings = s.seq.project;
        const int chosen = lab_track_find(&settings, selected_);
        const int slot = chosen < 0 ? settings.order[0] : chosen;
        const auto& part = p.parts[slot];
        const auto& track = settings.tracks[slot];
        const auto& pattern = *part.find(part.selected);
        const auto& cursor = s.track_transport.cursor(slot);
        const auto pages = track_pages(part);
        const int page = std::find(pages.begin(), pages.end(), page_) - pages.begin();
        v.title = std::to_string(lab_track_position(&settings, slot) + 1) + "/" +
                  std::to_string(settings.track_count) + " " + track.name + "  " + page_name(page_) +
                  " " + std::to_string(page + 1) + "/" + std::to_string(pages.size());
        v.rows[0] = "Edit " + pattern.name + " (" + std::to_string(pattern.steps) + ")  " +
                    (s.playing() ? "PLAY" : "STOP") + (s.seq.revision != saved_ ? " *" : "");
        v.rows[1] = "Play " + (cursor.pattern ? cursor.pattern->name + " @" + std::to_string(cursor.step + 1) : "-") +
                    (cursor.queued ? " > " + part.find(cursor.queued)->name : "") +
                    (s.track_transport.taking() ? " REC" : s.track_transport.pending_take() ? " TAKE QUEUED" : "");
        if (naming()) {
            v.rows[2] = "Enter name";
            v.rows[3] = typed_ + "_";
            v.rows[4] = "Enter accepts   Esc cancels";
            return;
        }
        if (help_) {
            v.rows = {"Ctrl+Fn+F automation  Ctrl+Fn+X pages",
                      "Ctrl+K Up   Ctrl+N Down",
                      "Alt+1/2 track  Alt+3/4 bank  Ctrl+E steps",
                      "Space play  5 arm/cancel  Ctrl+R WAV",
                      "Ctrl+O files   Ctrl+S save   Ctrl+T song",
                      "Ctrl+-/+ tempo  Ctrl+G mute Ctrl+H solo",
                      "Esc closes help"};
            return;
        }
        switch (page_) {
            case TrackPage::Sequencer: {
                v.rows[2] = "Step " + std::to_string(step_ + 1) + "  Bar " + std::to_string(step_ / 16 + 1) +
                            "  " + std::to_string(settings.bpm) + " BPM";
                v.rows[4] = live_ ? "LIVE: Z..P plays  Enter edits" : "Z..P notes | H copy J paste | Enter live";
                v.rows[5] = "A/D step S/bar  Alt+A/D jump 128";
                v.rows[6] = std::string(field_ ? "F Duration " : "F Velocity ") +
                            std::to_string(field_ ? length_ / (LAB_STEP / 4) : velocity_) + "   7/8 adjust";
                v.grid = true;
                const auto base = unsigned(step_ / 16) * LAB_BAR;
                auto event = std::lower_bound(pattern.events.begin(), pattern.events.end(), base,
                    [](const auto& e, auto start) { return e.tick < start; });
                for (; event != pattern.events.end() && event->tick < base + LAB_BAR; ++event)
                    if (event->kind == TrackEvent::Attack) v.hits[(event->tick - base) / LAB_STEP] = true;
                v.cursor = step_ % 16;
                if (cursor.pattern == &pattern && cursor.step / 16 == step_ / 16 && cursor.step >= 0)
                    v.sounding = cursor.step % 16;
                break;
            }
            case TrackPage::Automation: {
                const auto& control = s.descriptor(slot).parameters[parameter_];
                v.rows[2] = std::string(control.name) + " at step " + std::to_string(step_ + 1);
                v.rows[3] = "No point";
                for (auto point : pattern.points) if (point.step == step_ && point.parameter == parameter_)
                    v.rows[3] = "Value " + std::to_string(point.value);
                v.rows[4] = "A/D step  S bar  Alt+A/D jump 128";
                v.rows[5] = "G parameter  H add  7/8 value";
                v.rows[6] = "Backspace removes point";
                break;
            }
            case TrackPage::Patterns:
                v.rows[2] = std::to_string(part.patterns.size()) + " patterns   Launch " + part.find(part.launch)->name;
                v.rows[3] = "A/D select    Enter launch/queue";
                v.rows[4] = "N new J copy R rename K/L move";
                v.rows[5] = "7/8 length  Shift = 16  X cancel";
                v.rows[6] = "B trim to cursor  Backspace delete";
                break;
            case TrackPage::Chain:
                if (part.chain.empty()) v.rows[2] = "Empty chain";
                else {
                    const int n = std::min(chain_, int(part.chain.size()) - 1);
                    const auto& entry = part.chain[n];
                    v.rows[2] = std::to_string(n + 1) + "/" + std::to_string(part.chain.size()) + " " +
                                part.find(entry.pattern)->name + " x" + std::to_string(entry.repeats);
                }
                v.rows[3] = part.use_chain ? "Launch: Chain" : "Launch: Single pattern";
                v.rows[4] = "H append G replace with Edit pattern";
                v.rows[5] = "A/D entry  7/8 repeats  K/L move";
                v.rows[6] = "Enter toggle launch  Backspace delete";
                break;
            case TrackPage::Song:
                v.rows[2] = std::string(p.song ? "Song" : "Pattern") + " mode  " + (p.loop ? "Loop" : "Once") +
                            (s.track_transport.section() >= 0 ? "   Playing " + std::to_string(s.track_transport.section() + 1) : "");
                if (!p.sections.empty()) {
                    const auto& section = p.sections[section_];
                    v.rows[3] = std::to_string(section_ + 1) + "/" + std::to_string(p.sections.size()) + " " + section.name +
                                "  " + std::to_string(section.steps) + " steps x" + std::to_string(section.repeats);
                    v.rows[4] = "Track: Stop";
                    for (auto a : section.assignments) if (a.track == track.id)
                        v.rows[4] = std::string("Track: ") + assignment_name(a.mode) +
                            (a.pattern ? " " + part.find(a.pattern)->name : "");
                }
                v.rows[5] = std::string("A/D H add G assign F ") + (field_ ? "repeats" : "length") + " 7/8";
                v.rows[6] = "P mode Y loop Enter start Ctrl+R WAV";
                break;
            case TrackPage::Files:
                v.rows[2] = name_.empty() ? "Untitled track project" : name_;
                v.rows[3] = "2 Save As   3 Open by name";
                v.rows[4] = "G Odd song  D Dense  L Sparse 1024";
                v.rows[5] = "N New   I MC-101 input setup";
                v.rows[6] = "Ctrl+Shift+T return to Groovebox";
                break;
            default: {
                const auto& d = s.descriptor(slot);
                v.rows[2] = std::string(d.name) + "  " + (d.kind == TRACK_DRUM ? "Multi-lane" :
                    part.voice == VoiceMode::Mono ? "Mono retrigger" : "Poly") +
                    (track.mute ? " M" : "") + (track.solo ? " S" : "");
                if (part.engine.type == TrackType::Plugin) v.rows[2] = "Plugin assignment (host unavailable)";
                if (part.engine.type == TrackType::Midi) {
                    const std::string info[] = {"Receive " + std::to_string(track.channel), "Send " + std::to_string(track.send_channel),
                        track.output[0] ? track.output : "Output off", "Program " + std::to_string(track.program)};
                    if (field_ < 4) v.rows[3] = info[field_];
                    else if (field_ == 4) v.rows[3] = std::string("Sync ") + (settings.sync_mode == 2 ? "Clock + transport" :
                        settings.sync_mode == 1 ? "Clock" : "Off");
                    else v.rows[3] = "CC " + std::to_string(field_ - 4) + " = " + std::to_string(track.send_cc[field_ - 5]);
                } else {
                    const auto* patch = lab_patch(track.patch);
                    const std::string info[] = {"Receive channel " + std::to_string(track.channel), "Level " + std::to_string(track.level),
                        "Pan " + std::to_string(track.pan), "Voices " + std::to_string(track.voices), patch ? patch->name : "Kit"};
                    v.rows[3] = info[field_ % 5];
                }
                v.rows[4] = "F field  7/8 value   V Mono/Poly";
                v.rows[5] = "N synth D drum M MIDI X change type";
                v.rows[6] = "R rename K/L move Backspace delete";
                break;
            }
        }
    });
    return v;
}
}
