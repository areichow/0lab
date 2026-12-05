"""Render and measure the timing demo through the production phrase and adapter."""
import array
import math
from pathlib import Path
import statistics
import subprocess
import wave

root = Path("build/amy-live")
names = ("mix", "a-bass31", "b-reference18", "a-pad1", "b-steeldrums17")


def measure(pcm, start, end):
    window = pcm[2 * start:2 * end]
    return math.sqrt(sum(sample * sample for sample in window) / len(window))


def attack_frame(step):
    return math.ceil(step * 5512.5 / 256) * 256


metrics = {}
for mode, name in enumerate(names):
    raw = subprocess.check_output([root / "render-demo", str(mode)])
    with wave.open(str(root / f"timing-demo-{name}.wav"), "wb") as output:
        output.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
        output.writeframes(raw)
    pcm = array.array("h", raw)
    peak = max(map(abs, pcm))
    if name.startswith("b-"):
        attacks = [measure(pcm, attack_frame(i), attack_frame(i)+882) for i in range(32)]
        gaps = [measure(pcm, attack_frame(i+1)-794, attack_frame(i+1)) for i in range(32)]
        decay = [20*math.log10(max(1,a)/max(1,g)) for a,g in zip(attacks,gaps)]
        print(f"{name}: weakest attack {min(attacks):.1f} RMS, "
              f"weakest/median/seam gap {min(decay):.1f}/{statistics.median(decay):.1f}/{decay[-1]:.1f} dB")
        metrics[name] = min(attacks), min(decay)
    else:
        early = measure(pcm,0,882)
        rest = measure(pcm,14994,16317)
        print(f"{name}: first 20 ms {early:.1f} RMS, 340–370 ms {rest:.1f} RMS, peak {peak}")
        metrics[name] = early, rest, peak

bass, rest, _ = metrics["a-bass31"]
assert bass > 200 and bass > 4 * metrics["a-pad1"][0] and rest < bass / 10
attack, gap = metrics["b-reference18"]
assert attack > 200 and gap >= 20
assert 0 < metrics["mix"][2] < 32767
