#!/usr/bin/env bash
set -Eeuo pipefail
IFS=$'\n\t'

error() {
    printf '%b[ERROR]%b %b%s%b\n' "$UI_ERROR" "$UI_RESET" "$UI_PALE_SLATE" "$*" "$UI_RESET" >&2
}

UI_RESET=''
UI_BOLD=''
UI_YALE=''
UI_JET=''
UI_SEAGRASS=''
UI_PALE_SLATE=''
UI_CARBON=''
UI_ERROR=''
NO_SPLASH=0

die() {
    error "$*"
    exit 1
}

on_error() {
    local status=$?
    trap - ERR
    error "Setup failed with exit code ${status} near line ${BASH_LINENO[0]:-unknown}."
    exit "$status"
}
trap on_error ERR

usage() {
    cat <<'EOF'
Usage: setup.sh [--prefix DIR] [--version VERSION]

Install the global AarForge commands. Source checkouts are built locally;
release bundles install their included binaries. The script can be launched
from any working directory; its package files are located beside setup.sh.
Press Enter at the install-location prompt for the recommended ~/.local install.
Choose option 2 to browse for a custom location.

Options:
  --prefix DIR      Installation prefix (skip the directory selector)
  --version VERSION Versioned installation directory (default: VERSION file)
  -h, --help        Show this help
EOF
}

if [[ -t 1 && ! ${NO_COLOR+x} && "${TERM:-dumb}" != dumb ]]; then
    UI_RESET=$'\033[0m'
    UI_BOLD=$'\033[1m'
    UI_YALE=$'\033[48;2;38;79;106m'
    UI_JET=$'\033[48;2;35;44;51m'
    UI_SEAGRASS=$'\033[38;2;62;148;121m'
    UI_PALE_SLATE=$'\033[38;2;187;195;201m'
    UI_CARBON=$'\033[48;2;26;32;37m'
    UI_ERROR="${UI_BOLD}${UI_PALE_SLATE}${UI_CARBON}"
fi

ui_header() {
    local heading=" AarForge / $1 "
    local width=56 padding fill border
    ((${#heading} > width)) && width=${#heading}
    padding=$((width - ${#heading}))
    printf -v fill '%*s' "$padding" ''
    fill=${fill// /-}
    printf -v border '%*s' "$width" ''
    border=${border// /-}
    printf '\n%b+%b%s%b%b%s+%b\n' "$UI_SEAGRASS" "$UI_BOLD$UI_PALE_SLATE$UI_YALE" \
        "$heading" "$UI_RESET" "$UI_SEAGRASS" "$fill" "$UI_RESET"
    printf '%b+%s+%b\n' "$UI_SEAGRASS" "$border" "$UI_RESET"
    [[ -z "${2:-}" ]] || printf '%s\n' "$2"
}

ui_section() {
    local heading=" AarForge / $* "
    local width=56 padding fill border
    ((${#heading} > width)) && width=${#heading}
    padding=$((width - ${#heading}))
    printf -v fill '%*s' "$padding" ''
    fill=${fill// /-}
    printf -v border '%*s' "$width" ''
    border=${border// /-}
    printf '\n%b+%b%s%b%b%s+%b\n' "$UI_SEAGRASS" "$UI_BOLD$UI_PALE_SLATE$UI_YALE" \
        "$heading" "$UI_RESET" "$UI_SEAGRASS" "$fill" "$UI_RESET"
    printf '%b+%s+%b\n' "$UI_SEAGRASS" "$border" "$UI_RESET"
}

info() { printf '%b[INFO]%b %b%s%b\n' "$UI_BOLD$UI_PALE_SLATE$UI_YALE" "$UI_RESET" "$UI_PALE_SLATE" "$*" "$UI_RESET"; }
success() { printf '%b[OK]%b %b%s%b\n' "$UI_BOLD$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$*" "$UI_RESET"; }
warn() { printf '%b[WARN]%b %b%s%b\n' "$UI_BOLD$UI_PALE_SLATE$UI_JET" "$UI_RESET" "$UI_PALE_SLATE" "$*" "$UI_RESET" >&2; }

show_splash() {
    (( NO_SPLASH )) && return 0
    [[ -t 1 && ! ${NO_COLOR+x} && "${TERM:-dumb}" != dumb ]] || return 0
    cat -- "$SCRIPT_DIR/assets/ascii-logo.ans"
    printf '\n'
}

confirm() {
    local answer default="${2:-no}" suffix
    if [[ "$default" == yes ]]; then
        suffix='[Y/n]'
    else
        suffix='[y/N]'
    fi
    while :; do
        answer=''
        read -r -p "? $1 $suffix " answer || {
            info 'No answer received; skipping the optional alias setup.'
            return 1
        }
        case "${answer,,}" in
            '')
                if [[ "$default" == yes ]]; then return 0; else return 1; fi
                ;;
            y|yes) return 0 ;;
            n|no) return 1 ;;
            *) info 'Please answer y or n.' ;;
        esac
    done
}

expand_home() {
    case "$1" in
        '~') printf '%s' "$HOME" ;;
        '~/'*) printf '%s/%s' "$HOME" "${1#~/}" ;;
        *) printf '%s' "$1" ;;
    esac
}

shell_quote() {
    local value="$1"
    value=${value//\'/\'\\\'\'}
    printf "'%s'" "$value"
}

add_line_once() {
    local file="$1"
    local line="$2"
    mkdir -p -- "$(dirname -- "$file")"
    touch -- "$file"
    if ! grep -Fqx -- "$line" "$file"; then
        printf '\n%s\n' "$line" >> "$file"
    fi
}

begin_selector_frame() {
    [[ -t 0 && -t 1 && -n "${TERM:-}" && "$TERM" != dumb ]] || return 0
    if (( SELECTOR_ANCHORED )); then
        printf '\033[u\033[J'
    else
        printf '\033[s'
        SELECTOR_ANCHORED=1
    fi
}

finish_selector_frame() {
    [[ -t 0 && -t 1 && -n "${TERM:-}" && "$TERM" != dumb ]] || return 0
    if (( SELECTOR_ANCHORED )); then
        printf '\033[u\033[J'
        SELECTOR_ANCHORED=0
    fi
}

parse_workspace_actions() {
    local input="$1"
    local directory_count="$2"
    local number index character
    WORKSPACE_ACTIONS=()

    if [[ "$input" =~ ^[0-9]{2,6}$ ]]; then
        number=$((10#$input))
        if (( number > 9 && number <= directory_count )); then
            WORKSPACE_ACTIONS=("d:$number")
            return 0
        fi
    fi

    [[ "$input" =~ ^[uU0-9]+$ ]] || return 1
    for ((index = 0; index < ${#input}; index++)); do
        character="${input:index:1}"
        if [[ "$character" == [uU] ]]; then
            WORKSPACE_ACTIONS+=("u")
        else
            WORKSPACE_ACTIONS+=("d:$character")
        fi
    done
    ((${#WORKSPACE_ACTIONS[@]} > 0))
}

select_install_directory() {
    local current="$PWD"
    local input entry action name parent status=''
    local pending_index=0 directory_number
    local -a directories=() pending_actions=()
    SELECTOR_ANCHORED=0

    while :; do
        begin_selector_frame
        current="$(cd -- "$current" 2>/dev/null && pwd -P)" ||
            die "Cannot access directory: $current"
        [[ -r "$current" && -x "$current" ]] ||
            die "Cannot list directory: $current"
        directories=()
        mapfile -d '' -t directories < <(
            find "$current" -mindepth 1 -maxdepth 1 -type d \
                ! -name unsloth_compiled_cache -print0 2>/dev/null |
                LC_ALL=C sort -z
        )

        ui_section "Choose AarForge installation location"
        printf 'Current folder: %b%s%b\n' "$UI_YALE" "$current" "$UI_RESET"
        printf '  %b0)%b %bUse this directory%b\n' "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        printf '  %bu)%b %bGo to parent directory%b\n' "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        printf '  %bn)%b %bCreate a new folder here%b\n' "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        printf '  %bm)%b %bEnter a path manually%b\n' "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        printf '  %bTip: enter a folder number to open it; 0 chooses this folder.%b\n' \
            "$UI_PALE_SLATE" "$UI_RESET"
        for index in "${!directories[@]}"; do
            printf '  %b%d)%b %b%s/%b\n' "$UI_SEAGRASS" "$((index + 1))" "$UI_RESET" \
                "$UI_PALE_SLATE" "${directories[index]##*/}" "$UI_RESET"
        done
        if [[ -n "$status" ]]; then
            info "$status"
            status=''
        fi

        if (( pending_index < ${#pending_actions[@]} )); then
            action="${pending_actions[pending_index]}"
            pending_index=$((pending_index + 1))
        else
            input=''
            read -r -p '? Folder number, 0, u, n, or m: ' input ||
                die 'No installation location selected. Use --prefix DIR for non-interactive setup.'
            pending_actions=()
            pending_index=0
            case "$input" in
                n|N)
                    name=''
                    read -r -p '? New folder name: ' name ||
                        die 'No folder name received.'
                    if [[ -z "$name" || "$name" == . || "$name" == .. || "$name" == */* ]]; then
                        status='Enter a single folder name, without slashes.'
                        continue
                    fi
                    mkdir -p -- "$current/$name" ||
                        die "Cannot create installation directory: $current/$name"
                    SELECTED_PATH="$(cd -- "$current/$name" && pwd -P)" ||
                        die "Cannot access installation directory: $current/$name"
                    finish_selector_frame
                    return 0
                    ;;
                m|M)
                    entry=''
                    read -r -p '? Installation path: ' entry ||
                        die 'No installation path received.'
                    [[ -n "$entry" ]] || {
                        status='Enter an installation path.'
                        continue
                    }
                    entry="$(expand_home "$entry")"
                    [[ "$entry" == /* ]] || entry="$PWD/$entry"
                    mkdir -p -- "$entry" ||
                        die "Cannot create installation directory: $entry"
                    SELECTED_PATH="$(cd -- "$entry" && pwd -P)" ||
                        die "Cannot access installation directory: $entry"
                    finish_selector_frame
                    return 0
                    ;;
            esac
            if ! parse_workspace_actions "$input" "${#directories[@]}"; then
                status='Invalid selection.'
                continue
            fi
            pending_actions=("${WORKSPACE_ACTIONS[@]}")
            action="${pending_actions[0]}"
            pending_index=1
        fi

        case "$action" in
            u)
                parent="$(dirname -- "$current")"
                if [[ "$parent" == "$current" ]]; then
                    status='Already at the filesystem root.'
                else
                    current="$parent"
                fi
                ;;
            d:0)
                SELECTED_PATH="$current"
                finish_selector_frame
                return 0
                ;;
            d:*)
                directory_number="${action#d:}"
                if [[ ! "$directory_number" =~ ^[0-9]+$ ]] ||
                   (( directory_number < 1 || directory_number > ${#directories[@]} )); then
                    status='Folder selection is not available here.'
                    pending_actions=()
                    pending_index=0
                else
                    current="${directories[directory_number - 1]}"
                fi
                ;;
        esac
    done
}

choose_install_prefix() {
    local choice
    while :; do
        ui_section 'Install location'
        printf '  %b1)%b %bQuick install for this user (recommended)%b\n' \
            "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        printf '     %bPrefix: %s/.local%b\n' "$UI_YALE" "$HOME" "$UI_RESET"
        printf '  %b2)%b %bChoose a custom location%b\n' \
            "$UI_SEAGRASS" "$UI_RESET" "$UI_PALE_SLATE" "$UI_RESET"
        choice=''
        read -r -p '? Choose [1]: ' choice ||
            die 'No install option selected. Use --prefix DIR for non-interactive setup.'
        case "${choice,,}" in
            ''|1)
                SELECTED_PATH="$HOME/.local"
                return 0
                ;;
            2)
                select_install_directory
                return 0
                ;;
            *)
                info 'Choose 1 for quick install or 2 for a custom location.'
                ;;
        esac
    done
}

fish_quote() {
    local value="$1"
    value=${value//\\/\\\\}
    value=${value//\'/\\\'}
    printf "'%s'" "$value"
}

path_contains_directory() {
    local target="$1"
    local entry resolved
    local IFS=:
    local -a path_entries=()
    read -r -a path_entries <<< "${PATH:-}"
    for entry in "${path_entries[@]}"; do
        [[ -n "$entry" ]] || entry="$PWD"
        [[ -d "$entry" ]] || continue
        resolved="$(cd -- "$entry" 2>/dev/null && pwd -P)" || continue
        [[ "$resolved" == "$target" ]] && return 0
    done
    return 1
}

add_command_aliases() {
    local shell_name="$1"
    local install_command="$BIN_DIR/aarforge-install"
    local build_command="$BIN_DIR/aarforge-build"
    local login_rc="$HOME/.profile" candidate

    case "$shell_name" in
        bash)
            for candidate in "$HOME/.bash_profile" "$HOME/.bash_login"; do
                if [[ -f "$candidate" ]]; then
                    login_rc="$candidate"
                    break
                fi
            done
            add_line_once "$HOME/.bashrc" "alias aarforge-install=$(shell_quote "$install_command")"
            add_line_once "$HOME/.bashrc" "alias aarforge-build=$(shell_quote "$build_command")"
            add_line_once "$login_rc" "alias aarforge-install=$(shell_quote "$install_command")"
            add_line_once "$login_rc" "alias aarforge-build=$(shell_quote "$build_command")"
            ;;
        zsh)
            add_line_once "$HOME/.zshrc" "alias aarforge-install=$(shell_quote "$install_command")"
            add_line_once "$HOME/.zshrc" "alias aarforge-build=$(shell_quote "$build_command")"
            ;;
        fish)
            add_line_once "$HOME/.config/fish/conf.d/aarforge-aliases.fish" \
                "alias aarforge-install $(fish_quote "$install_command")"
            add_line_once "$HOME/.config/fish/conf.d/aarforge-aliases.fish" \
                "alias aarforge-build $(fish_quote "$build_command")"
            ;;
        *)
            add_line_once "$HOME/.profile" "alias aarforge-install=$(shell_quote "$install_command")"
            add_line_once "$HOME/.profile" "alias aarforge-build=$(shell_quote "$build_command")"
            warn "Alias syntax may vary for shell '$shell_name'; use the command paths printed below if needed."
            ;;
    esac
}

configure_command_access() {
    if path_contains_directory "$BIN_DIR"; then
        info "$BIN_DIR is already on PATH; no aliases are needed."
        COMMAND_ACCESS=path
        return 0
    fi

    warn "$BIN_DIR is not on PATH."
    if confirm "Add aarforge-install and aarforge-build aliases to your shell startup files?" yes; then
        COMMAND_ACCESS=aliases
    else
        info "Aliases were not added. Use the full command paths shown below."
        COMMAND_ACCESS=paths
    fi
}

apply_command_access() {
    if [[ "${COMMAND_ACCESS:-}" == aliases ]]; then
        add_command_aliases "$(basename -- "${SHELL:-bash}")"
        success "AarForge command aliases added for $(basename -- "${SHELL:-bash}")."
    fi
}

resolve_source_dir() {
    local source_file="${BASH_SOURCE[0]}"
    local link_dir link_target

    if [[ "$source_file" != /* ]]; then
        if [[ "$source_file" != */* ]]; then
            source_file="$(command -v "$source_file")" ||
                die "Cannot locate setup script in PATH: ${BASH_SOURCE[0]}"
        else
            source_file="$PWD/$source_file"
        fi
    fi
    while [[ -L "$source_file" ]]; do
        link_dir="$(cd -- "$(dirname -- "$source_file")" && pwd -P)" ||
            die "Cannot access setup script directory: $(dirname -- "$source_file")"
        link_target="$(readlink -- "$source_file")" ||
            die "Cannot resolve setup script symlink: $source_file"
        if [[ "$link_target" == /* ]]; then
            source_file="$link_target"
        else
            source_file="$link_dir/$link_target"
        fi
    done
    [[ -f "$source_file" ]] || die "Setup script not found: $source_file"
    cd -- "$(dirname -- "$source_file")" && pwd -P
}

PREFIX_FROM_ENV="${PREFIX:-}"
PREFIX="${PREFIX_FROM_ENV:-${HOME:-}/.local}"
PREFIX_EXPLICIT=0
[[ -n "$PREFIX_FROM_ENV" ]] && PREFIX_EXPLICIT=1
VERSION="${VERSION:-}"
while (($#)); do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --no-splash)
            NO_SPLASH=1
            shift
            ;;
        --prefix)
            (($# >= 2)) || die "--prefix requires a directory."
            PREFIX="$2"
            PREFIX_EXPLICIT=1
            shift 2
            ;;
        --prefix=*)
            PREFIX="${1#*=}"
            PREFIX_EXPLICIT=1
            shift
            ;;
        --version)
            (($# >= 2)) || die "--version requires a version."
            VERSION="$2"
            shift 2
            ;;
        --version=*)
            VERSION="${1#*=}"
            shift
            ;;
        *)
            die "Unknown option: $1. Use --help for usage."
            ;;
    esac
done

SCRIPT_DIR="$(resolve_source_dir)" || die 'Could not locate AarForge source directory.'
if [[ -z "$VERSION" ]]; then
    IFS= read -r VERSION < "$SCRIPT_DIR/VERSION" ||
        die "Could not read the package version from $SCRIPT_DIR/VERSION."
fi

[[ -n "${HOME:-}" && -d "$HOME" ]] || die 'HOME must point to an existing directory.'
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?(\+[0-9A-Za-z-]+(\.[0-9A-Za-z-]+)*)?$ ]] ||
    die "Invalid version '$VERSION'; expected a version such as 1.2.3 or 1.2.3-beta.2."

[[ "$(uname -s)" == Linux ]] || die 'AarForge setup currently supports Linux only.'
for tool in flock readlink realpath grep find sort cp install ln; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool is required."
done

PREBUILT_DIR="$SCRIPT_DIR/builds/$VERSION"
if [[ -f "$SCRIPT_DIR/Makefile" ]]; then
    BUNDLE_MODE=source
    command -v make >/dev/null 2>&1 || die 'make is required to build AarForge from source.'
    if [[ -n "${CXX:-}" ]]; then
        compiler="${CXX%% *}"
    elif command -v c++ >/dev/null 2>&1; then
        compiler=c++
    else
        compiler=g++
    fi
    command -v "$compiler" >/dev/null 2>&1 ||
        die "C++ compiler not found: $compiler"

    for source in Makefile VERSION src/++/main.cpp src/++/core.cpp src/++/core.hpp \
                  src/++/tests.cpp src/python/worker.py assets/ascii-logo.ans; do
        [[ -f "$SCRIPT_DIR/$source" ]] ||
            die "Required AarForge source file is missing: $SCRIPT_DIR/$source"
    done
else
    BUNDLE_MODE=prebuilt
    for artifact in aarforge-install build python/worker.py assets/ascii-logo.ans; do
        [[ -f "$PREBUILT_DIR/$artifact" ]] ||
            die "Prebuilt AarForge bundle is incomplete; missing: $PREBUILT_DIR/$artifact"
    done
    [[ -x "$PREBUILT_DIR/aarforge-install" && -x "$PREBUILT_DIR/build" ]] ||
        die 'Prebuilt AarForge commands are not executable.'
    [[ -f "$SCRIPT_DIR/assets/ascii-logo.ans" ]] ||
        die "Required setup splash asset is missing: $SCRIPT_DIR/assets/ascii-logo.ans"
fi

show_splash
ui_header 'Setup' 'Install AarForge commands for use from any directory.'
if (( PREFIX_EXPLICIT )); then
    info "Using the requested installation location: $PREFIX"
else
    choose_install_prefix
    PREFIX="$SELECTED_PATH"
fi

PREFIX="$(expand_home "$PREFIX")"
[[ "$PREFIX" == /* ]] || die "Installation prefix must be an absolute path: $PREFIX"
[[ "$PREFIX" != "/" ]] ||
    die "Refusing unsafe installation prefix: $PREFIX"
mkdir -p -- "$PREFIX"
PREFIX="$(cd -- "$PREFIX" && pwd -P)" || die "Cannot access installation prefix: $PREFIX"
[[ -w "$PREFIX" ]] || die "Installation prefix is not writable: $PREFIX"
BIN_DIR="$PREFIX/bin"
mkdir -p -- "$PREFIX/var/lock"
mkdir -p -- "$BIN_DIR"
BIN_DIR="$(cd -- "$BIN_DIR" && pwd -P)" ||
    die "Cannot access command directory: $BIN_DIR"
exec {lock_fd}>"$PREFIX/var/lock/aarforge-setup.lock"
flock -n "$lock_fd" || die 'Another AarForge setup is already running.'

for command_target in "aarforge-install:aarforge-install" "aarforge-build:build"; do
    IFS=: read -r command_name target_name <<< "$command_target"
    command_path="$BIN_DIR/$command_name"
    if [[ -e "$command_path" || -L "$command_path" ]]; then
        resolved_target="$(realpath -e -- "$command_path" 2>/dev/null || true)"
        case "$resolved_target" in
            "$PREFIX/lib/aarforge/"*/"$target_name") ;;
            *) die "Refusing to replace an unrelated command: $command_path" ;;
        esac
    fi
done

configure_command_access

ui_section "Installing AarForge $VERSION"
info "Install location: $PREFIX"
if [[ "$BUNDLE_MODE" == source ]]; then
    make -C "$SCRIPT_DIR" test install \
        PREFIX="$PREFIX" VERSION="$VERSION" CXX="${CXX:-$compiler}"
else
    install -d "$PREFIX/lib/aarforge/$VERSION" "$BIN_DIR"
    cp -a "$PREBUILT_DIR/." "$PREFIX/lib/aarforge/$VERSION/"
    ln -sfn "$PREFIX/lib/aarforge/$VERSION/aarforge-install" "$BIN_DIR/aarforge-install"
    ln -sfn "$PREFIX/lib/aarforge/$VERSION/build" "$BIN_DIR/aarforge-build"
fi

[[ -x "$BIN_DIR/aarforge-install" ]] ||
    die "Installer command was not created: $BIN_DIR/aarforge-install"
[[ -x "$BIN_DIR/aarforge-build" ]] ||
    die "Builder command was not created: $BIN_DIR/aarforge-build"
"$BIN_DIR/aarforge-install" --version | grep -Fx "AarForge $VERSION" >/dev/null ||
    die 'Installed installer failed its version check.'
"$BIN_DIR/aarforge-build" --help >/dev/null ||
    die 'Installed builder failed its help check.'

apply_command_access
ui_section 'Ready to go'
success "AarForge $VERSION is installed."
info "Setup a workspace: $BIN_DIR/aarforge-install"
info "Train in a workspace: cd /path/to/workspace && ./build"
info "Or train by path: $BIN_DIR/aarforge-build --workspace /path/to/workspace"
case "${COMMAND_ACCESS:-}" in
    aliases)
        info 'Open a new terminal to use the aliases, or use the command paths above.'
        ;;
    paths)
        info 'Use the command paths above; no aliases were added.'
        ;;
esac
