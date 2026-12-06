#include "system_controls.h"
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>
int main(int argc, char**) {
    platform::SystemControls controls;
    using A = platform::SystemAction;
    auto actions = argc > 1 ? std::vector<A>{A::BrightnessDown, A::BrightnessUp} :
                             std::vector<A>{A::VolumeUp, A::VolumeDown, A::Mute, A::Mute};
    for (auto action : actions) {
        controls.request(action);
        bool done = false;
        for (int i = 0; i < 500; ++i) {
            auto result = controls.poll();
            if (!result.empty()) { std::cout << result << '\n'; done = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!done) return 1;
    }
}
