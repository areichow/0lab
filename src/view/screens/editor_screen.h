// SPDX-License-Identifier: MIT
#pragma once

#include "base_screen.h"
#include "canvas_gfx.h"

#include <functional>
#include <vector>

namespace screen {

class EditorScreen final : public BaseScreen {
public:
    EditorScreen(viewmodel::BaseViewModel& model, app::AssetManager& assets, bool reference_size);
    ~EditorScreen() override;

    void set_overlay(std::function<void(IGfx&)> overlay) { overlay_ = std::move(overlay); }
    void render_now();

private:
    void build_content(lv_obj_t* content) override;
    void draw();

    std::function<void(IGfx&)> overlay_;
    bool reference_size_;
    std::unique_ptr<view::CanvasGfx> gfx_;
    bool measure_draw_ = false;
    std::vector<unsigned> draws_us_;
    lv_timer_t* timer_ = nullptr;
};

} // namespace screen
