#include "external_setup.h"
#include "hotkeys.h"
#include "system_controls.h"
#include "polyphonic_viewmodel.h"
#include "track_viewmodel.h"
#include "polyphonic_card.h"
#include "zero_keys.h"
/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "logger.h"
#include "linux_input.h"
#include "screenshot_service.h"
#include "editor_screen.h"
#include "base_viewmodel.h"
#include "theme.h"
#include "toast.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

#if !USE_DESKTOP
#include <chrono>
#include <thread>
#endif

#if USE_DESKTOP
#include "desktop_simulator_frame.h"
#include <SDL.h>
#endif

#if !USE_DESKTOP
#if APP_USE_DRM
#include "src/drivers/display/drm/lv_linux_drm.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif
#endif

#ifndef APP_FRAMEBUFFER_DEVICE
#define APP_FRAMEBUFFER_DEVICE "/dev/fb0"
#endif

#ifndef APP_DRM_DEVICE
#define APP_DRM_DEVICE "/dev/dri/card0"
#endif

#ifndef APP_DRM_CONNECTOR_ID
#define APP_DRM_CONNECTOR_ID -1
#endif

#ifndef APP_CONFIG_FILE
#define APP_CONFIG_FILE "zeroacid.conf"
#endif

namespace app {
namespace {

void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

class ShortcutController {
public:
    ShortcutController(viewmodel::BaseViewModel& model, screen::EditorScreen& editor,
                       ApplicationConfig& config, std::string path, const AssetManager& assets)
        : model_(model), editor_(editor), toast_(lv_layer_top()), config_(config),
          path_(std::move(path)), setup_(config), hotkeys_(config.hotkeys), poly_(model, assets.resolve("projects/arrangement-demo.zpoly").parent_path()), tracks_(model) {
        toast_.build();
        system_timer_ = lv_timer_create([](lv_timer_t* timer) {
            auto* self = static_cast<ShortcutController*>(lv_timer_get_user_data(timer));
            auto result = self->system_controls_.poll();
            if (!result.empty()) self->toast_.show(result, view::widgets::ToastTone::Success, 1200);
        }, 50, this);
        zero_keys::shortcut_label = [this](const std::string& name, const char* fallback) {
            return hotkeys_.label(name, fallback);
        };
        zero_keys::help_bindings = [this](const std::string& context) { return hotkeys_.help(context); };
        change_project();
        if (!hotkeys_.errors.empty())
            toast_.show("Invalid hotkeys: " + hotkeys_.errors, view::widgets::ToastTone::Error, 4500);
        platform::set_keyboard_listener(keyboard_listener, this);
    }

    ~ShortcutController() {
        lv_timer_delete(system_timer_);
        zero_keys::shortcut_label = {};
        zero_keys::help_bindings = {};
        platform::clear_keyboard_listener(keyboard_listener, this);
    }

    void show_audio_error() {
        toast_.show(lv_subject_get_string(model_.status_subject()), view::widgets::ToastTone::Error, 4500);
    }

    void show_recording_result() {
        if (const auto result = model_.recording_result()) {
            const auto tone = result->success ? view::widgets::ToastTone::Success : view::widgets::ToastTone::Error;
            toast_.show(result->message, tone, 3500);
        }
    }

private:
    void finish_quit() {
        if (!model_.groove_dirty()) { model_.request_quit(); return; }
        quit_confirmation_ = {[this] { model_.request_quit(); }, "Quit ZeroAcid", "Legacy scene",
                              "Unsaved scene edits will be lost"};
        editor_.set_overlay([this](IGfx& gfx) { draw_confirmation(gfx, quit_confirmation_); });
    }

    void request_quit() {
        if (tracks_.mode()) tracks_.discard_or("Quit ZeroAcid", [this] { finish_quit(); });
        else if (model_.polyphonic()) poly_.discard_or("Quit ZeroAcid", [this] { finish_quit(); });
        else finish_quit();
    }

    void change_project(bool confirmed = false) {
        if (setup_visible_) return;
        if (model_.polyphonic()) {
            if (tracks_.mode()) {
                if (!confirmed) {
                    tracks_.discard_or("Switch to Legacy", [this] { change_project(true); });
                    return;
                }
                tracks_.release_all();
            } else poly_.suspend();
            model_.activate_polyphonic(false);
            editor_.open_legacy();
            editor_.set_overlay({});
            LOG_INFO("Project mode: Legacy");
            if (model_.recovered_at_startup())
                toast_.show("Legacy scene load failed. Recovery opened", view::widgets::ToastTone::Error, 4500);
            return;
        }
        const bool retained = model_.groove_dirty();
        if (!model_.activate_polyphonic(true)) {
            model_.activate_polyphonic(false);
            editor_.open_legacy();
            toast_.show("Cannot prepare Groovebox instruments", view::widgets::ToastTone::Error, 2800);
            return;
        }
        if (!tracks_.mode()) {
            if (!compatibility_ready_) {
                poly_.suspend();
                compatibility_ready_ = true;
            }
            if (!tracks_.open(true)) poly_.resume();
        }
        LOG_INFO("Project mode: Groovebox");
        if (retained) toast_.show("Legacy edits kept for this session", view::widgets::ToastTone::Success, 1700);
        poly_help_ = false;
        restore_overlay();
    }

    void draw_confirmation(IGfx& gfx, const viewmodel::Confirmation& modal) {
        viewmodel::TrackView view;
        view.title = modal.title;
        view.rows[0] = modal.target;
        view.rows[1] = modal.detail;
        view.confirmation = true;
        screen::draw_tracks(gfx, view, model_.is_dark_mode());
    }

    void restore_overlay() {
        if (!model_.polyphonic()) { editor_.set_overlay({}); return; }
        editor_.set_overlay([this](IGfx& gfx) {
            if (tracks_.mode()) { screen::draw_tracks(gfx, tracks_.snapshot(), model_.is_dark_mode()); return; }
            if (poly_.confirming()) {
                draw_confirmation(gfx, poly_.confirmation());
                return;
            }
            const auto view = poly_.snapshot();
            const auto context = screen::polyphonic_context(view.card);
            const auto help = poly_help_ ? hotkeys_.poly_help(context, view.tracks[view.editor.track].kind == TRACK_DRUM) : std::vector<zero_keys::HelpBinding>{};
            std::string shortcuts = hotkeys_.label("polyphonic.next_card", "Alt+M") + " Cards   " +
                hotkeys_.label("polyphonic.files", "Ctrl+O") + " Files   " + hotkeys_.label("global.help", "Esc") + " Help";
            screen::draw_polyphonic(gfx, view, model_.external_status(), help, poly_help_page_, shortcuts, model_.is_dark_mode());
        });
    }

    bool app_compatibility() {
        if (compatibility_ready_) {
            poly_.resume();
            compatibility_ready_ = false;
            if (!tracks_.mode()) return true;
        }
        LabProject settings{};
        lab_project_init(&settings);
        return model_.install_polyphonic(settings);
    }

    void track_workspace(bool confirmed = false) {
        if (tracks_.mode()) {
            if (!confirmed) {
                tracks_.discard_or("Switch to v5 Groovebox", [this] { track_workspace(true); });
                return;
            }
            tracks_.release_all();
            if (!app_compatibility()) return;
        } else {
            poly_.suspend();
            compatibility_ready_ = true;
            if (!tracks_.open(true)) poly_.resume();
        }
        poly_help_ = false;
    }

    void track_key(const platform::KeyboardEvent& key, int lower) {
        if (key.shift && lower == '&') lower = '7';
        if (key.shift && lower == '*') lower = '8';
        if (key.reset) { tracks_.release_all(); return; }
        if (key.released) { if (lower) tracks_.release(lower); return; }
        if (tracks_.confirming()) {
            if (key.ctrl || key.alt || key.meta) return;
            if (key.key == LV_KEY_ESC && !key.repeat) tracks_.confirm_key("esc");
            else if (key.key == LV_KEY_ENTER && !key.repeat) tracks_.confirm_key("enter");
            else if (lower == 'f' || lower == 'g' || lower == '7' || lower == '8') {
                const char value = lower;
                if (!key.repeat || lower == '7' || lower == '8') tracks_.confirm_key(std::string_view(&value, 1));
            }
            return;
        }
        if (key.key == platform::kKeyClose || hotkeys_.matches("global.quit", key)) {
            if (!key.repeat) request_quit();
            return;
        }
        if (tracks_.naming()) {
            if (key.ctrl && !key.alt && !key.meta && !key.shift && !key.repeat) {
                if (lower == 'c') {
                    const auto& text = tracks_.copy_text();
#if USE_DESKTOP
                    SDL_SetClipboardText(text.c_str());
#else
                    (void)text;
#endif
                }
                if (lower == 'v') {
#if USE_DESKTOP
                    char* text = SDL_GetClipboardText();
                    tracks_.paste_text(text ? text : "");
                    SDL_free(text);
#else
                    tracks_.paste_text();
#endif
                }
                return;
            }
            if (!key.ctrl && !key.alt && !key.meta) tracks_.name_key(key.key == LV_KEY_ESC ? 27 :
                key.key == LV_KEY_ENTER ? '\n' : key.key == LV_KEY_BACKSPACE ? '\b' : (key.key == LV_KEY_NEXT || key.key == '\t') ? '\t' : key.key);
            return;
        }
        if (hotkeys_.matches("global.track_workspace", key)) { if (!key.repeat) track_workspace(); return; }
        if (hotkeys_.matches("global.polyphonic", key)) { if (!key.repeat) change_project(); return; }
        if (!key.repeat && (hotkeys_.matches("global.help", key) || key.key == platform::kKeyHelp)) {
            tracks_.action("help");
            return;
        }
        if (key.key == platform::kKeyPrintScreen && !key.repeat) { platform::screenshot::capture_active_screen(); return; }
        if (hotkeys_.matches("global.record", key) && !key.repeat) {
            if (model_.recording_active()) model_.stop_recording();
            else if (model_.is_playing()) model_.start_recording();
            else if (!model_.capture_song())
                toast_.show("Select Song mode or start playback", view::widgets::ToastTone::Warning, 1800);
            return;
        }
        const auto pattern_action = tracks_.pattern_page() ? hotkeys_.poly_action("track_patterns", key) : std::string_view{};
        const auto action = hotkeys_.poly_action("tracks", key);
        if (pattern_action == "quantize" || pattern_action == "clear" || pattern_action == "clear_notes" ||
            pattern_action == "clear_automation" || pattern_action == "double" || pattern_action == "halve" ||
            pattern_action == "capture_mode") {
            if (!key.repeat) tracks_.action(pattern_action);
        }
        else if (action == "undo" || action == "redo" || action == "copy" || action == "paste" ||
                 action == "capture_mode") { if (!key.repeat) tracks_.action(action, action == "capture_mode"); }
        else if (action == "swing_down" || action == "swing_up") tracks_.action(action);
        else if (action == "previous_card") tracks_.action("up_page");
        else if (action == "next_card") tracks_.action("down_page");
        else if (action == "track_previous") tracks_.action("prev_track");
        else if (action == "track_next") tracks_.action("next_track");
        else if (action == "track_bank_previous") tracks_.action("prev_bank");
        else if (action == "track_bank_next") tracks_.action("next_bank");
        else if (action == "files") tracks_.action("files");
        else if (action == "automation") tracks_.action("automation");
        else if (action == "edit") tracks_.action("sequencer");
        else if (action == "arrangement") tracks_.action("song");
        else if (action == "instrument") tracks_.action("instrument");
        else if (hotkeys_.matches("tracks.mixer", key)) tracks_.action("mixer");
        else if (action == "patterns") tracks_.action("patterns");
        else if (action == "write_automation" || action == "resume_automation") tracks_.action(action);
        else if (action == "controls" || action == "audition_at") tracks_.action(action);
        else if (hotkeys_.matches("global.play", key)) { if (!key.repeat) tracks_.action("play"); }
        else if (hotkeys_.matches("global.save", key)) { if (!key.repeat) tracks_.action("save"); }
        else if (key.ctrl && lower == 'g') { if (!key.repeat) tracks_.action("mute"); }
        else if (key.ctrl && lower == 'h') { if (!key.repeat) tracks_.action("solo"); }
        else if (key.ctrl && (lower == '-' || lower == '=' || lower == '+')) tracks_.action(lower == '-' ? "tempo_down" : "tempo_up", key.shift);
        else if (key.key == platform::kKeyPageUp || (key.alt && lower == 'a')) tracks_.action("jump_back");
        else if (key.key == platform::kKeyPageDown || (key.alt && lower == 'd')) tracks_.action("jump_forward");
        else if (key.alt && lower == 'f') tracks_.action("rotate_forward");
        else if (key.alt && lower == 'v') tracks_.action("rotate_back");
        else if (!key.ctrl && !key.alt && !key.meta) {
            if (key.key == LV_KEY_ENTER) { if (!key.repeat) tracks_.action("enter", key.shift); }
            else if (key.key == LV_KEY_BACKSPACE || key.key == LV_KEY_DEL) { if (!key.repeat) tracks_.action("backspace"); }
            else if (lower) {
                constexpr std::string_view chromatic = "zxcvbnmqwertyuiop";
                // Track view resolves card commands before audition input.
                if (!key.repeat && tracks_.accepts_note(lower) && chromatic.find(lower) != chromatic.npos)
                    tracks_.note(lower, chromatic.find(lower));
                else if (!key.repeat || lower == 'a' || lower == 'd' || lower == '7' || lower == '8') {
                    const char value = lower;
                    tracks_.action(std::string_view(&value, 1), key.shift);
                }
            }
        }
    }

    void poly_key(const platform::KeyboardEvent& key, int lower) {
        if (tracks_.mode()) { track_key(key, lower); return; }
        if (poly_.confirming() && !key.released && !key.reset) {
            if (!key.ctrl && !key.alt && !key.meta && !key.repeat) {
                if (key.key == LV_KEY_ESC) poly_.confirm(false);
                else if (key.key == LV_KEY_ENTER) poly_.confirm(true);
            }
            return;
        }
        if (!key.repeat && !key.released && !key.reset && !poly_.naming() &&
            hotkeys_.matches("global.track_workspace", key)) { track_workspace(); return; }
        if (key.reset) { poly_.release_all(); return; }
        if (key.released) { if (lower) poly_.release(lower); return; }
        if (key.repeat) return;
        if (key.key == platform::kKeyClose || hotkeys_.matches("global.quit", key)) {
            request_quit();
            return;
        }
        if (hotkeys_.matches("global.polyphonic", key)) { change_project(); return; }
        if (key.key == platform::kKeyPrintScreen) { platform::screenshot::capture_active_screen(); return; }
        if (poly_.naming()) {
            if (key.key == LV_KEY_UP || key.key == LV_KEY_DOWN) {
                poly_.browse_projects(key.key == LV_KEY_DOWN ? 1 : -1);
                return;
            }
            char value = key.key == LV_KEY_ESC ? '\x1b' : key.key == LV_KEY_ENTER ? '\n' :
                         key.key == LV_KEY_BACKSPACE ? '\b' : lower;
            if (!key.ctrl && !key.alt && !key.meta) poly_.name_key(value);
            return;
        }
        if (hotkeys_.matches("global.help", key) || key.key == platform::kKeyHelp) {
            poly_help_ = !poly_help_;
            poly_help_page_ = 0;
            return;
        }
        const auto context = screen::polyphonic_context(poly_.card());
        const auto action = hotkeys_.poly_action(context, key);
        if (poly_help_) {
            if (action == "decrease" && poly_help_page_) --poly_help_page_;
            if (action == "increase" && poly_help_page_ < 12) ++poly_help_page_;
            return;
        }
        if (action == "track_workspace") { track_workspace(); return; }
        if (action == "legacy") { change_project(); return; }
        if (hotkeys_.matches("global.record", key)) {
            if (model_.recording_active()) model_.stop_recording();
            else if (!model_.is_playing()) {
                if (!model_.capture_song())
                    toast_.show("Select a song or start Pattern playback", view::widgets::ToastTone::Warning, 2200);
            }
            else if (!model_.start_recording())
                toast_.show("Recording unavailable", view::widgets::ToastTone::Warning, 2200);
        } else if (hotkeys_.matches("global.play", key)) poly_.action("play");
        else if (hotkeys_.matches("global.save", key)) poly_.action("save");
        else if (!action.empty()) poly_.action(action);
        else if (!key.ctrl && !key.meta && !key.alt && lower) {
            constexpr std::string_view chromatic = "zxcvbnmqwertyuiop";
            const auto offset = chromatic.find(lower);
            if (offset != chromatic.npos) poly_.note(lower, offset);
        }
    }

    void handle_key(platform::KeyboardEvent key) {
        // Reserved physical keys and configurable alternatives precede every modal route.
        const char* names[] = {"global.system_mute", "global.system_volume_down", "global.system_volume_up",
                               "global.system_brightness_down", "global.system_brightness_up"};
        const uint32_t codes[] = {platform::kKeyMute, platform::kKeyVolumeDown, platform::kKeyVolumeUp,
                                  platform::kKeyBrightnessDown, platform::kKeyBrightnessUp};
        for (unsigned i = 0; i < 5; ++i) {
            if (key.key != codes[i] && !hotkeys_.matches(names[i], key)) continue;
            if (!key.released && !key.reset && !(i == 0 && key.repeat))
                system_controls_.request(static_cast<platform::SystemAction>(i));
            return;
        }
        if (quit_confirmation_) {
            if (!key.released && !key.reset && !key.repeat && !key.ctrl && !key.alt && !key.meta) {
                if (key.key == LV_KEY_ENTER) quit_confirmation_.finish(true);
                if (key.key == LV_KEY_ESC) {
                    quit_confirmation_.finish(false);
                    restore_overlay();
                }
            }
            return;
        }
        const auto original = key.key < 128 ? std::tolower(static_cast<unsigned char>(key.key)) : 0;
        if (!key.repeat && !key.released && !key.reset && hotkeys_.matches("global.setup", key) &&
            (setup_visible_ || (model_.polyphonic() ? (tracks_.mode() ? !tracks_.naming() && !tracks_.confirming() : !poly_.naming() && !poly_.confirming()) : editor_.hotkey_context() != "dialog"))) {
            setup_visible_ = !setup_visible_;
            if (setup_visible_) {
                setup_.open(model_.polyphonic());
                if (tracks_.mode()) tracks_.release_all();
                else if (model_.polyphonic()) poly_.release_all();
                editor_.set_overlay([this](IGfx& gfx) {
                    bool cr78 = false, sixw6 = false;
                    if (!model_.polyphonic()) model_.with_engine([&](MiniAcid& engine) {
                        cr78 = engine.isCR78();
                        sixw6 = engine.is6W6();
                    });
                    setup_.draw(gfx, model_.external_status(), model_.external_audio_connected(), cr78, sixw6);
                });
            } else {
                setup_.cancel();
                restore_overlay();
            }
            return;
        }
        if (!setup_visible_ && model_.polyphonic()) { poly_key(key, original); return; }
        if (key.released || key.reset) return;
        if (key.key == platform::kKeyClose) { request_quit(); return; }
        if (!setup_visible_ && editor_.hotkey_context() != "dialog" &&
            hotkeys_.matches("global.polyphonic", key)) {
            if (!key.repeat) change_project();
            return;
        }
        if (!hotkeys_.resolve(setup_visible_ ? "setup" : editor_.hotkey_context(), key)) return;
        const auto lower = key.key < 128 ? std::tolower(static_cast<unsigned char>(key.key)) : 0;
        if ((key.ctrl || key.meta) && lower == 'q') {
            if (!key.repeat) request_quit();
            return;
        }
        if (!setup_visible_ && (key.ctrl || key.meta) && lower == 'r') {
            if (key.repeat) return;
            if (model_.recording_active()) {
                model_.stop_recording();
            } else if (!model_.with_engine([](MiniAcid& engine) { return engine.isPlaying(); })) {
                toast_.show("Press Space to play before recording", view::widgets::ToastTone::Warning, 2200);
            } else if (!model_.start_recording()) {
                toast_.show("Recording unavailable. Wait for the previous take", view::widgets::ToastTone::Warning, 3000);
            }
            return;
        }
        if (key.key == platform::kKeyPrintScreen) {
            if (!key.repeat) {
                const auto result = platform::screenshot::capture_active_screen();
                toast_.show(result.success ? "Saved to " + result.path : "Screenshot failed: " + result.error,
                            result.success ? view::widgets::ToastTone::Success : view::widgets::ToastTone::Error,
                            4500);
            }
            return;
        }

        UIEvent event{};
        event.event_type = MINIACID_KEY_DOWN;
        event.shift = key.shift;
        event.ctrl = key.ctrl;
        event.alt = key.alt;
        event.meta = key.meta;
        event.repeat = key.repeat;
        switch (key.key) {
            case LV_KEY_LEFT: event.scancode = MINIACID_LEFT; break;
            case LV_KEY_RIGHT: event.scancode = MINIACID_RIGHT; break;
            case LV_KEY_UP: event.scancode = MINIACID_UP; break;
            case LV_KEY_DOWN: event.scancode = MINIACID_DOWN; break;
            case LV_KEY_ESC:
            case platform::kKeyHelp: event.scancode = MINIACID_ESCAPE; break;
            case platform::kKeyPageUp: event.key = '['; break;
            case platform::kKeyPageDown: event.key = ']'; break;
            case LV_KEY_ENTER: event.key = '\n'; break;
            case LV_KEY_PREV: event.shift = true; [[fallthrough]];
            case LV_KEY_NEXT: event.key = '\t'; break;
            case LV_KEY_DEL:
            case LV_KEY_BACKSPACE: event.key = '\b'; break;
            default:
                if (key.key >= 32 && key.key < 127) event.key = static_cast<char>(key.key);
                break;
        }

        if (!event.key && event.scancode == MINIACID_NO_SCANCODE) return;
        if (setup_visible_) {
            const auto result = setup_.handle(event, model_.external_status());
            if (result == ExternalSetup::Result::Close) {
                setup_visible_ = false;
                setup_.cancel();
                restore_overlay();
            } else if (result == ExternalSetup::Result::Save) {
                std::string error;
                if (save_application_config(path_, config_, error)) {
                    setup_.saved();
                    model_.configure_external(config_.external);
                    toast_.show("Setup saved", view::widgets::ToastTone::Success, 1200);
                } else toast_.show(error, view::widgets::ToastTone::Error, 3200);
            }
            return;
        }
        editor_.handle_event(event);
        using Flush = model::SceneSession::Flush;
        switch (model_.flush_scenes()) {
            case Flush::Saved:
                toast_.show("Scene saved", view::widgets::ToastTone::Success, 1400);
                break;
            case Flush::Failed:
                toast_.show("Save failed. Check data folder", view::widgets::ToastTone::Error, 4500);
                break;
            default:
                break;
        }
    }

    static void keyboard_listener(const platform::KeyboardEvent& key, void* user_data) {
        static_cast<ShortcutController*>(user_data)->handle_key(key);
    }

    viewmodel::BaseViewModel& model_;
    screen::EditorScreen& editor_;
    view::widgets::Toast toast_;
    ApplicationConfig& config_;
    std::string path_;
    ExternalSetup setup_;
    Hotkeys hotkeys_;
    viewmodel::PolyphonicViewModel poly_;
    viewmodel::TrackViewModel tracks_;
    bool compatibility_ready_ = false;
    bool poly_help_ = false;
    viewmodel::Confirmation quit_confirmation_;
    unsigned poly_help_page_ = 0;
    bool setup_visible_ = false;
    platform::SystemControls system_controls_;
    lv_timer_t* system_timer_ = nullptr;
};

#if !USE_DESKTOP
lv_display_t* init_device_display() {
#if APP_USE_DRM
    auto* display = lv_linux_drm_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_drm_set_file(display, APP_DRM_DEVICE, APP_DRM_CONNECTOR_ID) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#else
    auto* display = lv_linux_fbdev_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_fbdev_set_file(display, APP_FRAMEBUFFER_DEVICE) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#endif
}
#endif

} // namespace

int Application::run(bool reference_size) {
    logger::Logger::init();
    logger::Logger::set_tag("zeroacid");

    lv_init();
#if !USE_DESKTOP
    lv_delay_set_cb([](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
#endif

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    viewmodel::BaseViewModel view_model;
    ApplicationConfig config;
    std::string config_error;
    load_application_config(APP_CONFIG_FILE, config, config_error);
    const auto config_path = user_config_path(APP_CONFIG_FILE, config_error);
    if (!config_path.empty()) load_application_config(config_path, config, config_error);
    if (!config_error.empty()) LOG_WARN("Config settings: {}", config_error);
    view_model.set_dark_mode(config.dark_mode);
    view_model.configure_external(config.external);

#if USE_DESKTOP
    DesktopSimulatorFrame simulator_frame(assets);
    auto* display = simulator_frame.display();
#else
    auto* display = init_device_display();
#endif
    if (!display) {
        LOG_ERROR("failed to initialize display");
        return 1;
    }

    auto* standard_font = assets.load_standard_font(14);
    view::apply_lvgl_theme(display,
                           view_model.is_dark_mode(),
                           standard_font ? standard_font : LV_FONT_DEFAULT);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.dark_mode_subject());
#endif

    screen::EditorScreen editor(view_model, assets, reference_size);
    lv_screen_load(editor.root());
    ShortcutController shortcuts(view_model, editor, config, config_path, assets);

    auto previous_playback = platform::PlaybackState::Stopped;
    bool running = true;
    auto* quit_observer = lv_subject_add_observer(view_model.quit_requested_subject(),
                                                  quit_requested_observer,
                                                  &running);

    LOG_INFO("LVGL app started at {}x{}", lv_display_get_horizontal_resolution(display),
             lv_display_get_vertical_resolution(display));
    while (running
#if USE_DESKTOP
           && simulator_frame.process_events()
#endif
    ) {
        const auto playback = view_model.refresh_playback_status();
        if (playback == platform::PlaybackState::Error && playback != previous_playback) {
            shortcuts.show_audio_error();
        }
        previous_playback = playback;
        shortcuts.show_recording_result();
        lv_timer_handler();
        lv_delay_ms(5);
    }

    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }

    view_model.shutdown_audio();
    return 0;
}

} // namespace app
