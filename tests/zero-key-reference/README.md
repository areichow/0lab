# Rendered cutoff reference

These crops are from the visually inspected stopped-control screenshots in
`docs/performance-results/zero-key-discrete-20261204/control-stopped/`. The
transport crops are from the initial stopped and playing control screenshots.
The numbered images contain the cutoff value and `Hz` at screen coordinates
(14, 50)–(70, 62); the transport crops cover (150, 3)–(205, 19). Pixel equality
is deliberately strict: a different theme, font, resolution, or layout is a
failure requiring inspection, not evidence of an input failure by itself.

The busy scene starts at 800 Hz. The 303 cutoff descriptor has a step of
(2500 − 60) / 128 Hz, and each D invokes five steps. The displayed values are
800, 895, 991, 1086, 1181, 1277, 1372, and 1467 Hz. This fixture covers only
discrete cutoff edits and transport state; it is not a complete keyboard
qualification.

On the workstation, with Python Pillow, SSH credentials and host keys configured,
python3-evdev installed on the Zero, and the two binaries at the paths below:

```sh
python3 tests/zero-key-discrete.py /tmp/zeroacid-qualify/zeroacid-cb11cbe-before stopped /tmp/control-stopped-new
python3 tests/zero-key-discrete.py /tmp/zeroacid-qualify/zeroacid stopped /tmp/candidate-stopped-new
python3 tests/zero-key-discrete.py /tmp/zeroacid-qualify/zeroacid-cb11cbe-before playing /tmp/control-playing-new
python3 tests/zero-key-discrete.py /tmp/zeroacid-qualify/zeroacid playing /tmp/candidate-playing-new
```

Output directories must not exist. The script checks for an active ZeroAcid or
original key driver, starts a virtual evdev keyboard before the executable, uses
a fresh data/config/home with the fixed busy scene, and restores APPLaunch in a
cleanup block. It captures each rendered checkpoint and emits `results.json`;
exit status is nonzero if a reference differs. Review differing screenshots.
A network failure can prevent its cleanup from restoring APPLaunch; restore it manually after reconnecting. The end-to-end fixture verification was interrupted by an SSH outage. Do not run it during another test; its process check cannot detect every possible
unrelated test. The remote disposable files remain in `/tmp` for inspection.
