#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Bump 0lab's semantic version, build the ARM64 .deb, publish to GitHub via
# tools/publish.sh, and submit the version bump to the CardputerZero store
# via `czdev publish --deb <deb>`.
#
#  How to use
#
#  To publish 0.3.1 right now (uses the already-built dist/0lab_0.3.1_arm64.deb — add --allow-dirty if your unrelated AGENTS.md edit is still uncommitted):
#
#    ./tools/release.sh --no-bump --skip-build
#
#  For future releases:
#
#    ./tools/release.sh patch      # 0.3.1 -> 0.3.2 (default), build .deb, GitHub + czdev publish
#    ./tools/release.sh minor      # 0.3.1 -> 0.4.0 (alias: point)
#    ./tools/release.sh major      # 0.3.1 -> 1.0.0
#    ./tools/release.sh --dry-run  # preview without modifying or publishing
#
#  For a build-time override without editing files:
#
#    PKG_VERSION=0.3.2 cmake --workflow --preset cp0-cross-package
#

set -euo pipefail

gh auth setup-git
export GIT_CONFIG_COUNT=2
export GIT_CONFIG_KEY_0="url.https://github.com/.insteadOf"
export GIT_CONFIG_VALUE_0="git@github.com:"
export GIT_CONFIG_KEY_1="url.https://github.com/.insteadOf"
export GIT_CONFIG_VALUE_1="ssh://git@github.com/"

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

die() {
  printf 'Error: %s\n' "$*" >&2
  exit 1
}

log() {
  printf '\n==> %s\n' "$*"
}

need_cmd() {
  command -v "$1" >/dev/null 2>&1 || die "Required command not found: $1"
}

usage() {
  local current
  current="$("$ROOT/tools/bump-version.sh" --show)"
  cat <<EOF
Usage: ./tools/release.sh [patch|minor|major|point|point-point|<X.Y.Z>] [options]

Bumps the version (default: patch), commits the version bump, builds a fresh
ARM64 Debian package, publishes the release to GitHub via tools/publish.sh,
and runs \`czdev publish --deb <new-deb>\`.

Current version: ${current}

Bump targets:
  patch, point-point   Increment patch version (e.g. 0.3.1 -> 0.3.2) [default]
  minor, point         Increment minor/point version (e.g. 0.3.1 -> 0.4.0)
  major                Increment major version (e.g. 0.3.1 -> 1.0.0)
  <X.Y.Z>              Set an explicit semantic version

Options:
  --no-bump            Release the current version (${current}) without bumping
  --no-commit          Do not commit the version bump (implies --allow-dirty for publish)
  --skip-build         Reuse existing dist/0lab_<version>_arm64.deb instead of building
  --skip-github        Skip tools/publish.sh
  --skip-store         Skip \`czdev publish --deb ...\`
  --dry-run            Print the commands that would run without changing anything
  --draft              Forward --draft to tools/publish.sh
  --prerelease         Forward --prerelease to tools/publish.sh
  --title <text>       Forward --title to tools/publish.sh
  --prev-tag <tag>     Forward --prev-tag to tools/publish.sh (changelog base)
  --notes <text>       Forward --notes to tools/publish.sh
  --notes-file <path>  Forward --notes-file to tools/publish.sh
  --remote <name>      Forward --remote to tools/publish.sh
  --allow-dirty        Allow uncommitted tracked changes before release
  -h, --help           Show this help text
EOF
}

BUMP_TARGET="patch"
BUMP_SET=false
NO_BUMP=false
NO_COMMIT=false
SKIP_BUILD=false
SKIP_GITHUB=false
SKIP_STORE=false
DRY_RUN=false
ALLOW_DIRTY=false
CUSTOM_NOTES_SET=false
PREV_TAG_ARG=""
REMOTE_ARG=""
PUBLISH_ARGS=()

while (($# > 0)); do
  case "$1" in
    --no-bump)
      NO_BUMP=true
      shift
      ;;
    --no-commit)
      NO_COMMIT=true
      shift
      ;;
    --skip-build)
      SKIP_BUILD=true
      shift
      ;;
    --skip-github)
      SKIP_GITHUB=true
      shift
      ;;
    --skip-store)
      SKIP_STORE=true
      shift
      ;;
    --dry-run)
      DRY_RUN=true
      shift
      ;;
    --allow-dirty)
      ALLOW_DIRTY=true
      PUBLISH_ARGS+=(--allow-dirty)
      shift
      ;;
    --draft|--prerelease)
      PUBLISH_ARGS+=("$1")
      shift
      ;;
    --title)
      (($# >= 2)) || die "$1 requires an argument"
      PUBLISH_ARGS+=("$1" "$2")
      shift 2
      ;;
    --prev-tag)
      (($# >= 2)) || die "$1 requires an argument"
      PREV_TAG_ARG="$2"
      PUBLISH_ARGS+=("$1" "$2")
      shift 2
      ;;
    --notes|--notes-file)
      (($# >= 2)) || die "$1 requires an argument"
      CUSTOM_NOTES_SET=true
      PUBLISH_ARGS+=("$1" "$2")
      shift 2
      ;;
    --remote)
      (($# >= 2)) || die "$1 requires an argument"
      REMOTE_ARG="$2"
      PUBLISH_ARGS+=("$1" "$2")
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    -*)
      die "Unknown option: $1 (try --help)"
      ;;
    *)
      if [[ "$BUMP_SET" == true ]]; then
        die "Unexpected extra argument: $1"
      fi
      BUMP_TARGET="$1"
      BUMP_SET=true
      shift
      ;;
  esac
done

if [[ "$NO_BUMP" == true && "$BUMP_SET" == true ]]; then
  die "Cannot combine --no-bump with bump target '${BUMP_TARGET}'"
fi

need_cmd git
if [[ "$SKIP_BUILD" == false ]]; then
  need_cmd cmake
  need_cmd cpack
  need_cmd dpkg-deb
fi
if [[ "$SKIP_STORE" == false && "$DRY_RUN" == false ]]; then
  need_cmd czdev
fi

CURRENT_VERSION="$("$ROOT/tools/bump-version.sh" --show)"
if [[ "$NO_BUMP" == true ]]; then
  TARGET_VERSION="$CURRENT_VERSION"
else
  TARGET_VERSION="$("$ROOT/tools/bump-version.sh" "$BUMP_TARGET" --dry-run)"
fi

DEB_REL="dist/0lab_${TARGET_VERSION}_arm64.deb"

log "Release plan"
printf '  Current version: %s\n' "$CURRENT_VERSION"
printf '  Target version:  %s\n' "$TARGET_VERSION"
printf '  Package:         %s\n' "$DEB_REL"
printf '  GitHub publish:  %s\n' "$( [[ "$SKIP_GITHUB" == false ]] && echo "yes (tools/publish.sh)" || echo "skipped" )"
printf '  CZ store publish:   %s\n' "$( [[ "$SKIP_STORE" == false ]] && echo "yes (czdev publish --deb ${DEB_REL})" || echo "skipped" )"

if [[ "$DRY_RUN" == true ]]; then
  log "Dry run — commands that would be executed"
  if [[ "$NO_BUMP" == false ]]; then
    printf '  ./tools/bump-version.sh %q\n' "$BUMP_TARGET"
    if [[ "$NO_COMMIT" == false ]]; then
      printf '  git add -- CMakeLists.txt app-builder.json src/view/screens/splash_canvas.h README.md\n'
      printf '  git commit -m %q\n' "Release ${TARGET_VERSION}"
    fi
  fi
  if [[ "$SKIP_BUILD" == false ]]; then
    printf '  cmake --preset cp0-cross -DAPP_DEBIAN_REVISION=\n'
    printf '  cmake --build --preset cp0-cross-rel\n'
    printf '  cpack --preset cp0-cross-deb\n'
    printf '  dpkg-deb -f %q Package Version Architecture\n' "$DEB_REL"
    printf '  cmake -DPACKAGE_FILE=%q -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake\n' "$DEB_REL"
  fi
  if [[ "$SKIP_GITHUB" == false ]]; then
    printf '  ./tools/publish.sh'
    for arg in "${PUBLISH_ARGS[@]}"; do
      printf ' %q' "$arg"
    done
    printf '\n'
  fi
  if [[ "$SKIP_STORE" == false ]]; then
    printf '  gh repo sync <your-github-user>/packages -b main  # if fork exists\n'
    printf '  czdev publish --deb %q\n' "$DEB_REL"
  fi
  if [[ "$SKIP_GITHUB" == false && "$CUSTOM_NOTES_SET" == false ]]; then
    notes_args=(--print-notes --tag "v${TARGET_VERSION}")
    if [[ -n "$PREV_TAG_ARG" ]]; then
      notes_args+=(--prev-tag "$PREV_TAG_ARG")
    fi
    if [[ -n "$REMOTE_ARG" ]]; then
      notes_args+=(--remote "$REMOTE_ARG")
    fi
    log "Generated release notes preview"
    "$ROOT/tools/publish.sh" "${notes_args[@]}"
  fi
  exit 0
fi

if [[ "$ALLOW_DIRTY" == false ]]; then
  if ! git diff --quiet || ! git diff --cached --quiet; then
    die "Working tree has uncommitted changes in tracked files. Commit them first (or pass --allow-dirty)."
  fi
fi

if [[ "$NO_BUMP" == false ]]; then
  log "Bumping version (${CURRENT_VERSION} -> ${TARGET_VERSION})"
  "$ROOT/tools/bump-version.sh" "$BUMP_TARGET"

  if [[ "$NO_COMMIT" == false ]]; then
    log "Committing version bump"
    git add -- CMakeLists.txt app-builder.json src/view/screens/splash_canvas.h README.md
    if ! git diff --cached --quiet; then
      git commit -m "Release ${TARGET_VERSION}"
    fi
  else
    PUBLISH_ARGS+=(--allow-dirty)
  fi
fi

if [[ "$SKIP_BUILD" == false ]]; then
  log "Building ARM64 Debian package (${DEB_REL})"
  cmake --preset cp0-cross -DAPP_DEBIAN_REVISION=
  cmake --build --preset cp0-cross-rel
  cpack --preset cp0-cross-deb

  [[ -f "$ROOT/$DEB_REL" ]] || die "Expected package not found after build: ${DEB_REL}"

  log "Verifying package metadata and app-builder.json"
  dpkg-deb -f "$ROOT/$DEB_REL" Package Version Architecture
  pkg_version="$(dpkg-deb -f "$ROOT/$DEB_REL" Version)"
  [[ "$pkg_version" == "$TARGET_VERSION" ]] || die "Built .deb version '${pkg_version}' does not match '${TARGET_VERSION}'"
  cmake -DPACKAGE_FILE="$DEB_REL" -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake
fi

if [[ "$SKIP_GITHUB" == false ]]; then
  log "Publishing GitHub release via tools/publish.sh"
  "$ROOT/tools/publish.sh" "${PUBLISH_ARGS[@]}"
fi

if [[ "$SKIP_STORE" == false ]]; then
  if command -v gh >/dev/null 2>&1; then
    gh_user="$(gh api user --jq .login 2>/dev/null || true)"
    if [[ -n "$gh_user" ]] && gh repo view "${gh_user}/packages" >/dev/null 2>&1; then
      log "Syncing ${gh_user}/packages fork with upstream main"
      gh repo sync "${gh_user}/packages" -b main
    fi
  fi
  log "Submitting store version bump via czdev"
  czdev publish --deb "$DEB_REL"
fi

log "Release ${TARGET_VERSION} complete"
