#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture and check the seven discrete cutoff edits on a physical Zero.

Run on the workstation from the repository root; see zero-key-reference/README.md.
This is a partial keyboard qualification, not the full keyboard workflow matrix.
"""
import argparse
import json
import pathlib
import shlex
import signal
import subprocess
import time

from PIL import Image, ImageChops

ROOT = pathlib.Path(__file__).resolve().parent.parent
SSH = ['ssh', '-F', '/dev/null', '-o', 'BatchMode=yes',
       '-o', 'StrictHostKeyChecking=yes', '-o', 'ConnectTimeout=5',
       '-o', 'ServerAliveInterval=5', '-o', 'ServerAliveCountMax=2']
EXPECTED = [800, 895, 991, 1086, 1181, 1277, 1372, 1467]
REF = ROOT / 'tests/zero-key-reference'


def remote(user, command, **kwargs):
    return subprocess.run(SSH + [user + '@zero', command], check=True, **kwargs)


def check_images(directory):
    results = []
    for index, value in enumerate(EXPECTED):
        with Image.open(directory / f'{index}.png') as image, Image.open(REF / f'{index}.png') as reference:
            crop = image.convert('RGB').crop((14, 50, 70, 62))
            passed = ImageChops.difference(crop, reference.convert('RGB')).getbbox() is None
        results.append({'input': 'initial' if index == 0 else 'D',
                        'expected_hz': value, 'observed': 'matches reference' if passed else 'different pixels',
                        'screenshot': f'{index}.png', 'pass': passed})
    return results


def main():
    signal.signal(signal.SIGTERM, lambda *_: (_ for _ in ()).throw(KeyboardInterrupt()))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', help='absolute executable path on Zero')
    parser.add_argument('mode', choices=['stopped', 'playing'])
    parser.add_argument('output', type=pathlib.Path, help='new output directory on workstation')
    args = parser.parse_args()
    if not args.executable.startswith('/'):
        parser.error('executable must be an absolute path')
    args.output.mkdir(parents=True, exist_ok=False)
    # Refuse to interrupt another active ZeroAcid or driver session.
    remote('rev', "! pgrep -x 0lab && ! pgrep -x zeroacid && ! pgrep -f '[z]ero-key-driver.py' && ! pgrep -f '/tmp/[z]ero-key-discrete-.*/driver.py'")
    remote('rev', 'systemctl --user is-active --quiet APPLaunch.service')
    digest = subprocess.check_output(SSH + ['rev@zero', 'sha256sum ' + shlex.quote(args.executable)], text=True).split()[0]
    base = '/tmp/zero-key-discrete-' + str(time.time_ns())
    unit = 'zero-key-discrete-' + str(time.time_ns())
    remote('rev', f'mkdir -p {base}/home {base}/config {base}/data/zeroacid')
    remote('rev', f'cat > {base}/data/zeroacid/baseline-busy.adv', input=(ROOT / 'docs/performance-results/zero-20261204/baseline-busy.adv').read_bytes())
    remote('rev', f'printf baseline-busy > {base}/data/zeroacid/current')
    remote('root', f'cat > {base}/driver.py', input=(ROOT / 'tests/zero-key-driver.py').read_bytes())
    driver = None
    launcher_stopped = False
    try:
        remote('rev', 'systemctl --user stop APPLaunch.service')
        launcher_stopped = True
        driver = subprocess.Popen(SSH + ['root@zero', f'python3 -u {base}/driver.py'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        if driver.stdout.readline().strip() != 'ready':
            raise RuntimeError('virtual keyboard did not become ready')
        remote('rev', f'systemd-run --user --unit={unit} --collect --setenv=HOME={base}/home --setenv=XDG_DATA_HOME={base}/data --setenv=XDG_CONFIG_HOME={base}/config {shlex.quote(args.executable)}')
        time.sleep(8)
        def key(command):
            driver.stdin.write(command + '\n')
            driver.stdin.flush()
            response = driver.stdout.readline().strip()
            if response != 'sent ' + command:
                raise RuntimeError('driver response: ' + response)
            time.sleep(.7)
        if args.mode == 'playing':
            key('space')
        for index in range(8):
            if index:
                key('d')
            key('sysrq')
            path = subprocess.check_output(SSH + ['rev@zero', f'ls -t {base}/home/Pictures/Screenshots/*.png | head -1'], text=True).strip()
            with (args.output / f'{index}.png').open('wb') as output:
                remote('rev', 'cat ' + shlex.quote(path), stdout=output)
    finally:
        try:
            if driver:
                driver.stdin.close()
                driver.wait(timeout=10)
        finally:
            try:
                subprocess.run(SSH + ['rev@zero', f'systemctl --user stop {unit}.service'], check=False)
            finally:
                if launcher_stopped:
                    remote('rev', 'systemctl --user start APPLaunch.service && systemctl --user is-active APPLaunch.service')
    results = check_images(args.output)
    with Image.open(args.output / '0.png') as image, Image.open(REF / (args.mode + '.png')) as reference:
        playing_ok = ImageChops.difference(image.convert('RGB').crop((150, 3, 205, 19)), reference.convert('RGB')).getbbox() is None
    results.insert(0, {'input': 'space' if args.mode == 'playing' else 'none', 'expected': args.mode, 'observed': 'matches transport reference' if playing_ok else 'different transport pixels', 'screenshot': '0.png', 'pass': playing_ok})
    report = {'executable': args.executable, 'sha256': digest, 'mode': args.mode,
              'initial_state': 'baseline-busy scene, 303A Params, cutoff 800 Hz',
              'checks': results, 'pass': all(item['pass'] for item in results)}
    (args.output / 'results.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    return 0 if report['pass'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
