/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "base_model.h"
#include "master_recording.h"
#include "external_io.h"
#include "pattern.h"
#include "scene_session.h"
#include "pattern_playback.h"
#include "subjects.h"

#include <optional>

namespace viewmodel {

class BaseViewModel {
public:
    lv_subject_t* title_subject();
    lv_subject_t* status_subject();
    lv_subject_t* theme_subject();
    lv_subject_t* quit_requested_subject();

    bool is_dark_theme() const;
    model::ThemeSelection theme_selection() const;
    model::ThemeSelection saved_theme_selection() const { return saved_theme_selection_; }
    const model::ThemeColors& theme_colors() const;
    bool theme_fallback() const;
    const std::string& theme_fallback_reason() const;

    using ThemeResolver = std::function<void(model::ThemeSelection requested,
                                             model::ThemeColors& colors,
                                             bool& fallback,
                                             std::string& reason)>;
    void set_theme_resolver(ThemeResolver resolver);
    void apply_resolved_theme(model::ThemeSelection selection,
                              const model::ThemeColors& colors,
                              bool fallback,
                              std::string reason);
    void select_theme(model::ThemeSelection selection);
    void toggle_theme_selection();
    template <typename Action>
    decltype(auto) with_engine(Action action
#ifdef ZEROACID_PERF_TRACE
                              , performance_trace::LockSite site = performance_trace::LockSite::current()
#endif
                              ) {
#ifdef ZEROACID_PERF_TRACE
        return pattern_.with_engine(action, site);
#else
        return pattern_.with_engine(action);
#endif
    }
    bool polyphonic() const { return pattern_.polyphonic(); }
    bool activate_polyphonic(bool);
    bool install_polyphonic(const LabProject&);
    bool install_track_project(const LabProject&, model::TrackProject,
                               model::PolyphonicSession::LoadProgress progress = {},
                               const std::atomic<bool>* cancel = nullptr,
                               std::function<void()> before_commit = {});
    bool is_playing() { return pattern_.is_playing(); }
    template <typename Action>
    void with_polyphonic(Action action
#ifdef ZEROACID_PERF_TRACE
                         , performance_trace::LockSite site = performance_trace::LockSite::current()
#endif
                         ) {
#ifdef ZEROACID_PERF_TRACE
        pattern_.with_polyphonic(action, site);
#else
        pattern_.with_polyphonic(action);
#endif
    }
    template <typename Action>
    void inspect_polyphonic(Action action
#ifdef ZEROACID_PERF_TRACE
                         , performance_trace::LockSite site = performance_trace::LockSite::current()
#endif
                         ) {
#ifdef ZEROACID_PERF_TRACE
        pattern_.inspect_polyphonic(action, site);
#else
        pattern_.inspect_polyphonic(action);
#endif
    }
    void toggle_playback();
    bool start_polyphonic_entry(int entry);
    void set_playing(bool playing);
    platform::PlaybackState refresh_playback_status();
    void request_quit();
    void shutdown_audio();
    void publish_controls(const model::SynthControls& before, const model::SynthControls& after) {
        io_->publish_controls(before, after);
    }
    using ConfigSaver = std::function<bool(model::ThemeSelection theme, const model::ExternalSettings&, std::string& error)>;
    void configure_external(const model::ExternalSettings& settings);
    void set_config_context(model::ThemeSelection saved_theme, const model::ExternalSettings& saved_external, ConfigSaver saver);
    const model::ExternalSettings& external_settings() const { return external_settings_; }
    const model::ExternalSettings& saved_external_settings() const { return saved_external_settings_; }
    bool apply_audio_settings(bool usb_audio, const std::string& audio_sink, std::string& error);
    bool apply_midi_settings(bool midi_in, const std::string& source, bool midi_out, const std::string& destination, std::string& error);
    bool apply_encoder_settings(bool encoder, const std::string& bus, std::string& error);
    bool apply_learn_all_channels(bool all_channels, bool persist, std::string& error);
    bool save_user_config(std::string& error);
    void revert_user_config();
    void rescan_external_io() { if (io_) io_->rescan(); }
    platform::ExternalStatus external_status() const { return io_->status(); }
    platform::PlaybackState playback_state() const { return playback_->state(); }
    bool external_audio_connected() const { return playback_->external_connected(); }
    platform::WavAudition& wav_audition() { return playback_->audition(); }
    bool recording_busy() const { return recording_.busy(); }
    bool recording_active() const { return recording_.active(); }
    bool recording_master() const { return recording_.ready(); }
    uint32_t recording_seconds() const { return recording_.recorded_frames() / 44100u; }
    void prepare_audio_transition() { pattern_.prepare_audio_transition(); }
    bool start_recording() {
        if (!recording_.start(polyphonic() ? 2 : 1)) return false;
        pattern_.prepare_audio_transition();
        return true;
    }
    bool capture_song();
    void stop_recording() { song_capture_pending_ = false; recording_.stop(); }
    std::optional<platform::MasterRecording::Result> recording_result() { return recording_.take_result(); }
    bool recovered_at_startup() const { return scenes_.recovered_at_startup(); }
    model::SceneSession::Flush flush_scenes();
    bool groove_dirty();

private:
    model::BaseModel model_;
    reactive::StringSubject<32> title_subject_{model_.app_title()};
    reactive::StringSubject<112> status_subject_{"Stopped"};
    reactive::PointerSubject<model::ThemeColors> theme_subject_{model_.mutable_theme_colors()};
    reactive::BoolSubject quit_requested_subject_{false};
    platform::PlaybackState last_status_ = platform::PlaybackState::Stopped;
    model::SceneSession scenes_;
    model::Pattern pattern_{&scenes_, !USE_DESKTOP};
    platform::MasterRecording recording_;
    bool song_capture_pending_ = false;
    model::ExternalSettings external_settings_;
    model::ExternalSettings saved_external_settings_;
    model::ThemeSelection saved_theme_selection_ = model::ThemeSelection::Default;
    ThemeResolver theme_resolver_;
    ConfigSaver config_saver_;
    std::optional<platform::ExternalIo> io_{std::in_place, pattern_};
    std::string groove_baseline_;
    std::optional<platform::PatternPlayback> playback_{std::in_place, pattern_, recording_};
};

} // namespace viewmodel
