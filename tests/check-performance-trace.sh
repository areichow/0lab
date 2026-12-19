#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
cat > "$scratch/test.cpp" <<'CPP'
#define ZEROACID_PERF_TRACE
#include "src/platform/performance_trace.h"
#include <cstdlib>
int main(int argc, char**) {
    const unsigned count = argc == 1 ? 100 : 40000;
    for (unsigned i = 0; i < count; ++i) performance_trace::value(performance_trace::QueueDepth, i);
    ++performance_trace::samples.lock_misses;
}
CPP
"${CXX:-c++}" -std=c++17 -O2 -pthread -I"$root" "$scratch/test.cpp" -o "$scratch/test"
"$scratch/test" 2>"$scratch/small"
"$scratch/test" large 2>"$scratch/large"
grep -Eq 'metric=queue_depth_frames count=100 stored=100 min=0 p50=49 p95=94 p99=98 max=99 lock_misses=1' "$scratch/small"
grep -Eq 'metric=queue_depth_frames count=40000 stored=32768 min=0 .* max=39999 lock_misses=1' "$scratch/large"
echo 'Trace quantiles, truncation and full-stream extrema passed'

cat > "$scratch/depth.cpp" <<'CPP'
#include "src/platform/audio_queue_depth.h"
#include "src/platform/audio_wake.h"
#include "src/model/midi_timeline.h"
#include <cassert>
#include <chrono>

int main() {
#ifdef __linux__
    platform::AudioWake wake(true);
    assert(wake.available() && !wake.wait(0));
    wake.signal();
    wake.signal();
    assert(wake.wait(0) && !wake.wait(0));
    platform::AudioWake disabled(false);
    assert(!disabled.available());
#endif
    using platform::AudioQueueDepth;
    using namespace std::chrono_literals;
    const auto start = AudioQueueDepth::Clock::time_point{};
    AudioQueueDepth depth(start);
    model::MidiTimeline timeline;
    constexpr uint32_t block = 256;
    const auto fill = [&] {
        while (timeline.rendered - timeline.presented < depth.blocks() * block)
            timeline.rendered += block;
    };
    fill();
    assert(timeline.rendered == AudioQueueDepth::floor * block);
    depth.late(start, 100);
    assert(depth.blocks() == AudioQueueDepth::steady_limit);
    depth.transition(start);
    fill();
    const auto rendered = timeline.rendered.load();
    assert(rendered == AudioQueueDepth::ceiling * block);
    depth.update(start + 999ms);
    assert(depth.blocks() == AudioQueueDepth::ceiling);
    depth.update(start + 1s);
    assert(depth.blocks() == AudioQueueDepth::steady_limit);
    timeline.presented += block;
    fill();
    assert(timeline.rendered == rendered);
    timeline.presented += block;
    fill();
    assert(timeline.rendered == rendered + block);
    assert(timeline.rendered - timeline.presented == depth.blocks() * block);
    for (unsigned i = 2; i <= AudioQueueDepth::ceiling + 1; ++i)
        depth.update(start + i * 1s);
    assert(depth.blocks() == AudioQueueDepth::floor);
}
CPP
"${CXX:-c++}" -std=c++17 -O2 -pthread -I"$root" "$scratch/depth.cpp" -o "$scratch/depth"
"$scratch/depth"
echo 'Audio wake, queue growth, decay and timeline alignment passed'

cat > "$scratch/log.cpp" <<'CPP'
#define ZEROACID_PERF_TRACE
#include "src/platform/audio_trace_log.h"
#include <cassert>

int main() {
    performance_trace::AudioEventRing<unsigned, 2> ring;
    ring.push(11);
    ring.push(12);
    ring.push(99);
    assert(ring.dropped() == 1);
    unsigned next = 11;
    ring.drain([&](auto value) { assert(value == next++); });
    ring.push(13);
    ring.drain([&](auto value) { assert(value == next++); });
    assert(next == 14);

    performance_trace::PatternHolds holds;
    platform::AudioTraceLog log(holds);
    holds.push({105, 120, "model.cpp", 42, 3});
    log.events.callbacks.push({130, 131, 132, 0, 256, 0});
    log.events.pulse.push(140);
    log.push(platform::AudioTraceLog::Depth{100, 768, 512});
    log.push(platform::AudioTraceLog::Window{50, 150, 45, 8, 1, 256, 2, 768, 0});
}
CPP
"${CXX:-c++}" -std=c++17 -O2 -pthread -I"$root" "$scratch/log.cpp" -o "$scratch/log"
"$scratch/log" 2>"$scratch/log-output"
cat > "$scratch/log-expected" <<'EXPECTED'
Audio depth time_us=100 target=768 queued=512
Audio window start_us=50 end_us=150 renders=8 busy=1 peak_us=45 missed=256
Audio health end_us=150 pulse_underflows=2 target=768 midi_ring_overflows=0
Audio hold acquired=105 releasing=120 tid=3 site=model.cpp:42
Audio callback start=130 signal=131 end=132 queued=0 requested=256 supplied=0
Audio pulse underflow time=140
Audio events dropped holds_total=0 renders=0 wakes=0 callbacks=0 pulse=0 ALSA poll_xruns=0 broken_pipe_writes=0
EXPECTED
diff -u <(head -n 3 "$scratch/log-expected") <(grep -E '^Audio (depth|window|health)' "$scratch/log-output")
diff -u <(tail -n +4 "$scratch/log-expected" | sort) <(grep -E '^Audio (hold|callback|pulse|events)' "$scratch/log-output" | sort)
echo 'Audio trace worker drains ordered diagnostics at shutdown'
