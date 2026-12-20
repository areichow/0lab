// SPDX-License-Identifier: MIT
#pragma once

namespace platform {

// Opt-in on the Zero. All operations belong on normal-priority threads.
class AudioResidency {
public:
    AudioResidency() = default;
    ~AudioResidency();
    AudioResidency(const AudioResidency&) = delete;
    AudioResidency& operator=(const AudioResidency&) = delete;

    void prepare_launch();
    void acquire(const char* label, const void* module_address);
    void reset();

private:
    const void* module_ = nullptr;
};

} // namespace platform
