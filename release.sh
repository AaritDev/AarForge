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
VERSION_PATTERN='^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?(\+[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?$'
[[ "$CURRENT_VERSION" =~ $VERSION_PATTERN ]] ||
    die "Invalid version in $VERSION_FILE: $CURRENT_VERSION"

[[ "$(uname -s)" == Linux ]] || die 'Release packaging currently supports Linux only.'
case "$(uname -m)" in
    x86_64|amd64) ;;
    *) die "This release script packages x86-64 only; detected $(uname -m)." ;;
esac
for tool in make c++ python3 git; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is required to create a release."
done
WINDOWS_CXX="${WINDOWS_CXX:-x86_64-w64-mingw32-g++}"
command -v "$WINDOWS_CXX" >/dev/null 2>&1 ||
    die "$WINDOWS_CXX is required to build the Windows x86-64 application."
[[ "$(git -C "$ROOT_DIR" rev-parse --is-inside-work-tree 2>/dev/null)" == true ]] ||
    die 'Release tagging requires this project to be inside a Git working tree.'
git -C "$ROOT_DIR" var GIT_COMMITTER_IDENT >/dev/null 2>&1 ||
    die 'Configure your Git committer name and email before creating a release tag.'
[[ -t 0 ]] || die 'Run release.sh from an interactive terminal to enter the release version.'

printf 'Release version [%s]: ' "$CURRENT_VERSION"
IFS= read -r RELEASE_VERSION || die 'No release version was entered.'
RELEASE_VERSION="${RELEASE_VERSION:-$CURRENT_VERSION}"
[[ "$RELEASE_VERSION" =~ $VERSION_PATTERN ]] ||
    die "Invalid release version '$RELEASE_VERSION'; expected a version such as 1.2.3 or 1.2.3-beta.2."
RELEASE_TAG="v$RELEASE_VERSION"
RELEASE_ROOT="$ROOT_DIR/release"
RELEASE_DIR="$RELEASE_ROOT/$RELEASE_VERSION"
TAG_EXISTS=0
if git -C "$ROOT_DIR" rev-parse --verify --quiet "refs/tags/$RELEASE_TAG" >/dev/null; then
    TAG_EXISTS=1
fi
RELEASE_DIR_EXISTS=0
if [[ -e "$RELEASE_DIR" || -L "$RELEASE_DIR" ]]; then
    [[ -d "$RELEASE_DIR" && ! -L "$RELEASE_DIR" ]] ||
        die "Existing release path is not a real directory: $RELEASE_DIR"
    RELEASE_DIR_EXISTS=1
fi
if (( TAG_EXISTS || RELEASE_DIR_EXISTS )); then
    printf '\nRelease v%s already exists' "$RELEASE_VERSION"
    if (( TAG_EXISTS )); then
        printf ' as a Git tag'
    fi
    printf '.\n'
    if (( TAG_EXISTS )); then
        printf '[WARN] Rebuilt archives will come from the current working tree; tag %s remains unchanged.\n' "$RELEASE_TAG"
    fi
    printf 'Rebuild its local ZIPs from this working tree? The existing tag will not be changed. [y/N]: '
    IFS= read -r REBUILD_ANSWER || die 'No answer received; existing release was left unchanged.'
    case "${REBUILD_ANSWER,,}" in
        y|yes) ;;
        *) die 'Existing release was left unchanged.' ;;
    esac
fi

for source in VERSION setup.sh setup.ps1 LICENSE assets/ascii-logo.ans \
              assets/Install-linux-x86-64.md assets/Install-linux-x86.md \
              assets/Install-windows-x86-64.md; do
    [[ -f "$ROOT_DIR/$source" ]] ||
        die "Required release file is missing: $ROOT_DIR/$source"
done

printf '\nBuilding and testing AarForge %s...\n' "$RELEASE_VERSION"
make -C "$ROOT_DIR" -B test all linux-x86 linux-x86-test windows-x86-64 windows-x86-64-test python-test \
    VERSION="$RELEASE_VERSION" WINDOWS_CXX="$WINDOWS_CXX"

BUILD_OUTPUT_DIR="$ROOT_DIR/builds/$RELEASE_VERSION"
for artifact in aarforge-install build python/worker.py assets/ascii-logo.ans tests/core-tests \
               linux-x86/aarforge-install linux-x86/build linux-x86/python/worker.py \
               linux-x86/assets/ascii-logo.ans linux-x86/tests/core-tests \
               windows-x86-64/aarforge-install.exe windows-x86-64/build.exe \
               windows-x86-64/python/worker.py windows-x86-64/assets/ascii-logo.ans \
               windows-x86-64/tests/core-tests.exe; do
    [[ -f "$BUILD_OUTPUT_DIR/$artifact" ]] ||
        die "Build output is missing: $BUILD_OUTPUT_DIR/$artifact"
done
[[ -x "$BUILD_OUTPUT_DIR/aarforge-install" && -x "$BUILD_OUTPUT_DIR/build" &&
   -x "$BUILD_OUTPUT_DIR/linux-x86/aarforge-install" &&
   -x "$BUILD_OUTPUT_DIR/linux-x86/build" ]] ||
    die 'One or more Linux release binaries are not executable.'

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
cp -p -- "$ROOT_DIR/setup.sh" "$ROOT_DIR/LICENSE" \
    "$ROOT_DIR/VERSION" "$PACKAGE_DIR/"
cp -p -- "$ROOT_DIR/assets/Install-linux-x86-64.md" "$PACKAGE_DIR/Install.md"
cp -p -- "$ROOT_DIR/assets/ascii-logo.ans" "$PACKAGE_DIR/assets/"
cp -p -- "$BUILD_OUTPUT_DIR/aarforge-install" "$BUILD_OUTPUT_DIR/build" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/"
cp -p -- "$BUILD_OUTPUT_DIR/python/worker.py" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/python/"
cp -p -- "$BUILD_OUTPUT_DIR/assets/ascii-logo.ans" \
    "$PACKAGE_DIR/builds/$RELEASE_VERSION/assets/"
printf '%s\n' "$RELEASE_VERSION" > "$PACKAGE_DIR/VERSION"

create_zip() {
    local source_dir="$1"
    local archive_path="$2"
    local archive_root="${3:-AarForge}"
    python3 - "$source_dir" "$archive_path" "$archive_root" <<'PY'
from pathlib import Path
import sys
import zipfile

source = Path(sys.argv[1])
archive = Path(sys.argv[2])
root = Path(sys.argv[3])
with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as output:
    for path in sorted(source.rglob("*")):
        if path.is_file():
            output.write(path, root / path.relative_to(source))
PY
}

write_checksum() {
    python3 - "$1" <<'PY'
import hashlib
from pathlib import Path
import sys

archive = Path(sys.argv[1])
digest = hashlib.sha256(archive.read_bytes()).hexdigest()
archive.with_suffix(archive.suffix + ".sha256").write_text(
    f"{digest}  {archive.name}\n", encoding="ascii"
)
PY
}

ARCHIVE_X64="$RELEASE_CONTENTS/AarForge-linux-x86-64.zip"
ARCHIVE_X86="$RELEASE_CONTENTS/AarForge-linux-x86.zip"
ARCHIVE_WINDOWS="$RELEASE_CONTENTS/AarForge-windows-x86-64.zip"
create_zip "$PACKAGE_DIR" "$ARCHIVE_X64"
write_checksum "$ARCHIVE_X64"

PACKAGE_X86="$STAGE_DIR/AarForge-x86"
mkdir -p -- "$PACKAGE_X86/assets" "$PACKAGE_X86/builds/$RELEASE_VERSION/assets" \
    "$PACKAGE_X86/builds/$RELEASE_VERSION/python"
cp -p -- "$ROOT_DIR/setup.sh" "$ROOT_DIR/LICENSE" \
    "$ROOT_DIR/VERSION" "$PACKAGE_X86/"
cp -p -- "$ROOT_DIR/assets/Install-linux-x86.md" "$PACKAGE_X86/Install.md"
cp -p -- "$ROOT_DIR/assets/ascii-logo.ans" "$PACKAGE_X86/assets/"
cp -p -- "$BUILD_OUTPUT_DIR/linux-x86/aarforge-install" \
    "$BUILD_OUTPUT_DIR/linux-x86/build" "$PACKAGE_X86/builds/$RELEASE_VERSION/"
cp -p -- "$BUILD_OUTPUT_DIR/linux-x86/python/worker.py" \
    "$PACKAGE_X86/builds/$RELEASE_VERSION/python/"
cp -p -- "$BUILD_OUTPUT_DIR/linux-x86/assets/ascii-logo.ans" \
    "$PACKAGE_X86/builds/$RELEASE_VERSION/assets/"
printf '%s\n' "$RELEASE_VERSION" > "$PACKAGE_X86/VERSION"
create_zip "$PACKAGE_X86" "$ARCHIVE_X86"
write_checksum "$ARCHIVE_X86"

PACKAGE_WINDOWS="$STAGE_DIR/AarForge-windows-x86-64"
mkdir -p -- "$PACKAGE_WINDOWS/assets" \
    "$PACKAGE_WINDOWS/builds/$RELEASE_VERSION/windows-x86-64/assets" \
    "$PACKAGE_WINDOWS/builds/$RELEASE_VERSION/windows-x86-64/python"
cp -p -- "$ROOT_DIR/setup.ps1" "$ROOT_DIR/LICENSE" "$ROOT_DIR/VERSION" \
    "$PACKAGE_WINDOWS/"
cp -p -- "$ROOT_DIR/assets/Install-windows-x86-64.md" "$PACKAGE_WINDOWS/Install.md"
cp -p -- "$ROOT_DIR/assets/ascii-logo.ans" "$PACKAGE_WINDOWS/assets/"
cp -p -- "$BUILD_OUTPUT_DIR/windows-x86-64/aarforge-install.exe" \
    "$BUILD_OUTPUT_DIR/windows-x86-64/build.exe" \
    "$PACKAGE_WINDOWS/builds/$RELEASE_VERSION/windows-x86-64/"
cp -p -- "$BUILD_OUTPUT_DIR/windows-x86-64/python/worker.py" \
    "$PACKAGE_WINDOWS/builds/$RELEASE_VERSION/windows-x86-64/python/"
cp -p -- "$BUILD_OUTPUT_DIR/windows-x86-64/assets/ascii-logo.ans" \
    "$PACKAGE_WINDOWS/builds/$RELEASE_VERSION/windows-x86-64/assets/"
printf '%s\n' "$RELEASE_VERSION" > "$PACKAGE_WINDOWS/VERSION"
create_zip "$PACKAGE_WINDOWS" "$ARCHIVE_WINDOWS" "AarForge-windows-x86-64"
write_checksum "$ARCHIVE_WINDOWS"

if (( RELEASE_DIR_EXISTS )); then
    for archive_name in \
        AarForge-linux-x86-64.zip AarForge-linux-x86-64.zip.sha256 \
        AarForge-linux-x86.zip AarForge-linux-x86.zip.sha256 \
        AarForge-windows-x86-64.zip AarForge-windows-x86-64.zip.sha256; do
        [[ -f "$RELEASE_CONTENTS/$archive_name" ]] ||
            die "Staged release archive is missing: $RELEASE_CONTENTS/$archive_name"
        mv -f -- "$RELEASE_CONTENTS/$archive_name" "$RELEASE_DIR/$archive_name"
    done
    rmdir -- "$RELEASE_CONTENTS"
else
    mv -T -n -- "$RELEASE_CONTENTS" "$RELEASE_DIR"
    [[ ! -d "$RELEASE_CONTENTS" ]] ||
        die "Release directory appeared while packaging; refusing to overwrite: $RELEASE_DIR"
fi
printf '%s\n' "$RELEASE_VERSION" > "$VERSION_TMP"
mv -f -- "$VERSION_TMP" "$VERSION_FILE"
VERSION_TMP=''

if (( TAG_EXISTS )); then
    printf '[INFO] Kept existing tag %s unchanged.\n' "$RELEASE_TAG"
else
    if ! git -C "$ROOT_DIR" tag -a "$RELEASE_TAG" -m "Release $RELEASE_TAG"; then
        die "The release files are ready, but Git tag $RELEASE_TAG was not created. Resolve the Git error, then create the tag manually."
    fi

    if ! git -C "$ROOT_DIR" push origin --tags; then
        die "Release files and local tag $RELEASE_TAG are ready, but pushing tags to origin failed. Push manually with: git push origin --tags"
    fi
fi

printf '\n[OK] AarForge %s is ready:\n' "$RELEASE_VERSION"
printf '  Directory: %s\n' "$RELEASE_DIR"
printf '  Linux x86-64: %s\n' "$RELEASE_DIR/AarForge-linux-x86-64.zip"
printf '  Linux x86:    %s\n' "$RELEASE_DIR/AarForge-linux-x86.zip"
printf '  Windows x86-64: %s\n' "$RELEASE_DIR/AarForge-windows-x86-64.zip"
if (( TAG_EXISTS )); then
    printf '  Git tag:   %s (existing; unchanged)\n' "$RELEASE_TAG"
else
    printf '  Git tag:   %s (pushed to origin)\n' "$RELEASE_TAG"
fi
printf 'Updated %s to %s.\n' "$VERSION_FILE" "$RELEASE_VERSION"
