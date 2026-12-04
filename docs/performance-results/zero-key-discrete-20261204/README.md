# Physical Zero: discrete cutoff checkpoints

These captures are a partial keyboard investigation, not a completed input
qualification. Each case started a fresh process with a disposable home,
configuration and busy scene, and a virtual evdev keyboard started before the
app. Playing cases sent Space and the initial screenshots show the green playing
indicator. Each then captured the initial 303A Params screen and sent seven
separate D presses, capturing after each. Screenshots were compared to the
visually checked crops in `tests/zero-key-reference`; `results.json` records each
expected value and comparison. A driver acknowledgment alone was not counted as
an observation. The initial captures were made with a development runner using
the same sequence; the committed fixture makes the comparison repeatable.

| Check | Control stopped | Candidate stopped | Control playing | Candidate playing |
| --- | --- | --- | --- | --- |
| Transport indicator | Pass | Pass | Pass | Pass |
| Initial 800 Hz and seven D edits (895, 991, 1086, 1181, 1277, 1372, 1467 Hz) | 8/8 | 8/8 | 8/8 | 8/8 |
| Modifier release, drum edits, auto-repeat, one-shot hold, help/quit/relaunch | Not tested | Not tested | Not tested | Not tested |

Control `cb11cbe` SHA-256 `921508d6b3d2c5d36eb4d7a5f0042e49d157ee4e0cc3eb7e429b898a6df73050`;
candidate `d2d9c9f` SHA-256 `6ed8956f2742b9307774ea83c51372a01e2f171baca7eac30aa3ac65949244a1`.
APPLaunch was active after each of the four captures. A subsequent fixture verification was interrupted by an SSH banner timeout after four screenshots. Its cleanup could not reconnect to restore APPLaunch. After connectivity returned, the interrupted test unit was stopped and APPLaunch was restored and verified active. The system journal shows the same boot throughout the run and records a launcher restart after each of the four captures; those restarts explain the repeated launcher startup sounds. SSH authentication slowed and timed out, but the logs inspected do not establish why. The results do not establish keyboard
reliability for the remaining workflows or justify a full no-regression claim.
See `tests/zero-key-reference/README.md` for the reproduction commands and
fixture limitations.

## Committed-runner retry

After the device returned, a precheck showed `rev`, `zero`, `aarch64`, an active
APPLaunch and no ZeroAcid process. A five-minute device-side systemd timer named
`zero-key-watchdog` was armed to stop `zero-key-discrete-*.service` and start
APPLaunch. The exact fixture invocation was:

```sh
python3 tests/zero-key-discrete.py /tmp/zeroacid-qualify/zeroacid playing /tmp/zero-key-candidate-playing-verify
```

The runner exited nonzero (Python traceback, status 1) before transferring its
first screenshot. Its `ls -t .../Pictures/Screenshots/*.png | head -1` SSH
command failed with `Connection timed out during banner exchange` and status
255. The driver wait then timed out, and the cleanup SSH commands encountered
the same banner timeout. No `results.json` was produced. This is not a measured
screenshot mismatch or evidence of a wrong app state. An immediate separate
cleanup attempt also timed out. The watchdog was confirmed active before the
failure; its actual execution and launcher status require verification after
connectivity returns. The existing four capture sets above are unchanged.
After the timer deadline, a status check instead failed with `ssh: connect to
host zero port 22: No route to host`; the launcher and watchdog state remain
unconfirmed. The first missing case on recovery is the committed-runner
candidate-playing verification.

After SSH returned, boot history showed a new boot at 17:28:49, during the
failed verification. The preceding boot's final recorded kernel message at
17:27:24 reported an MMC rescan worker blocked for over 120 seconds. The
previous journal shows the recovery timer was armed at 17:23:52, but does not
show its service running before the reboot. The current boot has a hardware
watchdog configured; the available logs do not establish the reset cause or
whether this test caused the MMC hang. No reboot command was issued by the
fixture. After reboot, APPLaunch was active, no ZeroAcid process or test unit
was present, and the installed executable retained SHA-256
`f181124f414874c502f922e90be9a555ea29dce49ae017c6c8ad7e9a896240be`.
A device-side user timer cannot be assumed to recover a kernel-level hang.
