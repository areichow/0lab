// SPDX-License-Identifier: MIT
#pragma once

#if defined(__linux__) && defined(USE_DESKTOP) && !USE_DESKTOP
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
#if defined(__linux__) && defined(USE_DESKTOP) && !USE_DESKTOP
    ~AudioThreadPriority() { restore(); }

    void raise(const char* name, int priority) {
        if (denied_ || raised_) return;
        rlimit limit{};
        if (getrlimit(RLIMIT_RTPRIO, &limit) != 0 || limit.rlim_cur < static_cast<rlim_t>(priority)) {
            std::fprintf(stderr, "%s: normal priority (inherited RLIMIT_RTPRIO below %d)\n", name, priority);
            denied_ = true;
            return;
        }
        sched_param requested{};
        requested.sched_priority = priority;
        int result = pthread_getschedparam(pthread_self(), &policy_, &original_);
        if (!result) result = pthread_setschedparam(pthread_self(), SCHED_RR, &requested);
        if (result) {
            std::fprintf(stderr, "%s: normal priority (%s)\n", name, std::strerror(result));
            denied_ = true;
        } else raised_ = true;
    }

    void restore() {
        if (!raised_) return;
        pthread_setschedparam(pthread_self(), policy_, &original_);
        raised_ = false;
    }

private:
    int policy_ = SCHED_OTHER;
    sched_param original_{};
    bool raised_ = false, denied_ = false;
#else
    void raise(const char*, int) {}
    void restore() {}
#endif
};

} // namespace platform
