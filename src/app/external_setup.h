// SPDX-License-Identifier: MIT
#pragma once
#include "application_config.h"
#include "external_io.h"
#include "ui_core.h"
#include <variant>

namespace app {
class ExternalSetup {
public:
    explicit ExternalSetup(ApplicationConfig& config);
    enum class Result { Handled, Close, Save };
    Result handle(UIEvent event, const platform::ExternalStatus& status);
    void saved() { saved_ = config_.external; }
    void cancel() { config_.external = saved_; editing_ = false; }
    void draw(IGfx& gfx, const platform::ExternalStatus& status, bool audio_connected, bool cr78, bool sixw6, bool groovebox);
private:
    struct Row {
        std::string name;
        std::variant<bool*, int*, std::string*> value;
        int min = 0, max = 0;
    };
    ApplicationConfig& config_;
    model::ExternalSettings saved_;
    std::string original_text_;
    std::vector<Row> rows_;
    int cursor_ = 0;
    bool editing_ = false, groovebox_ = false;
};
}
