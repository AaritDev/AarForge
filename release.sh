#!/usr/bin/env bash
set -Eeuo pipefail
IFS=$'\n\t'

error() {
    printf '[ERROR] %s\n' "$*" >&2
}

die() {
    error "$*"
    exit 1
}

on_error() {
    local status=$?
    trap - ERR
    error "Release failed with exit code ${status} near line ${BASH_LINENO[0]:-unknown}."
    exit "$status"
}
trap on_error ERR

SCRIPT_PATH="$(readlink -f -- "${BASH_SOURCE[0]}")" ||
    die 'Could not resolve release.sh path.'
ROOT_DIR="$(cd -- "$(dirname -- "$SCRIPT_PATH")" && pwd -P)" ||
    die 'Could not locate the AarForge project root.'

VERSION_FILE="$ROOT_DIR/VERSION"
[[ -f "$VERSION_FILE" ]] || die "Version file not found: $VERSION_FILE"
IFS= read -r CURRENT_VERSION < "$VERSION_FILE" ||
    die "Could not read the version file: $VERSION_FILE"
[[ "$CURRENT_VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] ||
    die "Invalid version in $VERSION_FILE: $CURRENT_VERSION"

[[ "$(uname -s)" == Linux ]] || die 'Release packaging currently supports Linux only.'
case "$(uname -m)" in
    x86_64|amd64) ;;
    *) die "This release script packages x86-64 only; detected $(uname -m)." ;;
esac
for tool in make c++ python3 git; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is required to create a release."
done
[[ "$(git -C "$ROOT_DIR" rev-parse --is-inside-work-tree 2>/dev/null)" == true ]] ||
    die 'Release tagging requires this project to be inside a Git working tree.'
git -C "$ROOT_DIR" var GIT_COMMITTER_IDENT >/dev/null 2>&1 ||
    die 'Configure your Git committer name and email before creating a release tag.'
[[ -t 0 ]] || die 'Run release.sh from an interactive terminal to enter the release version.'

printf 'Release version [%s]: ' "$CURRENT_VERSION"
IFS= read -r RELEASE_VERSION || die 'No release version was entered.'
RELEASE_VERSION="${RELEASE_VERSION:-$CURRENT_VERSION}"
[[ "$RELEASE_VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] ||
    die "Invalid release version '$RELEASE_VERSION'; expected MAJOR.MINOR.PATCH."
RELEASE_TAG="v$RELEASE_VERSION"
if git -C "$ROOT_DIR" rev-parse --verify --quiet "refs/tags/$RELEASE_TAG" >/dev/null; then
    die "Git tag already exists: $RELEASE_TAG"
fi

RELEASE_ROOT="$ROOT_DIR/release"
RELEASE_DIR="$RELEASE_ROOT/$RELEASE_VERSION"
[[ ! -e "$RELEASE_DIR" && ! -L "$RELEASE_DIR" ]] ||
    die "Release directory already exists: $RELEASE_DIR"

for source in VERSION setup.sh LICENSE assets/ascii-logo.ans; do
    [[ -f "$ROOT_DIR/$source" ]] ||
        die "Required release file is missing: $ROOT_DIR/$source"
done

printf '\nBuilding and testing AarForge %s...\n' "$RELEASE_VERSION"
make -C "$ROOT_DIR" -B test all python-test VERSION="$RELEASE_VERSION"

BUILD_OUTPUT_DIR="$ROOT_DIR/builds/$RELEASE_VERSION"
for artifact in aarforge-install build python/worker.py assets/ascii-logo.ans tests/core-tests; do
    [[ -f "$BUILD_OUTPUT_DIR/$artifact" ]] ||
        die "Build output is missing: $BUILD_OUTPUT_DIR/$artifact"
done
[[ -x "$BUILD_OUTPUT_DIR/aarforge-install" && -x "$BUILD_OUTPUT_DIR/build" ]] ||
    die 'The release binaries are not executable.'

if [[ -L "$RELEASE_ROOT" ]]; then
    die "Refusing to write through a release output symlink: $RELEASE_ROOT"
fi
if [[ -e "$RELEASE_ROOT" && ! -d "$RELEASE_ROOT" ]]; then
    die "Release output path is not a directory: $RELEASE_ROOT"
fi
mkdir -p -- "$RELEASE_ROOT"

STAGE_DIR="$RELEASE_ROOT/.staging-$RELEASE_VERSION-$$"
VERSION_TMP="$ROOT_DIR/.VERSION-release-$$"
[[ ! -e "$STAGE_DIR" && ! -L "$STAGE_DIR" &&
   ! -e "$VERSION_TMP" && ! -L "$VERSION_TMP" ]] ||
    die 'A temporary release path already exists; remove it only after confirming it is stale.'

cleanup() {
    [[ -z "${STAGE_DIR:-}" || ! -d "$STAGE_DIR" ]] || rm -rf -- "$STAGE_DIR"
    [[ -z "${VERSION_TMP:-}" || ! -e "$VERSION_TMP" ]] || rm -f -- "$VERSION_TMP"
}
trap cleanup EXIT

PACKAGE_DIR="$STAGE_DIR/AarForge"
RELEASE_CONTENTS="$STAGE_DIR/output"
mkdir -p -- "$PACKAGE_DIR/assets" "$PACKAGE_DIR/builds/$RELEASE_VERSION/assets" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/python" "$RELEASE_CONTENTS"
cp -p -- "$ROOT_DIR/setup.sh" "$ROOT_DIR/LICENSE" "$ROOT_DIR/VERSION" "$PACKAGE_DIR/"
cp -p -- "$ROOT_DIR/assets/ascii-logo.ans" "$PACKAGE_DIR/assets/"
cp -p -- "$BUILD_OUTPUT_DIR/aarforge-install" "$BUILD_OUTPUT_DIR/build" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/"
cp -p -- "$BUILD_OUTPUT_DIR/python/worker.py" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/python/"
cp -p -- "$BUILD_OUTPUT_DIR/assets/ascii-logo.ans" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/assets/"
printf '%s\n' "$RELEASE_VERSION" > "$PACKAGE_DIR/VERSION"

ARCHIVE_PATH="$RELEASE_CONTENTS/AarForge-linux-x86-64.zip"
python3 - "$PACKAGE_DIR" "$ARCHIVE_PATH" <<'PY'
from pathlib import Path
import sys
import zipfile

source = Path(sys.argv[1])
archive = Path(sys.argv[2])
with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output:
    for path in sorted(source.rglob("*")):
        if path.is_file():
            output.write(path, Path("AarForge") / path.relative_to(source))
PY

python3 - "$ARCHIVE_PATH" <<'PY'
import hashlib
from pathlib import Path
import sys

archive = Path(sys.argv[1])
digest = hashlib.sha256(archive.read_bytes()).hexdigest()
archive.with_suffix(archive.suffix + ".sha256").write_text(
    f"{digest}  {archive.name}\n", encoding="ascii"
)
PY

mv -T -n -- "$RELEASE_CONTENTS" "$RELEASE_DIR"
[[ ! -d "$RELEASE_CONTENTS" ]] ||
    die "Release directory appeared while packaging; refusing to overwrite: $RELEASE_DIR"
printf '%s\n' "$RELEASE_VERSION" > "$VERSION_TMP"
mv -f -- "$VERSION_TMP" "$VERSION_FILE"
VERSION_TMP=''

if ! git -C "$ROOT_DIR" tag -a "$RELEASE_TAG" -m "Release $RELEASE_TAG"; then
    die "The release files are ready, but Git tag $RELEASE_TAG was not created. Resolve the Git error, then create the tag manually."
fi

printf '\n[OK] AarForge %s is ready:\n' "$RELEASE_VERSION"
printf '  Directory: %s\n' "$RELEASE_DIR"
printf '  Archive:   %s\n' "$RELEASE_DIR/AarForge-linux-x86-64.zip"
printf '  Checksum:  %s\n' "$RELEASE_DIR/AarForge-linux-x86-64.zip.sha256"
printf '  Git tag:   %s\n' "$RELEASE_TAG"
printf 'Updated %s to %s.\n' "$VERSION_FILE" "$RELEASE_VERSION"
