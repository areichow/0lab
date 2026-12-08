#pragma once

#include "lvgl.h"
#include "keyboard_event.h"

#include <cstddef>
#include <cstdint>

namespace platform {

constexpr size_t kNavKeyCount = 5;
static_assert(kKeyUp == LV_KEY_UP && kKeyDown == LV_KEY_DOWN &&
              kKeyLeft == LV_KEY_LEFT && kKeyRight == LV_KEY_RIGHT &&
              kKeyEscape == LV_KEY_ESC && kKeyDelete == LV_KEY_DEL &&
              kKeyBackspace == LV_KEY_BACKSPACE && kKeyEnter == LV_KEY_ENTER &&
              kKeyTab == LV_KEY_NEXT && kKeyBackTab == LV_KEY_PREV);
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
