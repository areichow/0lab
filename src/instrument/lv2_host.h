// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace instrument {
struct Lv2Parameter {
    std::string symbol, name, unit, group, group_id;
    float minimum = 0, maximum = 1, initial = 0;
    bool integer = false, toggle = false, logarithmic = false, enumeration = false;
    bool semitones = false;
    std::vector<std::pair<float, std::string>> choices;
    float clamp(float) const;
    float from_normal(float) const;
    float adjust(float, int steps) const;
};
enum class Lv2PortType { Optional, AudioIn, AudioOut, ControlIn, ControlOut, SequenceIn, SequenceOut };
struct Lv2Port {
    Lv2PortType type = Lv2PortType::Optional;
    std::string symbol;
    bool midi = false, time = false, patch = false;
    unsigned sequence_bytes = 0;
};
struct Lv2Preset {
    std::string uri, label, bank;
};
struct Lv2Plugin {
    std::string uri, name, classification, unavailable;
    std::string author, description;
    std::vector<std::string> required;
    std::vector<Lv2Port> ports;
    std::vector<Lv2Parameter> parameters;
    std::vector<Lv2Preset> presets;
    bool is_instrument = false, is_effect = false;
    unsigned audio_inputs = 0, audio_outputs = 0;
    unsigned sequence_storage = 0;
    bool state = false, worker = false;
    std::string file_property;
};
constexpr size_t lv2_asset_max = 8 * 1024 * 1024;
constexpr size_t lv2_state_max = 64 * 1024;
struct Lv2Property {
    std::string key, type;
    uint32_t flags = 0;
    std::vector<uint8_t> bytes;
};
struct Lv2Asset {
    std::string name;
    std::vector<uint8_t> bytes;
};
struct Lv2State {
    std::vector<Lv2Property> properties;
    std::vector<Lv2Asset> assets;
    bool operator==(const Lv2State& rhs) const {
        if (properties.size() != rhs.properties.size() || assets.size() != rhs.assets.size()) return false;
        for (size_t i = 0; i < properties.size(); ++i) {
            const auto& a = properties[i];
            const auto& b = rhs.properties[i];
            if (a.key != b.key || a.type != b.type || a.flags != b.flags || a.bytes != b.bytes) return false;
        }
        for (size_t i = 0; i < assets.size(); ++i)
            if (assets[i].name != rhs.assets[i].name || assets[i].bytes != rhs.assets[i].bytes) return false;
        return true;
    }
};

struct Lv2Position {
    uint64_t frame = 0;
    double beat = 0;
    float bpm = 120;
    bool playing = false;
};

class Lv2Instance {
public:
    ~Lv2Instance();
    const Lv2Plugin& plugin() const;
    void control(unsigned index, float value);
    void note(int pitch, int velocity);
    void cc(int controller, int value);
    void all_notes_off();
    void run(float* left, float* right, const Lv2Position&);
    void run_effect(float* left, float* right, const Lv2Position&);
    bool save(Lv2State&, std::string& error);
    // Caller excludes pending sample loads. LV2 State permits save during run.
    bool save_instrument_state(Lv2State&, std::string& error);
    bool save_effect_state(Lv2State&, std::string& error);
    bool restore(const Lv2State&, std::string& error);
    bool apply_preset(const std::string& preset_uri, std::vector<std::pair<std::string, float>>& controls,
                      Lv2State& state, std::string& error, const std::string& bundle_hint = {});
    bool sample(const std::filesystem::path&, std::string& error);
    unsigned overflows() const;
    bool failed() const;

private:
    friend std::unique_ptr<Lv2Instance> make_lv2(const std::string&, std::string&, bool);
    bool save_state(Lv2State&, std::string&, bool concurrent);
    struct Impl;
    explicit Lv2Instance(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};

using Lv2ProgressCallback = std::function<void(const std::string& status, float progress)>;

class ScopedLv2Progress {
public:
    explicit ScopedLv2Progress(Lv2ProgressCallback callback);
    ~ScopedLv2Progress();
    ScopedLv2Progress(const ScopedLv2Progress&) = delete;
    ScopedLv2Progress& operator=(const ScopedLv2Progress&) = delete;
private:
    Lv2ProgressCallback previous_;
};

enum class Lv2ProbeHealth : uint8_t { Unchecked, Verified, Failed };
Lv2ProbeHealth lv2_probe_health(const std::string& uri);
void enable_lv2_probe();
int run_lv2_helper(int argc, char** argv);
void start_lv2_background_warmup();
void stop_lv2_background_warmup();
bool lv2_catalog_ready();
std::filesystem::path lv2_cache_path();
const std::vector<Lv2Plugin>& lv2_catalog();
const std::vector<Lv2Plugin>& lv2_instruments();
const std::vector<Lv2Plugin>& lv2_effects();
const Lv2Plugin* lv2_plugin(const std::string& uri);
std::unique_ptr<Lv2Instance> make_lv2(const std::string& uri, std::string& error, bool isolate = false);
}
