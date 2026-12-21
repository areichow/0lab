/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
#include "base_viewmodel.h"

#include <cstdio>

namespace viewmodel {

model::SceneSession::Flush BaseViewModel::flush_scenes() {
    const auto flush = scenes_.flush();
    if (flush == model::SceneSession::Flush::Saved || flush == model::SceneSession::Flush::Selected)
        groove_baseline_ = with_engine([](MiniAcid& e) { return e.sceneSnapshot(); });
    return flush;
}

bool BaseViewModel::groove_dirty() {
    bool dirty = false;
    pattern_.with_prepared_legacy([&](MiniAcid& e) { dirty = groove_baseline_ != e.sceneSnapshot(); });
    return dirty;
}

lv_subject_t* BaseViewModel::title_subject() {
    return title_subject_.native();
}

lv_subject_t* BaseViewModel::status_subject() {
    return status_subject_.native();
}

lv_subject_t* BaseViewModel::theme_subject() {
    return theme_subject_.native();
}

lv_subject_t* BaseViewModel::quit_requested_subject() {
    return quit_requested_subject_.native();
}

bool BaseViewModel::is_dark_theme() const {
    return model_.dark_mode();
}

model::ThemeSelection BaseViewModel::theme_selection() const {
    return model_.theme_selection();
}

const model::ThemeColors& BaseViewModel::theme_colors() const {
    return model_.theme_colors();
}

bool BaseViewModel::theme_fallback() const {
    return model_.theme_fallback();
}

const std::string& BaseViewModel::theme_fallback_reason() const {
    return model_.theme_fallback_reason();
}

void BaseViewModel::set_theme_resolver(ThemeResolver resolver) {
    theme_resolver_ = std::move(resolver);
}

void BaseViewModel::apply_resolved_theme(model::ThemeSelection selection,
                                         const model::ThemeColors& colors,
                                         bool fallback,
                                         std::string reason) {
    model_.set_theme(selection, colors, fallback, std::move(reason));
    theme_subject_.notify();
}

void BaseViewModel::select_theme(model::ThemeSelection selection) {
    model::ThemeColors colors = model::default_theme_colors();
    bool fallback = false;
    std::string reason;
    if (selection == model::ThemeSelection::User) {
        if (theme_resolver_) {
            theme_resolver_(selection, colors, fallback, reason);
        } else {
            fallback = true;
            reason = "no [theme] block";
        }
    }
    apply_resolved_theme(selection, colors, fallback, std::move(reason));
}

void BaseViewModel::toggle_theme_selection() {
    select_theme(theme_selection() == model::ThemeSelection::Default
                     ? model::ThemeSelection::User
                     : model::ThemeSelection::Default);
}

bool BaseViewModel::activate_polyphonic(bool active) {
    stop_recording();
    playback_->suspend();
    io_.reset();
    const bool changed = pattern_.activate_polyphonic(active);
    if (active) {
        pattern_.with_polyphonic([this](model::PolyphonicSession& session) {
            session.set_learn_all_channels(external_settings_.midi_learn_all_channels);
        });
    }
    io_.emplace(pattern_);
    io_->configure(external_settings_);
    if (!active && groove_baseline_.empty())
        groove_baseline_ = with_engine([](MiniAcid& e) { return e.sceneSnapshot(); });
    last_status_ = platform::PlaybackState::Stopped;
    playback_->set_playing(pattern_.needs_audio());
    return changed;
}

bool BaseViewModel::install_polyphonic(const LabProject& project) {
    stop_recording();
    playback_->suspend();
    bool installed = false;
    pattern_.with_polyphonic([&](model::PolyphonicSession& session) { installed = session.install(project); });
    last_status_ = platform::PlaybackState::Stopped;
    playback_->set_playing(true);
    return installed;
}

bool BaseViewModel::install_track_project(const LabProject& settings, model::TrackProject tracks,
                                          model::PolyphonicSession::LoadProgress progress,
                                          const std::atomic<bool>* cancel,
                                          std::function<void()> before_commit) {
    wav_audition().stop();
    prepare_audio_transition();
    auto prepared = model::PolyphonicSession::prepare_tracks(settings, std::move(tracks), std::move(progress), cancel);
    if (!prepared) return false;
    if (before_commit) before_commit();
    stop_recording();
    playback_->suspend();
    bool installed = false;
    pattern_.with_polyphonic([&](auto& s) { installed = s.install_tracks(settings, *prepared); });
    last_status_ = platform::PlaybackState::Stopped;
    playback_->set_playing(true);
    return installed;
}

void BaseViewModel::toggle_playback() {
    if (song_capture_pending_) return;
    wav_audition().stop();
    if (polyphonic()) {
        pattern_.with_polyphonic([](model::PolyphonicSession& session) { session.toggle_transport(); });
        set_playing(pattern_.is_playing());
        return;
    }
    const bool playing = with_engine([](MiniAcid& engine) {
        if (engine.isPlaying()) engine.stop();
        else engine.start();
        return engine.isPlaying();
    });
    set_playing(playing);
}

bool BaseViewModel::start_polyphonic_entry(int entry) {
    if (song_capture_pending_) return false;
    wav_audition().stop();
    bool started = false;
    pattern_.with_polyphonic([&](auto& session) { started = session.start_entry(entry); });
    if (started) set_playing(true);
    return started;
}

bool BaseViewModel::capture_song() {
    bool ready = false;
    pattern_.with_polyphonic([&](auto& session) {
        ready = session.song_ready();
    });
    if (!ready || !start_recording()) return false;
    song_capture_pending_ = true;
    return true;
}

void BaseViewModel::set_playing(bool playing) {
    wav_audition().stop();
    if (!playing) stop_recording();
    if (!playing) pattern_.midi.transport(false);
    const auto needs = pattern_.needs_audio();
    playback_->set_playing(needs);
}

void BaseViewModel::configure_external(const model::ExternalSettings& settings) {
    external_settings_ = settings;
    io_->configure(settings);
    playback_->set_external_sink(settings.usb_audio ? settings.audio_sink : "");
    if (pattern_.polyphonic()) {
        pattern_.with_polyphonic([&](model::PolyphonicSession& session) {
            session.set_learn_all_channels(settings.midi_learn_all_channels);
        });
    }
}

void BaseViewModel::set_config_context(model::ThemeSelection saved_theme,
                                       const model::ExternalSettings& saved_external,
                                       ConfigSaver saver) {
    saved_theme_selection_ = saved_theme;
    saved_external_settings_ = saved_external;
    config_saver_ = std::move(saver);
}

bool BaseViewModel::apply_audio_settings(bool usb_audio, const std::string& audio_sink, std::string& error) {
    error.clear();
    const std::string target_sink = usb_audio ? audio_sink : "";
    if (!playback_->reconfigure_external_sink(target_sink, error)) {
        return false;
    }
    external_settings_.usb_audio = usb_audio;
    external_settings_.audio_sink = audio_sink;
    io_->configure(external_settings_);
    return true;
}

bool BaseViewModel::apply_midi_settings(bool midi_in, const std::string& source,
                                        bool midi_out, const std::string& destination,
                                        std::string& error) {
    error.clear();
    io_->rescan();
    const auto status = io_->status();
    if (midi_in && !source.empty() &&
        !platform::ExternalIo::midi_port_available(source, status.midi_ports, false)) {
        error = "MIDI source unavailable - rolled back";
        return false;
    }
    if (midi_out && !destination.empty() &&
        !platform::ExternalIo::midi_port_available(destination, status.midi_ports, true)) {
        error = "MIDI dest unavailable - rolled back";
        return false;
    }
    external_settings_.midi_in = midi_in;
    external_settings_.source = source;
    external_settings_.midi_out = midi_out;
    external_settings_.destination = destination;
    io_->configure(external_settings_);
    return true;
}

bool BaseViewModel::apply_encoder_settings(bool encoder, const std::string& bus, std::string& error) {
    error.clear();
    if (encoder && !platform::ExternalIo::valid_i2c_bus(bus)) {
        error = "Invalid I2C bus - rolled back";
        return false;
    }
    external_settings_.encoder = encoder;
    external_settings_.encoder_bus = bus;
    io_->configure(external_settings_);
    return true;
}

bool BaseViewModel::apply_learn_all_channels(bool all_channels, bool persist, std::string& error) {
    error.clear();
    external_settings_.midi_learn_all_channels = all_channels;
    if (pattern_.polyphonic()) {
        pattern_.with_polyphonic([all_channels](model::PolyphonicSession& session) {
            session.set_learn_all_channels(all_channels);
        });
    }
    if (persist) return save_user_config(error);
    return true;
}

bool BaseViewModel::save_user_config(std::string& error) {
    error.clear();
    if (!config_saver_) {
        error = "Config path unavailable";
        return false;
    }
    if (!config_saver_(theme_selection(), external_settings_, error)) {
        return false;
    }
    saved_theme_selection_ = theme_selection();
    saved_external_settings_ = external_settings_;
    return true;
}

void BaseViewModel::revert_user_config() {
    select_theme(saved_theme_selection_);
    configure_external(saved_external_settings_);
}

platform::PlaybackState BaseViewModel::refresh_playback_status() {
    if (song_capture_pending_ && recording_.ready()) {
        song_capture_pending_ = false;
        if (!start_polyphonic_entry(0)) stop_recording();
    }
    if (song_capture_pending_ && !recording_.active()) song_capture_pending_ = false;
    const auto needs = pattern_.needs_audio();
    if (last_status_ != platform::PlaybackState::Error || !needs)
        playback_->set_playing(needs);
    const auto state = playback_->state();
    if (state == last_status_) return state;

    last_status_ = state;
    using platform::PlaybackState;
    switch (state) {
        case PlaybackState::Stopped: status_subject_.set("Stopped"); break;
        case PlaybackState::Opening: status_subject_.set("Opening audio..."); break;
        case PlaybackState::Playing: status_subject_.set("Playing"); break;
        case PlaybackState::Stopping: status_subject_.set("Stopping..."); break;
        case PlaybackState::Error:
            wav_audition().stop();
            stop_recording();
            pattern_.with_active([](MiniAcid& engine) { if (engine.isPlaying()) engine.stop(); },
                                 [](model::PolyphonicSession& session) { session.panic(); });
#if USE_DESKTOP
            status_subject_.set("Audio unavailable. Check the default output, then press Space to retry.");
#else
            status_subject_.set("Audio unavailable. Check the sound session (pactl info), then press Space to retry.");
#endif
            break;
    }
    return state;
}

void BaseViewModel::request_quit() {
    quit_requested_subject_.set(true);
}

void BaseViewModel::shutdown_audio() {
    stop_recording();
    pattern_.midi.transport(false);
    playback_.reset();
    io_.reset();
    pattern_.with_polyphonic([](auto& session) {
        std::fprintf(stderr, "Polyphonic input overflows: %u\nGroovebox MIDI output overflows: %u\nLV2 queue overflows/timeouts: %u\n",
                     session.overflows(), session.midi_output_overflows(), session.plugin_overflows());
        session.panic();
    });
    recording_.finish();
    if (const auto result = recording_result()) {
        std::fprintf(stderr, "%s\n", result->message.c_str());
    }
}

} // namespace viewmodel
