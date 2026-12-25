// SPDX-License-Identifier: MIT
#include "wav_stream.h"
#include "wav_pcm.h"
#include "signalsmith-stretch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#if defined(__linux__)
#include <pthread.h>
#endif

namespace model {
namespace {

uint16_t le16(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// KSDATAFORMAT_SUBTYPE_PCM:        00000001-0000-0010-8000-00aa00389b71
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT: 00000003-0000-0010-8000-00aa00389b71
constexpr std::array<uint8_t, 16> kGuidPcm{
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};
constexpr std::array<uint8_t, 16> kGuidFloat{
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};

constexpr uint32_t kMinSampleRate = 8000;
constexpr uint32_t kMaxSampleRate = 192000;

} // namespace

void decode_frame(const uint8_t* src, const WavInfo& info, float& left, float& right) {
    const auto sample_at = [&](unsigned ch) -> float {
        const uint8_t* p = src + ch * (info.bits_per_sample / 8);
        if (info.is_float) {
            float v = 0.0f;
            std::memcpy(&v, p, 4);
            if (!std::isfinite(v)) return 0.0f;
            return std::clamp(v, -1.0f, 1.0f);
        }
        switch (info.bits_per_sample) {
            case 8:
                return (int(p[0]) - 128) / 128.0f;
            case 16: {
                const int16_t s = static_cast<int16_t>(le16(p));
                return float(s) / 32768.0f;
            }
            case 24: {
                int32_t s = int32_t(p[0]) | (int32_t(p[1]) << 8) | (int32_t(p[2]) << 16);
                if (s & 0x800000) s |= ~0xFFFFFF;
                return float(s) / 8388608.0f;
            }
            case 32: {
                const int32_t s = static_cast<int32_t>(le32(p));
                return float(double(s) / 2147483648.0);
            }
            default:
                return 0.0f;
        }
    };
    left = sample_at(0);
    right = info.channels == 2 ? sample_at(1) : left;
}

std::optional<WavInfo> inspect_wav(const std::filesystem::path& path, std::string* error) {
    const auto fail = [&](const char* msg) -> std::optional<WavInfo> {
        if (error) *error = msg;
        return std::nullopt;
    };
    if (path.empty()) return fail("No WAV file selected");
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) return fail("WAV file not found");
    if (!std::filesystem::is_regular_file(path, ec) || ec) return fail("Not a regular WAV file");

    std::ifstream file(path, std::ios::binary);
    if (!file) return fail("Cannot open WAV file");
    file.seekg(0, std::ios::end);
    const auto file_len_pos = file.tellg();
    if (file_len_pos < 12) return fail("Invalid WAV header");
    const uint64_t file_len = uint64_t(file_len_pos);
    file.seekg(0, std::ios::beg);

    std::array<uint8_t, 40> buf{};
    if (!file.read(reinterpret_cast<char*>(buf.data()), 12)) return fail("Cannot read WAV header");
    if (std::memcmp(buf.data(), "RIFF", 4) != 0) {
        if (std::memcmp(buf.data(), "RF64", 4) == 0) return fail("Unsupported RF64 WAV");
        return fail("Not a RIFF/WAVE file");
    }
    if (std::memcmp(buf.data() + 8, "WAVE", 4) != 0) return fail("Not a WAVE file");

    const uint64_t riff_end = std::min<uint64_t>(file_len, uint64_t(le32(buf.data() + 4)) + 8);
    WavInfo info{};
    info.file_bytes = file_len;
    bool has_fmt = false;
    bool has_data = false;
    uint64_t data_bytes = 0;

    uint64_t offset = 12;
    for (unsigned chunk = 0; chunk < 4096 && offset + 8 <= riff_end; ++chunk) {
        file.seekg(std::streamoff(offset), std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(buf.data()), 8)) break;
        const uint32_t size = le32(buf.data() + 4);
        offset += 8;
        const uint64_t padded = uint64_t(size) + (size & 1u);
        const uint64_t next = offset + padded;

        if (!has_fmt && std::memcmp(buf.data(), "fmt ", 4) == 0) {
            if (size < 16 || offset + 16 > file_len) return fail("Truncated WAV fmt chunk");
            const size_t to_read = std::min<size_t>(size, 40);
            if (!file.read(reinterpret_cast<char*>(buf.data()), std::streamsize(to_read)))
                return fail("Cannot read WAV fmt chunk");
            const uint16_t format_tag = le16(buf.data());
            const uint16_t channels = le16(buf.data() + 2);
            const uint32_t rate = le32(buf.data() + 4);
            const uint16_t block_align = le16(buf.data() + 12);
            const uint16_t bits = le16(buf.data() + 14);

            bool is_float = false;
            if (format_tag == 1) {
                if (bits != 8 && bits != 16 && bits != 24 && bits != 32)
                    return fail("Unsupported PCM bit depth (use 8/16/24/32-bit)");
            } else if (format_tag == 3) {
                if (bits != 32) return fail("Unsupported float bit depth (use 32-bit float)");
                is_float = true;
            } else if (format_tag == 0xFFFE) {
                if (to_read < 40) return fail("Truncated WAV extensible header");
                if (std::memcmp(buf.data() + 24, kGuidPcm.data(), 16) == 0) {
                    if (bits != 8 && bits != 16 && bits != 24 && bits != 32)
                        return fail("Unsupported PCM bit depth (use 8/16/24/32-bit)");
                } else if (std::memcmp(buf.data() + 24, kGuidFloat.data(), 16) == 0) {
                    if (bits != 32) return fail("Unsupported float bit depth (use 32-bit float)");
                    is_float = true;
                } else {
                    return fail("Unsupported WAV extensible encoding");
                }
            } else {
                return fail("Unsupported WAV encoding (PCM or 32-bit float required)");
            }

            if (channels != 1 && channels != 2)
                return fail("Unsupported channel count (mono/stereo only)");
            if (rate < kMinSampleRate || rate > kMaxSampleRate)
                return fail("Unsupported WAV sample rate");
            const uint16_t expected_align = uint16_t(channels * (bits / 8));
            if (block_align != expected_align || expected_align == 0)
                return fail("Invalid WAV block alignment");

            info.sample_rate = rate;
            info.channels = channels;
            info.bits_per_sample = bits;
            info.block_align = block_align;
            info.is_float = is_float;
            has_fmt = true;
        } else if (!has_data && std::memcmp(buf.data(), "data", 4) == 0) {
            info.data_offset = offset;
            data_bytes = std::min<uint64_t>(size, file_len > offset ? file_len - offset : 0);
            has_data = true;
        }

        if (has_fmt && has_data) break;
        if (next <= offset || next > file_len) break;
        offset = next;
    }

    if (!has_fmt) return fail("Missing WAV fmt chunk");
    if (!has_data) return fail("Missing WAV data chunk");
    info.total_frames = data_bytes / info.block_align;
    if (info.total_frames == 0) return fail("WAV file contains no audio data");
    if (error) error->clear();
    return info;
}

std::string format_wav_time(uint64_t frames, uint32_t sample_rate) {
    if (!sample_rate) return "0:00.000";
    const uint64_t millis = (frames * 1000ull + sample_rate / 2ull) / sample_rate;
    const uint64_t total_sec = millis / 1000ull;
    const unsigned ms = unsigned(millis % 1000ull);
    const unsigned sec = unsigned(total_sec % 60ull);
    const uint64_t min = total_sec / 60ull;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%llu:%02u.%03u",
                  static_cast<unsigned long long>(min), sec, ms);
    return std::string(buf);
}

float bpm_for_bars(uint64_t frames, uint32_t sample_rate, int bars) {
    if (!frames || !sample_rate || bars <= 0) return 0.0f;
    const double sec = double(frames) / double(sample_rate);
    const double bpm = (double(bars) * 240.0) / sec;
    if (!std::isfinite(bpm) || bpm < 20.0 || bpm > 300.0) return 0.0f;
    return float(std::round(bpm * 10.0) / 10.0);
}

uint64_t frames_for_bars(float bpm, uint32_t sample_rate, int bars) {
    if (!std::isfinite(bpm) || bpm <= 0.0f || !sample_rate || bars <= 0) return 0;
    const double sec = (double(bars) * 240.0) / double(bpm);
    return uint64_t(std::llround(sec * double(sample_rate)));
}

bool render_stretched_wav(const OfflineStretchRequest& req,
                          uint64_t& out_frames,
                          std::string& error,
                          const std::function<void(float)>& progress,
                          const std::atomic<bool>* cancel) {
    out_frames = 0;
    const auto info = inspect_wav(req.source_path, &error);
    if (!info) return false;
    const uint64_t start = std::min(req.start_frame, info->total_frames);
    const uint64_t end = req.end_frame > start ? std::min(req.end_frame, info->total_frames) : info->total_frames;
    if (end <= start) {
        error = "Selected WAV range is empty";
        return false;
    }
    const double tempo_ratio = std::clamp(std::isfinite(req.tempo_ratio) ? req.tempo_ratio : 1.0, 0.25, 4.0);
    const uint64_t src_frames = end - start;
    const double src_44k_exact = double(src_frames) * double(kAudioSampleRate) / double(info->sample_rate);
    const uint64_t src_44k = std::max<uint64_t>(1, uint64_t(std::llround(src_44k_exact)));
    const uint64_t target_out = std::max<uint64_t>(1, uint64_t(std::llround(src_44k_exact / tempo_ratio)));
    if (target_out > max_wav_frames(2)) {
        error = "Rendered WAV exceeds 4 GiB RIFF limit";
        return false;
    }

    std::ifstream in(req.source_path, std::ios::binary);
    if (!in) { error = "Cannot open source WAV"; return false; }

    // Buffered sequential source reader with optional resampling to 44.1 kHz
    constexpr uint32_t kCache = 1024;
    uint64_t cache_start = UINT64_MAX;
    uint32_t cache_count = 0;
    std::vector<uint8_t> raw_buf(size_t(kCache) * info->block_align);
    std::array<float, kCache * 2> dec_cache{};

    const auto read_src_frame = [&](uint64_t rel_idx, float& l, float& r) {
        if (rel_idx >= src_frames) { l = r = 0.0f; return; }
        const uint64_t abs_idx = start + rel_idx;
        if (abs_idx < cache_start || abs_idx >= cache_start + cache_count) {
            const uint32_t n = uint32_t(std::min<uint64_t>(kCache, info->total_frames - abs_idx));
            in.clear();
            in.seekg(std::streamoff(info->data_offset + abs_idx * info->block_align), std::ios::beg);
            if (!in.read(reinterpret_cast<char*>(raw_buf.data()), std::streamsize(size_t(n) * info->block_align))) {
                const auto got = in.gcount();
                cache_count = got > 0 ? uint32_t(got / info->block_align) : 0;
            } else {
                cache_count = n;
            }
            cache_start = abs_idx;
            for (uint32_t i = 0; i < cache_count; ++i)
                decode_frame(raw_buf.data() + size_t(i) * info->block_align, *info, dec_cache[i * 2], dec_cache[i * 2 + 1]);
        }
        if (abs_idx < cache_start || abs_idx >= cache_start + cache_count) { l = r = 0.0f; return; }
        const uint32_t k = uint32_t(abs_idx - cache_start);
        l = dec_cache[k * 2];
        r = dec_cache[k * 2 + 1];
    };

    const double src_per_44k = double(info->sample_rate) / double(kAudioSampleRate);
    const auto sample_44k = [&](int64_t idx_44k, float& l, float& r) {
        if (req.loop_wrap) {
            int64_t m = idx_44k % int64_t(src_44k);
            if (m < 0) m += int64_t(src_44k);
            idx_44k = m;
        } else if (idx_44k < 0 || uint64_t(idx_44k) >= src_44k) {
            l = r = 0.0f;
            return;
        }
        if (info->sample_rate == kAudioSampleRate) {
            read_src_frame(uint64_t(idx_44k), l, r);
            return;
        }
        const double pos = double(idx_44k) * src_per_44k;
        const uint64_t f0 = std::min<uint64_t>(uint64_t(pos), src_frames - 1);
        const uint64_t f1 = (f0 + 1 < src_frames) ? (f0 + 1) : (req.loop_wrap ? 0 : f0);
        const float frac = float(pos - double(f0));
        float l0, r0, l1, r1;
        read_src_frame(f0, l0, r0);
        read_src_frame(f1, l1, r1);
        l = l0 + frac * (l1 - l0);
        r = r0 + frac * (r1 - r0);
    };

    signalsmith::stretch::SignalsmithStretch<float> stretch;
    stretch.presetDefault(2, float(kAudioSampleRate));
    if (req.semitones != 0) stretch.setTransposeSemitones(float(req.semitones));
    const int in_lat = stretch.inputLatency();
    const int out_lat = stretch.outputLatency();

    // Prime STFT with pre-roll (loop tail if looping, silence if one-shot)
    std::vector<float> pre_l(size_t(in_lat), 0.0f), pre_r(size_t(in_lat), 0.0f);
    for (int i = 0; i < in_lat; ++i) {
        sample_44k(int64_t(i) - int64_t(in_lat), pre_l[size_t(i)], pre_r[size_t(i)]);
    }
    float* pre_ptrs[2]{pre_l.data(), pre_r.data()};
    stretch.seek(pre_ptrs, in_lat, tempo_ratio);

    std::error_code ec;
    std::filesystem::create_directories(req.output_path.parent_path(), ec);
    const auto temp_path = req.output_path.parent_path() / (".stretch-" + req.output_path.filename().string() + ".tmp");
    std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
    if (!out) { error = "Cannot create output WAV"; return false; }

    const auto placeholder = pcm_header(0, 2);
    out.write(placeholder.data(), placeholder.size());

    constexpr uint32_t kOutBlock = 2048;
    std::vector<float> in_l, in_r;
    std::vector<float> out_l(kOutBlock), out_r(kOutBlock);
    std::vector<int16_t> pcm_buf(kOutBlock * 2);

    const uint64_t total_gen = target_out + uint64_t(out_lat);
    uint64_t produced = 0;
    uint64_t written = 0;
    int64_t in_cursor = 0;

    while (produced < total_gen) {
        if (cancel && cancel->load(std::memory_order_acquire)) {
            out.close();
            std::filesystem::remove(temp_path, ec);
            error = "Cancelled";
            return false;
        }
        const uint32_t out_n = uint32_t(std::min<uint64_t>(kOutBlock, total_gen - produced));
        const int64_t next_in = int64_t(std::llround(double(produced + out_n) * tempo_ratio));
        const uint32_t in_n = uint32_t(std::max<int64_t>(0, next_in - in_cursor));
        in_l.resize(in_n);
        in_r.resize(in_n);
        for (uint32_t i = 0; i < in_n; ++i) {
            sample_44k(in_cursor + int64_t(i), in_l[i], in_r[i]);
        }
        in_cursor += int64_t(in_n);

        float* in_ptrs[2]{in_l.data(), in_r.data()};
        float* out_ptrs[2]{out_l.data(), out_r.data()};
        stretch.process(in_ptrs, int(in_n), out_ptrs, int(out_n));

        for (uint32_t i = 0; i < out_n; ++i) {
            if (produced + i < uint64_t(out_lat)) continue;
            if (written >= target_out) break;
            const auto to_i16 = [](float s) {
                return int16_t(std::lround(std::clamp(s, -1.0f, 32767.0f / 32768.0f) * 32768.0f));
            };
            const uint32_t dst = uint32_t(written % kOutBlock);
            pcm_buf[dst * 2] = to_i16(out_l[i]);
            pcm_buf[dst * 2 + 1] = to_i16(out_r[i]);
            ++written;
            if (written % kOutBlock == 0) {
                out.write(reinterpret_cast<const char*>(pcm_buf.data()), std::streamsize(kOutBlock * 4));
            }
        }
        produced += out_n;
        if (progress) progress(float(double(produced) / double(total_gen)));
    }
    const uint32_t rem = uint32_t(written % kOutBlock);
    if (rem) {
        out.write(reinterpret_cast<const char*>(pcm_buf.data()), std::streamsize(rem * 4));
    }
    if (!out) {
        out.close();
        std::filesystem::remove(temp_path, ec);
        error = "Failed writing stretched WAV";
        return false;
    }
    const auto final_hdr = pcm_header(uint32_t(written), 2);
    out.seekp(0, std::ios::beg);
    out.write(final_hdr.data(), final_hdr.size());
    out.flush();
    out.close();
    if (!out) {
        std::filesystem::remove(temp_path, ec);
        error = "Failed finalizing stretched WAV";
        return false;
    }
    std::filesystem::rename(temp_path, req.output_path, ec);
    if (ec) {
        std::filesystem::remove(temp_path, ec);
        error = "Cannot install stretched WAV";
        return false;
    }
    out_frames = written;
    error.clear();
    return true;
}

float detect_wav_bpm(const std::filesystem::path& path, uint64_t start_frame, uint64_t end_frame) {
    const auto info = inspect_wav(path);
    if (!info || !info->sample_rate || !info->total_frames) return 0.0f;
    const uint64_t start = std::min(start_frame, info->total_frames);
    const uint64_t raw_end = end_frame > start ? std::min(end_frame, info->total_frames) : info->total_frames;
    const uint64_t max_scan = uint64_t(info->sample_rate) * 24ull;
    const uint64_t span = std::min(raw_end - start, max_scan);
    if (span < info->sample_rate) return 0.0f; // need at least ~1 s

    std::ifstream file(path, std::ios::binary);
    if (!file) return 0.0f;
    file.seekg(std::streamoff(info->data_offset + start * info->block_align), std::ios::beg);

    constexpr double kEnvRate = 100.0; // 10 ms hops
    const uint32_t hop = std::max<uint32_t>(1, uint32_t(std::lround(double(info->sample_rate) / kEnvRate)));
    const size_t num_hops = size_t(span / hop);
    if (num_hops < 80) return 0.0f;

    std::vector<uint8_t> buf(size_t(hop) * info->block_align);
    std::vector<float> onset(num_hops, 0.0f);
    float prev_log_e = 0.0f;
    float max_onset = 0.0f;
    for (size_t h = 0; h < num_hops; ++h) {
        if (!file.read(reinterpret_cast<char*>(buf.data()), std::streamsize(buf.size()))) {
            onset.resize(h);
            break;
        }
        double sum_sq = 0.0;
        for (uint32_t i = 0; i < hop; ++i) {
            float l = 0.0f, r = 0.0f;
            decode_frame(buf.data() + size_t(i) * info->block_align, *info, l, r);
            const float m = 0.5f * (l + r);
            sum_sq += double(m) * double(m);
        }
        const float rms = float(std::sqrt(sum_sq / double(hop)));
        const float log_e = std::log1p(80.0f * rms);
        const float diff = h > 0 ? std::max(0.0f, log_e - prev_log_e) : 0.0f;
        prev_log_e = log_e;
        onset[h] = diff;
        if (diff > max_onset) max_onset = diff;
    }
    if (onset.size() < 80 || max_onset < 1e-4f) return 0.0f;

    // Normalize & subtract mean for crisp autocorrelation peaks
    double mean = 0.0;
    for (float v : onset) mean += v;
    mean /= double(onset.size());
    for (float& v : onset) v = std::max(0.0f, v - float(mean * 0.5));

    // Lags for 60..180 BPM at 100 Hz: lag = 6000 / bpm -> [33..100]
    constexpr int kMinLag = 33;
    constexpr int kMaxLag = 100;
    const int max_usable_lag = std::min(kMaxLag * 2, int(onset.size()) - 1);
    std::vector<double> acf(size_t(max_usable_lag + 1), 0.0);
    for (int lag = kMinLag; lag <= max_usable_lag; ++lag) {
        double acc = 0.0;
        const size_t n = onset.size() - size_t(lag);
        for (size_t i = 0; i < n; ++i) acc += double(onset[i]) * double(onset[i + size_t(lag)]);
        acf[size_t(lag)] = acc / double(n);
    }

    int best_lag = 50;
    double best_score = -1.0;
    for (int lag = kMinLag; lag <= kMaxLag && lag <= max_usable_lag; ++lag) {
        const double bpm = (60.0 * kEnvRate) / double(lag);
        // Gentle musical tempo prior centered around 116 BPM to disambiguate half/double-time
        const double oct_dist = std::log2(bpm / 116.0);
        const double prior = std::exp(-0.5 * (oct_dist / 0.65) * (oct_dist / 0.65));
        double score = acf[size_t(lag)];
        if (lag * 2 <= max_usable_lag) score += 0.35 * acf[size_t(lag * 2)];
        score *= prior;
        if (score > best_score) {
            best_score = score;
            best_lag = lag;
        }
    }
    if (best_score <= 0.0) return 0.0f;

    // Parabolic refinement around best_lag using raw acf
    double refined_lag = double(best_lag);
    if (best_lag > kMinLag && best_lag < kMaxLag && best_lag + 1 <= max_usable_lag) {
        const double y0 = acf[size_t(best_lag - 1)];
        const double y1 = acf[size_t(best_lag)];
        const double y2 = acf[size_t(best_lag + 1)];
        const double denom = y0 - 2.0 * y1 + y2;
        if (std::abs(denom) > 1e-9) {
            const double delta = std::clamp(0.5 * (y0 - y2) / denom, -0.5, 0.5);
            refined_lag += delta;
        }
    }
    const double bpm = (60.0 * kEnvRate) / refined_lag;
    return float(std::clamp(std::round(bpm * 10.0) / 10.0, 40.0, 240.0));
}

struct AudioStreamPool::Channel {
    static constexpr uint32_t kMask = kRingFrames - 1;
    std::array<float, kRingFrames * 2> ring{};
    std::atomic<uint32_t> read_pos{0};
    std::atomic<uint32_t> write_pos{0};
    std::atomic<uint64_t> generation{0};
    std::atomic<uint32_t> eof{0};
    std::atomic<uint32_t> failed{0};

    // Worker-only state:
    uint64_t worker_gen = 0;
    AudioStreamSpec spec;
    WavInfo info{};
    std::ifstream file;
    bool open = false;
    uint64_t effective_start = 0;
    uint64_t effective_end = 0;
    uint64_t effective_loop_start = 0;
    uint64_t effective_loop_end = 0;
    bool effective_loop = false;
    double src_pos = 0.0;
    uint64_t int_pos = 0;

    // Small worker-local decoded source cache for resampling / sequential reads:
    static constexpr uint32_t kChunkFrames = 512;
    uint64_t cache_start = UINT64_MAX;
    uint32_t cache_count = 0;
    std::array<float, kChunkFrames * 2> cache{};
    std::vector<uint8_t> io_buf;

    // Real-time pitch-preserving WSOLA state (50% COLA Hann, W=1024, Hs=512, search +-256):
    static constexpr uint32_t kWsolaWin = 1024;
    static constexpr uint32_t kWsolaHop = 512;
    static constexpr int kWsolaSearch = 256;
    std::array<float, kWsolaHop * 2> wsola_tail{};
    std::array<float, kWsolaHop> wsola_ref{};
    std::array<float, kWsolaHop * 2> wsola_out{};
    uint32_t wsola_out_pos = kWsolaHop;
    bool wsola_primed = false;

    static const std::array<float, kWsolaWin>& hann_window() {
        static const std::array<float, kWsolaWin> win = [] {
            std::array<float, kWsolaWin> w{};
            constexpr double kTwoPi = 6.28318530717958647692;
            for (uint32_t i = 0; i < kWsolaWin; ++i)
                w[i] = float(0.5 * (1.0 - std::cos(kTwoPi * double(i) / double(kWsolaWin))));
            return w;
        }();
        return win;
    }

    void reset_wsola() {
        wsola_tail.fill(0.0f);
        wsola_ref.fill(0.0f);
        wsola_out.fill(0.0f);
        wsola_out_pos = kWsolaHop;
        wsola_primed = false;
    }

    void close_worker() {
        if (file.is_open()) file.close();
        open = false;
        cache_start = UINT64_MAX;
        cache_count = 0;
        reset_wsola();
    }

    bool open_worker(const AudioStreamSpec& s, uint64_t gen, std::string& error) {
        close_worker();
        spec = s;
        worker_gen = gen;
        read_pos.store(0, std::memory_order_relaxed);
        write_pos.store(0, std::memory_order_relaxed);
        eof.store(0, std::memory_order_relaxed);
        failed.store(0, std::memory_order_relaxed);

        if (s.path.empty()) {
            eof.store(1, std::memory_order_release);
            generation.store(gen, std::memory_order_release);
            error.clear();
            return true;
        }
        auto inspected = inspect_wav(s.path, &error);
        if (!inspected) {
            failed.store(1, std::memory_order_release);
            eof.store(1, std::memory_order_release);
            generation.store(gen, std::memory_order_release);
            return false;
        }
        file.open(s.path, std::ios::binary);
        if (!file) {
            error = "Cannot open WAV file";
            failed.store(1, std::memory_order_release);
            eof.store(1, std::memory_order_release);
            generation.store(gen, std::memory_order_release);
            return false;
        }
        info = *inspected;
        effective_start = std::min(s.start_frame, info.total_frames);
        effective_end = s.end_frame > 0 ? std::min(s.end_frame, info.total_frames) : info.total_frames;
        if (effective_start >= effective_end) {
            close_worker();
            eof.store(1, std::memory_order_release);
            generation.store(gen, std::memory_order_release);
            error.clear();
            return true;
        }
        effective_loop_start = std::clamp(s.loop_start, effective_start, effective_end);
        effective_loop_end = s.loop_end > 0
            ? std::clamp(s.loop_end, effective_loop_start, effective_end)
            : effective_end;
        effective_loop = s.loop && effective_loop_start < effective_loop_end;
        src_pos = double(effective_start);
        int_pos = effective_start;
        open = true;
        if (io_buf.size() < kChunkFrames * info.block_align)
            io_buf.resize(kChunkFrames * info.block_align);
        generation.store(gen, std::memory_order_release);
        error.clear();
        return true;
    }

    bool load_source_frame(uint64_t frame_idx, float& l, float& r) {
        if (frame_idx >= info.total_frames) { l = r = 0.0f; return false; }
        if (frame_idx < cache_start || frame_idx >= cache_start + cache_count) {
            const uint64_t avail = info.total_frames - frame_idx;
            const uint32_t to_read = uint32_t(std::min<uint64_t>(kChunkFrames, avail));
            const uint64_t byte_off = info.data_offset + frame_idx * info.block_align;
            file.clear();
            file.seekg(std::streamoff(byte_off), std::ios::beg);
            const size_t bytes = size_t(to_read) * info.block_align;
            if (!file.read(reinterpret_cast<char*>(io_buf.data()), std::streamsize(bytes))) {
                const auto got = file.gcount();
                const uint32_t got_frames = got > 0 ? uint32_t(got / info.block_align) : 0;
                if (!got_frames) {
                    cache_start = UINT64_MAX;
                    cache_count = 0;
                    l = r = 0.0f;
                    return false;
                }
                cache_start = frame_idx;
                cache_count = got_frames;
            } else {
                cache_start = frame_idx;
                cache_count = to_read;
            }
            for (uint32_t i = 0; i < cache_count; ++i) {
                decode_frame(io_buf.data() + size_t(i) * info.block_align, info,
                             cache[i * 2], cache[i * 2 + 1]);
            }
        }
        const uint32_t idx = uint32_t(frame_idx - cache_start);
        l = cache[idx * 2];
        r = cache[idx * 2 + 1];
        return true;
    }

    bool sample_at_pos(double pos, float& l, float& r) {
        if (effective_loop) {
            const double loop_len = double(effective_loop_end - effective_loop_start);
            if (loop_len <= 0.0) { l = r = 0.0f; return false; }
            if (pos >= double(effective_loop_end)) {
                pos = double(effective_loop_start) + std::fmod(pos - double(effective_loop_start), loop_len);
            } else if (pos < double(effective_loop_start)) {
                if (pos < double(effective_start)) pos = double(effective_start);
            }
        } else {
            if (pos < double(effective_start) || pos >= double(effective_end)) {
                l = r = 0.0f;
                return false;
            }
        }
        const uint64_t f0 = uint64_t(pos);
        const float frac = float(pos - double(f0));
        uint64_t f1 = f0 + 1;
        if (effective_loop && f1 >= effective_loop_end) f1 = effective_loop_start;
        else if (!effective_loop && f1 >= effective_end) f1 = effective_end - 1;
        float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
        if (!load_source_frame(f0, l0, r0)) { l = r = 0.0f; return false; }
        if (f1 != f0) {
            if (!load_source_frame(f1, l1, r1)) { l1 = l0; r1 = r0; }
        } else {
            l1 = l0;
            r1 = r0;
        }
        l = l0 + frac * (l1 - l0);
        r = r0 + frac * (r1 - r0);
        return true;
    }

    bool generate_wsola_hop(double tempo_ratio, double pitch_ratio) {
        const auto& win = hann_window();
        const double base_step = double(info.sample_rate) / double(kAudioSampleRate);
        const double pitch_step = base_step * pitch_ratio;
        const double tempo_step = base_step * tempo_ratio;

        if (!effective_loop && src_pos >= double(effective_end)) {
            if (wsola_primed) {
                wsola_out = wsola_tail;
                wsola_out_pos = 0;
                wsola_primed = false;
                return true;
            }
            eof.store(1, std::memory_order_release);
            close_worker();
            return false;
        }
        if (effective_loop && src_pos >= double(effective_loop_end)) {
            const double loop_len = double(effective_loop_end - effective_loop_start);
            src_pos = double(effective_loop_start) + std::fmod(src_pos - double(effective_loop_start), loop_len);
        }

        double chosen_pos = src_pos;
        if (!wsola_primed) {
            // Grain 0: emit first half unwindowed to keep beat-1 transient crisp!
            for (uint32_t i = 0; i < kWsolaHop; ++i) {
                float l = 0.0f, r_s = 0.0f;
                sample_at_pos(chosen_pos + double(i) * pitch_step, l, r_s);
                wsola_out[i * 2] = l;
                wsola_out[i * 2 + 1] = r_s;
            }
            for (uint32_t i = 0; i < kWsolaHop; ++i) {
                float l = 0.0f, r_s = 0.0f;
                sample_at_pos(chosen_pos + double(kWsolaHop + i) * pitch_step, l, r_s);
                const float w = win[kWsolaHop + i];
                wsola_tail[i * 2] = l * w;
                wsola_tail[i * 2 + 1] = r_s * w;
                wsola_ref[i] = 0.5f * (l + r_s);
            }
            wsola_primed = true;
        } else {
            // Build mono candidate strip [src_pos - Search .. src_pos + Search + Hop]
            constexpr int kStrip = kWsolaHop + 2 * kWsolaSearch;
            std::array<float, kStrip> cand{};
            const double strip_start = src_pos - double(kWsolaSearch) * pitch_step;
            for (int i = 0; i < kStrip; ++i) {
                float l = 0.0f, r_s = 0.0f;
                sample_at_pos(strip_start + double(i) * pitch_step, l, r_s);
                cand[size_t(i)] = 0.5f * (l + r_s);
            }
            float ref_e = 1e-6f;
            for (uint32_t i = 0; i < kWsolaHop; i += 4) ref_e += wsola_ref[i] * wsola_ref[i];

            const auto eval_k = [&](int k) -> float {
                const int off = k + kWsolaSearch;
                float dot = 0.0f, ce = 1e-6f;
                for (uint32_t i = 0; i < kWsolaHop; i += 4) {
                    const float c = cand[size_t(off + int(i))];
                    dot += wsola_ref[i] * c;
                    ce += c * c;
                }
                return dot / std::sqrt(ref_e * ce);
            };
            int best_k = 0;
            float best_cc = -2.0f;
            for (int k = -kWsolaSearch; k <= kWsolaSearch; k += 4) {
                const float cc = eval_k(k);
                if (cc > best_cc) { best_cc = cc; best_k = k; }
            }
            const int r0 = std::max(-kWsolaSearch, best_k - 3);
            const int r1 = std::min(kWsolaSearch, best_k + 3);
            for (int k = r0; k <= r1; ++k) {
                const float cc = eval_k(k);
                if (cc > best_cc) { best_cc = cc; best_k = k; }
            }
            chosen_pos = src_pos + double(best_k) * pitch_step;
            if (!effective_loop && chosen_pos < double(effective_start)) chosen_pos = double(effective_start);

            for (uint32_t i = 0; i < kWsolaHop; ++i) {
                float l = 0.0f, r_s = 0.0f;
                sample_at_pos(chosen_pos + double(i) * pitch_step, l, r_s);
                const float w = win[i];
                wsola_out[i * 2] = wsola_tail[i * 2] + l * w;
                wsola_out[i * 2 + 1] = wsola_tail[i * 2 + 1] + r_s * w;
            }
            for (uint32_t i = 0; i < kWsolaHop; ++i) {
                float l = 0.0f, r_s = 0.0f;
                sample_at_pos(chosen_pos + double(kWsolaHop + i) * pitch_step, l, r_s);
                const float w = win[kWsolaHop + i];
                wsola_tail[i * 2] = l * w;
                wsola_tail[i * 2 + 1] = r_s * w;
                wsola_ref[i] = 0.5f * (l + r_s);
            }
        }
        wsola_out_pos = 0;
        src_pos += double(kWsolaHop) * tempo_step;
        int_pos = uint64_t(std::max(0.0, src_pos));
        return true;
    }

    // Fills up to `max_frames` into the ring buffer. Returns true if more work remains.
    bool fill_worker(float tempo_ratio, float pitch_ratio, AudioStretchMode mode, uint32_t max_frames = 1024) {
        if (!open || eof.load(std::memory_order_relaxed)) return false;
        const uint32_t r = read_pos.load(std::memory_order_acquire);
        uint32_t w = write_pos.load(std::memory_order_relaxed);
        const uint32_t free_space = kRingFrames - (w - r);
        if (free_space < 64) return false;
        const uint32_t count = std::min(free_space, max_frames);
        uint32_t produced = 0;

        const bool use_wsola = (mode == AudioStretchMode::Wsola) &&
                               (std::abs(tempo_ratio - pitch_ratio) > 1e-4f);
        if (use_wsola) {
            while (produced < count) {
                if (wsola_out_pos >= kWsolaHop) {
                    if (!generate_wsola_hop(double(tempo_ratio), double(pitch_ratio))) break;
                }
                const uint32_t n = std::min(count - produced, kWsolaHop - wsola_out_pos);
                for (uint32_t i = 0; i < n; ++i) {
                    const uint32_t pos = (w + produced + i) & kMask;
                    ring[pos * 2] = wsola_out[(wsola_out_pos + i) * 2];
                    ring[pos * 2 + 1] = wsola_out[(wsola_out_pos + i) * 2 + 1];
                }
                wsola_out_pos += n;
                produced += n;
            }
            if (produced) write_pos.store(w + produced, std::memory_order_release);
            return open && !eof.load(std::memory_order_relaxed) &&
                   (kRingFrames - ((w + produced) - read_pos.load(std::memory_order_acquire))) >= 256;
        }
        wsola_primed = false;
        wsola_out_pos = kWsolaHop;

        const float speed_ratio = (mode == AudioStretchMode::Repitch) ? (tempo_ratio * pitch_ratio) : pitch_ratio;
        const bool unity_speed = std::abs(speed_ratio - 1.0f) < 1e-5f;
        if (info.sample_rate == kAudioSampleRate && unity_speed &&
            std::abs(src_pos - double(int_pos)) < 1e-4) {
            // Fast path: 1:1 native 44.1 kHz at unity speed
            while (produced < count) {
                if (effective_loop && int_pos >= effective_loop_end) {
                    int_pos = effective_loop_start;
                } else if (!effective_loop && int_pos >= effective_end) {
                    eof.store(1, std::memory_order_release);
                    close_worker();
                    break;
                }
                float l = 0.0f, r_s = 0.0f;
                if (!load_source_frame(int_pos, l, r_s)) {
                    eof.store(1, std::memory_order_release);
                    close_worker();
                    break;
                }
                const uint32_t pos = (w + produced) & kMask;
                ring[pos * 2] = l;
                ring[pos * 2 + 1] = r_s;
                ++int_pos;
                ++produced;
            }
            src_pos = double(int_pos);
        } else {
            // Linear resampling from (info.sample_rate * speed_ratio) -> kAudioSampleRate
            const double step = (double(info.sample_rate) * double(speed_ratio)) / double(kAudioSampleRate);
            const double loop_len = double(effective_loop_end - effective_loop_start);
            while (produced < count) {
                if (effective_loop && src_pos >= double(effective_loop_end)) {
                    src_pos = double(effective_loop_start) +
                              std::fmod(src_pos - double(effective_loop_start), loop_len);
                } else if (!effective_loop && src_pos >= double(effective_end)) {
                    eof.store(1, std::memory_order_release);
                    close_worker();
                    break;
                }
                const uint64_t f0 = uint64_t(src_pos);
                const float frac = float(src_pos - double(f0));
                uint64_t f1 = f0 + 1;
                if (effective_loop && f1 >= effective_loop_end) f1 = effective_loop_start;
                else if (!effective_loop && f1 >= effective_end) f1 = effective_end - 1;

                float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
                if (!load_source_frame(f0, l0, r0)) {
                    eof.store(1, std::memory_order_release);
                    close_worker();
                    break;
                }
                if (f1 != f0) {
                    if (!load_source_frame(f1, l1, r1)) { l1 = l0; r1 = r0; }
                } else {
                    l1 = l0;
                    r1 = r0;
                }
                const uint32_t pos = (w + produced) & kMask;
                ring[pos * 2] = l0 + frac * (l1 - l0);
                ring[pos * 2 + 1] = r0 + frac * (r1 - r0);
                src_pos += step;
                ++produced;
            }
            int_pos = uint64_t(src_pos);
        }
        if (produced) {
            write_pos.store(w + produced, std::memory_order_release);
        }
        return open && !eof.load(std::memory_order_relaxed) &&
               (kRingFrames - ((w + produced) - read_pos.load(std::memory_order_acquire))) >= 256;
    }
};

struct AudioStreamPool::TrackSlot {
    std::array<Channel, 2> channels;
    std::atomic<uint32_t> active_idx{0};
    std::atomic<uint64_t> active_gen{0};
    std::atomic<uint64_t> standby_gen{0};
    std::atomic<float> tempo_ratio{1.0f};
    std::atomic<float> pitch_ratio{1.0f};
    std::atomic<uint8_t> stretch_mode{0};
    std::atomic<uint64_t> param_epoch{0};

    // Short-held mutex for copying small AudioStreamSpec structs only (NEVER held across I/O).
    std::mutex req_mutex;
    uint64_t pending_active_gen = 0;
    uint32_t pending_active_idx = 0;
    AudioStreamSpec pending_active_spec;
    bool has_pending_active = false;

    uint64_t pending_standby_gen = 0;
    uint32_t pending_standby_idx = 1;
    uint64_t standby_param_epoch = 0;
    AudioStreamSpec pending_standby_spec;
    AudioStreamSpec standby_spec;
    bool has_pending_standby = false;
    bool standby_valid = false;

    std::string last_error;
};

AudioStreamPool::AudioStreamPool() {
    for (auto& s : slots_) s.store(nullptr, std::memory_order_relaxed);
    worker_ = std::thread([this] { worker_loop(); });
}

AudioStreamPool::~AudioStreamPool() {
    quitting_.store(true, std::memory_order_release);
    notify_worker();
    if (worker_.joinable()) worker_.join();
    for (auto& s : slots_) {
        delete s.load(std::memory_order_relaxed);
        s.store(nullptr, std::memory_order_relaxed);
    }
}

void AudioStreamPool::notify_worker() {
    if (!work_pending_.exchange(true, std::memory_order_acq_rel)) {
        std::lock_guard lock(wake_mutex_);
        wake_cv_.notify_one();
    }
}

void AudioStreamPool::ensure_slot(int slot) {
    if (slot < 0 || slot >= kMaxTracks) return;
    if (slots_[slot].load(std::memory_order_acquire)) return;
    std::lock_guard lock(alloc_mutex_);
    if (!slots_[slot].load(std::memory_order_relaxed)) {
        slots_[slot].store(new TrackSlot(), std::memory_order_release);
    }
}

void AudioStreamPool::release_slot(int slot) {
    if (slot < 0 || slot >= kMaxTracks) return;
    if (!slots_[slot].load(std::memory_order_acquire)) return;
    stop(slot);
}

void AudioStreamPool::prepare_standby(int slot, const AudioStreamSpec& spec) {
    if (slot < 0 || slot >= kMaxTracks) return;
    ensure_slot(slot);
    auto& ts = *slots_[slot].load(std::memory_order_acquire);
    {
        std::lock_guard lock(ts.req_mutex);
        const uint32_t sb_idx = 1u - ts.active_idx.load(std::memory_order_relaxed);
        const uint64_t cur_epoch = ts.param_epoch.load(std::memory_order_acquire);
        if (ts.standby_valid && ts.standby_spec == spec && ts.standby_param_epoch == cur_epoch &&
            ts.pending_standby_idx == sb_idx && !ts.has_pending_standby) {
            return;
        }
        const uint64_t gen = next_gen_.fetch_add(1, std::memory_order_relaxed);
        ts.pending_standby_gen = gen;
        ts.pending_standby_idx = sb_idx;
        ts.pending_standby_spec = spec;
        ts.standby_spec = spec;
        ts.standby_param_epoch = cur_epoch;
        ts.has_pending_standby = true;
        ts.standby_valid = true;
        ts.standby_gen.store(gen, std::memory_order_release);
    }
    notify_worker();
}

void AudioStreamPool::launch(int slot, const AudioStreamSpec& spec) {
    if (slot < 0 || slot >= kMaxTracks) return;
    auto* ts_ptr = slots_[slot].load(std::memory_order_acquire);
    if (!ts_ptr) return;
    auto& ts = *ts_ptr;
    {
        std::lock_guard lock(ts.req_mutex);
        const uint32_t cur_idx = ts.active_idx.load(std::memory_order_relaxed);
        const uint32_t sb_idx = 1u - cur_idx;
        const uint64_t sb_gen = ts.standby_gen.load(std::memory_order_acquire);
        const uint64_t cur_epoch = ts.param_epoch.load(std::memory_order_acquire);
        if (ts.standby_valid && sb_gen != 0 && ts.standby_spec == spec &&
            ts.standby_param_epoch == cur_epoch && ts.pending_standby_idx == sb_idx) {
            // Promote pre-buffered standby channel immediately!
            ts.active_idx.store(sb_idx, std::memory_order_release);
            ts.active_gen.store(sb_gen, std::memory_order_release);
            ts.standby_gen.store(0, std::memory_order_release);
            ts.standby_valid = false;
            ts.has_pending_active = false;
            // If standby was still pending open, transfer it to active pending
            if (ts.has_pending_standby) {
                ts.pending_active_gen = ts.pending_standby_gen;
                ts.pending_active_idx = sb_idx;
                ts.pending_active_spec = ts.pending_standby_spec;
                ts.has_pending_active = true;
                ts.has_pending_standby = false;
            }
        } else {
            // Switch to alternate channel so stale audio in cur_idx cannot bleed
            const uint32_t new_idx = sb_idx;
            const uint64_t gen = next_gen_.fetch_add(1, std::memory_order_relaxed);
            ts.active_idx.store(new_idx, std::memory_order_release);
            ts.active_gen.store(gen, std::memory_order_release);
            ts.standby_gen.store(0, std::memory_order_release);
            ts.standby_valid = false;
            ts.has_pending_standby = false;
            ts.pending_active_gen = gen;
            ts.pending_active_idx = new_idx;
            ts.pending_active_spec = spec;
            ts.has_pending_active = true;
        }
    }
    notify_worker();
}

void AudioStreamPool::set_stretch_params(int slot, float tempo_ratio, float pitch_ratio, AudioStretchMode mode) {
    if (slot < 0 || slot >= kMaxTracks) return;
    auto* ts_ptr = slots_[slot].load(std::memory_order_acquire);
    if (!ts_ptr) return;
    const float tr = std::isfinite(tempo_ratio) ? std::clamp(tempo_ratio, 0.25f, 4.0f) : 1.0f;
    const float pr = std::isfinite(pitch_ratio) ? std::clamp(pitch_ratio, 0.0625f, 16.0f) : 1.0f;
    const uint8_t sm = uint8_t(mode);
    const float old_tr = ts_ptr->tempo_ratio.load(std::memory_order_relaxed);
    const float old_pr = ts_ptr->pitch_ratio.load(std::memory_order_relaxed);
    const uint8_t old_sm = ts_ptr->stretch_mode.load(std::memory_order_relaxed);
    if (std::abs(tr - old_tr) < 1e-5f && std::abs(pr - old_pr) < 1e-5f && sm == old_sm) return;
    ts_ptr->tempo_ratio.store(tr, std::memory_order_relaxed);
    ts_ptr->pitch_ratio.store(pr, std::memory_order_relaxed);
    ts_ptr->stretch_mode.store(sm, std::memory_order_relaxed);
    ts_ptr->param_epoch.fetch_add(1, std::memory_order_release);
}

void AudioStreamPool::stop(int slot) {
    if (slot < 0 || slot >= kMaxTracks) return;
    auto* ts_ptr = slots_[slot].load(std::memory_order_acquire);
    if (!ts_ptr) return;
    auto& ts = *ts_ptr;
    ts.active_gen.store(0, std::memory_order_release);
    {
        std::lock_guard lock(ts.req_mutex);
        ts.has_pending_active = false;
    }
    notify_worker();
}

void AudioStreamPool::stop_all() {
    for (int i = 0; i < kMaxTracks; ++i) {
        if (slots_[i].load(std::memory_order_acquire)) stop(i);
    }
}

void AudioStreamPool::render_block(int slot, float* left, float* right, uint32_t frames) {
    auto* ts_ptr = (slot >= 0 && slot < kMaxTracks) ? slots_[slot].load(std::memory_order_acquire) : nullptr;
    if (!ts_ptr) {
        std::fill_n(left, frames, 0.0f);
        std::fill_n(right, frames, 0.0f);
        return;
    }
    auto& ts = *ts_ptr;
    const uint64_t gen = ts.active_gen.load(std::memory_order_acquire);
    if (gen == 0) {
        std::fill_n(left, frames, 0.0f);
        std::fill_n(right, frames, 0.0f);
        return;
    }
    const uint32_t idx = ts.active_idx.load(std::memory_order_acquire);
    auto& ch = ts.channels[idx];
    if (ch.generation.load(std::memory_order_acquire) != gen) {
        std::fill_n(left, frames, 0.0f);
        std::fill_n(right, frames, 0.0f);
        if (!ch.failed.load(std::memory_order_acquire)) {
            underruns_.fetch_add(1, std::memory_order_relaxed);
            notify_worker();
        }
        return;
    }
    const uint32_t r = ch.read_pos.load(std::memory_order_relaxed);
    const uint32_t w = ch.write_pos.load(std::memory_order_acquire);
    const uint32_t avail = w - r;
    const uint32_t n = std::min(frames, avail);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t pos = (r + i) & Channel::kMask;
        left[i] = ch.ring[pos * 2];
        right[i] = ch.ring[pos * 2 + 1];
    }
    if (n) ch.read_pos.store(r + n, std::memory_order_release);
    if (n < frames) {
        std::fill_n(left + n, frames - n, 0.0f);
        std::fill_n(right + n, frames - n, 0.0f);
        if (!ch.eof.load(std::memory_order_acquire) && !ch.failed.load(std::memory_order_acquire)) {
            underruns_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if ((avail - n) < (kRingFrames / 2) && !ch.eof.load(std::memory_order_acquire)) {
        notify_worker();
    }
}

bool AudioStreamPool::active(int slot) const {
    auto* ts_ptr = (slot >= 0 && slot < kMaxTracks) ? slots_[slot].load(std::memory_order_acquire) : nullptr;
    return ts_ptr && ts_ptr->active_gen.load(std::memory_order_acquire) != 0;
}

bool AudioStreamPool::eof(int slot) const {
    auto* ts_ptr = (slot >= 0 && slot < kMaxTracks) ? slots_[slot].load(std::memory_order_acquire) : nullptr;
    if (!ts_ptr) return true;
    const auto& ts = *ts_ptr;
    const uint64_t gen = ts.active_gen.load(std::memory_order_acquire);
    if (!gen) return true;
    const auto& ch = ts.channels[ts.active_idx.load(std::memory_order_acquire)];
    return ch.generation.load(std::memory_order_acquire) == gen &&
           ch.eof.load(std::memory_order_acquire) != 0 &&
           ch.read_pos.load(std::memory_order_acquire) == ch.write_pos.load(std::memory_order_acquire);
}

std::string AudioStreamPool::last_error(int slot) const {
    auto* ts_ptr = (slot >= 0 && slot < kMaxTracks) ? slots_[slot].load(std::memory_order_acquire) : nullptr;
    if (!ts_ptr) return {};
    std::lock_guard lock(ts_ptr->req_mutex);
    return ts_ptr->last_error;
}

void AudioStreamPool::wait_primed(int slot, uint32_t min_frames, int timeout_ms) {
    auto* ts_ptr = (slot >= 0 && slot < kMaxTracks) ? slots_[slot].load(std::memory_order_acquire) : nullptr;
    if (!ts_ptr) return;
    notify_worker();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    auto& ts = *ts_ptr;
    while (std::chrono::steady_clock::now() < deadline) {
        const uint64_t gen = ts.active_gen.load(std::memory_order_acquire);
        if (!gen) return;
        const auto& ch = ts.channels[ts.active_idx.load(std::memory_order_acquire)];
        if (ch.generation.load(std::memory_order_acquire) == gen) {
            const uint32_t avail = ch.write_pos.load(std::memory_order_acquire) -
                                   ch.read_pos.load(std::memory_order_acquire);
            if (avail >= min_frames || ch.eof.load(std::memory_order_acquire) ||
                ch.failed.load(std::memory_order_acquire)) {
                return;
            }
        }
        notify_worker();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void AudioStreamPool::worker_loop() {
#if defined(__linux__)
    pthread_setname_np(pthread_self(), "0lab-wav-io");
#endif
    while (!quitting_.load(std::memory_order_acquire)) {
        work_pending_.store(false, std::memory_order_release);
        bool more_work = false;

        for (int i = 0; i < kMaxTracks; ++i) {
            auto* ts = slots_[i].load(std::memory_order_acquire);
            if (!ts) continue;

            // 1. Copy out any pending open requests under the brief req_mutex.
            bool do_active = false, do_standby = false;
            uint64_t a_gen = 0, s_gen = 0;
            uint32_t a_idx = 0, s_idx = 1;
            AudioStreamSpec a_spec, s_spec;
            {
                std::lock_guard lock(ts->req_mutex);
                if (ts->has_pending_active) {
                    do_active = true;
                    a_gen = ts->pending_active_gen;
                    a_idx = ts->pending_active_idx;
                    a_spec = ts->pending_active_spec;
                    ts->has_pending_active = false;
                }
                if (ts->has_pending_standby) {
                    do_standby = true;
                    s_gen = ts->pending_standby_gen;
                    s_idx = ts->pending_standby_idx;
                    s_spec = ts->pending_standby_spec;
                    ts->has_pending_standby = false;
                }
            }

            const float tr = ts->tempo_ratio.load(std::memory_order_relaxed);
            const float pr = ts->pitch_ratio.load(std::memory_order_relaxed);
            const auto sm = static_cast<AudioStretchMode>(ts->stretch_mode.load(std::memory_order_relaxed));
            if (do_active) {
                std::string err;
                ts->channels[a_idx].open_worker(a_spec, a_gen, err);
                {
                    std::lock_guard lock(ts->req_mutex);
                    ts->last_error = std::move(err);
                }
                if (ts->channels[a_idx].fill_worker(tr, pr, sm, 2048)) more_work = true;
            }
            if (do_standby) {
                // Only open standby if it is still not the active channel
                if (s_idx != ts->active_idx.load(std::memory_order_acquire) ||
                    ts->active_gen.load(std::memory_order_acquire) == 0) {
                    std::string err;
                    ts->channels[s_idx].open_worker(s_spec, s_gen, err);
                    if (ts->channels[s_idx].fill_worker(tr, pr, sm, 2048)) more_work = true;
                }
            }

            // 2. Service active & standby channels, and close stopped channels.
            const uint64_t cur_active_gen = ts->active_gen.load(std::memory_order_acquire);
            const uint32_t cur_active_idx = ts->active_idx.load(std::memory_order_acquire);
            const uint64_t cur_sb_gen = ts->standby_gen.load(std::memory_order_acquire);

            for (uint32_t c = 0; c < 2; ++c) {
                auto& ch = ts->channels[c];
                const bool is_live_active = (cur_active_gen != 0 && c == cur_active_idx && ch.worker_gen == cur_active_gen);
                const bool is_live_sb = (cur_sb_gen != 0 && c != cur_active_idx && ch.worker_gen == cur_sb_gen);
                if (is_live_active || is_live_sb) {
                    if (ch.fill_worker(tr, pr, sm, 1024)) more_work = true;
                } else if (ch.open) {
                    ch.close_worker();
                }
            }
        }

        if (!more_work && !work_pending_.load(std::memory_order_acquire) &&
            !quitting_.load(std::memory_order_acquire)) {
            std::unique_lock lock(wake_mutex_);
            wake_cv_.wait_for(lock, std::chrono::milliseconds(5), [this] {
                return quitting_.load(std::memory_order_acquire) ||
                       work_pending_.load(std::memory_order_acquire);
            });
        }
    }
    // Close all open files cleanly on exit
    for (int i = 0; i < kMaxTracks; ++i) {
        if (auto* ts = slots_[i].load(std::memory_order_acquire)) {
            ts->channels[0].close_worker();
            ts->channels[1].close_worker();
        }
    }
}

} // namespace model
