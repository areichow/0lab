// SPDX-License-Identifier: MIT
#pragma once
#include "track_project.h"
#include <chrono>
#include <deque>
#include <memory>

namespace model {
class PolyphonicSession;
struct PerformanceState;
class PreparedFxRecall;

class TrackHistory {
public:
    void reset(const PolyphonicSession&, bool clean);
    void collect(const PolyphonicSession&);
    void describe(std::string label, std::string gesture = {});
    void describe_routing(std::string label, std::string gesture = {});
    void describe_pad(TrackId track, int lane);
    void describe_midi_import();
    void describe_native_base(TrackId owner, std::vector<int> controls, std::string label, std::string gesture = {});
    void describe_performance(std::shared_ptr<const PerformanceState> before,
                              std::shared_ptr<const PerformanceState> after);
    void save_plugin_state(int slot, const instrument::Lv2State&);
    void save_state(const PolyphonicSession&);
    void save_fx_state(const PolyphonicSession&, int track, int first, int end);
    std::shared_ptr<const PerformanceState> performance_target(bool redo) const;
    bool is_routing_only(bool redo) const;
    std::unique_ptr<PreparedFxRecall> prepare_restore_fx(const PolyphonicSession&, bool redo, std::string&) const;
    bool restore(PolyphonicSession&, bool redo, std::string& message, PreparedFxRecall* prepared = nullptr);
    bool dirty() const;
    uint64_t token() const;
    void mark_saved(uint64_t token);
    std::string label(bool redo) const;
private:
    struct NativeEdit { TrackId owner = 0; std::vector<int> controls; };
    struct PerformanceEdit { std::shared_ptr<const PerformanceState> before, after; };
    NativeEdit pending_native_;
    TrackId pending_pcm_ = 0;
    bool pending_midi_import_ = false;
    bool pending_routing_only_ = false;
    PerformanceEdit pending_performance_;
    struct Entry {
        NativeEdit native;
        TrackId pcm_owner = 0;
        bool midi_import = false;
        bool routing_only = false;
        PerformanceEdit performance;
        LabProject settings;
        TrackProject project;
        std::string label;
        uint64_t token;
        size_t bytes;
        Entry(const PolyphonicSession&, std::string, uint64_t);
    };
    void enforce_budget();
    void update_state_bytes();
    static constexpr size_t budget = 128 * 1024 * 1024;
    static constexpr size_t levels = 32;
    std::deque<Entry> entries_;
    size_t cursor_ = 0, bytes_ = 0;
    unsigned revision_ = 0;
    uint64_t next_ = 1, saved_ = 0;
    std::string pending_, gesture_, previous_gesture_;
    std::chrono::steady_clock::time_point last_;
};

enum class ClipboardKind { Empty, Track, Configuration, Pattern };
class TrackClipboard {
public:
    ClipboardKind kind() const { return kind_; }
    const char* label() const;
    bool copy(PolyphonicSession&, int slot, ClipboardKind, std::string& message);
    bool paste(PolyphonicSession&, int slot, TrackId& selected, std::string& message) const;
private:
    ClipboardKind kind_ = ClipboardKind::Empty;
    LabTrack track_{};
    TrackPart part_;
    std::array<uint8_t, AMY_LEGACY_PARAMS> synth_base_{};
    std::array<uint32_t, AMY_PARAMS> synth_edits_{};
    LabControlBank synth_controls_{};
    std::array<std::array<uint8_t, DRUM_CONTROLS>, DRUM_KITS> drum_base_{};
    std::array<LabControlBank, DRUM_KITS> drum_controls_{};
};
}
