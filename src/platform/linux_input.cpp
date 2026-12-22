#include "linux_input.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#if !USE_DESKTOP
#include <bitset>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <string>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#ifndef APP_KEY_INPUT_DEVICE
#define APP_KEY_INPUT_DEVICE ""
#endif

namespace platform {
namespace {

std::array<lv_obj_t*, kNavKeyCount> nav_buttons{};
KeyboardListener keyboard_listener = nullptr;
void* keyboard_listener_data = nullptr;
uint32_t last_key = 0;
bool last_key_pressed = false;
bool nav_shortcut_mode = false;
uint32_t pressed_key = 0;
uint32_t press_started_at = 0;
bool long_press_sent = false;
bool pressed_key_consumed = false;
lv_timer_t* long_press_timer = nullptr;
KeyReleaseListener key_release_listener = nullptr;
void* key_release_listener_user_data = nullptr;
GlobalKeyListener global_key_listener = nullptr;
void* global_key_listener_user_data = nullptr;

constexpr uint32_t kLongPressMs = 700;

#if !USE_DESKTOP
struct EvdevKeypad {
    int fd{-1};
    lv_indev_state_t state{LV_INDEV_STATE_RELEASED};
    uint32_t key{0};
    bool router_event_pending{false};
    uint32_t router_key{0};
    bool router_pressed{false};
    std::bitset<KEY_CNT> held;
    uint16_t repeating = 0;
    uint32_t last_repeat = 0;
    bool repeat_started = false;
    bool kernel_repeat = false;
    bool cardputer = false;
    bool caps_lock = false;
    bool sync_lost = false;
};
#endif

size_t nav_key_to_index(uint32_t key) {
    if (nav_shortcut_mode) {
        switch (key) {
            case LV_KEY_ESC:
                return 4;
            case 'z':
            case 'Z':
            case LV_KEY_LEFT:
                return 1;
            case 'c':
            case 'C':
            case LV_KEY_RIGHT:
                return 3;
            default:
                return kNavKeyCount;
        }
    }

    switch (key) {
        case '4':
        case LV_KEY_ESC:
            return 0;
        case '5':
            return 1;
        case '6':
            return 2;
        case '7':
            return 3;
        case '8':
            return 4;
        default:
            return kNavKeyCount;
    }
}

void dispatch_nav_key(uint32_t key) {
    const auto index = nav_key_to_index(key);
    if (index >= nav_buttons.size()) {
        return;
    }

    auto* button = nav_buttons[index];
    if (!button || !lv_obj_is_valid(button) || !lv_obj_has_flag(button, LV_OBJ_FLAG_CLICKABLE)) {
        return;
    }

    lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
}

bool emit_global_key(uint32_t key, bool long_pressed) {
    return global_key_listener &&
           global_key_listener(key, describe_key(key), long_pressed, global_key_listener_user_data);
}

void long_press_timer_cb(lv_timer_t*) {
    if (!pressed_key || long_press_sent || lv_tick_elaps(press_started_at) < kLongPressMs) {
        return;
    }

    long_press_sent = true;
    if (emit_global_key(pressed_key, true)) {
        pressed_key_consumed = true;
    }
}

void ensure_long_press_timer() {
    if (!long_press_timer) {
        long_press_timer = lv_timer_create(long_press_timer_cb, 40, nullptr);
    }
    if (long_press_timer) {
        lv_timer_resume(long_press_timer);
        lv_timer_reset(long_press_timer);
    }
}

void route_key_state(uint32_t key, bool pressed) {
    const bool new_hold = pressed && (!last_key_pressed || pressed_key != key);
    if (new_hold) {
        pressed_key = key;
        press_started_at = lv_tick_get();
        long_press_sent = false;
        pressed_key_consumed = emit_global_key(key, false);
        ensure_long_press_timer();
        if (!pressed_key_consumed) {
            dispatch_nav_key(key);
        }
    }
    else if (!pressed && last_key_pressed && pressed_key == key) {
        if (key_release_listener) {
            key_release_listener(key, describe_key(key), key_release_listener_user_data);
        }
        pressed_key = 0;
        pressed_key_consumed = false;
        if (long_press_timer) {
            lv_timer_pause(long_press_timer);
        }
    }

    last_key = key;
    last_key_pressed = pressed;
}

void key_event_cb(lv_event_t* event) {
    LV_UNUSED(event);

    auto* indev = lv_indev_active();
    if (!indev) {
        return;
    }

#if !USE_DESKTOP
    auto* keypad = static_cast<EvdevKeypad*>(lv_indev_get_driver_data(indev));
    if (keypad) {
        // LVGL emits LV_EVENT_KEY on every poll, even when evdev had no new event.
        if (!keypad->router_event_pending) {
            return;
        }

        keypad->router_event_pending = false;
        const auto key = keypad->router_key;
        const bool pressed = keypad->router_pressed;

        route_key_state(key, pressed);
        return;
    }
#endif

    const auto key = lv_indev_get_key(indev);
    const bool pressed = lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED;

    route_key_state(key, pressed);
}

#if !USE_DESKTOP
uint32_t cardputer_symbol(uint16_t code) {
    // Vendor tca8418_keypad_m5stack_keymap.map. These codes mean something
    // different on ordinary USB keyboards.
    switch (code) {
        case 26: return '!';
        case 27: return '@';
        case 39: return '#';
        case 40: return '$';
        case 41: return '%';
        case 43: return '^';
        case 51: return '&';
        case 52: return '*';
        case 53: return '(';
        case 94: return ')';
        case 55: return '~';
        case 69: return '`';
        case 70: return '_';
        case 71: return '-';
        case 72: return '+';
        case 73: return '=';
        case 74: return '[';
        case 75: return ']';
        case 76: return '{';
        case 77: return '}';
        case 79: return ';';
        case 80: return ':';
        case 81: return '\'';
        case 82: return '"';
        case 83: return '<';
        case 85: return '>';
        case 86: return '\\';
        case 89: return '|';
        case 90: return ',';
        case 91: return '.';
        case 92: return '/';
        case 93: return '?';
        default: return 0;
    }
}

uint32_t map_evdev_key(uint16_t code, bool shift, bool caps) {
    if (code >= KEY_Q && code <= KEY_P)
        return (shift != caps ? "QWERTYUIOP" : "qwertyuiop")[code - KEY_Q];
    if (code >= KEY_A && code <= KEY_L)
        return (shift != caps ? "ASDFGHJKL" : "asdfghjkl")[code - KEY_A];
    if (code >= KEY_Z && code <= KEY_M)
        return (shift != caps ? "ZXCVBNM" : "zxcvbnm")[code - KEY_Z];
    if (code >= KEY_1 && code <= KEY_0)
        return (shift ? "!@#$%^&*()" : "1234567890")[code - KEY_1];

    switch (code) {
        case KEY_MUTE: return kKeyMute;
        case KEY_VOLUMEDOWN: return kKeyVolumeDown;
        case KEY_VOLUMEUP: return kKeyVolumeUp;
        case KEY_BRIGHTNESSDOWN: return kKeyBrightnessDown;
        case KEY_BRIGHTNESSUP: return kKeyBrightnessUp;
        case KEY_SPACE: return ' ';
        case KEY_ESC: return LV_KEY_ESC;
        case KEY_LEFT: return LV_KEY_LEFT;
        case KEY_RIGHT: return LV_KEY_RIGHT;
        case KEY_UP: return LV_KEY_UP;
        case KEY_DOWN: return LV_KEY_DOWN;
        case KEY_ENTER:
        case KEY_KPENTER: return LV_KEY_ENTER;
        case KEY_TAB: return LV_KEY_NEXT;
        case KEY_BACKSPACE: return LV_KEY_BACKSPACE;
        case KEY_DELETE: return LV_KEY_DEL;
        case KEY_HOME: return kKeyHome;
        case KEY_END: return kKeyEnd;
        case KEY_PAGEUP: return kKeyPageUp;
        case KEY_PAGEDOWN: return kKeyPageDown;
        case KEY_SYSRQ: return kKeyPrintScreen;
        case KEY_HELP:
        case KEY_F1: return kKeyHelp;
        case KEY_MINUS: return shift ? '_' : '-';
        case KEY_EQUAL: return shift ? '+' : '=';
        case KEY_GRAVE: return shift ? '~' : '`';
        case KEY_LEFTBRACE: return shift ? '{' : '[';
        case KEY_RIGHTBRACE: return shift ? '}' : ']';
        case KEY_SEMICOLON: return shift ? ':' : ';';
        case KEY_APOSTROPHE: return shift ? '"' : '\'';
        case KEY_BACKSLASH: return shift ? '|' : '\\';
        case KEY_COMMA: return shift ? '<' : ',';
        case KEY_DOT: return shift ? '>' : '.';
        case KEY_SLASH: return shift ? '?' : '/';
        default: return 0;
    }
}

KeyboardEvent evdev_keyboard_event(const EvdevKeypad& keypad, uint16_t code, bool repeat) {
    KeyboardEvent event;
    event.timestamp_ms = lv_tick_get();
    event.physical_key = code;
    switch (code) {
        case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: event.mod_key = ModKey::Shift; break;
        case KEY_LEFTALT: case KEY_RIGHTALT: event.mod_key = ModKey::Alt; break;
        case KEY_LEFTCTRL: case KEY_RIGHTCTRL: event.mod_key = ModKey::Ctrl; break;
        case KEY_FN: event.mod_key = ModKey::Fn; break;
        case 383: if (keypad.cardputer) event.mod_key = ModKey::Sym; break;
        default: break;
    }
    event.shift = keypad.held[KEY_LEFTSHIFT] || keypad.held[KEY_RIGHTSHIFT];
    event.ctrl = keypad.held[KEY_LEFTCTRL] || keypad.held[KEY_RIGHTCTRL];
    event.alt = keypad.held[KEY_LEFTALT] || keypad.held[KEY_RIGHTALT];
    event.meta = keypad.held[KEY_LEFTMETA] || keypad.held[KEY_RIGHTMETA];
    event.repeat = repeat;
    if (keypad.cardputer) event.key = cardputer_symbol(code);
    if (!event.key) event.key = map_evdev_key(code, event.shift, keypad.caps_lock);
    return event;
}

bool has_nav_keys(int fd) {
    unsigned long key_bits[(KEY_MAX / (sizeof(unsigned long) * 8)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(key_bits)), key_bits) < 0) {
        return false;
    }

    auto has_key = [&](int code) {
        const auto bits_per_word = static_cast<int>(sizeof(unsigned long) * 8);
        return (key_bits[code / bits_per_word] & (1UL << (code % bits_per_word))) != 0;
    };

    return has_key(KEY_ESC) || has_key(KEY_LEFT) || has_key(KEY_RIGHT) || has_key(KEY_Z) ||
           has_key(KEY_C) || has_key(KEY_4) || has_key(KEY_5) || has_key(KEY_6) ||
           has_key(KEY_7) || has_key(KEY_8) || has_key(KEY_SYSRQ) || has_key(KEY_HELP);
}

void evdev_read_cb(lv_indev_t* indev, lv_indev_data_t* data) {
    auto* keypad = static_cast<EvdevKeypad*>(lv_indev_get_driver_data(indev));
    data->continue_reading = false;
    if (!keypad) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    input_event input{};
    for (int count = 0; count < 32 && read(keypad->fd, &input, sizeof(input)) == sizeof(input); ++count) {
        if (input.type == EV_SYN && input.code == SYN_DROPPED) {
            keypad->sync_lost = true;
            keypad->held.reset();
            KeyboardEvent reset{};
            reset.reset = true;
            reset.timestamp_ms = lv_tick_get();
            dispatch_keyboard(reset);
            keypad->repeating = 0;
            continue;
        }
        if (keypad->sync_lost) {
            if (input.type == EV_SYN && input.code == SYN_REPORT) keypad->sync_lost = false;
            continue;
        }
        if (input.type != EV_KEY || input.code >= KEY_CNT) continue;

        keypad->held[input.code] = input.value != 0;
        if (input.code == KEY_CAPSLOCK && input.value == 1) keypad->caps_lock = !keypad->caps_lock;
        if (input.value == 0 && input.code == keypad->repeating) keypad->repeating = 0;

        auto event = evdev_keyboard_event(*keypad, input.code, input.value == 2);
        if (event.mod_key != ModKey::None) {
            event.released = input.value == 0;
            if (input.value != 2) dispatch_keyboard(event);
            continue;
        }
        if (!event.key) continue;
        if (keyboard_listener) {
            event.released = input.value == 0;
            dispatch_keyboard(event);
            if (!keypad->kernel_repeat && input.value == 1) {
                keypad->repeating = input.code;
                keypad->last_repeat = lv_tick_get();
                keypad->repeat_started = false;
            }
            continue;
        }
        if (input.value == 2) continue;
        keypad->key = event.key;
        keypad->state = input.value ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        keypad->router_event_pending = true;
        keypad->router_key = keypad->key;
        keypad->router_pressed = keypad->state == LV_INDEV_STATE_PRESSED;
        data->continue_reading = true;
        break;
    }

    if (keyboard_listener && keypad->repeating != 0 &&
        lv_tick_elaps(keypad->last_repeat) >= (keypad->repeat_started ? 55U : 375U)) {
        dispatch_keyboard(evdev_keyboard_event(*keypad, keypad->repeating, true));
        keypad->last_repeat = lv_tick_get();
        keypad->repeat_started = true;
    }

    data->key = keypad->key;
    data->state = keypad->state;
}

void evdev_delete_cb(lv_event_t* event) {
    auto* indev = static_cast<lv_indev_t*>(lv_event_get_target(event));
    auto* keypad = static_cast<EvdevKeypad*>(lv_indev_get_driver_data(indev));
    if (!keypad) {
        return;
    }

    if (keypad->fd >= 0) {
        close(keypad->fd);
    }
    delete keypad;
}

lv_indev_t* create_keypad_from_fd(int fd) {
    // This fullscreen fbdev application owns its keyboard until indev teardown.
    // Otherwise labwc also executes media keys (double steps / double mute).
    if (ioctl(fd, EVIOCGRAB, 1) < 0) {
        LV_LOG_WARN("cannot acquire exclusive keyboard: %s", strerror(errno));
        close(fd);
        return nullptr;
    }
    auto* keypad = new EvdevKeypad;
    keypad->fd = fd;
    char name[128]{};
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0) {
        keypad->cardputer = std::strstr(name, "tca8418") != nullptr;
    }
    unsigned long event_types = 0;
    if (ioctl(fd, EVIOCGBIT(0, sizeof(event_types)), &event_types) >= 0) {
        keypad->kernel_repeat = (event_types & (1UL << EV_REP)) != 0;
    }

    auto* indev = lv_indev_create();
    if (!indev) {
        delete keypad;
        close(fd);
        return nullptr;
    }

    lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(indev, evdev_read_cb);
    lv_indev_set_driver_data(indev, keypad);
    lv_indev_add_event_cb(indev, evdev_delete_cb, LV_EVENT_DELETE, nullptr);
    attach_key_router(indev);
    return indev;
}

lv_indev_t* try_create_keypad(const char* path) {
    if (!path || path[0] == '\0') {
        return nullptr;
    }

    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        LV_LOG_WARN("failed to open input device %s: %s", path, strerror(errno));
        return nullptr;
    }

    if (!has_nav_keys(fd)) {
        close(fd);
        return nullptr;
    }

    LV_LOG_INFO("using evdev key input %s", path);
    return create_keypad_from_fd(fd);
}

void discover_keypads(lv_display_t* display) {
    const char* configured_device = APP_KEY_INPUT_DEVICE;
    if (configured_device[0] != '\0') {
        auto* indev = try_create_keypad(configured_device);
        if (indev) {
            lv_indev_set_display(indev, display);
        }
        return;
    }

    auto* dir = opendir("/dev/input");
    if (!dir) {
        LV_LOG_WARN("failed to open /dev/input: %s", strerror(errno));
        return;
    }

    while (auto* entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "event", 5) != 0) {
            continue;
        }

        std::string path = "/dev/input/";
        path += entry->d_name;
        auto* indev = try_create_keypad(path.c_str());
        if (indev) {
            lv_indev_set_display(indev, display);
        }
    }

    closedir(dir);
}
#endif

} // namespace

void set_keyboard_listener(KeyboardListener listener, void* user_data) {
    keyboard_listener = listener;
    keyboard_listener_data = user_data;
}

void clear_keyboard_listener(KeyboardListener listener, void* user_data) {
    if (keyboard_listener == listener && keyboard_listener_data == user_data) {
        keyboard_listener = nullptr;
        keyboard_listener_data = nullptr;
    }
}

bool dispatch_keyboard(const KeyboardEvent& event) {
    if ((!event.key && !event.reset && event.mod_key == ModKey::None) || !keyboard_listener) return false;
    keyboard_listener(event, keyboard_listener_data);
    return true;
}

void init_key_input(lv_display_t* display) {
#if !USE_DESKTOP
    discover_keypads(display);
#else
    LV_UNUSED(display);
#endif
}

void attach_key_router(lv_indev_t* indev) {
    if (!indev || lv_indev_get_type(indev) != LV_INDEV_TYPE_KEYPAD) {
        return;
    }

    lv_indev_add_event_cb(indev, key_event_cb, LV_EVENT_KEY, nullptr);
}

void set_nav_shortcut_mode(bool enabled) {
    nav_shortcut_mode = enabled;
}

void register_nav_button(size_t index, lv_obj_t* button) {
    if (index >= nav_buttons.size()) {
        return;
    }

    nav_buttons[index] = button;
}

void unregister_nav_button(size_t index, lv_obj_t* button) {
    if (index >= nav_buttons.size()) {
        return;
    }

    if (!button || nav_buttons[index] == button) {
        nav_buttons[index] = nullptr;
    }
}

void set_key_release_listener(KeyReleaseListener listener, void* user_data) {
    key_release_listener = listener;
    key_release_listener_user_data = user_data;
}

void clear_key_release_listener(KeyReleaseListener listener, void* user_data) {
    if (key_release_listener == listener && key_release_listener_user_data == user_data) {
        key_release_listener = nullptr;
        key_release_listener_user_data = nullptr;
    }
}

void set_global_key_listener(GlobalKeyListener listener, void* user_data) {
    global_key_listener = listener;
    global_key_listener_user_data = user_data;
}

void clear_global_key_listener(GlobalKeyListener listener, void* user_data) {
    if (global_key_listener == listener && global_key_listener_user_data == user_data) {
        global_key_listener = nullptr;
        global_key_listener_user_data = nullptr;
    }
}

const char* describe_key(uint32_t key) {
    switch (key) {
        case LV_KEY_ESC:
            return "Esc";
        case LV_KEY_LEFT:
            return "Left";
        case LV_KEY_RIGHT:
            return "Right";
        case kKeyPrintScreen:
            return "PrintScreen";
        case kKeyHelp:
            return "Help";
        default:
            break;
    }

    static char buffer[24];
    if (key >= 32 && key <= 126) {
        std::snprintf(buffer, sizeof(buffer), "%c", static_cast<char>(key));
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "Key_%u", key);
    }
    return buffer;
}

} // namespace platform
