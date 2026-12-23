// SPDX-License-Identifier: MIT
#pragma once

#include "base_viewmodel.h"
#include "canvas_gfx.h"
#include "lvgl.h"

#include <functional>
#include <memory>
#include <vector>

namespace app {
class AssetManager;
}

namespace screen {

class EditorScreen final {
public:
    EditorScreen(viewmodel::BaseViewModel& model, app::AssetManager& assets, bool reference_size);
    ~EditorScreen();

    EditorScreen(const EditorScreen&) = delete;
    EditorScreen& operator=(const EditorScreen&) = delete;

    lv_obj_t* root() const { return root_; }
    void set_overlay(std::function<void(IGfx&)> overlay) { overlay_ = std::move(overlay); }
    void render_now();

private:
    void draw();

    viewmodel::BaseViewModel& view_model_;
    lv_obj_t* root_ = nullptr;
    std::function<void(IGfx&)> overlay_;
    bool reference_size_;
    std::unique_ptr<view::CanvasGfx> gfx_;
    bool measure_draw_ = false;
    std::vector<unsigned> draws_us_;
    lv_timer_t* timer_ = nullptr;
};

} // namespace screen
