// SPDX-License-Identifier: MIT
#pragma once

#if defined(__linux__)
#include <cstdint>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

namespace platform {

class AudioWake {
public:
#if defined(__linux__)
    // Pattern is compiled independently of the platform's desktop flag.
    explicit AudioWake(bool enabled) : fd_(enabled ? eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC) : -1) {}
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

    bool wait(int timeout_ms) const {
        pollfd ready{fd_, POLLIN, 0};
        if (poll(&ready, 1, timeout_ms) > 0) {
            uint64_t pending;
            return read(fd_, &pending, sizeof(pending)) == sizeof(pending);
        }
        return false;
    }

private:
    const int fd_;
#else
    explicit AudioWake(bool) {}
    bool available() const { return false; }
    void signal() const {}
    bool wait(int) const { return false; }
#endif
};

} // namespace platform
