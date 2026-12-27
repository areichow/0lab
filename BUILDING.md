# Building and releasing 0lab

Run commands from the repository root. Builds use CMake 3.31 or newer and Ninja Multi-Config. A first configure can download dependencies, including LVGL; the CardputerZero cross build can also download its BSP, fmt, and miniaudio. Preserve `.cache/` and `build/` when troubleshooting. See `docs/rev12-build.md` for an example of dependency pins and toolchain versions.

## Desktop simulator

Install a C/C++ compiler, CMake, Ninja, and SDL2, FreeType, libpng, libjpeg, zlib, libarchive (libarchive-dev on Debian), and fmt development libraries. Linux also needs the Lilv and LV2 development headers, named `liblilv-dev` and `lv2-dev` on Debian. On Linux x86-64:

```sh
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/0lab
```

Use `linux-x86-64-rel` and `Release/0lab` for an optimized build. `--editor-240` selects the compact 240×135 editor; the default is 320×170.

The other desktop configure presets are `darwin-arm64` (Apple Silicon), `darwin-x86-64` (Intel Mac), `win32-msvc`, and `win32-mingw64`. Select the appropriate native compiler and dependencies. Windows presets use vcpkg via `VCPKG_ROOT`; MSVC requires its developer environment and MinGW requires the corresponding toolchain. For each preset, configure with `cmake --preset <name>` and build with `cmake --build --preset <name>-dbg` or `<name>-rel`. The MinGW preset does not explicitly set `USE_DESKTOP`; confirm the CMake cache has `USE_DESKTOP=ON`. Executables are under the preset's `build/` directory, in `Debug` or `Release`. These presets exist but have not all been verified as part of this documentation change.

## CardputerZero

For a Linux x86-64 cross build, put `aarch64-linux-gnu-gcc` and `aarch64-linux-gnu-g++` on `PATH`. Install the same architecture-independent Lilv and LV2 development headers on the Linux cross-build host. The arm64 link uses the BSP Lilv runtime. The `cp0-cross` preset uses the BSP sysroot at `.cache/sdk_bsp-src` and fetches it if missing. Configure, build Release, and package in one command:

```sh
cmake --workflow --preset cp0-cross-package
```

The package is written to `dist/0lab_<version>_<revision>_arm64.deb`. For a build without packaging, use `cmake --preset cp0-cross` followed by `cmake --build --preset cp0-cross-dbg` or `cp0-cross-rel`. The `cp0-native` preset is for building directly on a compatible CardputerZero Linux environment: configure with `cmake --preset cp0-native`, then build with `cmake --build --preset cp0-native-rel` (or `cp0-native-dbg`). It does not cross compile.

Inspect and validate a package before release, substituting the actual filename:

```sh
dpkg-deb -f dist/0lab_0.3.0_rev41_arm64.deb Package Version Architecture
dpkg-deb -c dist/0lab_0.3.0_rev41_arm64.deb
cmake -DPACKAGE_FILE=dist/0lab_0.3.0_rev41_arm64.deb -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake
```

The package installs `/usr/bin/0lab`, assets, `/etc/0lab.conf`, and an APPLaunch entry (declaring `Replaces: zeroacid` / `Conflicts: zeroacid`). Device installation and audio, keyboard, and performance checks require a physical Zero. `deploy.sh` is a device deployment helper, not a GitHub release tool.

## Version and revision

The application version is `project(0lab VERSION ...)` in `CMakeLists.txt`; keep `app-builder.json`'s `version` in sync. The Debian revision defaults to `APP_DEBIAN_REVISION` in `cmake/cm0-package.cmake`. For example, application version `0.3.0` and revision `rev41` produce Debian version `0.3.0-rev41` and filename `0lab_0.3.0_rev41_arm64.deb`.

For each new package release, advance the revision and commit that change along with the release source. Change the application version when appropriate and keep the manifest aligned. CMake caches the revision: changing the file's default does not replace an existing cache value. Set it explicitly on the existing build before packaging, for example:

```sh
cmake --preset cp0-cross -DAPP_DEBIAN_REVISION=rev14
cmake --workflow --preset cp0-cross-package
```

Check the resulting package version with `dpkg-deb -f` rather than relying on its filename. Avoid reusing a revision for different builds: CPack can overwrite the existing file. Builds are not currently guaranteed bit-for-bit reproducible across directories.

## GitHub releases

Build from the committed source that should be tagged, verify the package, then publish with `tools/publish.sh`:

```sh
./tools/publish.sh --dry-run
./tools/publish.sh --draft
./tools/publish.sh
```

`tools/publish.sh` reads `project(0lab VERSION ...)` from `CMakeLists.txt` and `APP_DEBIAN_REVISION` / `APP_DEBIAN_ARCHITECTURE` from `cmake/cm0-package.cmake`, validates `app-builder.json` and the matching `dist/0lab_<version>_<revision>_arm64.deb`, creates the `git archive` source snapshot and `SHA256SUMS`, tags `v<version>-<revision>`, pushes the commit and tag, and creates the GitHub release via `gh`.

For manual steps (for example, using rev14; replace the version and revision consistently):

```sh
git status --short --branch
git archive --format=tar.gz --prefix=zeroacid-0.2.1-rev14/ -o dist/zeroacid_0.2.1_rev14_source.tar.gz HEAD
(cd dist && sha256sum zeroacid_0.2.1_rev14_arm64.deb zeroacid_0.2.1_rev14_source.tar.gz > zeroacid_0.2.1_rev14_SHA256SUMS)
(cd dist && sha256sum -c zeroacid_0.2.1_rev14_SHA256SUMS)
```

A source snapshot from `git archive` contains committed files only. Make sure the package was built from that commit with no uncommitted source changes. Authenticate with `gh auth login` and push the release commit before publishing. Create an annotated tag and push it, then attach the package, source snapshot, and checksums to a GitHub release:

```sh
git tag -a v0.2.1-rev14 -m 'ZeroAcid 0.2.1 rev14'
git push origin HEAD
git push origin v0.2.1-rev14
gh release create v0.2.1-rev14 dist/zeroacid_0.2.1_rev14_arm64.deb dist/zeroacid_0.2.1_rev14_source.tar.gz dist/zeroacid_0.2.1_rev14_SHA256SUMS --verify-tag --title 'ZeroAcid 0.2.1 rev14' --generate-notes
```

Each new `.deb` gets its own revision and release command using the corresponding tag and filenames. Add `--draft` to review a release before publishing; remove it to publish immediately. GitHub automatically supplies source archives for the tag as well. Do not upload credentials or local reference checkouts.

The locally available rev13 `.deb` no longer matches the hash recorded in `dist/zeroacid_0.2.1_rev13_SHA256SUMS`. Its provenance and matching source snapshot need to be established before publishing that particular artifact; do not reuse the stale checksum.
