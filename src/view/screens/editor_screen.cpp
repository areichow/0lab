// SPDX-License-Identifier: MIT
#include "editor_screen.h"

#include "theme.h"
#include "../../platform/performance_trace.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace screen {

EditorScreen::EditorScreen(viewmodel::BaseViewModel& model, app::AssetManager& assets, bool reference_size)
    : BaseScreen(model, assets, false), reference_size_(reference_size) {
    measure_draw_ = std::getenv("ZEROACID_DRAW_TIMING") != nullptr;
    if (measure_draw_) draws_us_.reserve(4096);
    init();
}

EditorScreen::~EditorScreen() {
    if (timer_) lv_timer_delete(timer_);
    if (!draws_us_.empty()) {
        std::sort(draws_us_.begin(), draws_us_.end());
        const auto mean = std::accumulate(draws_us_.begin(), draws_us_.end(), 0.0) / draws_us_.size();
        std::fprintf(stderr, "Playing canvas draw: %zu frames, mean %.1f us, p95 %u us, max %u us\n",
                     draws_us_.size(), mean, draws_us_[(draws_us_.size() - 1) * 95 / 100], draws_us_.back());
    }
}

void EditorScreen::build_content(lv_obj_t* content) {
    const int width = reference_size_ ? 240 : view::kScreenWidth;
    const int height = reference_size_ ? 135 : view::kScreenHeight;
    gfx_ = std::make_unique<view::CanvasGfx>(content, width, height);
    timer_ = lv_timer_create([](lv_timer_t* timer) {
        static_cast<EditorScreen*>(lv_timer_get_user_data(timer))->draw();
    }, 33, this);
}

void EditorScreen::open_legacy() {
    if (editor_) return;
    editor_ = view_model().with_engine([&](MiniAcid& engine) {
        return std::make_unique<MiniAcidDisplay>(*gfx_, engine);
    });
    editor_->setRecordingIndicator([this] { return view_model().recording_active(); });
}

void EditorScreen::draw() {
#ifdef ZEROACID_PERF_TRACE
    performance_trace::Scope draw_time(performance_trace::UiDraw);
#endif
    if (overlay_) {
        overlay_(*gfx_);
        gfx_->endWrite();
        return;
    }
    if (!editor_) return;
    // Upstream pages read the engine directly, including their waveform and
    // automation pointers. Keep the entire frame on one side of a render block.
    using Clock = std::chrono::steady_clock;
    unsigned elapsed = 0;
    view_model().with_engine([&](MiniAcid& engine) {
        if (!measure_draw_ || !engine.isPlaying()) {
            editor_->update();
            return;
        }
        const auto start = Clock::now();
        editor_->update();
        elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
    });
    if (elapsed && draws_us_.size() < draws_us_.capacity()) draws_us_.push_back(elapsed);
}

std::string EditorScreen::hotkey_context() const {
    return editor_->hotkeyContext();
}

bool EditorScreen::handle_event(UIEvent event) {
    bool handled;
    model::SynthControls before{}, after{};
    const bool playing = view_model().with_engine([&](MiniAcid& engine) {
        editor_->dismissSplash();
        before = model::synth_controls(engine);
        handled = editor_->handleEvent(event);
        after = model::synth_controls(engine);
        return engine.isPlaying();
    });
    view_model().publish_controls(before, after);
    view_model().set_playing(playing);
    return handled;
}

} // namespace screen
