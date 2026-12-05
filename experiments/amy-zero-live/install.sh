#!/usr/bin/env bash
set -euo pipefail
src=experiments/amy-zero-live
bundle=$(mktemp -d)
trap 'rm -rf -- "$bundle"' EXIT
install -m 755 build/amy-zero-live/amy-zero-live "$bundle/amy-lab"
install -m 755 "$src/start" "$bundle/start"
(cd "$bundle" && sha256sum amy-lab start > SHA256SUMS)
printf '%s\n' 'AMY Lab 0.2.0' > "$bundle/VERSION"
remote=$(cat <<'REMOTE'
set -eu
test "$(id -un)" = rev
test "$(uname -m)" = aarch64
umask 077
exec 9>"/run/user/$(id -u)/amy-lab.lock"
flock -n 9 || { echo 'Quit AMY Lab before installing' >&2; exit 1; }
if pgrep -x amy-zero-live >/dev/null; then echo 'Another Zero trial is active' >&2; exit 1; fi
parent="$HOME/.local/opt"
mkdir -p "$parent"
stage=$(mktemp -d "$parent/.amy-lab.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
tar -xf - -C "$stage"
(cd "$stage" && sha256sum -c SHA256SUMS)
dest="$parent/amy-lab"
mkdir -p "$dest"
for file in amy-lab start VERSION SHA256SUMS; do
    mv -f -- "$stage/$file" "$dest/$file"
done
(cd "$dest" && cat VERSION && sha256sum -c SHA256SUMS && sha256sum amy-lab && stat -c '%U %a %n' amy-lab start)
REMOTE
)
tar -C "$bundle" -cf - amy-lab start VERSION SHA256SUMS |
    ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=5 rev@zero "$remote"
