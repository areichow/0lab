// SPDX-License-Identifier: MIT
#pragma once
#include "application_config.h"
#include "external_io.h"
#include "ui_core.h"
#include <array>
#include <variant>

namespace app {
class ExternalSetup {
public:
    explicit ExternalSetup(ApplicationConfig& config);
    enum class Result { Handled, Close, Save };
    Result handle(UIEvent event, const platform::ExternalStatus& status);
    void open(bool groovebox) { groovebox_ = groovebox; cursor_ = 0; }
    void saved() { saved_ = config_.external; }
    void cancel() { config_.external = saved_; editing_ = false; }
    void draw(IGfx& gfx, const platform::ExternalStatus& status, bool audio_connected, bool cr78, bool sixw6);
private:
    struct Row {
        std::string name;
        std::variant<bool*, int*, std::string*> value;
        int min = 0, max = 0;
    };
    static constexpr std::array<int, 5> shared_rows_{2, 3, 5, 6, 7};
    int row_index(int position) const { return groovebox_ ? shared_rows_[position] : position; }
    int row_count() const { return groovebox_ ? shared_rows_.size() : rows_.size(); }
    ApplicationConfig& config_;
    model::ExternalSettings saved_;
    std::string original_text_;
    std::vector<Row> rows_;
    int cursor_ = 0;
    bool editing_ = false, groovebox_ = false;
};
}
