#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
c++ -std=c++17 -pthread -DUSE_DESKTOP=1 -Isrc/platform tests/system-controls.cpp src/platform/system_controls.cpp -o "$scratch/test"
cat > "$scratch/pactl" <<'PY'
#!/usr/bin/env python3
import os, pathlib, sys
assert os.environ['LC_ALL'] == 'C'
p = pathlib.Path(os.environ['STATE'])
volume, mute = map(int, p.read_text().split())
args = sys.argv[1:]
if args[0] == 'get-default-sink': print('active-output')
else:
    assert args[1] == 'active-output'
    if args[0] == 'get-sink-volume': print(f'Volume: front-left: 65536 / {volume}% / 0 dB')
    elif args[0] == 'get-sink-mute': print('Mute: ' + ('yes' if mute else 'no'))
    elif args[0] == 'set-sink-volume': volume = int(args[2][:-1])
    elif args[0] == 'set-sink-mute': mute ^= 1
    else: raise AssertionError(args)
p.write_text(f'{volume} {mute}')
PY
chmod +x "$scratch/pactl"
printf '98 0' > "$scratch/state"
PATH="$scratch:$PATH" STATE="$scratch/state" LC_ALL=C "$scratch/test" > "$scratch/result"
printf 'System volume 100%%\nSystem volume 95%%\nSystem audio muted\nSystem volume 95%%\n' > "$scratch/expected"
diff -u "$scratch/expected" "$scratch/result"
printf 'system control worker checks passed\n'
