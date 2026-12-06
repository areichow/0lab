#pragma once
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace platform {
enum class SystemAction { Mute, VolumeDown, VolumeUp, BrightnessDown, BrightnessUp };
// Service I/O runs on one worker; UI only submits and polls results.
class SystemControls {
public:
    SystemControls();
    ~SystemControls();
    void request(SystemAction action);
    std::string poll();
private:
    void run();
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<SystemAction> pending_;
    std::string result_;
    bool stop_ = false;
    std::thread worker_;
};
}
