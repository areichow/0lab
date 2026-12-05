#!/usr/bin/env python3
"""Exercise the SDL callback twice and compare its recorded PCM."""
import array
import math
import os
import subprocess

root = "build/amy-live"
env = dict(os.environ, SDL_AUDIODRIVER="dummy")
processes = [subprocess.Popen([f"{root}/amy-live", mode, f"{root}/{name}.raw"], env=env,
                              stdout=subprocess.PIPE, text=True)
             for mode, name in [("--phrase-test", "phrase"), ("--phrase-reference", "reference")]]
for proc in processes:
    output, _ = proc.communicate()
    print(output, end="")
    assert proc.returncode == 0 and "input_queue_overflows=0" in output and "capture_errors=0" in output

def load(name):
    samples = array.array("h")
    with open(f"{root}/{name}.raw", "rb") as source:
        samples.frombytes(source.read())
    return samples

def window(samples, start, end):
    return samples[int(start * 44100) * 2:int(end * 44100) * 2]

def rms(samples):
    assert samples
    return math.sqrt(sum(x*x for x in samples)/len(samples))

played, reference = load("phrase"), load("reference")
quiet = rms(window(played, 1.5, 2.0))
loop = rms(window(played, 4.05, 4.20))
a = window(played, 4.30, 4.40)
b = window(reference, 4.30, 4.40)
assert len(a) == len(b) and len(a)>0
layer_difference = rms([x-y for x,y in zip(a,b)])
print(f"PCM: post-release quiet RMS={quiet:.1f}, next-loop A RMS={loop:.1f}, live B difference RMS={layer_difference:.1f}")
assert quiet < 1 and loop > 100 and layer_difference > 100
