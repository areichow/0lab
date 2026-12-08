// SPDX-License-Identifier: MIT
#pragma once
#include <functional>
#include <string>
#include <utility>

namespace viewmodel {
struct Confirmation {
    std::function<void()> accept;
    std::string title, target, detail;

    explicit operator bool() const { return bool(accept); }

    void finish(bool proceed) {
        auto action = std::move(accept);
        accept = nullptr;
        if (proceed && action) action();
    }
};
}
