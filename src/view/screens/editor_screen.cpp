// SPDX-License-Identifier: MIT
#include "editor_screen.h"

#include "bindings.h"
#include "theme.h"
#include "../../platform/performance_trace.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace screen {

EditorScreen::EditorScreen(viewmodel::BaseViewModel& model, app::AssetManager&, bool reference_size)
    : view_model_(model), reference_size_(reference_size) {
    measure_draw_ = std::getenv("ZEROACID_DRAW_TIMING") != nullptr;
    if (measure_draw_) draws_us_.reserve(4096);

    root_ = lv_obj_create(nullptr);
    lv_obj_remove_style_all(root_);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(root_, view::kScreenWidth, view::kScreenHeight);
    reactive::bind_theme(root_, view_model_.theme_subject(), reactive::ThemeRole::Screen);

    const int width = reference_size_ ? 240 : view::kScreenWidth;
    const int height = reference_size_ ? 135 : view::kScreenHeight;
    gfx_ = std::make_unique<view::CanvasGfx>(root_, width, height);
    timer_ = lv_timer_create([](lv_timer_t* timer) {
        static_cast<EditorScreen*>(lv_timer_get_user_data(timer))->draw();
    }, 33, this);
}

EditorScreen::~EditorScreen() {
    if (timer_) lv_timer_delete(timer_);
    if (!draws_us_.empty()) {
        std::sort(draws_us_.begin(), draws_us_.end());
        const auto mean = std::accumulate(draws_us_.begin(), draws_us_.end(), 0.0) / draws_us_.size();
        std::fprintf(stderr, "Playing canvas draw: %zu frames, mean %.1f us, p95 %u us, max %u us\n",
                     draws_us_.size(), mean, draws_us_[(draws_us_.size() - 1) * 95 / 100], draws_us_.back());
    }
    gfx_.reset();
    if (root_ && lv_obj_is_valid(root_)) {
        lv_obj_delete(root_);
    }
}

void EditorScreen::render_now() {
    draw();
}

void EditorScreen::draw() {
#ifdef ZEROACID_PERF_TRACE
    performance_trace::Scope draw_time(performance_trace::UiDraw);
#endif
    if (!overlay_) return;
    const auto start = std::chrono::steady_clock::now();
    overlay_(*gfx_);
    gfx_->endWrite();
    if (measure_draw_ && view_model_.is_playing() && draws_us_.size() < draws_us_.capacity())
        draws_us_.push_back(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start).count());
}

} // namespace screen
