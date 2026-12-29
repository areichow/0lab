#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Create and publish a GitHub release for the latest built 0lab Debian package.
# Reads version and Debian revision from the same canonical build files used by
# CMake and validate_app_builder.cmake:
#   - CMakeLists.txt           (project(<name> VERSION <version>))
#   - cmake/cm0-package.cmake  (APP_DISPLAY_NAME, APP_DEBIAN_REVISION, APP_DEBIAN_ARCHITECTURE)
#   - app-builder.json         (validated against CMakeLists.txt and the .deb)
set -euo pipefail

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

parse_cmake_project() {
  local cmake_file="$ROOT/CMakeLists.txt"
  [[ -f "$cmake_file" ]] || die "Missing $cmake_file"

  local line
  line="$(sed -nE 's/^[[:space:]]*project\([[:space:]]*([A-Za-z0-9_.+-]+)[[:space:]]+VERSION[[:space:]]+([0-9]+(\.[0-9]+)+).*/\1 \2/p' "$cmake_file" | head -n 1)"
  [[ -n "$line" ]] || die "Could not parse project name and VERSION from $cmake_file"

  PROJECT_NAME="${line%% *}"
  PROJECT_VERSION="${line#* }"
}

parse_package_var() {
  local var_name="$1"
  local allow_empty="${2:-false}"
  local pkg_cmake="$ROOT/cmake/cm0-package.cmake"
  [[ -f "$pkg_cmake" ]] || die "Missing $pkg_cmake"

  local line
  line="$(grep -E "^[[:space:]]*set\(${var_name}[[:space:]]+\"[^\"]*\"" "$pkg_cmake" | head -n 1 || true)"
  [[ -n "$line" ]] || die "Could not parse ${var_name} from $pkg_cmake"

  local val
  val="$(printf '%s\n' "$line" | sed -nE "s/^[[:space:]]*set\\(${var_name}[[:space:]]+\"([^\"]*)\".*/\\1/p")"
  if [[ -z "$val" && "$allow_empty" != true ]]; then
    die "Empty value for ${var_name} in $pkg_cmake"
  fi
  printf '%s' "$val"
}

parse_cmake_project
APP_DISPLAY_NAME="$(parse_package_var APP_DISPLAY_NAME)"
APP_DEBIAN_REVISION="$(parse_package_var APP_DEBIAN_REVISION true)"
APP_DEBIAN_ARCHITECTURE="$(parse_package_var APP_DEBIAN_ARCHITECTURE)"

if [[ -n "$APP_DEBIAN_REVISION" ]]; then
  DEFAULT_TAG="v${PROJECT_VERSION}-${APP_DEBIAN_REVISION}"
  DEFAULT_TITLE="${APP_DISPLAY_NAME} ${PROJECT_VERSION} ${APP_DEBIAN_REVISION}"
  DEFAULT_BASE_NAME="${PROJECT_NAME}_${PROJECT_VERSION}_${APP_DEBIAN_REVISION}"
  EXPECTED_DEB_VERSION="${PROJECT_VERSION}-${APP_DEBIAN_REVISION}"
  ARCHIVE_PREFIX="${PROJECT_NAME}-${PROJECT_VERSION}-${APP_DEBIAN_REVISION}/"
else
  DEFAULT_TAG="v${PROJECT_VERSION}"
  DEFAULT_TITLE="${APP_DISPLAY_NAME} ${PROJECT_VERSION}"
  DEFAULT_BASE_NAME="${PROJECT_NAME}_${PROJECT_VERSION}"
  EXPECTED_DEB_VERSION="${PROJECT_VERSION}"
  ARCHIVE_PREFIX="${PROJECT_NAME}-${PROJECT_VERSION}/"
fi

REMOTE="${REMOTE:-origin}"
DRAFT=false
PRERELEASE=false
DRY_RUN=false
ALLOW_DIRTY=false
SKIP_VALIDATE=false
PRINT_NOTES=false
CUSTOM_TITLE=""
CUSTOM_TAG=""
PREV_TAG=""
NOTES=""
NOTES_FILE=""
GENERATED_NOTES_FILE=""

cleanup() {
  if [[ -n "$GENERATED_NOTES_FILE" && -f "$GENERATED_NOTES_FILE" ]]; then
    rm -f "$GENERATED_NOTES_FILE"
  fi
}
trap cleanup EXIT

usage() {
  cat <<EOF
Usage: ./tools/publish.sh [options]

Publishes the current release to GitHub using the gh CLI.
When neither --notes nor --notes-file is given, generates an itemized
changelog from git log since the previous release tag.

Detected release metadata:
  Project:      ${PROJECT_NAME} (${APP_DISPLAY_NAME})
  Version:      ${PROJECT_VERSION}
  Revision:     ${APP_DEBIAN_REVISION:-<none>}
  Architecture: ${APP_DEBIAN_ARCHITECTURE}
  Tag:          ${DEFAULT_TAG}
  Package:      dist/${DEFAULT_BASE_NAME}_${APP_DEBIAN_ARCHITECTURE}.deb

Options:
  --draft              Create the GitHub release as a draft
  --prerelease         Mark the GitHub release as a prerelease
  --dry-run            Validate locally and print release commands without pushing or publishing
  --print-notes        Print the generated release notes and exit
  --title <text>       Override the release title (default: "${DEFAULT_TITLE}")
  --tag <tag>          Override the target tag (primarily for --print-notes)
  --prev-tag <tag>     Override the previous release tag used for changelog generation
  --notes <text>       Use explicit release notes instead of generated git-log notes
  --notes-file <path>  Read release notes from a file instead of generated git-log notes
  --remote <name>      Git remote to push commit and tag to (default: origin)
  --allow-dirty        Allow uncommitted changes in tracked files (not recommended)
  --skip-validate      Skip validate_app_builder.cmake check
  -h, --help           Show this help text
EOF
}

while (($# > 0)); do
  case "$1" in
    --draft)
      DRAFT=true
      shift
      ;;
    --prerelease)
      PRERELEASE=true
      shift
      ;;
    --dry-run)
      DRY_RUN=true
      shift
      ;;
    --allow-dirty)
      ALLOW_DIRTY=true
      shift
      ;;
    --skip-validate)
      SKIP_VALIDATE=true
      shift
      ;;
    --print-notes)
      PRINT_NOTES=true
      shift
      ;;
    --title)
      (($# >= 2)) || die "--title requires an argument"
      CUSTOM_TITLE="$2"
      shift 2
      ;;
    --tag)
      (($# >= 2)) || die "--tag requires an argument"
      CUSTOM_TAG="$2"
      shift 2
      ;;
    --prev-tag)
      (($# >= 2)) || die "--prev-tag requires an argument"
      PREV_TAG="$2"
      shift 2
      ;;
    --notes)
      (($# >= 2)) || die "--notes requires an argument"
      NOTES="$2"
      shift 2
      ;;
    --notes-file)
      (($# >= 2)) || die "--notes-file requires an argument"
      NOTES_FILE="$2"
      shift 2
      ;;
    --remote)
      (($# >= 2)) || die "--remote requires an argument"
      REMOTE="$2"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      die "Unknown option: $1 (try --help)"
      ;;
  esac
done

if [[ -n "$NOTES" && -n "$NOTES_FILE" ]]; then
  die "Use at most one of --notes or --notes-file"
fi

if [[ -n "$NOTES_FILE" && ! -f "$NOTES_FILE" ]]; then
  die "Notes file not found: $NOTES_FILE"
fi

github_web_url() {
  local url="$1"
  url="${url%.git}"
  case "$url" in
    git@github.com:*)
      printf 'https://github.com/%s' "${url#git@github.com:}"
      ;;
    ssh://git@github.com/*)
      printf 'https://github.com/%s' "${url#ssh://git@github.com/}"
      ;;
    https://github.com/*|http://github.com/*)
      printf '%s' "$url"
      ;;
    *)
      printf ''
      ;;
  esac
}

resolve_prev_tag() {
  if [[ -n "$PREV_TAG" ]]; then
    git rev-parse -q --verify "${PREV_TAG}^{commit}" >/dev/null 2>&1 \
      || die "Previous tag not found: ${PREV_TAG}"
    printf '%s' "$PREV_TAG"
    return
  fi
  git describe --tags --abbrev=0 --match 'v*' --exclude "$TAG" HEAD 2>/dev/null || true
}

generate_release_notes() {
  local prev_tag range raw_commits filtered_commits commits remote_url web_url
  prev_tag="$(resolve_prev_tag)"
  if [[ -n "$prev_tag" ]]; then
    range="${prev_tag}..HEAD"
  else
    range="HEAD"
  fi

  raw_commits="$(git log --no-merges --reverse --format='- %s (%h)' "$range")"
  # Omit boilerplate version-bump commits generated by tools/release.sh when
  # other commits are present in the release range.
  filtered_commits="$(printf '%s\n' "$raw_commits" | grep -Ev '^- Release [0-9]+\.[0-9]+(\.[0-9]+)? \([0-9a-f]+\)$' || true)"
  if [[ -n "$filtered_commits" ]]; then
    commits="$filtered_commits"
  else
    commits="$raw_commits"
  fi

  printf "## What's Changed\n\n"
  if [[ -n "$commits" ]]; then
    printf '%s\n' "$commits"
  elif [[ -n "$prev_tag" ]]; then
    printf -- '- No commits since %s.\n' "$prev_tag"
  else
    printf -- '- Initial release.\n'
  fi

  if [[ -n "$prev_tag" ]]; then
    remote_url="$(git remote get-url "$REMOTE" 2>/dev/null || true)"
    web_url="$(github_web_url "$remote_url")"
    if [[ -n "$web_url" ]]; then
      printf '\n**Full Changelog**: %s/compare/%s...%s\n' "$web_url" "$prev_tag" "$TAG"
    fi
  fi
}

need_cmd git

TAG="${CUSTOM_TAG:-${DEFAULT_TAG}}"
TITLE="${CUSTOM_TITLE:-${DEFAULT_TITLE}}"

if [[ "$PRINT_NOTES" == true ]]; then
  generate_release_notes
  exit 0
fi

need_cmd gh
need_cmd sha256sum
need_cmd dpkg-deb
if [[ "$SKIP_VALIDATE" == false ]]; then
  need_cmd cmake
fi

BASE_NAME="${DEFAULT_BASE_NAME}"
DEB_REL="dist/${BASE_NAME}_${APP_DEBIAN_ARCHITECTURE}.deb"
SOURCE_TAR_REL="dist/${BASE_NAME}_source.tar.gz"
CHECKSUMS_REL="dist/${BASE_NAME}_SHA256SUMS"
DEB_PATH="${ROOT}/${DEB_REL}"
SOURCE_TAR_PATH="${ROOT}/${SOURCE_TAR_REL}"
CHECKSUMS_PATH="${ROOT}/${CHECKSUMS_REL}"

log "Release metadata"
printf '  Project:  %s\n' "$PROJECT_NAME"
printf '  Version:  %s\n' "$EXPECTED_DEB_VERSION"
printf '  Tag:      %s\n' "$TAG"
printf '  Title:    %s\n' "$TITLE"
printf '  Package:  %s\n' "$DEB_REL"
printf '  Remote:   %s\n' "$REMOTE"

if [[ ! -f "$DEB_PATH" ]]; then
  die "Package not found: ${DEB_REL}
Build it first with:
  cmake --workflow --preset cp0-cross-package"
fi

log "Verifying Debian package metadata"
pkg_name="$(dpkg-deb -f "$DEB_PATH" Package)"
pkg_version="$(dpkg-deb -f "$DEB_PATH" Version)"
pkg_arch="$(dpkg-deb -f "$DEB_PATH" Architecture)"
printf '  Package:      %s\n' "$pkg_name"
printf '  Version:      %s\n' "$pkg_version"
printf '  Architecture: %s\n' "$pkg_arch"

[[ "$pkg_name" == "$PROJECT_NAME" ]] || die "Package name mismatch: got '${pkg_name}', expected '${PROJECT_NAME}'"
[[ "$pkg_version" == "$EXPECTED_DEB_VERSION" ]] || die "Package version mismatch: got '${pkg_version}', expected '${EXPECTED_DEB_VERSION}'"
[[ "$pkg_arch" == "$APP_DEBIAN_ARCHITECTURE" ]] || die "Package architecture mismatch: got '${pkg_arch}', expected '${APP_DEBIAN_ARCHITECTURE}'"

if [[ "$SKIP_VALIDATE" == false ]]; then
  log "Validating app-builder.json and package"
  cmake -DPACKAGE_FILE="$DEB_REL" -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake
fi

if [[ "$ALLOW_DIRTY" == false ]]; then
  if ! git diff --quiet || ! git diff --cached --quiet; then
    die "Working tree has uncommitted changes in tracked files. Commit them before publishing (or pass --allow-dirty)."
  fi
fi

git remote get-url "$REMOTE" >/dev/null 2>&1 || die "Git remote not found: $REMOTE"

head_commit="$(git rev-parse HEAD)"
tag_exists_locally=false
if git rev-parse -q --verify "refs/tags/${TAG}" >/dev/null 2>&1; then
  tag_commit="$(git rev-list -n 1 "$TAG")"
  if [[ "$tag_commit" != "$head_commit" ]]; then
    die "Local tag ${TAG} already exists on ${tag_commit}, which does not match HEAD (${head_commit})"
  fi
  tag_exists_locally=true
fi

gh_args=(
  release create "$TAG"
  "$DEB_REL"
  "$SOURCE_TAR_REL"
  "$CHECKSUMS_REL"
  --verify-tag
  --title "$TITLE"
)

AUTO_NOTES=""
if [[ -n "$NOTES" ]]; then
  gh_args+=(--notes "$NOTES")
elif [[ -n "$NOTES_FILE" ]]; then
  gh_args+=(--notes-file "$NOTES_FILE")
else
  AUTO_NOTES="$(generate_release_notes)"
  if [[ "$DRY_RUN" == true ]]; then
    gh_args+=(--notes-file "<generated-changelog>")
  else
    GENERATED_NOTES_FILE="$(mktemp "${TMPDIR:-/tmp}/0lab-release-notes-XXXXXX.md")"
    printf '%s\n' "$AUTO_NOTES" > "$GENERATED_NOTES_FILE"
    gh_args+=(--notes-file "$GENERATED_NOTES_FILE")
  fi
fi

if [[ "$DRAFT" == true ]]; then
  gh_args+=(--draft)
fi

if [[ "$PRERELEASE" == true ]]; then
  gh_args+=(--prerelease)
fi

if [[ "$DRY_RUN" == true ]]; then
  log "Dry run — commands that would be executed"
  printf '  git archive --format=tar.gz --prefix=%q -o %q HEAD\n' "$ARCHIVE_PREFIX" "$SOURCE_TAR_REL"
  printf '  (cd dist && sha256sum %q %q > %q)\n' "$(basename "$DEB_REL")" "$(basename "$SOURCE_TAR_REL")" "$(basename "$CHECKSUMS_REL")"
  printf '  (cd dist && sha256sum -c %q)\n' "$(basename "$CHECKSUMS_REL")"
  if [[ "$tag_exists_locally" == false ]]; then
    printf '  git tag -a %q -m %q\n' "$TAG" "$TITLE"
  else
    printf '  # tag %s already exists at HEAD (%s)\n' "$TAG" "$head_commit"
  fi
  printf '  git push %q HEAD\n' "$REMOTE"
  printf '  git push %q %q\n' "$REMOTE" "refs/tags/${TAG}"
  printf '  gh'
  for arg in "${gh_args[@]}"; do
    printf ' %q' "$arg"
  done
  printf '\n'
  if [[ -n "$AUTO_NOTES" ]]; then
    log "Generated release notes preview"
    printf '%s\n' "$AUTO_NOTES"
  fi
  exit 0
fi

if [[ -n "$AUTO_NOTES" ]]; then
  log "Generated release notes"
  printf '%s\n' "$AUTO_NOTES"
fi

log "Checking GitHub authentication"
gh auth status >/dev/null 2>&1 || die "Not authenticated with GitHub CLI. Run: gh auth login"

if gh release view "$TAG" >/dev/null 2>&1; then
  die "GitHub release ${TAG} already exists"
fi

log "Creating source archive and SHA-256 checksums"
git archive --format=tar.gz --prefix="$ARCHIVE_PREFIX" -o "$SOURCE_TAR_PATH" HEAD
(
  cd "$ROOT/dist"
  sha256sum "$(basename "$DEB_PATH")" "$(basename "$SOURCE_TAR_PATH")" > "$(basename "$CHECKSUMS_PATH")"
  sha256sum -c "$(basename "$CHECKSUMS_PATH")"
)

if [[ "$tag_exists_locally" == false ]]; then
  log "Creating annotated tag ${TAG}"
  git tag -a "$TAG" -m "$TITLE"
else
  log "Using existing tag ${TAG} at HEAD (${head_commit})"
fi

log "Pushing commit and tag to ${REMOTE}"
git push "$REMOTE" HEAD
git push "$REMOTE" "refs/tags/${TAG}"

log "Creating GitHub release ${TAG}"
gh "${gh_args[@]}"

log "Published ${TITLE} (${TAG})"
