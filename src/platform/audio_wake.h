// SPDX-License-Identifier: MIT
#pragma once

#if defined(__linux__) && defined(USE_DESKTOP) && !USE_DESKTOP
#include <cstdint>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

namespace platform {

class AudioWake {
public:
#if defined(__linux__) && defined(USE_DESKTOP) && !USE_DESKTOP
    AudioWake() : fd_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {}
    ~AudioWake() { if (fd_ >= 0) close(fd_); }
    AudioWake(const AudioWake&) = delete;
    AudioWake& operator=(const AudioWake&) = delete;

    bool available() const { return fd_ >= 0; }
    void signal() const {
        if (available()) {
            const uint64_t one = 1;
            (void)write(fd_, &one, sizeof(one));
        }
    }

    void wait(int timeout_ms) const {
        pollfd ready{fd_, POLLIN, 0};
        if (poll(&ready, 1, timeout_ms) > 0) {
            uint64_t pending;
            (void)read(fd_, &pending, sizeof(pending));
        }
    }

private:
    const int fd_;
#else
    bool available() const { return false; }
    void signal() const {}
    void wait(int) const {}
#endif
};

} // namespace platform
