#pragma once

#include "lvgl.h"

#include <cstddef>
#include <cstdint>

namespace platform {

constexpr size_t kNavKeyCount = 5;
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

struct KeyboardEvent {
    uint32_t key = 0;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool meta = false;
    bool repeat = false;
    bool released = false;
    bool reset = false;
};

using KeyboardListener = void (*)(const KeyboardEvent& event, void* user_data);

void set_keyboard_listener(KeyboardListener listener, void* user_data);
void clear_keyboard_listener(KeyboardListener listener, void* user_data);
bool dispatch_keyboard(const KeyboardEvent& event);

using KeyReleaseListener = void (*)(uint32_t key, const char* key_name, void* user_data);
using GlobalKeyListener = bool (*)(uint32_t key,
                                   const char* key_name,
                                   bool long_pressed,
                                   void* user_data);

void init_key_input(lv_display_t* display);
void attach_key_router(lv_indev_t* indev);
void set_nav_shortcut_mode(bool enabled);
void register_nav_button(size_t index, lv_obj_t* button);
void unregister_nav_button(size_t index, lv_obj_t* button);
void set_key_release_listener(KeyReleaseListener listener, void* user_data);
void clear_key_release_listener(KeyReleaseListener listener, void* user_data);
void set_global_key_listener(GlobalKeyListener listener, void* user_data);
void clear_global_key_listener(GlobalKeyListener listener, void* user_data);
const char* describe_key(uint32_t key);

} // namespace platform
