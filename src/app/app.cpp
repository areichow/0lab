#include "system_controls.h"
#include "input_router.h"
#include "track_viewmodel.h"
#include "track_canvas.h"
/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "device_status.h"
#include "logger.h"
#include "linux_input.h"
#include "screenshot_service.h"
#include "editor_screen.h"
#include "splash_canvas.h"
#include "user_migration.h"
#include "base_viewmodel.h"
#include "theme.h"
#include "toast.h"

#include <array>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <string_view>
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
#define APP_CONFIG_FILE "0lab.conf"
#endif

namespace app {
namespace {

void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

std::optional<platform::KeyboardEvent> system_alias(std::string text) {
    platform::KeyboardEvent chord{};
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string_view key(text);
    for (size_t end = key.find('+'); end != key.npos; end = key.find('+')) {
        const auto modifier = key.substr(0, end);
        if (modifier == "ctrl" && !chord.ctrl) chord.ctrl = true;
        else if (modifier == "alt" && !chord.alt) chord.alt = true;
        else if (modifier == "shift" && !chord.shift) chord.shift = true;
        else if (modifier == "meta" && !chord.meta) chord.meta = true;
        else return {};
        key.remove_prefix(end + 1);
    }
    if (key.size() == 1 && key[0] >= 33 && key[0] <= 126) chord.key = key[0];
    else if (key == "space") chord.key = ' ';
    else if (key == "esc") chord.key = LV_KEY_ESC;
    else if (key == "backspace") chord.key = LV_KEY_BACKSPACE;
    else if (key == "enter") chord.key = LV_KEY_ENTER;
    else if (key == "up") chord.key = LV_KEY_UP;
    else if (key == "down") chord.key = LV_KEY_DOWN;
    else if (key == "left") chord.key = LV_KEY_LEFT;
    else if (key == "right") chord.key = LV_KEY_RIGHT;
    else return {};
    // Panic remains reserved even if a configuration tries to rebind it.
    if (chord.ctrl && chord.key == LV_KEY_ESC) return {};
    return chord;
}

class TrackController {
public:
    TrackController(viewmodel::BaseViewModel& model, screen::EditorScreen& editor,
                    lv_display_t* display, const ApplicationConfig& config, const AssetManager& assets)
        : model_(model), editor_(editor), display_(display), tracks_(model),
          toast_(lv_layer_top(), model.theme_subject()),
          router_([this](InputCommand command) { dispatch(command); }) {
        tracks_.set_file_templates(assets.resolve("projects/templates"));
        tracks_.set_dx7_factory(assets.resolve("patches/dx7"));
        tracks_.set_help_file(assets.resolve("help.md"));
        toast_.build();
        theme_redraw_observer_ = lv_subject_add_observer(
            model_.theme_subject(),
            [](lv_observer_t* observer, lv_subject_t*) {
                auto* self = static_cast<TrackController*>(lv_observer_get_user_data(observer));
                if (!self) return;
                self->editor_.render_now();
                if (self->display_) lv_refr_now(self->display_);
            },
            this);
        constexpr const char* names[] = {"global.system_mute", "global.system_volume_down",
            "global.system_volume_up", "global.system_brightness_down", "global.system_brightness_up"};
        for (size_t i = 0; i < aliases_.size(); ++i) {
            const auto found = config.hotkeys.find(names[i]);
            if (found != config.hotkeys.end()) aliases_[i] = system_alias(found->second);
        }
    }

    bool start(const std::function<void(const std::string&, float)>& progress = {}) {
        if (progress) progress("Starting audio engine...", 0.60f);
        if (!model_.activate_polyphonic(true)) return false;
        if (progress) progress("Opening workspace...", 0.78f);
        if (!tracks_.open(true, progress)) return false;
        if (progress) progress("Ready", 1.0f);
        editor_.set_overlay([this](IGfx& gfx) {
            auto view = tracks_.snapshot();
            view.go = router_.go_active();
            view.go_buffer = router_.go_buffer();
            if (view.go) view.go_destination = router_.go_destination();
            view.global_places = router_.global_places();
            view.go_places = router_.go_places();
            view.alt = router_.alt_mode();
            view.shift = router_.shift_active();
            view.mute_bank = router_.mute_bank();
            view.kit_macros = router_.kit_macros();
            view.pattern_queue = router_.pattern_queue();
            screen::draw_tracks(gfx, view, model_.theme_colors());
        });
        tracks_.set_progress_presenter([this](const std::string&, float) {
            editor_.render_now();
            if (display_) lv_refr_now(display_);
        });
        timer_ = lv_timer_create([](lv_timer_t* timer) {
            auto& self = *static_cast<TrackController*>(lv_timer_get_user_data(timer));
            const auto ds = self.device_monitor_.snapshot();
            if (self.battery_alert_.update(ds)) {
                self.toast_.show("LOW BATTERY " + std::to_string(ds.battery_percent) + "%",
                                 view::widgets::ToastTone::Error, 4000);
            }
            self.tracks_.set_device_status(ds, self.battery_alert_.low_active);
            self.tracks_.set_shift_active(self.router_.shift_active());
            self.tracks_.refresh();
            self.router_.sync_scope(self.tracks_.scope());
            self.router_.tick(lv_tick_get(), self.tracks_.input_context());
            const auto result = self.system_controls_.poll();
            if (!result.empty()) self.toast_.show(result, view::widgets::ToastTone::Success, 1200);
        }, 20, this);
        platform::set_keyboard_listener(keyboard_listener, this);
        LOG_INFO("0lab boot: SEQ [Q]");
        return true;
    }

    ~TrackController() {
        platform::clear_keyboard_listener(keyboard_listener, this);
        if (theme_redraw_observer_) lv_observer_remove(theme_redraw_observer_);
        if (timer_) lv_timer_delete(timer_);
        editor_.set_overlay({});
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
    void dispatch(InputCommand command) {
        if (command.action == InputAction::System) {
            if (command.value >= int(platform::kKeyMute) && command.value <= int(platform::kKeyBrightnessUp)) {
                system_controls_.request(static_cast<platform::SystemAction>(command.value - platform::kKeyMute));
                return;
            }
            if (command.value == int(platform::kKeyPrintScreen)) {
                platform::screenshot::capture_active_screen();
                return;
            }
        }
        if (command.action == InputAction::Text && command.argument) {
            if (command.value == 'c') {
                const auto& text = tracks_.copy_text();
#if USE_DESKTOP
                SDL_SetClipboardText(text.c_str());
#else
                (void)text;
#endif
            } else if (command.value == 'v') {
#if USE_DESKTOP
                char* text = SDL_GetClipboardText();
                if (text && *text) tracks_.paste_text(text);
                SDL_free(text);
#else
                tracks_.paste_text();
#endif
            }
            return;
        }
        tracks_.input(command);
        router_.sync_scope(tracks_.scope());
        if (auto notice = tracks_.take_setup_notice()) {
            using Notice = viewmodel::TrackViewModel::SetupNotice;
            using Tone = view::widgets::ToastTone;
            const auto tone = notice->tone == Notice::Error ? Tone::Error :
                              notice->tone == Notice::Warning ? Tone::Warning : Tone::Success;
            toast_.show(notice->text, tone, 1500);
        }
    }

    static void keyboard_listener(const platform::KeyboardEvent& key, void* user_data) {
        auto& self = *static_cast<TrackController*>(user_data);
        // Reserved keys are dispatched unchanged; only configured system aliases are normalized here.
        auto input = key;
        if (!key.reset && key.mod_key == platform::ModKey::None && key.key < platform::kSpecialKeyBase) {
            const auto lower = key.key < 128 ? uint32_t(std::tolower(static_cast<unsigned char>(key.key))) : key.key;
            for (size_t i = 0; i < self.aliases_.size(); ++i) {
                const auto& alias = self.aliases_[i];
                if (alias && lower == alias->key && key.ctrl == alias->ctrl && key.alt == alias->alt &&
                    key.shift == alias->shift && key.meta == alias->meta) {
                    input.key = platform::kKeyMute + i;
                    break;
                }
            }
        }
        self.router_.sync_scope(self.tracks_.scope());
        self.router_.route(input, self.tracks_.input_context());
        self.tracks_.set_shift_active(self.router_.shift_active());
    }

    viewmodel::BaseViewModel& model_;
    screen::EditorScreen& editor_;
    lv_display_t* display_ = nullptr;
    viewmodel::TrackViewModel tracks_;
    view::widgets::Toast toast_;
    InputRouter router_;
    std::array<std::optional<platform::KeyboardEvent>, 5> aliases_{};
    platform::SystemControls system_controls_;
    platform::DeviceStatusMonitor device_monitor_{6000};
    platform::BatteryAlertState battery_alert_{};
    lv_observer_t* theme_redraw_observer_ = nullptr;
    lv_timer_t* timer_ = nullptr;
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

    return display;
#endif
}
#endif

} // namespace

int Application::run(bool reference_size) {
    logger::Logger::init();
    logger::Logger::set_tag("0lab");

    lv_init();
#if !USE_DESKTOP
    lv_delay_set_cb([](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
#endif

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    viewmodel::BaseViewModel view_model;
    const auto mig_paths = resolve_migration_paths();
    {
        // Peek existing user preference before migration so the splash uses the resolved palette.
        std::filesystem::path peek_conf;
        std::error_code ec;
        const std::array<std::filesystem::path, 4> candidates = {
            mig_paths.home / ".0lab.conf",
            mig_paths.home / ".zeroacid.conf",
            mig_paths.xdg_config_home.empty() ? std::filesystem::path{} : mig_paths.xdg_config_home / "zeroacid" / "zeroacid.conf",
            mig_paths.xdg_config_home.empty() ? std::filesystem::path{} : mig_paths.xdg_config_home / "0lab" / "0lab.conf",
        };
        for (const auto& candidate : candidates) {
            if (!candidate.empty() && std::filesystem::exists(candidate, ec) && !ec) {
                peek_conf = candidate;
                break;
            }
            ec.clear();
        }
        ApplicationConfig peek_config;
        std::string peek_error;
        load_application_config(APP_CONFIG_FILE, peek_config, peek_error);
        if (!peek_conf.empty()) {
            load_application_config(peek_conf.string(), peek_config, peek_error);
        }
        const auto peek_theme = resolve_theme_config(peek_config.theme, APP_CONFIG_FILE, peek_conf.string());
        view_model.apply_resolved_theme(peek_theme.requested, peek_theme.colors,
                                        peek_theme.fallback, peek_theme.fallback_reason);
    }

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
    const lv_font_t* theme_font = standard_font ? standard_font : LV_FONT_DEFAULT;
    view::apply_lvgl_theme(display, view_model.theme_colors(), theme_font);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.theme_subject());
#endif

    screen::EditorScreen editor(view_model, assets, reference_size);
    lv_screen_load(editor.root());

    struct ThemeRefreshContext {
        lv_display_t* display;
        screen::EditorScreen* editor;
        viewmodel::BaseViewModel* view_model;
        const lv_font_t* font;
    } theme_refresh_ctx{display, &editor, &view_model, theme_font};
    auto* theme_refresh_observer = lv_subject_add_observer(
        view_model.theme_subject(),
        [](lv_observer_t* observer, lv_subject_t*) {
            auto* ctx = static_cast<ThemeRefreshContext*>(lv_observer_get_user_data(observer));
            if (!ctx || !ctx->display || !ctx->view_model) return;
            view::apply_lvgl_theme(ctx->display, ctx->view_model->theme_colors(), ctx->font);
            if (ctx->editor) {
                ctx->editor->render_now();
                if (ctx->editor->root()) lv_obj_invalidate(ctx->editor->root());
            }
            lv_refr_now(ctx->display);
        },
        &theme_refresh_ctx);

    screen::SplashState splash_state{};
    editor.set_overlay([&](IGfx& gfx) {
        screen::draw_splash(gfx, splash_state, view_model.theme_colors());
    });
    const bool capture_splash = std::getenv("OLAB_CAPTURE_SPLASH") != nullptr;
    bool captured_splash = false;
    auto update_splash = [&](const std::string& status, float progress) {
        splash_state.status = status;
        splash_state.progress = progress;
        editor.render_now();
        lv_refr_now(display);
        if (capture_splash && !captured_splash && progress >= 0.55f) {
            captured_splash = true;
            const auto result = platform::screenshot::capture_active_screen();
            if (result.success) LOG_INFO("Splash screenshot saved: {}", result.path);
            else LOG_WARN("Splash screenshot failed: {}", result.error);
        }
    };

    update_splash("Checking user data...", 0.15f);
    if (has_legacy_zeroacid_data(mig_paths)) {
        const auto report = migrate_legacy_zeroacid_data(mig_paths, [&](const std::string& status) {
            update_splash(status, 0.28f);
        });
        LOG_INFO("ZeroAcid->0lab migration: config={}, files={}, projects={}, collisions={}, preserved={}, errors={}",
                 report.migrated_config ? 1 : 0, report.migrated_files, report.renamed_projects,
                 report.collisions, report.preserved_existing, report.errors.size());
        for (const auto& err : report.errors) {
            LOG_WARN("Migration: {}", err);
        }
    }

    update_splash("Loading configuration...", 0.42f);
    ApplicationConfig config;
    std::string config_error;
    {
        std::string factory_error;
        load_application_config(APP_CONFIG_FILE, config, factory_error);
    }
    const auto config_path = user_config_path(APP_CONFIG_FILE, config_error);
    if (!config_path.empty()) load_application_config(config_path, config, config_error);
    if (!config_error.empty()) LOG_WARN("Config settings: {}", config_error);
    view_model.set_theme_resolver([config_path](model::ThemeSelection requested,
                                                model::ThemeColors& colors,
                                                bool& fallback,
                                                std::string& reason) {
        const auto resolved = resolve_theme_config(requested, APP_CONFIG_FILE, config_path);
        colors = resolved.colors;
        fallback = resolved.fallback;
        reason = resolved.fallback_reason;
        if (fallback) LOG_WARN("Theme fallback to Default: {}", reason);
    });
    {
        const auto resolved = resolve_theme_config(config.theme, APP_CONFIG_FILE, config_path);
        if (resolved.fallback) LOG_WARN("Theme fallback to Default: {}", resolved.fallback_reason);
        view_model.apply_resolved_theme(resolved.requested, resolved.colors,
                                        resolved.fallback, resolved.fallback_reason);
    }
    view_model.configure_external(config.external);
    view_model.set_config_context(config.theme, config.external,
        [config_path, hotkeys = config.hotkeys](model::ThemeSelection theme,
                                                const model::ExternalSettings& ext,
                                                std::string& err) {
            ApplicationConfig next;
            next.theme = theme;
            next.external = ext;
            next.hotkeys = hotkeys;
            return save_application_config(config_path, next, err);
        });

    TrackController controller(view_model, editor, display, config, assets);
    if (!controller.start(update_splash)) {
        LOG_ERROR("failed to initialize the v2 track workspace");
        view_model.shutdown_audio();
        return 1;
    }
    instrument::start_lv2_background_warmup();

#if USE_DESKTOP
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_KEYDOWN, SDL_TEXTINPUT);
#else
    platform::init_key_input(display);
#endif
    editor.render_now();
    lv_refr_now(display);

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
            controller.show_audio_error();
        }
        previous_playback = playback;
        controller.show_recording_result();
        lv_timer_handler();
        lv_delay_ms(5);
    }

    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }
    if (theme_refresh_observer) {
        lv_observer_remove(theme_refresh_observer);
    }

    instrument::stop_lv2_background_warmup();
    view_model.shutdown_audio();
    return 0;
}

} // namespace app
