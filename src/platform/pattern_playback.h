// SPDX-License-Identifier: MIT
#pragma once

#include <condition_variable>
#include <mutex>
#include <thread>
#include <string>

namespace model {
class Pattern;
}

namespace platform {

enum class PlaybackState { Stopped, Opening, Playing, Stopping, Error };

class MasterRecording;

class PatternPlayback {
public:
    PatternPlayback(model::Pattern& pattern, MasterRecording& recording);
    ~PatternPlayback();

    void set_playing(bool playing);
    PlaybackState state() const;
    void suspend();
    void set_external_sink(std::string sink);
    bool external_connected() const;

private:
    void run();

    model::Pattern& pattern_;
    MasterRecording& recording_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    PlaybackState state_ = PlaybackState::Stopped;
    std::string sink_;
    bool routed_ = false;
    unsigned route_version_ = 0;
    bool requested_ = false;
    bool quitting_ = false;
    std::thread worker_;
};

} // namespace platform
