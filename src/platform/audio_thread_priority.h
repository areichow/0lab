// SPDX-License-Identifier: MIT
#pragma once

#if defined(__linux__) && !USE_DESKTOP
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <sys/resource.h>
#endif

namespace platform {

// The Zero launcher already provides RLIMIT_RTPRIO to the audio group.
// Use modest priorities below the system audio server, with a normal fallback
// for sessions that did not inherit the limit.
class AudioThreadPriority {
public:
#if defined(__linux__) && !USE_DESKTOP
    ~AudioThreadPriority() { restore(); }

    AudioThreadPriority() = default;
    AudioThreadPriority(const AudioThreadPriority&) = delete;
    AudioThreadPriority& operator=(const AudioThreadPriority&) = delete;

    void raise(const char* name, int priority, pthread_t thread = pthread_self()) {
        if (denied_ || raised_) return;
        rlimit limit{};
        if (getrlimit(RLIMIT_RTPRIO, &limit) != 0 || limit.rlim_cur < static_cast<rlim_t>(priority)) {
            std::fprintf(stderr, "%s: normal priority (inherited RLIMIT_RTPRIO below %d)\n", name, priority);
            denied_ = true;
            return;
        }
        sched_param requested{};
        requested.sched_priority = priority;
        int result = pthread_getschedparam(thread, &policy_, &original_);
        if (!result) result = pthread_setschedparam(thread, SCHED_RR, &requested);
        if (result) {
            std::fprintf(stderr, "%s: normal priority (%s)\n", name, std::strerror(result));
            denied_ = true;
        } else {
            thread_ = thread;
            raised_ = true;
        }
    }

    bool raised() const { return raised_; }

    void restore() {
        if (!raised_) return;
        pthread_setschedparam(thread_, policy_, &original_);
        raised_ = false;
    }

private:
    pthread_t thread_{};
    int policy_ = SCHED_OTHER;
    sched_param original_{};
    bool raised_ = false, denied_ = false;
#else
    void raise(const char*, int) {}
    bool raised() const { return false; }
    void restore() {}
#endif
};

} // namespace platform
