#include "system_controls.h"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>
#if defined(__linux__)
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace platform {
namespace {
#if defined(__linux__)
bool pactl(std::vector<std::string> args, std::string& output) {
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC | O_NONBLOCK)) return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    std::vector<char*> argv{const_cast<char*>("pactl")};
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    std::vector<std::string> environment;
    for (char** e = environ; *e; ++e)
        if (std::string(*e).compare(0, 7, "LC_ALL=") != 0) environment.emplace_back(*e);
    environment.emplace_back("LC_ALL=C");
    std::vector<char*> env;
    for (auto& e : environment) env.push_back(e.data());
    env.push_back(nullptr);
    pid_t pid;
    const int error = posix_spawnp(&pid, "pactl", &actions, nullptr, argv.data(), env.data());
    posix_spawn_file_actions_destroy(&actions);
    close(pipefd[1]);
    if (error) { close(pipefd[0]); return false; }
    int status = 0;
    bool finished = false;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    output.clear();
    do {
        char buffer[512];
        ssize_t count;
        while ((count = read(pipefd[0], buffer, sizeof(buffer))) > 0)
            if (output.size() < 8192) output.append(buffer, count);
        if (waitpid(pid, &status, WNOHANG) == pid) { finished = true; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (std::chrono::steady_clock::now() < deadline);
    if (!finished) { kill(pid, SIGKILL); waitpid(pid, &status, 0); }
    char remaining[512];
    ssize_t count;
    while ((count = read(pipefd[0], remaining, sizeof(remaining))) > 0)
        if (output.size() < 8192) output.append(remaining, count);
    close(pipefd[0]);
    return finished && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif
std::string apply(SystemAction action) {
#if defined(__linux__)
    if (action == SystemAction::BrightnessDown || action == SystemAction::BrightnessUp) {
#if USE_DESKTOP
        return "Physical brightness unavailable on desktop";
#else
        const std::string path = "/sys/class/backlight/backlight/";
        int current = 0, maximum = 0;
        if (!(std::ifstream(path + "brightness") >> current) ||
            !(std::ifstream(path + "max_brightness") >> maximum) || maximum <= 0)
            return "Brightness service unavailable";
        const int step = std::max(1, maximum * 5 / 100);
        const int minimum = std::max(1, (maximum + 9) / 10);
        const int next = std::clamp(current + (action == SystemAction::BrightnessUp ? step : -step), minimum, maximum);
        std::ofstream out(path + "brightness");
        out << next; out.close();
        if (!out || !(std::ifstream(path + "brightness") >> current)) return "Brightness update failed";
        return "Brightness " + std::to_string(current * 100 / maximum) + "%";
#endif
    }
    std::string sink, output;
    if (!pactl({"get-default-sink"}, sink)) return "System audio unavailable";
    while (!sink.empty() && (sink.back() == '\n' || sink.back() == '\r')) sink.pop_back();
    if (sink.empty()) return "No system output sink";
    if (action == SystemAction::Mute) {
        if (!pactl({"set-sink-mute", sink, "toggle"}, output)) return "System mute failed";
    } else {
        if (!pactl({"get-sink-volume", sink}, output)) return "System volume unavailable";
        auto percent = output.find('%');
        if (percent == output.npos) return "System volume unavailable";
        auto begin = percent;
        while (begin && output[begin-1] >= '0' && output[begin-1] <= '9') --begin;
        if (begin == percent) return "System volume unavailable";
        const int current = std::stoi(output.substr(begin, percent-begin));
        const int next = std::clamp(current + (action == SystemAction::VolumeUp ? 5 : -5), 0, 100);
        if (!pactl({"set-sink-volume", sink, std::to_string(next) + "%"}, output)) return "System volume update failed";
    }
    if (!pactl({"get-sink-mute", sink}, output)) return "System mute state unavailable";
    if (output.find("yes") != output.npos) return "System audio muted";
    if (!pactl({"get-sink-volume", sink}, output)) return "System volume unavailable";
    const auto end = output.find('%');
    if (end == output.npos) return "System audio unmuted";
    auto begin = end;
    while (begin && output[begin-1] >= '0' && output[begin-1] <= '9') --begin;
    return "System volume " + output.substr(begin, end-begin+1);
#else
    return "System controls unavailable on this platform";
#endif
}
}
SystemControls::SystemControls() : worker_([this] { run(); }) {}
SystemControls::~SystemControls() {
    { std::lock_guard<std::mutex> lock(mutex_); stop_ = true; pending_.clear(); }
    wake_.notify_one();
    worker_.join();
}
void SystemControls::request(SystemAction action) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_.size() < 16) pending_.push_back(action);
    wake_.notify_one();
}
std::string SystemControls::poll() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string result; result.swap(result_); return result;
}
void SystemControls::run() {
    for (;;) {
        SystemAction action;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !pending_.empty(); });
            if (stop_) return;
            action = pending_.front(); pending_.pop_front();
        }
        auto result = apply(action);
        std::lock_guard<std::mutex> lock(mutex_);
        result_ = std::move(result);
    }
}
}
