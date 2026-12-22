// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace platform {

constexpr uint32_t kSpecialKeyBase = 0x200000U;
constexpr uint32_t kKeyPrintScreen = kSpecialKeyBase | 18U;
constexpr uint32_t kKeyHelp = kSpecialKeyBase | 19U;

constexpr uint32_t kKeyPageUp = kSpecialKeyBase | 20U;
constexpr uint32_t kKeyPageDown = kSpecialKeyBase | 21U;
constexpr uint32_t kKeyClose = kSpecialKeyBase | 22U;

constexpr uint32_t kKeyMute = kSpecialKeyBase | 23U;
constexpr uint32_t kKeyVolumeDown = kSpecialKeyBase | 24U;
constexpr uint32_t kKeyVolumeUp = kSpecialKeyBase | 25U;
constexpr uint32_t kKeyBrightnessDown = kSpecialKeyBase | 26U;
constexpr uint32_t kKeyBrightnessUp = kSpecialKeyBase | 27U;

// Control characters carried by the keyboard transport.
constexpr uint32_t kKeyUp = 17, kKeyDown = 18, kKeyRight = 19, kKeyLeft = 20;
constexpr uint32_t kKeyHome = 2, kKeyEnd = 3;
constexpr uint32_t kKeyEscape = 27, kKeyDelete = 127;
constexpr uint32_t kKeyBackspace = '\b', kKeyEnter = '\n', kKeyTab = '\t', kKeyBackTab = 11;

enum class ModKey : uint8_t { None, Shift, Ctrl, Alt, Sym, Fn };

struct KeyboardEvent {
    uint32_t key = 0;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool meta = false;
    bool repeat = false;
    bool released = false;
    bool reset = false;
    uint32_t timestamp_ms = 0;
    ModKey mod_key = ModKey::None;
    uint32_t physical_key = 0;
};

} // namespace platform
