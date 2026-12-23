#!/usr/bin/env bash
# ==============================================================================
#  ॥ आकल्पजन्मकोटीनां यज्ञव्रततपःक्रियाः ।
#    ताः सर्वाः सफला देवि गुरोः सन्तोषमात्रतः ॥
#
#  🙏 Dedicated in the Beloved Lotus Feet of My Pujya Gurudev
#     Sant Shri Asharamji Bapu ♥️ 🙇
#
#  ✨ Made with devotion by Narayan Bhardwaj
# ==============================================================================
# Akshar Input Tools — Modern Linux Setup & Maintenance Utility

set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1

readonly INSTALLER_VERSION="3.11"
readonly SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
readonly BUILD_DIR="$SCRIPT_DIR/build"
readonly CORE_DIR="$SCRIPT_DIR/core"
readonly FCITX5_DIR="$SCRIPT_DIR/fcitx5"
readonly ASSETS_DIR="$SCRIPT_DIR/assets"
readonly SRC_DIR="$SCRIPT_DIR/src"
readonly DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}"
readonly GTK_APP_DIR="$DATA_DIR/akshar/app"

readonly CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/akshar-input-tools"
readonly CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/akshar-input-tools"
readonly FCITX_CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/fcitx5"
readonly ENV_CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/environment.d"
readonly AUTOSTART_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/autostart"

# Runtime state
SUDO_KEEPALIVE_PID=""
ACTIVE_CHILD_PID=""
NON_INTERACTIVE=0
MENU_RESULT=""
MENU_INDEX=0
CACHED_STATUS_BLOCK=""
UI_PAD="  "
UI_TABLE_PAD="  "
TERM_COLS=80
TERM_ROWS=24
readonly UI_WIDTH=90
UI_CONTENT_W=90
UI_TABLE_W=126
UI_COMPACT=0
UI_RESIZED=0
FORCE_FULL_STATUS=0

# Size tracking state for summary tables
declare -A PRE_REMOVE_SIZES=()
declare -A SEEN_TOTAL_PATHS=()
TABLE_BYTES=0
TABLE_KEPT_BYTES=0
GRAND_BYTES=0
GRAND_KEPT_BYTES=0

# In-script Preferences (defaults)
PREF_SHOW_SUMMARY="yes"
PREF_INSTALL_SYS_PKGS="yes"
PREF_REMOVE_SYS_PKGS="no"
PREF_PURGE_USER_DATA="no"
PREF_SYNC_ACCENT="yes"
PREF_HIDE_FCITX_CONFIG="yes"
PREF_CLEAN_BUILD_AFTER_INSTALL="yes"
PREF_GTK_LANGS=""
PREF_FCITX_LANGS=""

# CLI overrides (empty = use in-script default/prompted value)
CLI_SUMMARY=""
CLI_INSTALL_SYS_PKGS=""
CLI_REMOVE_SYS_PKGS=""
CLI_PURGE_DATA=""
CLI_CLEAN_BUILD=""
CLI_HIDE_FCITX_CONFIG=""
CLI_GTK_LANGS=""
CLI_FCITX_LANGS=""
CLI_LANG_STATUS_CODE=""
CLI_TARGET_LANG=""
SELECTED_LANG_CODE=""

# ==============================================================================
# TERMINAL PALETTE & LIFECYCLE SAFETY
# ==============================================================================

if [[ -t 1 && "${TERM:-dumb}" != "dumb" && -z "${NO_COLOR:-}" ]]; then
    readonly IS_TTY=1
    readonly C_RESET=$'\033[0m'
    readonly C_BOLD=$'\033[1m'
    readonly C_ACCENT=$'\033[38;5;75m'
    readonly C_CYAN=$'\033[38;5;81m'
    readonly C_WHITE=$'\033[38;5;255m'
    readonly C_MUTED=$'\033[38;5;244m'
    readonly C_GREEN=$'\033[38;5;78m'
    readonly C_YELLOW=$'\033[38;5;221m'
    readonly C_RED=$'\033[38;5;203m'
    readonly C_SEL_BG=$'\033[48;5;236m'
    readonly ESC_CLEAR_EOL=$'\033[K'
    readonly ESC_CLEAR_EOS=$'\033[J'
    readonly ESC_HOME=$'\033[H'
else
    readonly IS_TTY=0
    readonly C_RESET='' C_BOLD='' C_ACCENT='' C_CYAN=''
    readonly C_WHITE='' C_MUTED='' C_GREEN='' C_YELLOW='' C_RED='' C_SEL_BG=''
    readonly ESC_CLEAR_EOL='' ESC_CLEAR_EOS='' ESC_HOME=''
fi

_kill_tree() {
    local pid="$1"
    local child
    if command -v pgrep >/dev/null 2>&1; then
        while read -r child; do
            [[ -n "$child" ]] && _kill_tree "$child"
        done < <(pgrep -P "$pid" 2>/dev/null || true)
    fi
    kill "$pid" 2>/dev/null || true
}

cleanup() {
    if [[ -n "${ACTIVE_CHILD_PID:-}" ]] && kill -0 "$ACTIVE_CHILD_PID" 2>/dev/null; then
        _kill_tree "$ACTIVE_CHILD_PID"
    fi
    if [[ -n "${SUDO_KEEPALIVE_PID:-}" ]] && kill -0 "$SUDO_KEEPALIVE_PID" 2>/dev/null; then
        kill "$SUDO_KEEPALIVE_PID" 2>/dev/null || true
    fi
    printf '%s' "$C_RESET"
    if (( IS_TTY == 1 )); then
        printf '\033[?25h'
    fi
}

handle_signal() {
    local code="${1:-130}"
    cleanup
    printf '\n%s%sInterrupted. Terminal restored.%s\n' "${UI_PAD}" "$C_YELLOW" "$C_RESET"
    exit "$code"
}

quit_and_close_terminal() {
    cleanup
    clear_screen
    exit 0
}

trap 'cleanup' EXIT
trap 'handle_signal 130' INT
trap 'handle_signal 143' TERM
trap 'handle_signal 129' HUP
trap 'UI_RESIZED=1' WINCH

cd "$SCRIPT_DIR"

# ==============================================================================
# SYSTEM & PACKAGE DETECTION (CACHED DISTRO METADATA + NATIVE PKG QUERIES)
# ==============================================================================

_detect_distro_family() {
    local combined=""
    if [[ -f /etc/os-release ]]; then
        combined="$( (
            # shellcheck disable=SC1091
            source /etc/os-release 2>/dev/null || true
            printf '%s %s' "${ID:-}" "${ID_LIKE:-}"
        ) )"
    fi

    if [[ "$combined" =~ (arch|cachyos|manjaro|endeavouros|garuda|artix) ]]; then
        printf 'arch'
    elif [[ "$combined" =~ (debian|ubuntu|mint|pop|elementary|kali|raspbian) ]]; then
        printf 'debian'
    elif [[ "$combined" =~ (fedora|rhel|centos|almalinux|rocky) ]]; then
        printf 'fedora'
    elif [[ "$combined" =~ (suse|opensuse) ]]; then
        printf 'suse'
    elif command -v pacman >/dev/null 2>&1; then
        printf 'arch'
    elif command -v apt-get >/dev/null 2>&1; then
        printf 'debian'
    elif command -v dnf >/dev/null 2>&1; then
        printf 'fedora'
    elif command -v zypper >/dev/null 2>&1; then
        printf 'suse'
    else
        printf 'unknown'
    fi
}

readonly DISTRO_FAMILY="$(_detect_distro_family)"

case "$DISTRO_FAMILY" in
    arch)
        readonly DISTRO_DISPLAY="Arch Linux (pacman)"
        readonly DISTRO_SHORT="pacman"
        readonly -a MARISA_PKGS=(marisa)
        readonly -a FCITX5_PKGS=(fcitx5 fcitx5-gtk fcitx5-qt)
        ;;
    debian)
        readonly DISTRO_DISPLAY="Debian / Ubuntu (apt)"
        readonly DISTRO_SHORT="apt"
        readonly -a MARISA_PKGS=(libmarisa-dev libmarisa0)
        readonly -a FCITX5_PKGS=(fcitx5 libfcitx5core-dev libfcitx5utils-dev libfcitx5config-dev fcitx5-frontend-gtk4 fcitx5-frontend-gtk3 fcitx5-frontend-qt5)
        ;;
    fedora)
        readonly DISTRO_DISPLAY="Fedora / RHEL (dnf)"
        readonly DISTRO_SHORT="dnf"
        readonly -a MARISA_PKGS=(marisa-devel marisa)
        readonly -a FCITX5_PKGS=(fcitx5 fcitx5-devel fcitx5-gtk fcitx5-qt)
        ;;
    suse)
        readonly DISTRO_DISPLAY="openSUSE (zypper)"
        readonly DISTRO_SHORT="zypper"
        readonly -a MARISA_PKGS=(marisa-devel)
        readonly -a FCITX5_PKGS=(fcitx5 fcitx5-devel fcitx5-gtk fcitx5-qt5)
        ;;
    *)
        readonly DISTRO_DISPLAY="Linux (Generic)"
        readonly DISTRO_SHORT="system"
        readonly -a MARISA_PKGS=(marisa)
        readonly -a FCITX5_PKGS=(fcitx5 fcitx5-gtk fcitx5-qt)
        ;;
esac

_is_pkg_installed() {
    local pkg="$1"
    case "$DISTRO_FAMILY" in
        arch)        pacman -Q "$pkg" >/dev/null 2>&1 ;;
        debian)      dpkg-query -W -f='${Status}\n' "$pkg" 2>/dev/null | grep -qx "install ok installed" ;;
        fedora|suse) rpm -q "$pkg" >/dev/null 2>&1 ;;
        *)           command -v "$pkg" >/dev/null 2>&1 ;;
    esac
}

_get_pkg_bytes() {
    local pkg="$1"
    local val=""
    case "$DISTRO_FAMILY" in
        arch)
            val="$(LC_ALL=C pacman -Qi "$pkg" 2>/dev/null | awk -F': ' '/^Installed Size/ {
                split($2, a, " ");
                num = a[1] + 0; unit = a[2];
                if (unit ~ /^Gi?B$/) printf "%.0f", num * 1073741824;
                else if (unit ~ /^Mi?B$/) printf "%.0f", num * 1048576;
                else if (unit ~ /^Ki?B$/) printf "%.0f", num * 1024;
                else printf "%.0f", num;
                exit
            }' || true)"
            ;;
        debian)
            val="$(dpkg-query -W -f='${Installed-Size}\n' "$pkg" 2>/dev/null | awk '{printf "%.0f", ($1 + 0) * 1024}' || true)"
            ;;
        fedora|suse)
            val="$(rpm -q --queryformat '%{SIZE}\n' "$pkg" 2>/dev/null || true)"
            ;;
    esac
    if [[ "$val" =~ ^[0-9]+$ ]]; then
        printf '%s' "$val"
    else
        printf '0'
    fi
}

_get_pkg_version() {
    local pkg="$1"
    case "$DISTRO_FAMILY" in
        arch)        LC_ALL=C pacman -Qi "$pkg" 2>/dev/null | awk -F': ' '/^Version/ {print $2; exit}' || true ;;
        debian)      dpkg-query -W -f='${Version}\n' "$pkg" 2>/dev/null || true ;;
        fedora|suse) rpm -q --queryformat '%{VERSION}-%{RELEASE}\n' "$pkg" 2>/dev/null || true ;;
    esac
}

_get_pkg_role() {
    case "$1" in
        marisa|libmarisa0)             printf 'MARISA Trie succinct library' ;;
        libmarisa-dev|marisa-devel)    printf 'MARISA Trie C++ dev headers' ;;
        fcitx5)                        printf 'Fcitx 5 core framework & daemon' ;;
        fcitx5-devel)                  printf 'Fcitx 5 C++ development headers' ;;
        libfcitx5core-dev)             printf 'Fcitx 5 core development headers' ;;
        libfcitx5utils-dev)            printf 'Fcitx 5 utils development headers' ;;
        libfcitx5config-dev)           printf 'Fcitx 5 config development headers' ;;
        fcitx5-gtk)                    printf 'Fcitx 5 GTK input method modules' ;;
        fcitx5-frontend-gtk3)          printf 'Fcitx 5 GTK 3 frontend module' ;;
        fcitx5-frontend-gtk4)          printf 'Fcitx 5 GTK 4 frontend module' ;;
        fcitx5-qt|fcitx5-qt5)          printf 'Fcitx 5 Qt input method module' ;;
        fcitx5-frontend-qt5)           printf 'Fcitx 5 Qt 5 frontend module' ;;
        *)                             printf 'Akshar system dependency' ;;
    esac
}

_get_missing_from_list() {
    local -a missing=()
    local pkg
    for pkg in "$@"; do
        if ! _is_pkg_installed "$pkg"; then
            missing+=("$pkg")
        fi
    done
    if (( ${#missing[@]} > 0 )); then
        printf '%s\n' "${missing[*]}"
    fi
}

_get_installed_from_list() {
    local -a installed=()
    local pkg
    for pkg in "$@"; do
        if _is_pkg_installed "$pkg"; then
            installed+=("$pkg")
        fi
    done
    if (( ${#installed[@]} > 0 )); then
        printf '%s\n' "${installed[*]}"
    fi
}

_get_missing_marisa_packages() {
    _get_missing_from_list "${MARISA_PKGS[@]}"
}

_get_installed_marisa_packages() {
    _get_installed_from_list "${MARISA_PKGS[@]}"
}

_get_missing_fcitx5_packages() {
    _get_missing_from_list "${FCITX5_PKGS[@]}"
}

_get_installed_fcitx5_packages() {
    _get_installed_from_list "${FCITX5_PKGS[@]}"
}

detect_system_accent_color() {
    local accent=""
    if command -v gsettings >/dev/null 2>&1; then
        accent="$(gsettings get org.gnome.desktop.interface accent-color 2>/dev/null | tr -d "'\" " || true)"
    fi
    case "$accent" in
        teal)   printf '#2190a4 #5bc8af' ;;
        green)  printf '#3a944a #62c073' ;;
        yellow) printf '#c88800 #e5a50a' ;;
        orange) printf '#ed5b00 #ff7800' ;;
        red)    printf '#e62d42 #ff5a6a' ;;
        pink)   printf '#d56199 #f085b7' ;;
        purple) printf '#9141ac #c061cb' ;;
        slate)  printf '#6f8396 #99aab8' ;;
        *)      printf '#3584e4 #78aeed' ;;
    esac
}

# ==============================================================================
# MINIMAL UI PRIMITIVES & BYTE SIZE HELPERS
# ==============================================================================

_make_rule() {
    local width="${1:-90}"
    local line
    printf -v line '%*s' "$width" ''
    printf '%s' "${line// /─}"
}

readonly UI_RULE_LINE="$(_make_rule "$UI_WIDTH")"
UI_RULE_DRAW="$UI_RULE_LINE"
readonly UI_TABLE_FULL_RULE="$(_make_rule 126)"

_term_size() {
    local rows="" cols=""
    if (( IS_TTY == 1 )) && [[ -r /dev/tty ]]; then
        read -r rows cols < <(stty size </dev/tty 2>/dev/null || true)
    fi
    if [[ ! "$cols" =~ ^[0-9]+$ ]] && [[ "${COLUMNS:-}" =~ ^[0-9]+$ ]]; then
        cols="$COLUMNS"
    fi
    if [[ ! "$cols" =~ ^[0-9]+$ ]] && command -v tput >/dev/null 2>&1; then
        cols="$(tput cols 2>/dev/null || true)"
    fi
    if [[ ! "$rows" =~ ^[0-9]+$ ]] && [[ "${LINES:-}" =~ ^[0-9]+$ ]]; then
        rows="$LINES"
    fi
    if [[ ! "$rows" =~ ^[0-9]+$ ]] && command -v tput >/dev/null 2>&1; then
        rows="$(tput lines 2>/dev/null || true)"
    fi
    TERM_COLS="${cols:-80}"
    TERM_ROWS="${rows:-24}"
}

_refresh_ui_padding() {
    _term_size
    UI_CONTENT_W=$(( TERM_COLS >= UI_WIDTH ? UI_WIDTH : (TERM_COLS > 6 ? TERM_COLS - 2 : TERM_COLS) ))
    local pad_w=$(( (TERM_COLS - UI_CONTENT_W) / 2 ))
    (( pad_w < 0 )) && pad_w=0
    printf -v UI_PAD '%*s' "$pad_w" ''

    if (( UI_CONTENT_W <= UI_WIDTH )); then
        UI_RULE_DRAW="${UI_RULE_LINE:0:$UI_CONTENT_W}"
    else
        UI_RULE_DRAW="$UI_RULE_LINE"
    fi

    UI_TABLE_W=$(( TERM_COLS >= 132 ? 126 : UI_CONTENT_W ))
    local t_block_w=$(( TERM_COLS >= 132 ? 130 : UI_TABLE_W ))
    local tpad_w=$(( (TERM_COLS - t_block_w) / 2 ))
    (( tpad_w < 0 )) && tpad_w=0
    printf -v UI_TABLE_PAD '%*s' "$tpad_w" ''

    UI_COMPACT=0
    if (( IS_TTY == 1 )); then
        if (( TERM_ROWS < 20 )); then
            UI_COMPACT=2
        elif (( TERM_ROWS < 31 )) || (( TERM_COLS < UI_WIDTH && TERM_ROWS < 38 )); then
            UI_COMPACT=1
        fi
    fi
}

_truncate_str() {
    local s="$1" max="$2"
    if (( max <= 0 )); then
        return 0
    fi
    if (( ${#s} <= max )); then
        printf '%s' "$s"
    elif (( max > 3 )); then
        printf '%s...' "${s:0:$((max - 3))}"
    else
        printf '%s' "${s:0:$max}"
    fi
}

_truncate_path_mid() {
    local s="$1" max="$2"
    if (( max <= 0 )); then
        return 0
    fi
    if (( ${#s} <= max )); then
        printf '%s' "$s"
    elif (( max <= 8 )); then
        _truncate_str "$s" "$max"
    else
        local head=$(( (max - 3) / 3 ))
        (( head < 3 )) && head=3
        local tail=$(( max - 3 - head ))
        printf '%s...%s' "${s:0:$head}" "${s: -$tail}"
    fi
}

clear_screen() {
    if (( IS_TTY == 1 )); then
        printf '\033[2J\033[H'
    fi
}

ui_rule() {
    printf '%s%s%s%s\n' "$UI_PAD" "$C_MUTED" "$UI_RULE_DRAW" "$C_RESET"
}

ui_header() {
    local subtitle="${1:-Setup & Maintenance}"
    _refresh_ui_padding
    clear_screen
    local hdr_text
    if (( UI_CONTENT_W < 52 )); then
        hdr_text="$(_truncate_str "◆ AKSHAR · v${INSTALLER_VERSION}" "$UI_CONTENT_W")"
        printf '\n%s%s%s%s\n' "$UI_PAD" "$C_WHITE$C_BOLD" "$hdr_text" "$C_RESET"
    else
        local sub_short
        sub_short="$(_truncate_str "$subtitle · v${INSTALLER_VERSION}" "$(( UI_CONTENT_W - 24 ))")"
        printf '\n%s%s◆ AKSHAR INPUT TOOLS%s   %s%s%s\n' \
            "$UI_PAD" "$C_WHITE$C_BOLD" "$C_RESET" \
            "$C_MUTED" "$sub_short" "$C_RESET"
    fi
    ui_rule
}

ui_section() {
    printf '\n%s%s%s%s\n' "$UI_PAD" "$C_ACCENT$C_BOLD" "$(_truncate_str "$1" "$UI_CONTENT_W")" "$C_RESET"
}

ui_kv() {
    local kw=24
    if (( UI_CONTENT_W < 58 )); then
        kw=18
    fi
    printf '%s  %s%-*s%s %s\n' "$UI_PAD" "$C_MUTED" "$kw" "$(_truncate_str "$1" "$kw")" "$C_RESET" "$2"
}

pause_any_key() {
    if [[ -t 0 && "$NON_INTERACTIVE" -eq 0 ]]; then
        printf '\n%s%sPress any key to return to main menu...%s' "$UI_PAD" "$C_MUTED" "$C_RESET"
        local k=""
        IFS= read -rsn1 k || true
        if [[ "$k" == $'\x1b' ]]; then
            read -rsn2 -t 0.02 _ || true
        fi
        printf '\n'
    fi
}

_get_path_bytes() {
    local full="$1"
    if [[ ! -e "$full" && ! -L "$full" ]]; then
        printf '0'
        return 0
    fi
    local bytes=""
    bytes="$(du -sb "$full" 2>/dev/null | cut -f1 || true)"
    if [[ "$bytes" =~ ^[0-9]+$ ]]; then
        printf '%s' "$bytes"
    else
        printf '0'
    fi
}

_format_bytes() {
    local bytes="${1:-0}"
    if [[ ! "$bytes" =~ ^[0-9]+$ ]] || (( bytes <= 0 )); then
        printf '0 B'
        return 0
    fi
    awk -v b="$bytes" 'BEGIN {
        if (b < 1024) printf "%d B", b
        else if (b < 1048576) printf "%.1fK", b / 1024
        else if (b < 1073741824) printf "%.1fM", b / 1048576
        else printf "%.2fG", b / 1073741824
    }'
}

_display_path() {
    local p="$1"
    if [[ "$p" == "$HOME" ]]; then
        printf '~'
    elif [[ "$p" == "$HOME/"* ]]; then
        printf '~/%s' "${p#$HOME/}"
    else
        printf '%s' "$p"
    fi
}

_snapshot_removal_sizes() {
    PRE_REMOVE_SIZES=()
    local -a targets=(
        "~/.local/bin/akshar-input-tools"
        "$(_display_path "$DATA_DIR/akshar/app")"
        "$(_display_path "$DATA_DIR/applications/akshar-input-tools.desktop")"
        "$(_display_path "$DATA_DIR/applications/fcitx5-configtool.desktop")"
        "$(_display_path "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg")"
        "$(_display_path "$CONFIG_DIR/config.json")"
        "$(_display_path "$CONFIG_DIR/ime.conf")"
        "$(_display_path "$CACHE_DIR")"
        "~/.local/lib/fcitx5/libakshar-fcitx5.so"
        "$(_display_path "$DATA_DIR/fcitx5/addon/akshar.conf")"
        "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-light")"
        "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-dark")"
        "$(_display_path "$ENV_CONFIG_DIR/fcitx.conf")"
        "$(_display_path "$AUTOSTART_DIR/fcitx5.desktop")"
        "$(_display_path "$FCITX_CONFIG_DIR/config")"
        "$(_display_path "$FCITX_CONFIG_DIR/conf/classicui.conf")"
        "$(_display_path "$FCITX_CONFIG_DIR/profile")"
        "~/.local/lib/libakshar.so"
        "$(_display_path "$DATA_DIR/akshar/dicts")"
        "$(_display_path "$DATA_DIR/akshar/emoji")"
        "$(_display_path "$DATA_DIR/akshar/hindi_dict.bin")"
        "$(_display_path "$DATA_DIR/akshar")"
    )

    local p full
    for p in "${targets[@]}"; do
        full="${p/#\~/$HOME}"
        if [[ -e "$full" || -L "$full" ]]; then
            PRE_REMOVE_SIZES["$p"]="$(_get_path_bytes "$full")"
        fi
    done

    local im_conf im_total=0
    for im_conf in "$DATA_DIR/fcitx5/inputmethod/akshar-"*.conf; do
        if [[ -e "$im_conf" || -L "$im_conf" ]]; then
            im_total=$(( im_total + $(_get_path_bytes "$im_conf") ))
        fi
    done
    if (( im_total > 0 )); then
        PRE_REMOVE_SIZES["$(_display_path "$DATA_DIR/fcitx5/inputmethod/akshar-*.conf")"]="$im_total"
    fi

    local pkg
    for pkg in "${MARISA_PKGS[@]}" "${FCITX5_PKGS[@]}"; do
        if _is_pkg_installed "$pkg"; then
            PRE_REMOVE_SIZES["pkg:$pkg"]="$(_get_pkg_bytes "$pkg")"
        fi
    done
}

# ==============================================================================
# IN-SCRIPT PREFERENCES (INSTANT SINGLE-KEY TOGGLE — NO ENTER REQUIRED)
# ==============================================================================

apply_cli_preferences() {
    if [[ -n "$CLI_SUMMARY" ]]; then PREF_SHOW_SUMMARY="$CLI_SUMMARY"; fi
    if [[ -n "$CLI_INSTALL_SYS_PKGS" ]]; then PREF_INSTALL_SYS_PKGS="$CLI_INSTALL_SYS_PKGS"; fi
    if [[ -n "$CLI_REMOVE_SYS_PKGS" ]]; then PREF_REMOVE_SYS_PKGS="$CLI_REMOVE_SYS_PKGS"; fi
    if [[ -n "$CLI_PURGE_DATA" ]]; then PREF_PURGE_USER_DATA="$CLI_PURGE_DATA"; fi
    if [[ -n "$CLI_CLEAN_BUILD" ]]; then PREF_CLEAN_BUILD_AFTER_INSTALL="$CLI_CLEAN_BUILD"; fi
    if [[ -n "${CLI_HIDE_FCITX_CONFIG:-}" ]]; then PREF_HIDE_FCITX_CONFIG="$CLI_HIDE_FCITX_CONFIG"; fi
    if [[ -n "${CLI_GTK_LANGS:-}" ]]; then PREF_GTK_LANGS="$CLI_GTK_LANGS"; fi
    if [[ -n "${CLI_FCITX_LANGS:-}" ]]; then PREF_FCITX_LANGS="$CLI_FCITX_LANGS"; fi
    return 0
}

_normalize_lang_code() {
    local raw="${1:-}"
    raw="${raw,,}"
    raw="${raw%%-*}"
    raw="${raw// /}"
    printf '%s' "$raw"
}

_detect_fcitx_addon_dirs() {
    local -a dirs=("$HOME/.local/lib/fcitx5")
    local sys_dir=""
    if command -v pkg-config >/dev/null 2>&1; then
        sys_dir="$(pkg-config --variable=addondir Fcitx5Core 2>/dev/null || true)"
        if [[ -n "$sys_dir" && -d "$sys_dir" ]]; then
            dirs+=("$sys_dir")
        fi
    fi
    local d
    for d in /usr/lib/*/fcitx5 /usr/lib64/fcitx5 /usr/lib/fcitx5; do
        if [[ -d "$d" ]]; then
            local seen=0 existing
            for existing in "${dirs[@]}"; do
                [[ "$existing" == "$d" ]] && seen=1 && break
            done
            (( seen == 0 )) && dirs+=("$d")
        fi
    done
    local IFS=':'
    printf '%s' "${dirs[*]}"
}

_query_languages_tsv() {
    python3 "$SRC_DIR/lang_manager.py" list-json 2>/dev/null | python3 -c '
import json, sys
def _clean(v):
    return str(v).replace("\t", " ").replace("\r", " ").replace("\n", " ").replace("\x1e", " ").replace("\x1f", " ")
data = json.load(sys.stdin)
for item in data["languages"]:
    p = item["pillars"]
    fields = [item["code"], item["short"], item["name"], item["readiness_label"]]
    for k in ("cache", "dict", "rules", "google", "ai", "features"):
        fields.append(p[k]["state"])
        fields.append(p[k]["symbol"])
        fields.append(p[k]["state_label"])
        fields.append(p[k]["detail"])
    print("\x1e".join(_clean(f) for f in fields))
' 2>/dev/null || true
}

_has_any_akshar_im_conf() {
    compgen -G "$DATA_DIR/fcitx5/inputmethod/akshar-*.conf" >/dev/null
}

_resolve_saved_langs() {
    local target="$1"
    local val=""
    if [[ "$target" == "gtk" ]]; then
        val="$(python3 "$SRC_DIR/lang_manager.py" get-gtk 2>/dev/null || echo hi)"
    elif [[ "$target" == "installed" ]]; then
        val="$(python3 "$SRC_DIR/lang_manager.py" installed-langs 2>/dev/null || echo hi)"
    else
        val="$(python3 "$SRC_DIR/lang_manager.py" get-fcitx 2>/dev/null || echo hi)"
    fi
    printf '%s' "${val:-hi}"
}

_has_dict_dataset() {
    local code
    code="$(_normalize_lang_code "$1")"
    local lang_dir="$SCRIPT_DIR/data/words/raw/${code}"
    if [[ "$code" == "hi" && -f "$lang_dir/hindi_words_with_freq.tsv" ]]; then
        return 0
    fi
    [[ -f "$lang_dir/${code}_words_with_freq.tsv" || -f "$lang_dir/words_with_freq.tsv" ]]
}

select_installed_language() {
    local title="$1"
    local allow_all="${2:-1}"
    local mode="${3:-all}"
    SELECTED_LANG_CODE=""

    local installed_csv
    installed_csv="$(_resolve_saved_langs installed)"
    local raw_tsv
    raw_tsv="$(python3 "$SRC_DIR/lang_manager.py" list-json 2>/dev/null | python3 -c '
import json, sys
data = json.load(sys.stdin)
for item in data["languages"]:
    print("\t".join([item["code"], item["name"], item["readiness_label"], item["pillars"]["dict"]["state"]]))
' 2>/dev/null || true)"

    local -a opts=() opt_codes=()
    local sc=1
    local -a installed_list=()
    local -a arr=()
    IFS=',' read -ra arr <<< "$installed_csv"
    local c
    for c in "${arr[@]}"; do
        c="${c// /}"
        [[ -n "$c" ]] && installed_list+=("$c")
    done

    if (( allow_all == 1 )) && [[ ${#installed_list[@]} -gt 1 || "$mode" == "deployed" || "$mode" == "emoji" ]]; then
        if [[ "$mode" == "deployed" ]]; then
            opts+=("All Languages|Inspect common and language-specific deployed files for all languages.|a")
        elif [[ "$mode" == "emoji" ]]; then
            opts+=("All 24 Languages|Compile AKSHAR5 emoji dictionaries for all 24 languages.|a")
        else
            opts+=("All Installed Languages|Run for all enabled languages (${installed_csv}).|a")
        fi
        opt_codes+=("all")
    fi

    local code name readiness dstate key_s
    while IFS=$'\t' read -r code name readiness dstate; do
        [[ -n "$code" ]] || continue
        [[ ",${installed_csv}," == *",${code},"* ]] || continue
        if [[ "$mode" == "dict" && "$dstate" != "yes" ]]; then
            continue
        fi
        if (( sc <= 9 )); then
            key_s="$sc"
            sc=$(( sc + 1 ))
        else
            key_s=""
        fi
        local disp_name="${name%% (*} (${code})"
        local desc="Target ${disp_name}  (${readiness})"
        if [[ "$mode" == "dict" ]]; then
            desc="Build/verify MARISA Trie dictionary for ${disp_name}"
        fi
        opts+=("${disp_name}|${desc}|${key_s}")
        opt_codes+=("$code")
    done <<< "$raw_tsv"

    if (( ${#opt_codes[@]} == 0 )); then
        ui_header "$title"
        if [[ "$mode" == "dict" ]]; then
            printf '\n%s%s! None of the installed languages (%s) have a buildable dictionary dataset yet.%s\n' \
                "$UI_PAD" "$C_YELLOW" "$installed_csv" "$C_RESET"
        else
            printf '\n%s%s! No installed languages found.%s\n' "$UI_PAD" "$C_YELLOW" "$C_RESET"
        fi
        return 2
    fi

    local -a menu_items=("${opts[@]}" "Back|Return to previous menu.|b")
    select_option "$title" 0 0 "${menu_items[@]}"

    case "$MENU_RESULT" in
        b|B) return 1 ;;
        q|Q) quit_and_close_terminal ;;
    esac

    if (( MENU_INDEX >= 0 && MENU_INDEX < ${#opt_codes[@]} )); then
        SELECTED_LANG_CODE="${opt_codes[$MENU_INDEX]}"
        return 0
    fi
    return 1
}

select_languages_multi() {
    local target="$1"
    local title="$2"
    local default_csv="$3"

    if [[ ! -t 0 || "$NON_INTERACTIVE" -eq 1 || "$IS_TTY" -eq 0 ]]; then
        return 0
    fi

    local raw_tsv
    raw_tsv="$(_query_languages_tsv)"
    [[ -n "$raw_tsv" ]] || return 0

    local -a codes=() shorts=() names=() readiness=()
    local -a p_cache=() p_dict=() p_rules=() p_google=() p_ai=() p_features=()
    local c sh nm rd cs csym clbl cdet ds dsym dlbl ddet rs rsym rlbl rdet gs gsym glbl gdet as asym albl adet fs fsym flbl fdet
    while IFS=$'\x1e' read -r c sh nm rd \
        cs csym clbl cdet \
        ds dsym dlbl ddet \
        rs rsym rlbl rdet \
        gs gsym glbl gdet \
        as asym albl adet \
        fs fsym flbl fdet; do
        [[ -n "$c" ]] || continue
        codes+=("$c"); shorts+=("$sh"); names+=("$nm"); readiness+=("$rd")
        p_cache+=("${cs}"$'\x1f'"${csym}"$'\x1f'"${clbl}"$'\x1f'"${cdet}")
        p_dict+=("${ds}"$'\x1f'"${dsym}"$'\x1f'"${dlbl}"$'\x1f'"${ddet}")
        p_rules+=("${rs}"$'\x1f'"${rsym}"$'\x1f'"${rlbl}"$'\x1f'"${rdet}")
        p_google+=("${gs}"$'\x1f'"${gsym}"$'\x1f'"${glbl}"$'\x1f'"${gdet}")
        p_ai+=("${as}"$'\x1f'"${asym}"$'\x1f'"${albl}"$'\x1f'"${adet}")
        p_features+=("${fs}"$'\x1f'"${fsym}"$'\x1f'"${flbl}"$'\x1f'"${fdet}")
    done <<< "$raw_tsv"

    local total=${#codes[@]}
    (( total > 0 )) || return 0

    declare -A checked=()
    local part
    local -a def_arr=()
    IFS=',' read -ra def_arr <<< "$default_csv"
    for part in "${def_arr[@]}"; do
        part="${part// /}"
        [[ -n "$part" ]] && checked["$part"]=1
    done
    if (( ${#checked[@]} == 0 )); then
        checked["hi"]=1
    fi

    _pillar_color() {
        case "$1" in
            yes) printf '%s' "$C_GREEN" ;;
            *)   printf '%s' "$C_MUTED" ;;
        esac
    }

    local cursor=0 scroll_top=0 key="" rest="" i=0
    local min_notice=""
    printf '\033[?25l'
    while true; do
        _refresh_ui_padding
        local max_visible=$(( TERM_ROWS - 15 ))
        (( max_visible < 5 )) && max_visible=5
        (( max_visible > total )) && max_visible=$total
        if (( cursor < scroll_top )); then
            scroll_top=$cursor
        elif (( cursor >= scroll_top + max_visible )); then
            scroll_top=$(( cursor - max_visible + 1 ))
        fi
        local end_idx=$(( scroll_top + max_visible ))
        (( end_idx > total )) && end_idx=$total

        local buf=""
        buf+="${ESC_HOME}"
        buf+="${UI_PAD}${C_WHITE}${C_BOLD}◆ AKSHAR INPUT TOOLS${C_RESET}   ${C_MUTED}${title} · v${INSTALLER_VERSION}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        buf+="${UI_PAD}${C_MUTED}${UI_RULE_DRAW}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        buf+="${UI_PAD}${C_MUTED}↑/↓ Move  ·  Space Toggle  ·  a All  ·  r Reset (hi)  ·  Enter Confirm  ·  Esc/b Back${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        if (( scroll_top > 0 )); then
            buf+="${UI_PAD}${C_MUTED}  ↑ ${scroll_top} more above${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        else
            buf+="${ESC_CLEAR_EOL}"$'\n'
        fi

        for (( i = scroll_top; i < end_idx; i++ )); do
            local code="${codes[$i]}"
            local mark="[ ]" mark_col="$C_MUTED"
            if [[ -n "${checked[$code]:-}" ]]; then
                mark="[x]"
                mark_col="$C_GREEN$C_BOLD"
            fi
            local row_prefix="  "
            local row_style=""
            if (( i == cursor )); then
                row_prefix="▸ "
                row_style="${C_SEL_BG}${C_WHITE}${C_BOLD}"
            fi
            local nm_pad="" rd_pad=""
            local disp_name="${names[$i]%% (*} (${code})"
            printf -v nm_pad '%-24s' "$(_truncate_str "$disp_name" 24)"
            printf -v rd_pad '%4s' "${readiness[$i]}"
            buf+="${UI_PAD}${row_style}${row_prefix}${mark_col}${mark}${C_RESET}${row_style} ${nm_pad} ${C_CYAN}${rd_pad}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        done
        if (( end_idx < total )); then
            buf+="${UI_PAD}${C_MUTED}  ↓ $(( total - end_idx )) more below${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        fi

        # Hover (highlighted row) 6-pillar inspector
        buf+="${UI_PAD}${C_MUTED}${UI_RULE_DRAW}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        buf+="${UI_PAD}${C_ACCENT}${C_BOLD}Readiness & 6 Pillars — ${names[$cursor]}${C_RESET}  ${C_MUTED}(${readiness[$cursor]})${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        local -a p_labels=("Recents Cache" "Dictionary" "Syllable Rules" "Google API" "AI Model" "Features")
        local -a p_vals=("${p_cache[$cursor]}" "${p_dict[$cursor]}" "${p_rules[$cursor]}" "${p_google[$cursor]}" "${p_ai[$cursor]}" "${p_features[$cursor]}")
        local p_idx st sym lbl det pcol
        for (( p_idx = 0; p_idx < 6; p_idx++ )); do
            IFS=$'\x1f' read -r st sym lbl det <<< "${p_vals[$p_idx]}"
            pcol="$(_pillar_color "$st")"
            local plbl_pad="" slbl_pad=""
            printf -v plbl_pad '%-15s' "${p_labels[$p_idx]}"
            printf -v slbl_pad '%-5s' "$lbl"
            buf+="${UI_PAD}  ${pcol}${sym}${C_RESET} ${C_WHITE}${plbl_pad}${C_RESET} ${pcol}${slbl_pad}${C_RESET} ${C_MUTED}$(_truncate_str "$det" $(( UI_CONTENT_W - 27 )))${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        done

        # Selected languages summary strip
        local sel_strip="" sel_count=0
        for (( i = 0; i < total; i++ )); do
            local code="${codes[$i]}"
            if [[ -n "${checked[$code]:-}" ]]; then
                sel_count=$(( sel_count + 1 ))
                sel_strip+="${code}[${readiness[$i]}] "
            fi
        done
        buf+="${UI_PAD}${C_MUTED}${UI_RULE_DRAW}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        buf+="${UI_PAD}${C_GREEN}Selected (${sel_count}):${C_RESET} ${C_WHITE}${sel_strip}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
        if [[ -n "$min_notice" ]]; then
            buf+="${UI_PAD}${C_YELLOW}${min_notice}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            min_notice=""
        fi
        buf+="${ESC_CLEAR_EOS}"
        printf '%s' "$buf"

        IFS= read -rsn1 key || break
        if [[ "$key" == $'\x1b' ]]; then
            read -rsn2 -t 0.02 rest || true
            if [[ -z "$rest" ]]; then
                printf '\033[?25h'
                return 0
            fi
            key+="$rest"
        fi

        case "$key" in
            $'\x1b[A'|k|K) cursor=$(( cursor > 0 ? cursor - 1 : total - 1 )) ;;
            $'\x1b[B'|j|J) cursor=$(( cursor < total - 1 ? cursor + 1 : 0 )) ;;
            ' ')
                local cur_code="${codes[$cursor]}"
                if [[ -n "${checked[$cur_code]:-}" ]]; then
                    if (( sel_count <= 1 )); then
                        min_notice="! At least one language must remain selected."
                    else
                        unset 'checked[$cur_code]'
                    fi
                else
                    checked["$cur_code"]=1
                fi
                ;;
            a|A)
                for (( i = 0; i < total; i++ )); do
                    checked["${codes[$i]}"]=1
                done
                ;;
            r|R)
                checked=()
                checked["hi"]=1
                ;;
            b|B)
                printf '\033[?25h'
                return 0
                ;;
            '')
                local -a final_codes=()
                for (( i = 0; i < total; i++ )); do
                    if [[ -n "${checked[${codes[$i]}]:-}" ]]; then
                        final_codes+=("${codes[$i]}")
                    fi
                done
                local csv
                csv="$(IFS=','; echo "${final_codes[*]}")"
                if [[ "$target" == "gtk" ]]; then
                    PREF_GTK_LANGS="${csv:-hi}"
                else
                    PREF_FCITX_LANGS="${csv:-hi}"
                fi
                printf '\033[?25h'
                return 0
                ;;
        esac
    done
    printf '\033[?25h'
}

prompt_yes_no_var() {
    local var_name="$1"
    local label="$2"
    local current="$3"
    local hint="[Y/n]"
    if [[ "$current" == "no" ]]; then
        hint="[y/N]"
    fi

    local lbl_w=$(( UI_CONTENT_W - 10 ))
    (( lbl_w > 60 )) && lbl_w=60
    (( lbl_w < 20 )) && lbl_w=20
    local disp_label
    disp_label="$(_truncate_str "$label" "$lbl_w")"

    printf '%s  %s%-*s%s %s%s%s ' "$UI_PAD" "$C_WHITE" "$lbl_w" "$disp_label" "$C_RESET" "$C_MUTED" "$hint" "$C_RESET"

    local key=""
    while true; do
        IFS= read -rsn1 key || { key=""; break; }
        if [[ "$key" == $'\x1b' ]]; then
            read -rsn2 -t 0.02 _ || true
            continue
        fi
        case "$key" in
            [Yy])
                printf -v "$var_name" '%s' "yes"
                printf '%sy%s\n' "$C_GREEN$C_BOLD" "$C_RESET"
                return 0
                ;;
            [Nn])
                printf -v "$var_name" '%s' "no"
                printf '%sn%s\n' "$C_YELLOW$C_BOLD" "$C_RESET"
                return 0
                ;;
            ''|$'\n'|$'\r')
                printf -v "$var_name" '%s' "$current"
                if [[ "$current" == "yes" ]]; then
                    printf '%sy%s\n' "$C_GREEN" "$C_RESET"
                else
                    printf '%sn%s\n' "$C_YELLOW" "$C_RESET"
                fi
                return 0
                ;;
        esac
    done

    printf -v "$var_name" '%s' "$current"
    printf '\n'
}

collect_preferences() {
    local task_title="$1"
    shift
    local -a keys=("$@")

    apply_cli_preferences

    if [[ -t 0 && "$NON_INTERACTIVE" -eq 0 && ${#keys[@]} -gt 0 ]]; then
        ui_header "Preferences"
        ui_section "$task_title"
        printf '%s  %sPress Y / N (or Enter to use current default)%s\n\n' \
            "$UI_PAD" "$C_MUTED" "$C_RESET"

        local k
        for k in "${keys[@]}"; do
            case "$k" in
                install_sys_pkgs)
                    prompt_yes_no_var PREF_INSTALL_SYS_PKGS \
                        "Install missing system packages ($DISTRO_SHORT)" \
                        "$PREF_INSTALL_SYS_PKGS"
                    ;;
                remove_sys_pkgs)
                    prompt_yes_no_var PREF_REMOVE_SYS_PKGS \
                        "Uninstall system pkgs ($DISTRO_SHORT, may affect other apps)" \
                        "$PREF_REMOVE_SYS_PKGS"
                    ;;
                sync_accent)
                    prompt_yes_no_var PREF_SYNC_ACCENT \
                        "Sync desktop accent colour to Fcitx 5 theme" \
                        "$PREF_SYNC_ACCENT"
                    ;;
                hide_fcitx_config)
                    prompt_yes_no_var PREF_HIDE_FCITX_CONFIG \
                        "Hide 'Fcitx 5 Configuration' desktop icon (NoDisplay=true)" \
                        "$PREF_HIDE_FCITX_CONFIG"
                    ;;
                clean_build)
                    prompt_yes_no_var PREF_CLEAN_BUILD_AFTER_INSTALL \
                        "Clean codebase build artifacts after installation" \
                        "$PREF_CLEAN_BUILD_AFTER_INSTALL"
                    ;;
                purge_data)
                    prompt_yes_no_var PREF_PURGE_USER_DATA \
                        "Purge user config, autostart, Fcitx 5 configs & cache" \
                        "$PREF_PURGE_USER_DATA"
                    ;;
                summary)
                    prompt_yes_no_var PREF_SHOW_SUMMARY \
                        "Show file summary table after completion" \
                        "$PREF_SHOW_SUMMARY"
                    ;;
            esac
        done
    fi
}

check_gtk_runtime() {
    if python3 -c "import gi; gi.require_version('Gtk', '4.0'); gi.require_version('Adw', '1'); from gi.repository import Adw; assert hasattr(Adw, 'PreferencesDialog')" >/dev/null 2>&1; then
        return 0
    fi
    ui_header "Missing Dependency"
    printf '\n%s%s✖ Missing GTK 4 / Libadwaita (>= 1.5) / PyGObject runtime.%s\n' "$UI_PAD" "$C_RED$C_BOLD" "$C_RESET"
    case "$DISTRO_FAMILY" in
        arch)   printf '%s  %sInstall:%s sudo pacman -S --needed gtk4 libadwaita python-gobject\n' "$UI_PAD" "$C_MUTED" "$C_RESET" ;;
        debian) printf '%s  %sInstall:%s sudo apt install -y python3-gi python3-gi-cairo gir1.2-gtk-4.0 gir1.2-adw-1 (Ubuntu 24.04+ / Debian 13+)\n' "$UI_PAD" "$C_MUTED" "$C_RESET" ;;
        fedora) printf '%s  %sInstall:%s sudo dnf install -y python3-gobject gtk4 libadwaita\n' "$UI_PAD" "$C_MUTED" "$C_RESET" ;;
        suse)   printf '%s  %sInstall:%s sudo zypper install -y python3-gobject typelib-1_0-Gtk-4_0 typelib-1_0-Adw-1\n' "$UI_PAD" "$C_MUTED" "$C_RESET" ;;
        *)      printf '%s  %sInstall GTK 4, Libadwaita >= 1.5, and PyGObject via your package manager.%s\n' "$UI_PAD" "$C_MUTED" "$C_RESET" ;;
    esac
    return 1
}

# ==============================================================================
# SUDO PRE-AUTHENTICATION (BEFORE QUIET PROGRESS EXECUTION)
# ==============================================================================

_run_as_root() {
    if [[ "$(id -u)" -eq 0 ]]; then
        "$@"
    else
        sudo -n "$@"
    fi
}

authenticate_sudo() {
    local reason="${1:-System package operation requires sudo privileges.}"
    if [[ "$(id -u)" -eq 0 ]]; then
        return 0
    fi

    _refresh_ui_padding
    if ! sudo -n true 2>/dev/null; then
        if [[ ! -t 0 ]]; then
            printf '\n%s  %s✖ Sudo privileges required in non-interactive mode.%s\n' "$UI_PAD" "$C_RED" "$C_RESET" >&2
            return 1
        fi

        local current_user
        current_user="$(id -un)"
        ui_section "Authentication"
        printf '%s  %s%s%s\n\n' "$UI_PAD" "$C_WHITE" "$reason" "$C_RESET"
        if ! sudo -v -p "${UI_PAD}  [sudo] password for ${current_user}: "; then
            printf '\n%s  %s✖ Authentication cancelled.%s\n' "$UI_PAD" "$C_RED" "$C_RESET"
            return 1
        fi
    fi

    if [[ -z "${SUDO_KEEPALIVE_PID:-}" ]]; then
        ( while true; do sleep 50; sudo -n true 2>/dev/null || exit 0; done ) &
        SUDO_KEEPALIVE_PID=$!
    fi
    return 0
}

# ==============================================================================
# SMOOTH, QUIET SINGLE-BAR PIPELINE RUNNER
# ==============================================================================

_draw_bar() {
    local icon="$1"
    local icon_color="$2"
    local bar_color="$3"
    local pct="$4"
    local label="$5"
    local width=34 lbl_w=42
    if (( UI_CONTENT_W >= 86 )); then
        width=34
        lbl_w=$(( UI_CONTENT_W - 45 ))
        (( lbl_w > 42 )) && lbl_w=42
    elif (( UI_CONTENT_W >= 58 )); then
        width=20
        lbl_w=$(( UI_CONTENT_W - 31 ))
    else
        width=12
        lbl_w=$(( UI_CONTENT_W - 23 ))
        (( lbl_w < 8 )) && lbl_w=8
    fi

    local filled=$(( pct * width / 100 ))
    local empty=$(( width - filled ))
    local bar_fill bar_empty trunc_lbl
    trunc_lbl="$(_truncate_str "$label" "$lbl_w")"

    printf -v bar_fill  '%*s' "$filled" ''
    printf -v bar_empty '%*s' "$empty"  ''
    bar_fill="${bar_fill// /━}"
    bar_empty="${bar_empty// /─}"

    printf '\r%s%s%s%s  %s%s%s%s%s  %s%3d%%%s  %s%-*.*s%s%s' \
        "$UI_PAD" "$icon_color" "$icon" "$C_RESET" \
        "$bar_color" "$bar_fill" "$C_MUTED" "$bar_empty" "$C_RESET" \
        "$C_WHITE$C_BOLD" "$pct" "$C_RESET" \
        "$C_MUTED" "$lbl_w" "$lbl_w" "$trunc_lbl" "$C_RESET" "$ESC_CLEAR_EOL"
}

run_pipeline() {
    local title="$1"
    local done_label="$2"
    shift 2
    local -a steps=("$@")
    local total=${#steps[@]}
    (( total > 0 )) || return 0
    local log_file
    log_file="$(mktemp "${TMPDIR:-/tmp}/akshar-setup.XXXXXX.log")"

    if (( IS_TTY == 1 )); then
        ui_header "$title"
        printf '\n\033[?25l'
    fi

    local -a spin=("⠋" "⠙" "⠹" "⠸" "⠼" "⠴" "⠦" "⠧" "⠇" "⠏")
    local spin_i=0
    local cur_pct=0
    local idx=0
    local item label fn start_pct end_pct rc

    for item in "${steps[@]}"; do
        label="${item%%::*}"
        fn="${item#*::}"
        start_pct=$(( idx * 100 / total ))
        end_pct=$(( (idx + 1) * 100 / total ))
        if (( cur_pct < start_pct )); then
            cur_pct="$start_pct"
        fi

        printf '\n=== [%d/%d] %s ===\n' "$((idx + 1))" "$total" "$label" >> "$log_file"

        (
            set -euo pipefail
            "$fn"
        ) </dev/null >> "$log_file" 2>&1 &
        ACTIVE_CHILD_PID=$!

        if (( IS_TTY == 1 )); then
            while kill -0 "$ACTIVE_CHILD_PID" 2>/dev/null; do
                _draw_bar "${spin[$spin_i]}" "$C_CYAN$C_BOLD" "$C_ACCENT" "$cur_pct" "$label"
                spin_i=$(( (spin_i + 1) % ${#spin[@]} ))
                if (( cur_pct < end_pct - 2 )); then
                    cur_pct=$(( cur_pct + 1 ))
                fi
                sleep 0.05
            done
        fi

        if wait "$ACTIVE_CHILD_PID"; then
            rc=0
        else
            rc=$?
        fi
        ACTIVE_CHILD_PID=""

        if (( rc != 0 )); then
            if (( IS_TTY == 1 )); then
                _draw_bar "✖" "$C_RED$C_BOLD" "$C_RED" "$cur_pct" "Failed: $label"
                printf '\n\033[?25h'
            else
                printf '%s✖  %3d%%  Failed: %s\n' "$UI_PAD" "$cur_pct" "$label"
            fi
            printf '\n%s%sError log:%s %s\n\n' "$UI_PAD" "$C_MUTED" "$C_RESET" "$log_file"
            ui_rule
            tail -n 20 "$log_file" 2>/dev/null || true
            ui_rule
            return "$rc"
        fi

        if (( IS_TTY == 1 )); then
            while (( cur_pct < end_pct )); do
                cur_pct=$(( cur_pct + 2 ))
                if (( cur_pct > end_pct )); then
                    cur_pct="$end_pct"
                fi
                _draw_bar "${spin[$spin_i]}" "$C_CYAN$C_BOLD" "$C_ACCENT" "$cur_pct" "$label"
                spin_i=$(( (spin_i + 1) % ${#spin[@]} ))
                sleep 0.012
            done
        else
            cur_pct="$end_pct"
        fi

        idx=$(( idx + 1 ))
    done

    if (( IS_TTY == 1 )); then
        _draw_bar "✓" "$C_GREEN$C_BOLD" "$C_GREEN" 100 "$done_label"
        printf '\n\033[?25h'
    else
        printf '%s✓  100%%  %s\n' "$UI_PAD" "$done_label"
    fi

    rm -f "$log_file"
    return 0
}

# ==============================================================================
# ATOMIC WORKER FUNCTIONS (SILENT — INVOKED BY run_pipeline)
# ==============================================================================

_install_pkg_list() {
    local -a pkgs=("$@")
    (( ${#pkgs[@]} > 0 )) || return 0

    case "$DISTRO_FAMILY" in
        arch)
            _run_as_root pacman -S --needed --noconfirm "${pkgs[@]}"
            ;;
        debian)
            _run_as_root env DEBIAN_FRONTEND=noninteractive apt-get update -y
            _run_as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y "${pkgs[@]}"
            ;;
        fedora)
            _run_as_root dnf install -y "${pkgs[@]}"
            ;;
        suse)
            _run_as_root zypper --non-interactive install "${pkgs[@]}"
            ;;
        *)
            printf 'Unsupported package manager for distro: %s\n' "$DISTRO_FAMILY" >&2
            return 1
            ;;
    esac
}

_uninstall_pkg_list() {
    local -a pkgs=("$@")
    (( ${#pkgs[@]} > 0 )) || return 0

    case "$DISTRO_FAMILY" in
        arch)
            _run_as_root pacman -Rs --noconfirm "${pkgs[@]}" || \
            _run_as_root pacman -R --noconfirm "${pkgs[@]}"
            ;;
        debian)
            _run_as_root env DEBIAN_FRONTEND=noninteractive apt-get remove --purge -y "${pkgs[@]}"
            _run_as_root env DEBIAN_FRONTEND=noninteractive apt-get autoremove -y || true
            ;;
        fedora)
            _run_as_root dnf remove -y "${pkgs[@]}"
            ;;
        suse)
            _run_as_root zypper --non-interactive remove "${pkgs[@]}"
            ;;
        *)
            printf 'Unsupported package manager for distro: %s\n' "$DISTRO_FAMILY" >&2
            return 1
            ;;
    esac
}

_step_install_sys_marisa() {
    local missing_str
    missing_str="$(_get_missing_marisa_packages)"
    [[ -n "$missing_str" ]] || return 0
    local -a pkgs=()
    read -ra pkgs <<< "$missing_str"
    _install_pkg_list "${pkgs[@]}"
}

_step_install_sys_fcitx5() {
    local missing_str
    missing_str="$(_get_missing_fcitx5_packages)"
    [[ -n "$missing_str" ]] || return 0
    local -a pkgs=()
    read -ra pkgs <<< "$missing_str"
    _install_pkg_list "${pkgs[@]}"
}

_step_uninstall_sys_marisa() {
    local installed_str
    installed_str="$(_get_installed_marisa_packages)"
    [[ -n "$installed_str" ]] || return 0
    local -a pkgs=()
    read -ra pkgs <<< "$installed_str"
    _uninstall_pkg_list "${pkgs[@]}"
}

_step_uninstall_sys_fcitx5() {
    local installed_str
    installed_str="$(_get_installed_fcitx5_packages)"
    [[ -n "$installed_str" ]] || return 0
    local -a pkgs=()
    read -ra pkgs <<< "$installed_str"
    _uninstall_pkg_list "${pkgs[@]}"
}

_step_build_core() {
    make -s -C "$CORE_DIR"
    mkdir -p "$HOME/.local/lib"
    install -m 755 "$BUILD_DIR/core/libakshar.so" "$HOME/.local/lib/libakshar.so"
}

_collect_target_langs_csv() {
    local combined=""
    if [[ -n "${PREF_GTK_LANGS:-}" || -n "${PREF_FCITX_LANGS:-}" ]]; then
        combined="${PREF_GTK_LANGS:-},${PREF_FCITX_LANGS:-}"
    else
        combined="$(_resolve_saved_langs installed)"
    fi
    local -a raw_arr=() unique=()
    local code
    IFS=',' read -ra raw_arr <<< "$combined"
    for code in "${raw_arr[@]}"; do
        code="${code// /}"
        code="${code%%-*}"
        code="${code,,}"
        [[ -n "$code" ]] || continue
        if [[ ",$(IFS=','; echo "${unique[*]:-}")," != *",${code},"* ]]; then
            unique+=("$code")
        fi
    done
    if (( ${#unique[@]} == 0 )); then
        unique=("hi")
    fi
    (IFS=','; echo "${unique[*]}")
}

_step_build_dict() {
    local target_lang
    target_lang="$(_normalize_lang_code "${TARGET_LANG:-hi}")"
    python3 "$SCRIPT_DIR/tools/build_dictionary.py" --lang "$target_lang"
    mkdir -p "$DATA_DIR/akshar/dicts"
    if [[ "$target_lang" == "all" ]]; then
        local f
        for f in "$BUILD_DIR/data/dicts/"*.bin; do
            if [[ -f "$f" ]]; then
                install -m 644 "$f" "$DATA_DIR/akshar/dicts/$(basename "$f")"
            fi
        done
    else
        install -m 644 "$BUILD_DIR/data/dicts/${target_lang}.bin" "$DATA_DIR/akshar/dicts/${target_lang}.bin"
    fi
}

_is_akshar5_bin() {
    local p="$1"
    [[ -f "$p" ]] || return 1
    python3 - "$p" <<'PYEOF'
import struct, sys
try:
    with open(sys.argv[1], "rb") as f:
        hdr = f.read(64)
    if len(hdr) < 64 or hdr[:8] != b"AKSHAR5\x00":
        raise SystemExit(1)
    ver = struct.unpack_from("<I", hdr, 8)[0]
    raise SystemExit(0 if ver == 5 else 1)
except OSError:
    raise SystemExit(1)
PYEOF
}

_step_ensure_dict() {
    local target_csv buildable_csv
    target_csv="$(_collect_target_langs_csv)"
    buildable_csv="$(python3 -c '
import sys
sys.path.insert(0, sys.argv[1])
from tools.build_dictionary import ROMANIZERS
print(",".join(sorted(ROMANIZERS.keys())))
' "$SCRIPT_DIR" 2>/dev/null || echo hi)"
    local -a langs=()
    IFS=',' read -ra langs <<< "$target_csv"
    mkdir -p "$DATA_DIR/akshar/dicts"
    local code raw_ts="" bin_path
    for code in "${langs[@]}"; do
        code="${code// /}"
        [[ -n "$code" ]] || continue
        [[ ",${buildable_csv}," == *",${code},"* ]] || continue
        _has_dict_dataset "$code" || continue
        bin_path="$BUILD_DIR/data/dicts/${code}.bin"
        raw_ts="$SCRIPT_DIR/data/words/raw/${code}/${code}_words_with_freq.tsv"
        if [[ "$code" == "hi" && -f "$SCRIPT_DIR/data/words/raw/hi/hindi_words_with_freq.tsv" ]]; then
            raw_ts="$SCRIPT_DIR/data/words/raw/hi/hindi_words_with_freq.tsv"
        elif [[ ! -f "$raw_ts" ]]; then
            raw_ts="$SCRIPT_DIR/data/words/raw/${code}/words_with_freq.tsv"
        fi
        if ! _is_akshar5_bin "$bin_path" || [[ -f "$raw_ts" && "$raw_ts" -nt "$bin_path" ]]; then
            python3 "$SCRIPT_DIR/tools/build_dictionary.py" --lang "$code"
        fi
        if [[ -f "$bin_path" ]]; then
            install -m 644 "$bin_path" "$DATA_DIR/akshar/dicts/${code}.bin"
        fi
    done
}

_step_build_emoji() {
    local target_lang
    target_lang="$(_normalize_lang_code "${TARGET_LANG:-all}")"
    python3 "$SCRIPT_DIR/tools/build_emoji_dict.py" --lang "$target_lang"
    mkdir -p "$DATA_DIR/akshar/emoji"
    if [[ "$target_lang" == "all" ]]; then
        local f
        for f in "$BUILD_DIR/data/emoji/"emoji_*.bin; do
            if [[ -f "$f" ]]; then
                install -m 644 "$f" "$DATA_DIR/akshar/emoji/$(basename "$f")"
            fi
        done
    elif [[ -f "$BUILD_DIR/data/emoji/emoji_${target_lang}.bin" ]]; then
        install -m 644 "$BUILD_DIR/data/emoji/emoji_${target_lang}.bin" "$DATA_DIR/akshar/emoji/emoji_${target_lang}.bin"
    fi
}

_step_ensure_emoji() {
    local target_csv
    target_csv="$(_collect_target_langs_csv)"
    local -a langs=()
    IFS=',' read -ra langs <<< "$target_csv"
    # Always include en as the universal emoji fallback
    if [[ ",${target_csv}," != *",en,"* ]]; then
        langs+=("en")
    fi
    mkdir -p "$DATA_DIR/akshar/emoji"
    local code raw_tsv bin_path
    for code in "${langs[@]}"; do
        code="${code// /}"
        [[ -n "$code" ]] || continue
        raw_tsv="$SCRIPT_DIR/data/emoji/raw/${code}/emoji.tsv"
        [[ -f "$raw_tsv" ]] || continue
        bin_path="$BUILD_DIR/data/emoji/emoji_${code}.bin"
        if ! _is_akshar5_bin "$bin_path" || [[ "$raw_tsv" -nt "$bin_path" ]]; then
            python3 "$SCRIPT_DIR/tools/build_emoji_dict.py" --lang "$code"
        fi
        install -m 644 "$bin_path" "$DATA_DIR/akshar/emoji/emoji_${code}.bin"
    done
}

_step_build_fcitx_plugin() {
    make -s -C "$FCITX5_DIR" clean >/dev/null 2>&1 || true
    make -s -C "$FCITX5_DIR"
    mkdir -p "$HOME/.local/lib/fcitx5"
    install -m 755 "$BUILD_DIR/fcitx5/libakshar-fcitx5.so" "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so"
}

_step_deploy_gtk_app() {
    mkdir -p "$HOME/.local/bin" "$DATA_DIR/akshar" \
        "$DATA_DIR/icons/hicolor/scalable/apps" "$DATA_DIR/applications"

    (
        set -euo pipefail
        local tmp_app_dir="" tmp_launcher="" old_app_dir="" asset
        trap 'if [[ -n "${old_app_dir:-}" && -e "$old_app_dir" && ! -e "$GTK_APP_DIR" && ! -L "$GTK_APP_DIR" ]]; then mv "$old_app_dir" "$GTK_APP_DIR" 2>/dev/null || true; else rm -rf "${old_app_dir:-}"; fi; rm -rf "${tmp_app_dir:-}" "${tmp_launcher:-}"' EXIT
        trap 'exit 130' INT
        trap 'exit 143' TERM

        tmp_app_dir="$(mktemp -d "$DATA_DIR/akshar/.app.XXXXXX")"
        tmp_launcher="$(mktemp)"

        chmod 755 "$tmp_app_dir"
        mkdir -m 755 -p "$tmp_app_dir/src" "$tmp_app_dir/assets"
        install -m 644 "$SRC_DIR/"*.py "$tmp_app_dir/src/"
        for asset in "$ASSETS_DIR"/*; do
            if [[ -f "$asset" ]]; then
                install -m 644 "$asset" "$tmp_app_dir/assets/"
            fi
        done
        [[ -f "$tmp_app_dir/src/main.py" ]]
        cat > "$tmp_launcher" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
APP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/akshar/app"

if [[ ! -f "$APP_DIR/src/main.py" ]]; then
    echo "Error: Akshar GTK application files not found ($APP_DIR)." >&2
    exit 1
fi

exec python3 "$APP_DIR/src/main.py" "$@"
EOF

        if [[ -e "$GTK_APP_DIR" || -L "$GTK_APP_DIR" ]]; then
            old_app_dir="${GTK_APP_DIR}.old.$$"
            rm -rf "$old_app_dir"
            mv "$GTK_APP_DIR" "$old_app_dir"
        fi
        if mv "$tmp_app_dir" "$GTK_APP_DIR"; then
            tmp_app_dir=""
            if [[ -n "$old_app_dir" ]]; then
                rm -rf "$old_app_dir"
                old_app_dir=""
            fi
        else
            if [[ -n "$old_app_dir" ]]; then
                mv "$old_app_dir" "$GTK_APP_DIR"
                old_app_dir=""
            fi
            exit 1
        fi
        local staged_launcher="$HOME/.local/bin/.akshar-input-tools.tmp.$$"
        install -m 755 "$tmp_launcher" "$staged_launcher"
        mv -f "$staged_launcher" "$HOME/.local/bin/akshar-input-tools"
        rm -f "$tmp_launcher"
        tmp_launcher=""
    ) || return 1

    install -m 644 "$ASSETS_DIR/icon.svg" "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg"

    local exec_path="$HOME/.local/bin/akshar-input-tools"
    exec_path="${exec_path//\\/\\\\}"
    exec_path="${exec_path//\"/\\\"}"
    exec_path="${exec_path//\`/\\\`}"
    exec_path="${exec_path//\$/\\\$}"
    exec_path="${exec_path//%/%%}"

    local desktop_template="$SCRIPT_DIR/akshar-input-tools.desktop"
    local desktop_dst="$DATA_DIR/applications/akshar-input-tools.desktop"
    if [[ -f "$desktop_template" ]]; then
        python3 - "$desktop_template" "$desktop_dst" "$exec_path" <<'PYEOF'
import sys
from pathlib import Path

src, dst, exec_val = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
lines = src.read_text(encoding="utf-8").splitlines()
out = []
replaced = False
for line in lines:
    if line.startswith("Exec="):
        out.append(f'Exec="{exec_val}"')
        replaced = True
    else:
        out.append(line)
if not replaced:
    out.append(f'Exec="{exec_val}"')
dst.write_text("\n".join(out) + "\n", encoding="utf-8")
PYEOF
    else
        cat > "$desktop_dst" <<EOF
[Desktop Entry]
Name=Akshar Input Tools
GenericName=Indic Transliteration
Comment=Type phonetically in Hindi and other Indic languages with a real-time suggestion box
Exec="$exec_path"
Icon=akshar-input-tools
Terminal=false
Type=Application
Categories=Utility;TextEditor;GTK;
Keywords=akshar;input;tools;hindi;devanagari;transliteration;indic;typing;
StartupNotify=true
StartupWMClass=org.narayan.akshar_input_tools
EOF
    fi
    chmod +x "$desktop_dst"

    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DATA_DIR/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -f -t "$DATA_DIR/icons/hicolor" || true
    fi
}

_apply_accent_to_theme_file() {
    local file="$1"
    local accent_hex="$2"
    local comment_hex="$3"
    local is_dark="$4"
    if [[ ! -f "$file" ]]; then
        return 0
    fi

    sed -i "s/^HighlightBackgroundColor=.*/HighlightBackgroundColor=$accent_hex/" "$file"
    sed -i "s/^CandidateCommentColor=.*/CandidateCommentColor=$comment_hex/" "$file"
    sed -i "/^\[InputPanel\/Highlight\]/,/^\[/{ s/^Color=.*/Color=$accent_hex/; }" "$file"
    sed -i "/^\[Menu\/Highlight\]/,/^\[/{ s/^Color=.*/Color=$accent_hex/; }" "$file"
    sed -i "/^\[InputPanel\/Background\]/,/^\[/{ s/^BorderColor=.*/BorderColor=$accent_hex/; }" "$file"
    sed -i "/^\[Menu\/Background\]/,/^\[/{ s/^BorderColor=.*/BorderColor=$accent_hex/; }" "$file"

    if [[ "$is_dark" == "1" ]]; then
        sed -i "/^\[InputPanel\/Background\]/,/^\[/{ s/^Color=.*/Color=#000000/; }" "$file"
        sed -i "/^\[Menu\/Background\]/,/^\[/{ s/^Color=.*/Color=#000000/; }" "$file"
    fi
}

_step_sync_accent() {
    local accent_hex comment_hex
    read -r accent_hex comment_hex <<< "$(detect_system_accent_color)"

    _apply_accent_to_theme_file "$DATA_DIR/fcitx5/themes/akshar-light/theme.conf" "$accent_hex" "$accent_hex" 0
    _apply_accent_to_theme_file "$DATA_DIR/fcitx5/themes/akshar-dark/theme.conf"  "$accent_hex" "$comment_hex" 1
}

_step_deploy_gtk_langs() {
    local langs="${PREF_GTK_LANGS:-$(_resolve_saved_langs gtk)}"
    python3 "$SRC_DIR/lang_manager.py" set-gtk "$langs" >/dev/null
}

_step_deploy_fcitx_configs() {
    mkdir -p "$DATA_DIR/fcitx5/addon" "$DATA_DIR/fcitx5/inputmethod" "$DATA_DIR/fcitx5/themes"
    install -m 644 "$FCITX5_DIR/addon/akshar.conf" "$DATA_DIR/fcitx5/addon/"
    local langs="${PREF_FCITX_LANGS:-$(_resolve_saved_langs fcitx)}"
    python3 "$SRC_DIR/lang_manager.py" set-fcitx "$langs" >/dev/null
    python3 "$SRC_DIR/lang_manager.py" apply-fcitx --langs "$langs" --no-dbus >/dev/null
    local th
    for th in akshar-light akshar-dark; do
        local th_dst="$DATA_DIR/fcitx5/themes/$th"
        local th_tmp="$DATA_DIR/fcitx5/themes/.${th}.tmp.$$"
        local th_old="$DATA_DIR/fcitx5/themes/.${th}.old.$$"
        rm -rf "$th_tmp" "$th_old"
        cp -r "$FCITX5_DIR/themes/$th" "$th_tmp"
        if [[ -e "$th_dst" || -L "$th_dst" ]]; then
            mv "$th_dst" "$th_old"
        fi
        mv "$th_tmp" "$th_dst"
        rm -rf "$th_old"
    done

    if [[ "$PREF_SYNC_ACCENT" == "yes" ]]; then
        _step_sync_accent
    fi
}

_sync_fcitx_config_desktop_visibility() {
    local target="$DATA_DIR/applications/fcitx5-configtool.desktop"
    local sys_desktop="/usr/share/applications/fcitx5-configtool.desktop"
    local marker="# Managed by Akshar Input Tools"

    if [[ "$PREF_HIDE_FCITX_CONFIG" == "yes" ]]; then
        mkdir -p "$DATA_DIR/applications"
        if [[ -f "$sys_desktop" ]]; then
            python3 - "$sys_desktop" "$target" "$marker" <<'PYEOF'
import sys
from pathlib import Path

src_path, dst_path, marker = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
lines = src_path.read_text(encoding="utf-8").splitlines()
out = []
in_main = False
inserted = False
for line in lines:
    stripped = line.strip()
    if stripped.startswith("[") and stripped.endswith("]"):
        if in_main and not inserted:
            out.append("NoDisplay=true")
            out.append(marker)
            inserted = True
        in_main = (stripped == "[Desktop Entry]")
        out.append(line)
        continue
    if in_main and (line.startswith("NoDisplay=") or line == marker):
        continue
    out.append(line)
if in_main and not inserted:
    out.append("NoDisplay=true")
    out.append(marker)
dst_path.write_text("\n".join(out) + "\n", encoding="utf-8")
PYEOF
        else
            cat > "$target" <<EOF
[Desktop Entry]
Name=Fcitx 5 Configuration
GenericName=Input Method Configuration
Comment=Change Fcitx 5 Configuration
Exec=fcitx5-configtool
Icon=fcitx
Type=Application
Categories=Settings;
StartupNotify=false
NoDisplay=true
${marker}
EOF
        fi
        if command -v update-desktop-database >/dev/null 2>&1; then
            update-desktop-database "$DATA_DIR/applications" || true
        fi
    else
        if [[ -f "$target" ]] && grep -qF "$marker" "$target" 2>/dev/null; then
            rm -f "$target"
            if command -v update-desktop-database >/dev/null 2>&1; then
                update-desktop-database "$DATA_DIR/applications" || true
            fi
        fi
    fi
}

_backup_if_unmanaged() {
    local file="$1"
    local marker="# Managed by Akshar Input Tools"
    if [[ -f "$file" && ! -f "${file}.bak.akshar" ]] && ! grep -qF "$marker" "$file" 2>/dev/null; then
        cp -p "$file" "${file}.bak.akshar" || true
    fi
}

_step_deploy_fcitx_env() {
    mkdir -p "$ENV_CONFIG_DIR" "$AUTOSTART_DIR" "$FCITX_CONFIG_DIR/conf"

    local addon_dirs
    addon_dirs="$(_detect_fcitx_addon_dirs)"
    local env_addon_val="$addon_dirs"
    if [[ "$env_addon_val" == *[[:space:]]* ]]; then
        env_addon_val="\"${env_addon_val//\"/\\\"}\""
    fi

    _backup_if_unmanaged "$ENV_CONFIG_DIR/fcitx.conf"
    cat > "$ENV_CONFIG_DIR/fcitx.conf" <<EOF
# Managed by Akshar Input Tools
GTK_IM_MODULE=fcitx
QT_IM_MODULE=fcitx
XMODIFIERS=@im=fcitx
FCITX_ADDON_DIRS=$env_addon_val
EOF

    export GTK_IM_MODULE=fcitx
    export QT_IM_MODULE=fcitx
    export XMODIFIERS=@im=fcitx
    export FCITX_ADDON_DIRS="$addon_dirs"

    if command -v systemctl >/dev/null 2>&1; then
        systemctl --user import-environment GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS || true
    fi
    if command -v dbus-update-activation-environment >/dev/null 2>&1; then
        dbus-update-activation-environment --systemd GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS || true
    fi

    _backup_if_unmanaged "$AUTOSTART_DIR/fcitx5.desktop"
    cat > "$AUTOSTART_DIR/fcitx5.desktop" <<'EOF'
# Managed by Akshar Input Tools
[Desktop Entry]
Name=Fcitx 5
GenericName=Input Method
Comment=Start Input Method
Exec=fcitx5
Icon=fcitx
Terminal=false
Type=Application
Categories=System;Utility;
StartupNotify=false
EOF

    local cfg="$FCITX_CONFIG_DIR/config"
    local cfg_had_trigger=0 cfg_had_disabled=0
    if [[ -f "$cfg" ]]; then
        grep -qE '^\[Hotkey/TriggerKeys\]' "$cfg" 2>/dev/null && cfg_had_trigger=1
        grep -qE '^\[Behavior/DisabledAddons\]' "$cfg" 2>/dev/null && cfg_had_disabled=1
    fi
    if (( cfg_had_trigger == 0 || cfg_had_disabled == 0 )); then
        _backup_if_unmanaged "$cfg"
        if [[ -f "$cfg" ]]; then
            sed -i '/^# Managed by Akshar Input Tools$/d' "$cfg" || true
        fi
        {
            printf '\n# Managed by Akshar Input Tools\n'
            if (( cfg_had_trigger == 0 )); then
                printf '[Hotkey/TriggerKeys]\n0=Super+space\n\n'
            fi
            if (( cfg_had_disabled == 0 )); then
                printf '[Behavior/DisabledAddons]\n0=notificationitem\n'
            fi
        } >> "$cfg"
    fi

    local classicui="$FCITX_CONFIG_DIR/conf/classicui.conf"
    _backup_if_unmanaged "$classicui"
    cat > "$classicui" <<'EOF'
# Managed by Akshar Input Tools
Vertical Candidate List=True
Theme=akshar-light
DarkTheme=akshar-dark
UseDarkTheme=True
UseAccentColor=True
Font=Noto Sans 11
EOF

    _sync_fcitx_config_desktop_visibility
}

_step_start_fcitx_daemon() {
    mkdir -p "$CACHE_DIR" "$FCITX_CONFIG_DIR"
    _step_stop_fcitx

    local langs="${PREF_FCITX_LANGS:-$(_resolve_saved_langs fcitx)}"
    local addon_dirs
    addon_dirs="$(_detect_fcitx_addon_dirs)"

    if command -v fcitx5 >/dev/null 2>&1; then
        FCITX_ADDON_DIRS="$addon_dirs" \
            fcitx5 -d </dev/null >"$CACHE_DIR/fcitx5_start.log" 2>&1 || true
        sleep 0.7
    fi

    python3 "$SRC_DIR/lang_manager.py" apply-fcitx --langs "$langs" --apply-addon-defaults >/dev/null 2>&1 || true
}

_step_stop_fcitx() {
    pkill -x fcitx5 2>/dev/null || true
    local waited=0
    while pgrep -x fcitx5 >/dev/null 2>&1 && (( waited < 30 )); do
        sleep 0.1
        waited=$(( waited + 1 ))
    done
    if pgrep -x fcitx5 >/dev/null 2>&1; then
        pkill -9 -x fcitx5 2>/dev/null || true
    fi
}

_step_restart_fcitx() {
    mkdir -p "$CACHE_DIR"
    _step_stop_fcitx
    local addon_dirs
    addon_dirs="$(_detect_fcitx_addon_dirs)"
    if command -v fcitx5 >/dev/null 2>&1; then
        FCITX_ADDON_DIRS="$addon_dirs" \
            fcitx5 -d --replace </dev/null >"$CACHE_DIR/fcitx5_start.log" 2>&1 || true
        sleep 0.6
    fi
}

_step_remove_gtk_files() {
    rm -f \
        "$HOME/.local/bin/akshar-input-tools" \
        "$DATA_DIR/applications/akshar-input-tools.desktop"
    rm -rf "$GTK_APP_DIR"
    rmdir "$DATA_DIR/akshar" 2>/dev/null || true
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DATA_DIR/applications" || true
    fi
}

_restore_or_remove_managed_file() {
    local file="$1"
    if [[ -f "${file}.bak.akshar" ]]; then
        mv -f "${file}.bak.akshar" "$file"
    elif [[ -f "$file" ]] && grep -qF "# Managed by Akshar Input Tools" "$file" 2>/dev/null; then
        rm -f "$file"
    fi
}

_step_remove_fcitx_files() {
    rm -f \
        "$DATA_DIR/fcitx5/addon/akshar.conf" \
        "$DATA_DIR/fcitx5/inputmethod/akshar-"*.conf \
        "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" \
        "$CACHE_DIR/fcitx5_start.log"
    rm -rf \
        "$DATA_DIR/fcitx5/themes/akshar-light" \
        "$DATA_DIR/fcitx5/themes/akshar-dark"

    local fcitx_cfg_desktop="$DATA_DIR/applications/fcitx5-configtool.desktop"
    if [[ "$PREF_PURGE_USER_DATA" == "yes" ]]; then
        rm -f \
            "$ENV_CONFIG_DIR/fcitx.conf" \
            "$ENV_CONFIG_DIR/fcitx.conf.bak.akshar" \
            "$AUTOSTART_DIR/fcitx5.desktop" \
            "$AUTOSTART_DIR/fcitx5.desktop.bak.akshar" \
            "$FCITX_CONFIG_DIR/config" \
            "$FCITX_CONFIG_DIR/config.bak.akshar" \
            "$FCITX_CONFIG_DIR/conf/classicui.conf" \
            "$FCITX_CONFIG_DIR/conf/classicui.conf.bak.akshar" \
            "$FCITX_CONFIG_DIR/profile" \
            "$FCITX_CONFIG_DIR/profile.bak.akshar" \
            "$fcitx_cfg_desktop" \
            "$CONFIG_DIR/ime.conf"
        rmdir "$CONFIG_DIR" 2>/dev/null || true
        if command -v systemctl >/dev/null 2>&1; then
            systemctl --user unset-environment GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS 2>/dev/null || true
        fi
    else
        _restore_or_remove_managed_file "$ENV_CONFIG_DIR/fcitx.conf"
        _restore_or_remove_managed_file "$AUTOSTART_DIR/fcitx5.desktop"
        local f
        for f in "$FCITX_CONFIG_DIR/config" "$FCITX_CONFIG_DIR/conf/classicui.conf" "$FCITX_CONFIG_DIR/profile"; do
            _restore_or_remove_managed_file "$f"
        done

        if [[ -f "$fcitx_cfg_desktop" ]] && grep -qF "# Managed by Akshar Input Tools" "$fcitx_cfg_desktop" 2>/dev/null; then
            rm -f "$fcitx_cfg_desktop"
        fi
        if [[ "$PREF_REMOVE_SYS_PKGS" == "yes" ]] || ! command -v fcitx5 >/dev/null 2>&1; then
            if command -v systemctl >/dev/null 2>&1; then
                systemctl --user unset-environment GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS 2>/dev/null || true
            fi
        fi
    fi

    if [[ -d "$DATA_DIR/applications" ]] && command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$DATA_DIR/applications" || true
    fi

    rmdir "$HOME/.local/lib/fcitx5" 2>/dev/null || true
    rmdir "$DATA_DIR/fcitx5/addon" "$DATA_DIR/fcitx5/inputmethod" \
          "$DATA_DIR/fcitx5/themes" "$DATA_DIR/fcitx5" 2>/dev/null || true
    rmdir "$FCITX_CONFIG_DIR/conf" "$FCITX_CONFIG_DIR" 2>/dev/null || true
    rmdir "$ENV_CONFIG_DIR" "$AUTOSTART_DIR" 2>/dev/null || true
}

_step_clean_shared_runtime() {
    local gtk_present=0 fcitx_present=0
    if [[ -f "$HOME/.local/bin/akshar-input-tools" || -d "$GTK_APP_DIR" || -f "$DATA_DIR/applications/akshar-input-tools.desktop" ]]; then
        gtk_present=1
    fi
    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" || -f "$DATA_DIR/fcitx5/addon/akshar.conf" ]]; then
        fcitx_present=1
    fi

    if (( gtk_present == 0 && fcitx_present == 0 )); then
        rm -f "$HOME/.local/lib/libakshar.so" \
              "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg"
        rm -rf "$DATA_DIR/akshar/dicts" "$DATA_DIR/akshar/emoji"
        rm -f "$DATA_DIR/akshar/hindi_dict.bin"
        if [[ "$PREF_PURGE_USER_DATA" == "yes" ]]; then
            rm -rf "$DATA_DIR/akshar/models"
        fi
        rmdir "$DATA_DIR/akshar" 2>/dev/null || true
        rmdir "$HOME/.local/lib" 2>/dev/null || true
        if command -v gtk-update-icon-cache >/dev/null 2>&1; then
            gtk-update-icon-cache -f -t "$DATA_DIR/icons/hicolor" 2>/dev/null || true
        fi
    fi
}

_step_purge_gtk_only_data() {
    rm -f "$CONFIG_DIR/config.json"
    rmdir "$CONFIG_DIR" 2>/dev/null || true
}

_step_purge_user_data() {
    rm -rf "$CACHE_DIR"
    find "${TMPDIR:-/tmp}" -maxdepth 1 -user "$(id -u)" -name 'akshar-setup.*.log' -delete 2>/dev/null || true
    rm -f "$CONFIG_DIR/config.json" "$CONFIG_DIR/ime.conf"
    rmdir "$CONFIG_DIR" 2>/dev/null || true
}

_step_clear_cache() {
    local target_lang="${TARGET_LANG:-all}"
    if [[ -n "$target_lang" && "$target_lang" != "all" ]]; then
        python3 "$SRC_DIR/lang_manager.py" clear-cache --lang "$target_lang" >/dev/null
    else
        rm -rf "$CACHE_DIR"
        find "${TMPDIR:-/tmp}" -maxdepth 1 -user "$(id -u)" -name 'akshar-setup.*.log' -delete 2>/dev/null || true
    fi
}

_step_clean_repo() {
    make -s -C "$CORE_DIR" clean >/dev/null 2>&1 || true
    make -s -C "$FCITX5_DIR" clean >/dev/null 2>&1 || true
    rm -rf "$BUILD_DIR"
    rm -f "$CORE_DIR"/src/*.o "$CORE_DIR"/src/pillars/*.o "$CORE_DIR"/src/lexicons/*.o "$CORE_DIR"/src/rules/*.o "$CORE_DIR"/*.o "$CORE_DIR"/libakshar.so \
          "$FCITX5_DIR"/src/*.o "$FCITX5_DIR"/*.so "$SCRIPT_DIR/tools/marisa_dict_compiler"
    find "$SCRIPT_DIR" \( -name ".venv" -o -name "venv" \) -prune -o -name "__pycache__" -type d -exec rm -rf {} + 2>/dev/null || true
    find "${TMPDIR:-/tmp}" -maxdepth 1 -user "$(id -u)" -name 'akshar-setup.*.log' -delete 2>/dev/null || true
}

_step_noop_audit() {
    sleep 0.2
}

# ==============================================================================
# WIDE, PROPERLY ALIGNED SUMMARY REPORTING TABLES WITH TOTAL SIZES
# ==============================================================================

TBL_PATH_W=68
TBL_ROLE_W=38
TBL_SHOW_ROLE=1
TBL_FULL_RULE="$UI_TABLE_FULL_RULE"

_get_table_dims() {
    local st_w="${1:-6}"
    if (( UI_TABLE_W >= 126 )); then
        TBL_PATH_W=68
        TBL_ROLE_W=38
        TBL_SHOW_ROLE=1
        TBL_FULL_RULE="$UI_TABLE_FULL_RULE"
    else
        local fixed=$(( 2 + st_w + 2 + 8 + 2 ))
        local rem=$(( UI_TABLE_W - fixed ))
        if (( rem >= 54 )); then
            TBL_SHOW_ROLE=1
            TBL_PATH_W=$(( (rem - 2) * 62 / 100 ))
            TBL_ROLE_W=$(( rem - 2 - TBL_PATH_W ))
        else
            TBL_SHOW_ROLE=0
            TBL_PATH_W=$(( rem > 16 ? rem : 16 ))
            TBL_ROLE_W=0
        fi
        local rw=$(( UI_TABLE_W > 4 ? UI_TABLE_W - 2 : UI_TABLE_W ))
        TBL_FULL_RULE="$(_make_rule "$rw")"
    fi
}

_table_section() {
    printf '\n%s%s%s%s\n' "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$(_truncate_str "$1" "$UI_TABLE_W")" "$C_RESET"
}

_print_deploy_header() {
    local path_hdr="${1:-DEPLOYED PATH}"
    TABLE_BYTES=0
    _get_table_dims 6
    local p_rule r_rule
    p_rule="$(_make_rule "$TBL_PATH_W")"
    if (( TBL_SHOW_ROLE == 1 )); then
        r_rule="$(_make_rule "$TBL_ROLE_W")"
        printf '%s  %s%-6s  %-8s  %-*s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED$C_BOLD" "STATUS" "SIZE" "$TBL_PATH_W" "$path_hdr" "ROLE" "$C_RESET"
        printf '%s  %s%-6s  %-8s  %-*s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED" "──────" "────────" "$TBL_PATH_W" "$p_rule" "$r_rule" "$C_RESET"
    else
        printf '%s  %s%-6s  %-8s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED$C_BOLD" "STATUS" "SIZE" "$path_hdr" "$C_RESET"
        printf '%s  %s%-6s  %-8s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED" "──────" "────────" "$p_rule" "$C_RESET"
    fi
}

_print_deploy_row() {
    local path="$1" role="$2" is_runtime="${3:-0}" is_shared="${4:-0}"
    local full="${path/#\~/$HOME}"
    local display_path="$path"
    if [[ "$is_shared" == "1" ]]; then
        display_path="$path *"
    fi
    local trunc_path
    trunc_path="$(_truncate_path_mid "$display_path" "$TBL_PATH_W")"
    if [[ -e "$full" || -L "$full" ]]; then
        local bytes sz
        bytes="$(_get_path_bytes "$full")"
        sz="$(_format_bytes "$bytes")"
        TABLE_BYTES=$(( TABLE_BYTES + bytes ))
        if [[ -z "${SEEN_TOTAL_PATHS[$path]:-}" ]]; then
            SEEN_TOTAL_PATHS["$path"]=1
            GRAND_BYTES=$(( GRAND_BYTES + bytes ))
        fi
        if (( TBL_SHOW_ROLE == 1 )); then
            printf '%s    %s●%s     %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_WHITE" "$TBL_PATH_W" "$trunc_path" "$C_RESET" \
                "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
        else
            printf '%s    %s●%s     %s%-8s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_WHITE" "$trunc_path" "$C_RESET"
        fi
    elif [[ "$is_runtime" == "1" ]]; then
        if (( TBL_SHOW_ROLE == 1 )); then
            printf '%s    %s○%s     %s%-8s  %-*s  %s%s\n' \
                "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_MUTED" "-" \
                "$TBL_PATH_W" "$trunc_path" "$(_truncate_str "$role (created on first run)" "$TBL_ROLE_W")" "$C_RESET"
        else
            printf '%s    %s○%s     %s%-8s  %s (first run)%s\n' \
                "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_MUTED" "-" \
                "$(_truncate_path_mid "$display_path" "$(( TBL_PATH_W > 12 ? TBL_PATH_W - 12 : TBL_PATH_W ))")" "$C_RESET"
        fi
    else
        if (( TBL_SHOW_ROLE == 1 )); then
            printf '%s    %s○%s     %s%-8s  %-*s  %s%s\n' \
                "$UI_TABLE_PAD" "$C_RED" "$C_RESET" "$C_MUTED" "-" \
                "$TBL_PATH_W" "$trunc_path" "$(_truncate_str "$role (missing)" "$TBL_ROLE_W")" "$C_RESET"
        else
            printf '%s    %s○%s     %s%-8s  %s (missing)%s\n' \
                "$UI_TABLE_PAD" "$C_RED" "$C_RESET" "$C_MUTED" "-" \
                "$(_truncate_path_mid "$display_path" "$(( TBL_PATH_W > 10 ? TBL_PATH_W - 10 : TBL_PATH_W ))")" "$C_RESET"
        fi
    fi
}

_print_deploy_footer() {
    local label="${1:-Total Size}"
    printf '%s  %s%s%s\n' "$UI_TABLE_PAD" "$C_MUTED" "$TBL_FULL_RULE" "$C_RESET"
    printf '%s  %s%-16s%s%s%s\n' \
        "$UI_TABLE_PAD" "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET"
}

_print_remove_header() {
    local target_hdr="${1:-TARGET PATH}"
    TABLE_BYTES=0
    TABLE_KEPT_BYTES=0
    _get_table_dims 9
    local p_rule r_rule
    p_rule="$(_make_rule "$TBL_PATH_W")"
    if (( TBL_SHOW_ROLE == 1 )); then
        r_rule="$(_make_rule "$TBL_ROLE_W")"
        printf '%s  %s%-9s  %-8s  %-*s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED$C_BOLD" "STATUS" "SIZE" "$TBL_PATH_W" "$target_hdr" "CLEANUP RESULT" "$C_RESET"
        printf '%s  %s%-9s  %-8s  %-*s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED" "─────────" "────────" "$TBL_PATH_W" "$p_rule" "$r_rule" "$C_RESET"
    else
        printf '%s  %s%-9s  %-8s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED$C_BOLD" "STATUS" "SIZE" "$target_hdr" "$C_RESET"
        printf '%s  %s%-9s  %-8s  %s%s\n' \
            "$UI_TABLE_PAD" "$C_MUTED" "─────────" "────────" "$p_rule" "$C_RESET"
    fi
}

_print_remove_row() {
    local path="$1" role="$2" is_shared="${3:-0}"
    local full="${path/#\~/$HOME}"
    local display_path="$path"
    if [[ "$is_shared" == "1" ]]; then
        display_path="$path *"
    fi
    local trunc_path
    trunc_path="$(_truncate_path_mid "$display_path" "$TBL_PATH_W")"
    local exists=0 kept_bytes=0
    if [[ "$full" == *"*"* || "$full" == *"?"* ]]; then
        local m
        while IFS= read -r m; do
            [[ -n "$m" && ( -e "$m" || -L "$m" ) ]] || continue
            exists=1
            kept_bytes=$(( kept_bytes + $(_get_path_bytes "$m") ))
        done < <(compgen -G "$full" || true)
    elif [[ -e "$full" || -L "$full" ]]; then
        exists=1
        kept_bytes="$(_get_path_bytes "$full")"
    fi
    if (( exists == 0 )); then
        local bytes="${PRE_REMOVE_SIZES[$path]:-0}"
        local sz="-"
        if (( bytes > 0 )); then
            sz="$(_format_bytes "$bytes")"
            TABLE_BYTES=$(( TABLE_BYTES + bytes ))
            if [[ -z "${SEEN_TOTAL_PATHS[$path]:-}" ]]; then
                SEEN_TOTAL_PATHS["$path"]=1
                GRAND_BYTES=$(( GRAND_BYTES + bytes ))
            fi
        fi
        if (( TBL_SHOW_ROLE == 1 )); then
            printf '%s  %s✓ Removed%s  %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
                "$C_WHITE" "$TBL_PATH_W" "$trunc_path" "$C_RESET" \
                "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
        else
            printf '%s  %s✓ Removed%s  %s%-8s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
                "$C_WHITE" "$trunc_path" "$C_RESET"
        fi
    else
        local bytes="$kept_bytes" sz
        sz="$(_format_bytes "$bytes")"
        TABLE_KEPT_BYTES=$(( TABLE_KEPT_BYTES + bytes ))
        if [[ -z "${SEEN_TOTAL_PATHS[$path]:-}" ]]; then
            SEEN_TOTAL_PATHS["$path"]=1
            GRAND_KEPT_BYTES=$(( GRAND_KEPT_BYTES + bytes ))
        fi
        if (( TBL_SHOW_ROLE == 1 )); then
            printf '%s  %s▲ Kept   %s  %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_MUTED" "$TBL_PATH_W" "$trunc_path" "$C_RESET" \
                "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
        else
            printf '%s  %s▲ Kept   %s  %s%-8s%s  %s%s%s\n' \
                "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_MUTED" "$trunc_path" "$C_RESET"
        fi
    fi
}

_print_remove_footer() {
    local label="${1:-Total Freed Size}"
    printf '%s  %s%s%s\n' "$UI_TABLE_PAD" "$C_MUTED" "$TBL_FULL_RULE" "$C_RESET"
    if (( TABLE_KEPT_BYTES > 0 )); then
        printf '%s  %s%-19s%s%s%s   %s(Retained: %s)%s\n' \
            "$UI_TABLE_PAD" "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET" \
            "$C_YELLOW" "$(_format_bytes "$TABLE_KEPT_BYTES")" "$C_RESET"
    else
        printf '%s  %s%-19s%s%s%s\n' \
            "$UI_TABLE_PAD" "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET"
    fi
}

_print_shared_legend() {
    printf '\n%s%s* Shared files used by both GTK 4 App and Fcitx 5 Input Method.%s\n' \
        "$UI_TABLE_PAD" "$C_MUTED" "$C_RESET"
}

show_gtk_deployment_table() {
    _table_section "GTK 4 Application — Deployed Files"
    _print_deploy_header
    _print_deploy_row "~/.local/bin/akshar-input-tools" "Executable launcher"
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/app")" "Standalone GTK 4 app & assets"
    _print_deploy_row "~/.local/lib/libakshar.so" "Native C++20 core library" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/dicts")" "Per-language MARISA Trie dictionaries" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/emoji")" "Per-language AKSHAR5 emoji dictionaries" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/applications/akshar-input-tools.desktop")" "XDG desktop entry"
    _print_deploy_row "$(_display_path "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg")" "Scalable SVG icon" 0 1
    _print_deploy_row "$(_display_path "$CONFIG_DIR/config.json")" "Application preferences" 1
    _print_deploy_row "$(_display_path "$CACHE_DIR/cache.sqlite3")" "Local SQLite cache" 1 1
    _print_deploy_footer "Total Size"
}

show_fcitx_deployment_table() {
    _table_section "Fcitx 5 Input Method — Deployed Files"
    _print_deploy_header
    _print_deploy_row "~/.local/lib/fcitx5/libakshar-fcitx5.so" "Fcitx 5 IME plugin"
    _print_deploy_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/dicts")" "Per-language MARISA Trie dictionaries" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/emoji")" "Per-language AKSHAR5 emoji dictionaries" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg")" "Scalable SVG icon" 0 1
    _print_deploy_row "$(_display_path "$CACHE_DIR/cache.sqlite3")" "Local SQLite cache" 1 1
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/addon/akshar.conf")" "Addon registration"
    local im_conf
    local found_im=0
    for im_conf in "$DATA_DIR/fcitx5/inputmethod/akshar-"*.conf; do
        if [[ -f "$im_conf" ]]; then
            _print_deploy_row "$(_display_path "$im_conf")" "Phonetic IM config"
            found_im=1
        fi
    done
    if (( found_im == 0 )); then
        _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/inputmethod/akshar-*.conf")" "Phonetic IM configs"
    fi
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-light")" "Light candidate theme"
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-dark")" "Dark candidate theme"
    _print_deploy_row "$(_display_path "$ENV_CONFIG_DIR/fcitx.conf")" "Session IME environment"
    _print_deploy_row "$(_display_path "$AUTOSTART_DIR/fcitx5.desktop")" "Autostart daemon entry"
    if [[ -f "$DATA_DIR/applications/fcitx5-configtool.desktop" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/applications/fcitx5-configtool.desktop")" "Hide Fcitx 5 Config menu icon"
    fi
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/config")" "Hotkey config (Super+Space)"
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/conf/classicui.conf")" "Vertical UI & accent config"
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/profile")" "Active profile (selected Akshar IMs)"
    _print_deploy_row "$(_display_path "$CONFIG_DIR/ime.conf")" "Fcitx 5 IME module preferences" 1
    _print_deploy_footer "Total Size"
}

_get_scope_pkgs() {
    local scope="${1:-all}"
    if [[ "$scope" == "gtk" ]]; then
        printf '%s\n' "${MARISA_PKGS[@]}"
    else
        printf '%s\n' "${MARISA_PKGS[@]}" "${FCITX5_PKGS[@]}"
    fi
}

show_sys_pkgs_deployment_table() {
    local scope="${1:-all}"
    _table_section "System Packages ($DISTRO_SHORT) — Installed"
    _print_deploy_header "PACKAGE NAME"

    local -a pkgs=()
    mapfile -t pkgs < <(_get_scope_pkgs "$scope")

    local pkg role bytes sz ver display_pkg trunc_pkg
    for pkg in "${pkgs[@]}"; do
        role="$(_get_pkg_role "$pkg")"
        if _is_pkg_installed "$pkg"; then
            bytes="$(_get_pkg_bytes "$pkg")"
            sz="$(_format_bytes "$bytes")"
            ver="$(_get_pkg_version "$pkg")"
            display_pkg="$pkg"
            if [[ -n "$ver" ]]; then
                display_pkg="$pkg ($ver)"
            fi
            TABLE_BYTES=$(( TABLE_BYTES + bytes ))
            if [[ -z "${SEEN_TOTAL_PATHS[pkg:$pkg]:-}" ]]; then
                SEEN_TOTAL_PATHS["pkg:$pkg"]=1
                GRAND_BYTES=$(( GRAND_BYTES + bytes ))
            fi
            trunc_pkg="$(_truncate_str "$display_pkg" "$TBL_PATH_W")"
            if (( TBL_SHOW_ROLE == 1 )); then
                printf '%s    %s●%s     %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                    "$C_WHITE" "$TBL_PATH_W" "$trunc_pkg" "$C_RESET" \
                    "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
            else
                printf '%s    %s●%s     %s%-8s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                    "$C_WHITE" "$trunc_pkg" "$C_RESET"
            fi
        else
            trunc_pkg="$(_truncate_str "$pkg" "$TBL_PATH_W")"
            if (( TBL_SHOW_ROLE == 1 )); then
                printf '%s    %s○%s     %s%-8s  %-*s  %s%s\n' \
                    "$UI_TABLE_PAD" "$C_RED" "$C_RESET" "$C_MUTED" "-" \
                    "$TBL_PATH_W" "$trunc_pkg" "$(_truncate_str "$role (not installed)" "$TBL_ROLE_W")" "$C_RESET"
            else
                printf '%s    %s○%s     %s%-8s  %s (missing)%s\n' \
                    "$UI_TABLE_PAD" "$C_RED" "$C_RESET" "$C_MUTED" "-" \
                    "$(_truncate_str "$pkg" "$(( TBL_PATH_W > 10 ? TBL_PATH_W - 10 : TBL_PATH_W ))")" "$C_RESET"
            fi
        fi
    done
    _print_deploy_footer "Packages Size"
}

show_gtk_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_gtk_deployment_table
    show_sys_pkgs_deployment_table "gtk"
    printf '\n%s%sTotal Deployed Size (Files & Packages):%s %s%s%s\n' \
        "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_fcitx_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_fcitx_deployment_table
    show_sys_pkgs_deployment_table "fcitx"
    printf '\n%s%sTotal Deployed Size (Files & Packages):%s %s%s%s\n' \
        "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_language_deployments() {
    local code
    code="$(_normalize_lang_code "${1:-hi}")"
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0

    _table_section "Common / Shared Files (Used by All Languages)"
    _print_deploy_header
    _print_deploy_row "~/.local/bin/akshar-input-tools" "Executable launcher"
    _print_deploy_row "$(_display_path "$DATA_DIR/akshar/app")" "Standalone GTK 4 app & assets"
    _print_deploy_row "~/.local/lib/libakshar.so" "Native C++20 core library" 0 1
    _print_deploy_row "$(_display_path "$DATA_DIR/applications/akshar-input-tools.desktop")" "XDG desktop entry"
    _print_deploy_row "$(_display_path "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg")" "Scalable SVG icon" 0 1
    _print_deploy_row "$(_display_path "$CONFIG_DIR/config.json")" "GTK 4 preferences" 1
    _print_deploy_row "$(_display_path "$CACHE_DIR/cache.sqlite3")" "Shared SQLite recents cache" 1 1
    _print_deploy_row "~/.local/lib/fcitx5/libakshar-fcitx5.so" "Fcitx 5 IME plugin"
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/addon/akshar.conf")" "Fcitx 5 addon registration"
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-light")" "Light candidate theme"
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-dark")" "Dark candidate theme"
    _print_deploy_row "$(_display_path "$ENV_CONFIG_DIR/fcitx.conf")" "Session IME environment"
    _print_deploy_row "$(_display_path "$AUTOSTART_DIR/fcitx5.desktop")" "Autostart daemon entry"
    if [[ -f "$DATA_DIR/applications/fcitx5-configtool.desktop" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/applications/fcitx5-configtool.desktop")" "Hide Fcitx 5 Config menu icon"
    fi
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/config")" "Hotkey config (Super+Space)"
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/conf/classicui.conf")" "Vertical UI & accent config"
    _print_deploy_row "$(_display_path "$FCITX_CONFIG_DIR/profile")" "Active Fcitx 5 profile"
    _print_deploy_row "$(_display_path "$CONFIG_DIR/ime.conf")" "Fcitx 5 IME preferences" 1
    _print_deploy_footer "Common Files Size"

    _table_section "Language-Specific Files (${code^^})"
    _print_deploy_header
    if [[ "$code" != "en" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/dicts/${code}.bin")" "MARISA Trie dictionary (${code})" 0 1
    fi
    if [[ -f "$DATA_DIR/akshar/emoji/emoji_${code}.bin" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/emoji/emoji_${code}.bin")" "Emoji dictionary (${code})" 0 1
    fi
    if [[ "$code" != "en" && -f "$DATA_DIR/akshar/emoji/emoji_en.bin" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/emoji/emoji_en.bin")" "Universal English emoji fallback" 0 1
    fi
    if [[ "$code" == "hi" && -f "$DATA_DIR/akshar/hindi_dict.bin" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/hindi_dict.bin")" "Legacy Hindi MARISA Trie dictionary" 0 1
    fi
    if [[ -f "$DATA_DIR/akshar/models/${code}.onnx" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/models/${code}.onnx")" "Per-language ONNX AI model (${code})" 0 1
    fi
    if [[ -f "$DATA_DIR/akshar/models/${code}.gguf" ]]; then
        _print_deploy_row "$(_display_path "$DATA_DIR/akshar/models/${code}.gguf")" "Per-language GGUF AI model (${code})" 0 1
    fi
    _print_deploy_row "$(_display_path "$DATA_DIR/fcitx5/inputmethod/akshar-${code}.conf")" "Fcitx 5 IM config (${code})"
    _print_deploy_footer "Language Files Size"

    show_sys_pkgs_deployment_table
    printf '\n%s%sTotal Deployed Size (Common + %s + Packages):%s %s%s%s\n' \
        "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "${code^^}" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_all_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_gtk_deployment_table
    show_fcitx_deployment_table
    show_sys_pkgs_deployment_table
    printf '\n%s%sTotal Deployed Size (Unique Files & Packages):%s %s%s%s\n' \
        "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_gtk_uninstallation_table() {
    _table_section "GTK 4 Application — Removal Summary"
    _print_remove_header
    _print_remove_row "~/.local/bin/akshar-input-tools" "Executable launcher"
    _print_remove_row "$(_display_path "$DATA_DIR/akshar/app")" "Standalone GTK 4 app & assets"
    _print_remove_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 1
    _print_remove_row "$(_display_path "$DATA_DIR/akshar/dicts")" "Per-language MARISA Trie dictionaries" 1
    _print_remove_row "$(_display_path "$DATA_DIR/akshar/emoji")" "Per-language AKSHAR5 emoji dictionaries" 1
    _print_remove_row "$(_display_path "$DATA_DIR/applications/akshar-input-tools.desktop")" "XDG desktop entry"
    _print_remove_row "$(_display_path "$DATA_DIR/icons/hicolor/scalable/apps/akshar-input-tools.svg")" "Scalable SVG icon" 1
    _print_remove_row "$(_display_path "$CONFIG_DIR/config.json")" "Application preferences"
    _print_remove_row "$(_display_path "$CACHE_DIR")" "Local SQLite & runtime cache" 1
    _print_remove_footer "Total Freed Size"
}

show_fcitx_uninstallation_table() {
    _table_section "Fcitx 5 Input Method — Removal Summary"
    _print_remove_header
    _print_remove_row "~/.local/lib/fcitx5/libakshar-fcitx5.so" "Fcitx 5 IME plugin"
    _print_remove_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 1
    _print_remove_row "$(_display_path "$DATA_DIR/akshar/dicts")" "Per-language MARISA Trie dictionaries" 1
    _print_remove_row "$(_display_path "$DATA_DIR/akshar/emoji")" "Per-language AKSHAR5 emoji dictionaries" 1
    _print_remove_row "$(_display_path "$CACHE_DIR")" "Local SQLite & runtime cache" 1
    _print_remove_row "$(_display_path "$DATA_DIR/fcitx5/addon/akshar.conf")" "Addon registration"
    _print_remove_row "$(_display_path "$DATA_DIR/fcitx5/inputmethod/akshar-*.conf")" "Phonetic IM configs"
    _print_remove_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-light")" "Light candidate theme"
    _print_remove_row "$(_display_path "$DATA_DIR/fcitx5/themes/akshar-dark")" "Dark candidate theme"
    _print_remove_row "$(_display_path "$ENV_CONFIG_DIR/fcitx.conf")" "Session IME environment"
    _print_remove_row "$(_display_path "$AUTOSTART_DIR/fcitx5.desktop")" "Autostart daemon entry"
    local fcitx_cfg_key="$(_display_path "$DATA_DIR/applications/fcitx5-configtool.desktop")"
    if [[ -n "${PRE_REMOVE_SIZES[$fcitx_cfg_key]:-}" || -e "$DATA_DIR/applications/fcitx5-configtool.desktop" ]]; then
        _print_remove_row "$fcitx_cfg_key" "Fcitx 5 Config menu override"
    fi
    _print_remove_row "$(_display_path "$FCITX_CONFIG_DIR/config")" "Hotkey config (Super+Space)"
    _print_remove_row "$(_display_path "$FCITX_CONFIG_DIR/conf/classicui.conf")" "Vertical UI & accent config"
    _print_remove_row "$(_display_path "$FCITX_CONFIG_DIR/profile")" "Active input profile"
    _print_remove_row "$(_display_path "$CONFIG_DIR/ime.conf")" "Fcitx 5 IME module preferences"
    _print_remove_footer "Total Freed Size"
}

show_sys_pkgs_uninstallation_table() {
    local scope="${1:-all}"
    _table_section "System Packages ($DISTRO_SHORT) — Removal Summary"
    _print_remove_header "TARGET PACKAGE"

    local -a pkgs=()
    mapfile -t pkgs < <(_get_scope_pkgs "$scope")

    local pkg role bytes sz trunc_pkg
    for pkg in "${pkgs[@]}"; do
        role="$(_get_pkg_role "$pkg")"
        trunc_pkg="$(_truncate_str "$pkg" "$TBL_PATH_W")"
        if ! _is_pkg_installed "$pkg"; then
            bytes="${PRE_REMOVE_SIZES[pkg:$pkg]:-0}"
            sz="-"
            if (( bytes > 0 )); then
                sz="$(_format_bytes "$bytes")"
                TABLE_BYTES=$(( TABLE_BYTES + bytes ))
                if [[ -z "${SEEN_TOTAL_PATHS[pkg:$pkg]:-}" ]]; then
                    SEEN_TOTAL_PATHS["pkg:$pkg"]=1
                    GRAND_BYTES=$(( GRAND_BYTES + bytes ))
                fi
            fi
            if (( TBL_SHOW_ROLE == 1 )); then
                printf '%s  %s✓ Removed%s  %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
                    "$C_WHITE" "$TBL_PATH_W" "$trunc_pkg" "$C_RESET" \
                    "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
            else
                printf '%s  %s✓ Removed%s  %s%-8s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
                    "$C_WHITE" "$trunc_pkg" "$C_RESET"
            fi
        else
            bytes="$(_get_pkg_bytes "$pkg")"
            sz="$(_format_bytes "$bytes")"
            TABLE_KEPT_BYTES=$(( TABLE_KEPT_BYTES + bytes ))
            if [[ -z "${SEEN_TOTAL_PATHS[pkg:$pkg]:-}" ]]; then
                SEEN_TOTAL_PATHS["pkg:$pkg"]=1
                GRAND_KEPT_BYTES=$(( GRAND_KEPT_BYTES + bytes ))
            fi
            if (( TBL_SHOW_ROLE == 1 )); then
                printf '%s  %s▲ Kept   %s  %s%-8s%s  %s%-*s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                    "$C_MUTED" "$TBL_PATH_W" "$trunc_pkg" "$C_RESET" \
                    "$C_MUTED" "$(_truncate_str "$role" "$TBL_ROLE_W")" "$C_RESET"
            else
                printf '%s  %s▲ Kept   %s  %s%-8s%s  %s%s%s\n' \
                    "$UI_TABLE_PAD" "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                    "$C_MUTED" "$trunc_pkg" "$C_RESET"
            fi
        fi
    done
    _print_remove_footer "Packages Freed"
}

_print_grand_remove_total() {
    if (( GRAND_KEPT_BYTES > 0 )); then
        printf '\n%s%sTotal Freed Space (Unique Files & Packages):%s %s%s%s   %s(Retained: %s)%s\n' \
            "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET" \
            "$C_YELLOW" "$(_format_bytes "$GRAND_KEPT_BYTES")" "$C_RESET"
    else
        printf '\n%s%sTotal Freed Space (Unique Files & Packages):%s %s%s%s\n' \
            "$UI_TABLE_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    fi
}

show_gtk_uninstallations() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    GRAND_KEPT_BYTES=0
    show_gtk_uninstallation_table
    show_sys_pkgs_uninstallation_table "gtk"
    _print_grand_remove_total
    _print_shared_legend
}

show_fcitx_uninstallations() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    GRAND_KEPT_BYTES=0
    show_fcitx_uninstallation_table
    show_sys_pkgs_uninstallation_table "fcitx"
    _print_grand_remove_total
    _print_shared_legend
}

show_all_uninstallation_table() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    GRAND_KEPT_BYTES=0
    show_gtk_uninstallation_table
    show_fcitx_uninstallation_table
    show_sys_pkgs_uninstallation_table
    _print_grand_remove_total
    _print_shared_legend
}

# ==============================================================================
# WORKFLOWS (PREFERENCES FIRST -> SUDO IF NEEDED -> SINGLE BAR -> SUMMARY)
# ==============================================================================

install_gtk() {
    check_gtk_runtime || return 1
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"

    if [[ -n "$missing_marisa" ]]; then
        collect_preferences "Install GTK 4 Desktop Application" install_sys_pkgs clean_build summary
    else
        collect_preferences "Install GTK 4 Desktop Application" clean_build summary
    fi
    PREF_GTK_LANGS="${CLI_GTK_LANGS:-}"
    if [[ -z "$PREF_GTK_LANGS" ]]; then
        PREF_GTK_LANGS="$(_resolve_saved_langs gtk)"
    fi
    if [[ -z "${CLI_GTK_LANGS:-}" ]]; then
        select_languages_multi gtk "GTK 4 App Languages" "$PREF_GTK_LANGS"
    fi

    local -a steps=()
    if [[ -n "$missing_marisa" && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi

    steps+=(
        "Building native C++20 core library::_step_build_core"
        "Deploying GTK 4 app, launcher & icon::_step_deploy_gtk_app"
        "Saving GTK 4 language selection::_step_deploy_gtk_langs"
        "Verifying per-language MARISA Trie dictionaries::_step_ensure_dict"
        "Verifying per-language emoji dictionaries::_step_ensure_emoji"
    )
    if [[ "$PREF_CLEAN_BUILD_AFTER_INSTALL" == "yes" ]]; then
        steps+=("Cleaning codebase build artifacts::_step_clean_repo")
    fi

    run_pipeline "Install GTK 4 App" "GTK 4 Desktop Application installed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_gtk_deployments
    fi
    return 0
}

install_fcitx() {
    local missing_marisa missing_fcitx
    missing_marisa="$(_get_missing_marisa_packages)"
    missing_fcitx="$(_get_missing_fcitx5_packages)"

    if [[ -n "$missing_marisa" || -n "$missing_fcitx" ]]; then
        collect_preferences "Install Fcitx 5 Input Method" install_sys_pkgs sync_accent hide_fcitx_config clean_build summary
    else
        collect_preferences "Install Fcitx 5 Input Method" sync_accent hide_fcitx_config clean_build summary
    fi
    PREF_FCITX_LANGS="${CLI_FCITX_LANGS:-}"
    if [[ -z "$PREF_FCITX_LANGS" ]]; then
        PREF_FCITX_LANGS="$(_resolve_saved_langs fcitx)"
    fi
    if [[ -z "${CLI_FCITX_LANGS:-}" ]]; then
        select_languages_multi fcitx "Fcitx 5 IME Languages" "$PREF_FCITX_LANGS"
    fi

    local -a steps=()
    if [[ ( -n "$missing_marisa" || -n "$missing_fcitx" ) && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        local pkg_list="${missing_marisa}${missing_marisa:+${missing_fcitx:+ }}${missing_fcitx}"
        authenticate_sudo "Password required to install system packages (${pkg_list}):" || return 1
        if [[ -n "$missing_marisa" ]]; then
            steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
        fi
        if [[ -n "$missing_fcitx" ]]; then
            steps+=("Installing Fcitx 5 packages ($DISTRO_SHORT)::_step_install_sys_fcitx5")
        fi
    fi

    steps+=(
        "Stopping Fcitx 5 daemon::_step_stop_fcitx"
        "Building native C++20 core library::_step_build_core"
        "Building Fcitx 5 IME plugin::_step_build_fcitx_plugin"
        "Deploying configs & candidate themes::_step_deploy_fcitx_configs"
        "Verifying per-language MARISA Trie dictionaries::_step_ensure_dict"
        "Verifying per-language emoji dictionaries::_step_ensure_emoji"
        "Configuring session environment & autostart::_step_deploy_fcitx_env"
        "Activating input profile & Fcitx 5 daemon::_step_start_fcitx_daemon"
    )
    if [[ "$PREF_CLEAN_BUILD_AFTER_INSTALL" == "yes" ]]; then
        steps+=("Cleaning codebase build artifacts::_step_clean_repo")
    fi

    run_pipeline "Install Fcitx 5 IME" "Fcitx 5 Input Method installed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_fcitx_deployments
    fi
    return 0
}

install_all() {
    check_gtk_runtime || return 1
    local missing_marisa missing_fcitx
    missing_marisa="$(_get_missing_marisa_packages)"
    missing_fcitx="$(_get_missing_fcitx5_packages)"

    if [[ -n "$missing_marisa" || -n "$missing_fcitx" ]]; then
        collect_preferences "Complete Akshar Suite Installation" install_sys_pkgs sync_accent hide_fcitx_config clean_build summary
    else
        collect_preferences "Complete Akshar Suite Installation" sync_accent hide_fcitx_config clean_build summary
    fi
    PREF_GTK_LANGS="${CLI_GTK_LANGS:-}"
    PREF_FCITX_LANGS="${CLI_FCITX_LANGS:-}"
    if [[ -z "$PREF_GTK_LANGS" ]]; then
        PREF_GTK_LANGS="$(_resolve_saved_langs gtk)"
    fi
    if [[ -z "$PREF_FCITX_LANGS" ]]; then
        PREF_FCITX_LANGS="$(_resolve_saved_langs fcitx)"
    fi
    if [[ -z "${CLI_GTK_LANGS:-}" ]]; then
        select_languages_multi gtk "GTK 4 App Languages" "$PREF_GTK_LANGS"
    fi
    if [[ -z "${CLI_FCITX_LANGS:-}" ]]; then
        select_languages_multi fcitx "Fcitx 5 IME Languages" "$PREF_FCITX_LANGS"
    fi

    local -a steps=()
    if [[ ( -n "$missing_marisa" || -n "$missing_fcitx" ) && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        local pkg_list="${missing_marisa}${missing_marisa:+${missing_fcitx:+ }}${missing_fcitx}"
        authenticate_sudo "Password required to install system packages (${pkg_list}):" || return 1
        if [[ -n "$missing_marisa" ]]; then
            steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
        fi
        if [[ -n "$missing_fcitx" ]]; then
            steps+=("Installing Fcitx 5 packages ($DISTRO_SHORT)::_step_install_sys_fcitx5")
        fi
    fi

    steps+=(
        "Stopping Fcitx 5 daemon::_step_stop_fcitx"
        "Building native C++20 core library::_step_build_core"
        "Deploying GTK 4 app, launcher & icon::_step_deploy_gtk_app"
        "Saving GTK 4 language selection::_step_deploy_gtk_langs"
        "Building Fcitx 5 IME plugin::_step_build_fcitx_plugin"
        "Deploying Fcitx 5 configs & themes::_step_deploy_fcitx_configs"
        "Verifying per-language MARISA Trie dictionaries::_step_ensure_dict"
        "Verifying per-language emoji dictionaries::_step_ensure_emoji"
        "Configuring environment & autostart::_step_deploy_fcitx_env"
        "Activating input profile & Fcitx 5 daemon::_step_start_fcitx_daemon"
    )
    if [[ "$PREF_CLEAN_BUILD_AFTER_INSTALL" == "yes" ]]; then
        steps+=("Cleaning codebase build artifacts::_step_clean_repo")
    fi

    run_pipeline "Complete Installation" "Akshar Input Tools suite installed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_all_deployments
    fi
    return 0
}

uninstall_gtk() {
    local fcitx_installed=0
    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" || -f "$DATA_DIR/fcitx5/addon/akshar.conf" ]]; then
        fcitx_installed=1
    fi
    local installed_marisa=""
    if (( fcitx_installed == 0 )); then
        installed_marisa="$(_get_installed_marisa_packages)"
    fi

    if [[ -n "$installed_marisa" ]]; then
        collect_preferences "Uninstall GTK 4 Desktop Application" purge_data remove_sys_pkgs summary
    else
        collect_preferences "Uninstall GTK 4 Desktop Application" purge_data summary
    fi
    _snapshot_removal_sizes

    local -a steps=(
        "Removing launcher, desktop entry & icon::_step_remove_gtk_files"
        "Cleaning unused shared runtime files::_step_clean_shared_runtime"
    )
    if [[ "$PREF_PURGE_USER_DATA" == "yes" ]]; then
        if (( fcitx_installed == 0 )); then
            steps+=("Purging app cache & user config::_step_purge_user_data")
        else
            steps+=("Removing GTK 4 preferences (keeping shared IME cache)::_step_purge_gtk_only_data")
        fi
    fi
    if [[ -n "$installed_marisa" && "$PREF_REMOVE_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to remove MARISA packages ($installed_marisa):" || return 1
        steps+=("Removing MARISA packages ($DISTRO_SHORT)::_step_uninstall_sys_marisa")
    fi

    run_pipeline "Uninstall GTK 4 App" "GTK 4 Desktop Application removed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_gtk_uninstallations
    fi
    return 0
}

uninstall_fcitx() {
    local installed_fcitx installed_marisa=""
    installed_fcitx="$(_get_installed_fcitx5_packages)"
    local gtk_installed=0
    if [[ -f "$HOME/.local/bin/akshar-input-tools" || -d "$GTK_APP_DIR" || -f "$DATA_DIR/applications/akshar-input-tools.desktop" ]]; then
        gtk_installed=1
    fi
    if (( gtk_installed == 0 )); then
        installed_marisa="$(_get_installed_marisa_packages)"
    fi

    if [[ -n "$installed_fcitx" || -n "$installed_marisa" ]]; then
        collect_preferences "Uninstall Fcitx 5 Input Method" purge_data remove_sys_pkgs summary
    else
        collect_preferences "Uninstall Fcitx 5 Input Method" purge_data summary
    fi

    _snapshot_removal_sizes

    local -a steps=(
        "Stopping Fcitx 5 daemon::_step_stop_fcitx"
    )

    # Remove system packages first so compositor/autostart cannot respawn fcitx5 during config cleanup
    if [[ ( -n "$installed_fcitx" || -n "$installed_marisa" ) && "$PREF_REMOVE_SYS_PKGS" == "yes" ]]; then
        local rm_list="${installed_fcitx}${installed_fcitx:+${installed_marisa:+ }}${installed_marisa}"
        authenticate_sudo "Password required to remove system packages (${rm_list}):" || return 1
        if [[ -n "$installed_fcitx" ]]; then
            steps+=("Removing Fcitx 5 packages ($DISTRO_SHORT)::_step_uninstall_sys_fcitx5")
        fi
        if [[ -n "$installed_marisa" ]]; then
            steps+=("Removing MARISA packages ($DISTRO_SHORT)::_step_uninstall_sys_marisa")
        fi
    fi

    steps+=(
        "Removing plugin, themes & Fcitx 5 configs::_step_remove_fcitx_files"
        "Cleaning unused shared runtime files::_step_clean_shared_runtime"
    )
    if [[ "$PREF_PURGE_USER_DATA" == "yes" && "$gtk_installed" -eq 0 ]]; then
        steps+=("Purging app cache & user config::_step_purge_user_data")
    fi

    run_pipeline "Uninstall Fcitx 5 IME" "Fcitx 5 Input Method removed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_fcitx_uninstallations
    fi
    return 0
}

uninstall_all() {
    local installed_fcitx installed_marisa
    installed_fcitx="$(_get_installed_fcitx5_packages)"
    installed_marisa="$(_get_installed_marisa_packages)"

    if [[ -n "$installed_fcitx" || -n "$installed_marisa" ]]; then
        collect_preferences "Complete Akshar Suite Removal" purge_data remove_sys_pkgs summary
    else
        collect_preferences "Complete Akshar Suite Removal" purge_data summary
    fi

    _snapshot_removal_sizes

    local -a steps=(
        "Stopping Fcitx 5 daemon::_step_stop_fcitx"
    )

    # Remove system packages first so compositor/autostart cannot respawn fcitx5 during config cleanup
    if [[ ( -n "$installed_fcitx" || -n "$installed_marisa" ) && "$PREF_REMOVE_SYS_PKGS" == "yes" ]]; then
        local rm_list="${installed_fcitx}${installed_fcitx:+${installed_marisa:+ }}${installed_marisa}"
        authenticate_sudo "Password required to remove system packages (${rm_list}):" || return 1
        if [[ -n "$installed_fcitx" ]]; then
            steps+=("Removing Fcitx 5 packages ($DISTRO_SHORT)::_step_uninstall_sys_fcitx5")
        fi
        if [[ -n "$installed_marisa" ]]; then
            steps+=("Removing MARISA packages ($DISTRO_SHORT)::_step_uninstall_sys_marisa")
        fi
    fi

    steps+=(
        "Removing GTK 4 app, launcher & icon::_step_remove_gtk_files"
        "Removing Fcitx 5 plugin, themes & configs::_step_remove_fcitx_files"
        "Cleaning shared libs & runtime::_step_clean_shared_runtime"
        "Removing repository build outputs::_step_clean_repo"
    )

    if [[ "$PREF_PURGE_USER_DATA" == "yes" ]]; then
        steps+=("Purging app cache & user config::_step_purge_user_data")
    fi

    run_pipeline "Complete Cleanup" "Akshar Input Tools completely removed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_all_uninstallation_table
    fi
    return 0
}

uninstall_system_fcitx5_packages() {
    local installed
    installed="$(_get_installed_fcitx5_packages)"
    if [[ -z "$installed" ]]; then
        run_pipeline "Fcitx 5 Packages" "No Fcitx 5 system packages installed" \
            "Checking Fcitx 5 packages::_step_noop_audit"
        return 0
    fi
    _snapshot_removal_sizes
    authenticate_sudo "Password required to remove Fcitx 5 packages ($installed):" || return 1
    run_pipeline "Fcitx 5 Packages" "Fcitx 5 system packages removed" \
        "Stopping Fcitx 5 daemon::_step_stop_fcitx" \
        "Removing Fcitx 5 packages ($DISTRO_SHORT)::_step_uninstall_sys_fcitx5" || return 1
    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        SEEN_TOTAL_PATHS=()
        GRAND_BYTES=0
        GRAND_KEPT_BYTES=0
        show_sys_pkgs_uninstallation_table fcitx
    fi
}

# ==============================================================================
# MAINTENANCE & SOURCE BUILD ROUTINES
# ==============================================================================

clear_cache() {
    local target_lang="${1:-${CLI_TARGET_LANG:-all}}"
    local label="Transliteration cache cleared"
    local step_lbl="Purging SQLite & temporary caches"
    if [[ -n "$target_lang" && "$target_lang" != "all" ]]; then
        label="Cache cleared for ${target_lang}"
        step_lbl="Clearing SQLite cache (${target_lang})"
    fi
    TARGET_LANG="$target_lang" run_pipeline "Clear Cache" "$label" \
        "${step_lbl}::_step_clear_cache"
}

sync_accent_color() {
    run_pipeline "Accent Sync" "Desktop accent colour synced" \
        "Updating Fcitx 5 light & dark themes::_step_sync_accent"
}

restart_fcitx() {
    if ! command -v fcitx5 >/dev/null 2>&1; then
        ui_header "Restart Fcitx 5"
        printf '\n%s%s! fcitx5 binary not found. Install Fcitx 5 IME first.%s\n' "$UI_PAD" "$C_YELLOW" "$C_RESET"
        return 0
    fi
    run_pipeline "Restart Fcitx 5" "Fcitx 5 daemon restarted" \
        "Restarting background Fcitx 5 service::_step_restart_fcitx"
}

build_dict() {
    local target_lang="${1:-${CLI_TARGET_LANG:-hi}}"
    if [[ "$target_lang" != "all" ]] && ! _has_dict_dataset "$target_lang"; then
        ui_header "Build Dictionary"
        if [[ "$target_lang" == "hi" ]]; then
            printf '\n%s%s! No raw dataset found for language "hi" (expected data/words/raw/hi/hindi_words_with_freq.tsv or words_with_freq.tsv).%s\n' \
                "$UI_PAD" "$C_YELLOW" "$C_RESET"
        else
            printf '\n%s%s! No raw dataset found for language "%s" (expected data/words/raw/%s/%s_words_with_freq.tsv or words_with_freq.tsv).%s\n' \
                "$UI_PAD" "$C_YELLOW" "$target_lang" "$target_lang" "$target_lang" "$C_RESET"
        fi
        return 0
    fi
    local -a steps=()
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -n "$missing_marisa" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi
    TARGET_LANG="$target_lang"
    steps+=("Compiling & installing dictionary (${target_lang})::_step_build_dict")
    run_pipeline "Build Dictionary" "MARISA Trie compiled (${target_lang})" "${steps[@]}"
}

build_emoji() {
    local target_lang="${1:-${CLI_TARGET_LANG:-all}}"
    local -a steps=()
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -n "$missing_marisa" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi
    TARGET_LANG="$target_lang"
    steps+=("Compiling & installing emoji dictionary (${target_lang})::_step_build_emoji")
    run_pipeline "Build Emoji Dictionary" "Emoji dictionary compiled (${target_lang})" "${steps[@]}"
}

build_core() {
    local target_lang="${1:-${CLI_TARGET_LANG:-all}}"
    local -a steps=()
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -n "$missing_marisa" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi
    steps+=("Compiling libakshar.so::_step_build_core")
    if [[ "$target_lang" == "all" || "$target_lang" == "hi" ]]; then
        steps+=("Verifying MARISA Trie dictionary (hi)::_step_ensure_dict")
    fi
    local done_lbl="Native C++20 core deployed"
    [[ -n "$target_lang" && "$target_lang" != "all" ]] && done_lbl="Native C++20 core deployed (${target_lang})"
    run_pipeline "Build Core Engine" "$done_lbl" "${steps[@]}"
}

build_fcitx() {
    local target_lang="${1:-${CLI_TARGET_LANG:-all}}"
    local -a steps=()
    local missing_marisa missing_fcitx
    missing_marisa="$(_get_missing_marisa_packages)"
    missing_fcitx="$(_get_missing_fcitx5_packages)"
    if [[ -n "$missing_marisa" || -n "$missing_fcitx" ]]; then
        local pkg_list="${missing_marisa}${missing_marisa:+${missing_fcitx:+ }}${missing_fcitx}"
        authenticate_sudo "Password required to install system packages (${pkg_list}):" || return 1
        if [[ -n "$missing_marisa" ]]; then
            steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
        fi
        if [[ -n "$missing_fcitx" ]]; then
            steps+=("Installing Fcitx 5 packages ($DISTRO_SHORT)::_step_install_sys_fcitx5")
        fi
    fi
    steps+=(
        "Compiling native C++20 core::_step_build_core"
        "Compiling & deploying libakshar-fcitx5.so::_step_build_fcitx_plugin"
    )
    local done_lbl="Fcitx 5 plugin deployed"
    [[ -n "$target_lang" && "$target_lang" != "all" ]] && done_lbl="Fcitx 5 plugin deployed (${target_lang})"
    run_pipeline "Build Fcitx 5 Plugin" "$done_lbl" "${steps[@]}"
}

clean_build() {
    run_pipeline "Clean Repository" "Build artifacts cleaned" \
        "Removing objects, binaries & caches::_step_clean_repo"
}

run_diagnostics() {
    local target_lang="${1:-${CLI_TARGET_LANG:-all}}"
    run_pipeline "System Diagnostics" "System health audit complete" \
        "Checking runtime, binaries & daemon::_step_noop_audit" || return 1

    local issues=0
    ui_section "Diagnostic Report"
    ui_kv "Host distribution" "${C_CYAN}${DISTRO_DISPLAY}${C_RESET}"

    if python3 -c "import gi; gi.require_version('Gtk', '4.0'); gi.require_version('Adw', '1'); from gi.repository import Adw; assert hasattr(Adw, 'PreferencesDialog')" >/dev/null 2>&1; then
        ui_kv "GTK 4 / Adw (>= 1.5)" "${C_GREEN}● Pass${C_RESET}"
    else
        ui_kv "GTK 4 / Adw (>= 1.5)" "${C_RED}✖ Missing${C_RESET}  ${C_MUTED}(gtk4 / libadwaita >= 1.5 / python-gobject)${C_RESET}"
        issues=$((issues + 1))
    fi

    if command -v g++ >/dev/null 2>&1 && command -v make >/dev/null 2>&1 && command -v pkg-config >/dev/null 2>&1; then
        ui_kv "Build toolchain" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}(g++ / make / pkg-config)${C_RESET}"
        if pkg-config --exists libcurl sqlite3 marisa >/dev/null 2>&1; then
            ui_kv "Core dev headers" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}(libcurl / sqlite3 / marisa)${C_RESET}"
        else
            ui_kv "Core dev headers" "${C_YELLOW}◐ Missing${C_RESET}  ${C_MUTED}(install libcurl, sqlite3, marisa dev pkgs)${C_RESET}"
            issues=$((issues + 1))
        fi
    else
        ui_kv "Build toolchain" "${C_YELLOW}◐ Missing${C_RESET}  ${C_MUTED}(g++ / make / pkg-config)${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -f "$HOME/.local/lib/libakshar.so" ]]; then
        ui_kv "Core C++ library" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}(~/.local/lib/libakshar.so)${C_RESET}"
    else
        ui_kv "Core C++ library" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    local diag_dict_path=""
    if [[ -f "$DATA_DIR/akshar/dicts/hi.bin" ]] && _is_akshar5_bin "$DATA_DIR/akshar/dicts/hi.bin"; then
        diag_dict_path="$DATA_DIR/akshar/dicts/hi.bin"
    elif [[ -f "$DATA_DIR/akshar/hindi_dict.bin" ]] && _is_akshar5_bin "$DATA_DIR/akshar/hindi_dict.bin"; then
        diag_dict_path="$DATA_DIR/akshar/hindi_dict.bin"
    fi
    if [[ -n "$diag_dict_path" ]]; then
        local sz
        sz="$(_format_bytes "$(_get_path_bytes "$diag_dict_path")")"
        ui_kv "MARISA Trie dictionary" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}($sz)${C_RESET}"
    else
        ui_kv "MARISA Trie dictionary" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -f "$HOME/.local/bin/akshar-input-tools" && ! -L "$HOME/.local/bin/akshar-input-tools" && \
          -x "$HOME/.local/bin/akshar-input-tools" && -f "$GTK_APP_DIR/src/main.py" && \
          -f "$DATA_DIR/applications/akshar-input-tools.desktop" ]]; then
        ui_kv "GTK 4 launcher" "${C_GREEN}● Pass${C_RESET}"
    elif [[ -L "$HOME/.local/bin/akshar-input-tools" ]]; then
        ui_kv "GTK 4 launcher" "${C_YELLOW}◐ Symlink${C_RESET}  ${C_MUTED}(reinstall to deploy standalone app)${C_RESET}"
        issues=$((issues + 1))
    else
        ui_kv "GTK 4 launcher" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -z "$missing_marisa" ]]; then
        ui_kv "MARISA Trie library" "${C_GREEN}● Pass${C_RESET}"
    else
        ui_kv "MARISA Trie library" "${C_YELLOW}◐ Missing${C_RESET}  ${C_MUTED}($missing_marisa)${C_RESET}"
        issues=$((issues + 1))
    fi

    local missing_sys
    missing_sys="$(_get_missing_fcitx5_packages)"
    if [[ -z "$missing_sys" ]]; then
        ui_kv "Fcitx 5 system packages" "${C_GREEN}● Pass${C_RESET}"
    else
        ui_kv "Fcitx 5 system packages" "${C_YELLOW}◐ Missing${C_RESET}  ${C_MUTED}($missing_sys)${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" ]] && _has_any_akshar_im_conf; then
        local active_ime_langs
        active_ime_langs="$(_resolve_saved_langs fcitx)"
        ui_kv "Fcitx 5 Akshar plugin" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}($active_ime_langs)${C_RESET}"
    else
        ui_kv "Fcitx 5 Akshar plugin" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    local fcitx_pid=""
    fcitx_pid="$(pgrep -ox fcitx5 2>/dev/null || true)"
    if [[ -n "$fcitx_pid" ]]; then
        ui_kv "Fcitx 5 daemon" "${C_GREEN}● Active${C_RESET}  ${C_MUTED}(PID $fcitx_pid)${C_RESET}"
    else
        ui_kv "Fcitx 5 daemon" "${C_YELLOW}○ Inactive${C_RESET}"
    fi

    if [[ -n "$target_lang" && "$target_lang" != "all" ]]; then
        ui_section "Language Pillars (${target_lang})"
        show_language_status "$target_lang" 0 --inline
    fi

    printf '\n'
    if (( issues == 0 )); then
        printf '%s%s✓ All checks passed.%s\n' "$UI_PAD" "$C_GREEN$C_BOLD" "$C_RESET"
    else
        printf '%s%s! %d issue(s) found.%s Run Install to repair.\n' "$UI_PAD" "$C_YELLOW$C_BOLD" "$issues" "$C_RESET"
    fi
}

# ==============================================================================
# CACHED STATUS & ZERO-FLICKER BUFFERED MENU ENGINE
# ==============================================================================

_status_compact_summary() {
    local gtk_ok="$1" ime_ok="$2"
    local g_lbl="${C_MUTED}○ Not installed${C_RESET}"
    local i_lbl="${C_MUTED}○ Not installed${C_RESET}"
    (( gtk_ok == 1 )) && g_lbl="${C_GREEN}● Installed${C_RESET}"
    (( ime_ok == 1 )) && i_lbl="${C_GREEN}● Installed${C_RESET}"

    local sep="${C_MUTED} · ${C_RESET}"
    local l1 l2
    l1="${UI_PAD}${C_ACCENT}${C_BOLD}Distribution${C_RESET}      ${C_CYAN}${DISTRO_DISPLAY}${C_RESET}"
    l2="${UI_PAD}${C_ACCENT}${C_BOLD}Deployed Modules${C_RESET}  ${C_WHITE}GTK 4 App ${g_lbl}${sep}${C_WHITE}Fcitx 5 IME ${i_lbl}"
    CACHED_STATUS_BLOCK="${l1}${ESC_CLEAR_EOL}"$'\n'"${l2}${ESC_CLEAR_EOL}"$'\n'
}

refresh_status_cache() {
    _refresh_ui_padding

    local gtk_ok=0 fcitx_pkg_ok=0 ime_ok=0

    if [[ -f "$HOME/.local/bin/akshar-input-tools" && ! -L "$HOME/.local/bin/akshar-input-tools" && \
          -x "$HOME/.local/bin/akshar-input-tools" && -f "$GTK_APP_DIR/src/main.py" && \
          -f "$HOME/.local/lib/libakshar.so" && \
          -f "$DATA_DIR/applications/akshar-input-tools.desktop" ]]; then
        gtk_ok=1
    fi
    local missing_sys
    missing_sys="$(_get_missing_fcitx5_packages)"
    [[ -z "$missing_sys" ]] && fcitx_pkg_ok=1

    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" && \
          -f "$HOME/.local/lib/libakshar.so" && \
          -f "$DATA_DIR/fcitx5/addon/akshar.conf" ]] && _has_any_akshar_im_conf && \
       (( fcitx_pkg_ok == 1 )); then
        ime_ok=1
    fi

    if (( FORCE_FULL_STATUS == 0 && UI_COMPACT >= 1 )); then
        _status_compact_summary "$gtk_ok" "$ime_ok"
        return 0
    fi

    local g_lbl="${C_MUTED}○ Not installed${C_RESET}"
    local i_lbl="${C_MUTED}○ Not installed${C_RESET}"
    (( gtk_ok == 1 )) && g_lbl="${C_GREEN}● Installed${C_RESET}"
    (( ime_ok == 1 )) && i_lbl="${C_GREEN}● Installed${C_RESET}"

    CACHED_STATUS_BLOCK="${ESC_CLEAR_EOL}"$'\n'
    CACHED_STATUS_BLOCK+="${UI_PAD}${C_ACCENT}${C_BOLD}Distribution${C_RESET}      ${C_CYAN}${DISTRO_DISPLAY}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
    CACHED_STATUS_BLOCK+="${UI_PAD}${C_ACCENT}${C_BOLD}Deployed Modules${C_RESET}  ${C_WHITE}GTK 4 App: ${g_lbl}   ${C_WHITE}Fcitx 5 IME: ${i_lbl}${ESC_CLEAR_EOL}"$'\n'
}

select_option() {
    local title="$1"
    local is_main="$2"
    local selected="$3"
    shift 3
    local -a items=("$@")
    local total=${#items[@]}
    local i label desc shortcut key rest key_rc

    if (( selected < 0 || selected >= total )); then
        selected=0
    fi

    _refresh_ui_padding

    if [[ ! -t 0 || "$IS_TTY" -eq 0 ]]; then
        ui_section "$title"
        for i in "${!items[@]}"; do
            IFS='|' read -r label desc shortcut <<< "${items[$i]}"
            printf '%s  [%s] %-34s %s\n' "$UI_PAD" "$shortcut" "$label" "$desc"
        done
        printf '\n%s  Select: ' "$UI_PAD"
        read -r MENU_RESULT || MENU_RESULT="q"
        MENU_INDEX=-1
        for i in "${!items[@]}"; do
            IFS='|' read -r _label _desc shortcut <<< "${items[$i]}"
            if [[ "${MENU_RESULT,,}" == "${shortcut,,}" ]]; then
                MENU_INDEX="$i"
                break
            fi
        done
        return 0
    fi

    local -a labels=() descs=() shortcuts=()
    for i in "${!items[@]}"; do
        IFS='|' read -r label desc shortcut <<< "${items[$i]}"
        labels+=("$label")
        descs+=("$desc")
        shortcuts+=("$shortcut")
    done

    clear_screen
    printf '\033[?25l'
    [[ "$is_main" == "1" ]] && refresh_status_cache

    local frame="" line="" nav_tail=""
    local last_cols="$TERM_COLS" last_rows="$TERM_ROWS"
    local need_redraw=1
    UI_RESIZED=0

    while true; do
        if (( need_redraw == 1 )); then
            _refresh_ui_padding
            last_cols="$TERM_COLS"
            last_rows="$TERM_ROWS"

            if [[ "$is_main" == "1" ]]; then
                nav_tail="${C_WHITE}q${C_MUTED} Quit"
            else
                nav_tail="${C_WHITE}Esc${C_MUTED} Back   ${C_WHITE}q${C_MUTED} Quit"
            fi

            local body=""
            if (( UI_CONTENT_W < 54 )); then
                local hdr_s
                hdr_s="$(_truncate_str "◆ AKSHAR · v${INSTALLER_VERSION}" "$UI_CONTENT_W")"
                printf -v line '%s%s%s%s%s\n' "$UI_PAD" "$C_WHITE$C_BOLD" "$hdr_s" "$C_RESET" "$ESC_CLEAR_EOL"
            else
                printf -v line '%s%s◆ AKSHAR INPUT TOOLS%s   %sSetup & Maintenance · v%s%s%s\n' \
                    "$UI_PAD" "$C_WHITE$C_BOLD" "$C_RESET" "$C_MUTED" "$INSTALLER_VERSION" "$C_RESET" "$ESC_CLEAR_EOL"
            fi
            body+="$line"
            printf -v line '%s%s%s%s%s\n' "$UI_PAD" "$C_MUTED" "$UI_RULE_DRAW" "$C_RESET" "$ESC_CLEAR_EOL"
            body+="$line"

            if [[ "$is_main" == "1" ]]; then
                body+="$CACHED_STATUS_BLOCK"
            fi

            if (( UI_COMPACT < 2 )); then
                body+="${ESC_CLEAR_EOL}"$'\n'
            fi
            printf -v line '%s%s%s%s%s\n' "$UI_PAD" "$C_ACCENT$C_BOLD" "$title" "$C_RESET" "$ESC_CLEAR_EOL"
            body+="$line"

            local label_w=$(( UI_CONTENT_W - 8 ))
            (( label_w < 16 )) && label_w=16
            local trunc_lbl
            for i in "${!labels[@]}"; do
                trunc_lbl="$(_truncate_str "${labels[$i]}" "$label_w")"
                if (( i == selected )); then
                    printf -v line '%s%s ❯ %s%-2s%s  %-*.*s %s%s\n' \
                        "$UI_PAD" "$C_SEL_BG$C_ACCENT$C_BOLD" "$C_CYAN" "${shortcuts[$i]}" \
                        "$C_WHITE$C_BOLD" "$label_w" "$label_w" "$trunc_lbl" "$C_RESET" "$ESC_CLEAR_EOL"
                else
                    printf -v line '%s   %s%-2s%s  %-*.*s%s%s\n' \
                        "$UI_PAD" "$C_MUTED" "${shortcuts[$i]}" "$C_WHITE" "$label_w" "$label_w" "$trunc_lbl" "$C_RESET" "$ESC_CLEAR_EOL"
                fi
                body+="$line"
            done

            local desc_trunc
            if (( UI_COMPACT == 2 )); then
                desc_trunc="$(_truncate_str "${descs[$selected]}" "$(( UI_CONTENT_W > 8 ? UI_CONTENT_W - 7 : UI_CONTENT_W ))")"
                printf -v line '%s%sInfo:%s %s%s%s%s\n' "$UI_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$C_WHITE" "$desc_trunc" "$C_RESET" "$ESC_CLEAR_EOL"
                body+="$line"
            else
                desc_trunc="$(_truncate_str "${descs[$selected]}" "$(( UI_CONTENT_W > 4 ? UI_CONTENT_W - 2 : UI_CONTENT_W ))")"
                if (( UI_COMPACT == 0 )); then
                    body+="${ESC_CLEAR_EOL}"$'\n'
                fi
                printf -v line '%s%sDescription%s%s\n' "$UI_PAD" "$C_ACCENT$C_BOLD" "$C_RESET" "$ESC_CLEAR_EOL"
                body+="$line"
                printf -v line '%s  %s%s%s%s\n' "$UI_PAD" "$C_WHITE" "$desc_trunc" "$C_RESET" "$ESC_CLEAR_EOL"
                body+="$line"
            fi

            if (( UI_COMPACT == 0 )); then
                body+="${ESC_CLEAR_EOL}"$'\n'
            fi
            printf -v line '%s%s%s%s%s\n' "$UI_PAD" "$C_MUTED" "$UI_RULE_DRAW" "$C_RESET" "$ESC_CLEAR_EOL"
            body+="$line"

            if (( UI_CONTENT_W < 58 )); then
                printf -v line '%s%s↑/↓%s Move  %s↵%s Select  %s%s%s\n%s' \
                    "$UI_PAD" "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED" \
                    "$nav_tail" "$C_RESET" "$ESC_CLEAR_EOL" "$ESC_CLEAR_EOS"
            else
                printf -v line '%s%s↑/↓%s Move   %sEnter%s Select   %sKey%s Shortcut   %s%s%s\n%s' \
                    "$UI_PAD" "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED" \
                    "$nav_tail" "$C_RESET" "$ESC_CLEAR_EOL" "$ESC_CLEAR_EOS"
            fi
            body+="$line"

            local tmp_nl="${body//$'\n'/}"
            local content_lines=$(( ${#body} - ${#tmp_nl} ))
            local top_pad=0
            if (( TERM_ROWS > content_lines + 1 )); then
                top_pad=$(( (TERM_ROWS - content_lines) / 2 ))
                (( UI_COMPACT >= 1 && top_pad > 2 )) && top_pad=2
            fi

            frame="${ESC_HOME}"
            local t
            for (( t = 0; t < top_pad; t++ )); do
                frame+="${ESC_CLEAR_EOL}"$'\n'
            done
            frame+="$body"

            printf '%s' "$frame"
            need_redraw=0
        fi

        key=""
        rest=""
        key_rc=0
        IFS= read -rsn1 -t 0.25 key || key_rc=$?
        if (( key_rc != 0 )); then
            if (( key_rc == 1 && UI_RESIZED == 0 )); then
                printf '\033[?25h'
                MENU_RESULT="q"
                MENU_INDEX="$selected"
                return 0
            fi
            _refresh_ui_padding
            if (( TERM_COLS != last_cols || TERM_ROWS != last_rows || UI_RESIZED == 1 )); then
                UI_RESIZED=0
                [[ "$is_main" == "1" ]] && refresh_status_cache
                clear_screen
                need_redraw=1
            fi
            continue
        fi

        need_redraw=1
        if [[ "$key" == $'\x1b' ]]; then
            read -rsn2 -t 0.02 rest || true
            if [[ -z "$rest" ]]; then
                printf '\033[?25h'
                MENU_RESULT="b"
                MENU_INDEX="$selected"
                return 0
            fi
            key+="$rest"
        fi

        case "$key" in
            $'\x1b[A'|k|K) selected=$(( selected > 0 ? selected - 1 : total - 1 )) ;;
            $'\x1b[B'|j|J) selected=$(( selected < total - 1 ? selected + 1 : 0 )) ;;
            q|Q)
                MENU_RESULT="q"
                MENU_INDEX="$selected"
                printf '\033[?25h'
                return 0
                ;;
            '')
                MENU_RESULT="${shortcuts[$selected]}"
                MENU_INDEX="$selected"
                printf '\033[?25h'
                return 0
                ;;
            *)
                for i in "${!shortcuts[@]}"; do
                    if [[ "${key,,}" == "${shortcuts[$i],,}" ]]; then
                        MENU_RESULT="${shortcuts[$i]}"
                        MENU_INDEX="$i"
                        printf '\033[?25h'
                        return 0
                    fi
                done
                ;;
        esac
    done
}

# ==============================================================================
# INTERACTIVE MENUS (EVERY ACTION RETURNS TO MAIN MENU; 'q' CLOSES TERMINAL)
# ==============================================================================

menu_install() {
    select_option "Install" 0 0 \
        "GTK 4 Desktop Application|Build C++20 core, verify Trie dictionary, and deploy GTK 4 app.|1" \
        "Fcitx 5 Input Method|Install missing Fcitx 5 pkgs, build plugin, themes, and daemon.|2" \
        "Complete Akshar Suite|Install both GTK 4 desktop app and Fcitx 5 IME together.|3" \
        "Back|Return to the main menu.|b"

    case "$MENU_RESULT" in
        1) install_gtk || true; pause_any_key; refresh_status_cache ;;
        2) install_fcitx || true; pause_any_key; refresh_status_cache ;;
        3) install_all || true; pause_any_key; refresh_status_cache ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

menu_uninstall() {
    select_option "Uninstall" 0 0 \
        "GTK 4 Desktop Application|Remove launcher, desktop entry, icon, and optional user cache.|1" \
        "Fcitx 5 Input Method|Stop daemon, remove IME plugin, configs, themes, and optional pkgs.|2" \
        "Complete System Cleanup|Remove GTK 4 app, Fcitx 5 IME, configs, build files, and pkgs.|3" \
        "Back|Return to the main menu.|b"

    case "$MENU_RESULT" in
        1) uninstall_gtk || true; pause_any_key; refresh_status_cache ;;
        2) uninstall_fcitx || true; pause_any_key; refresh_status_cache ;;
        3) uninstall_all || true; pause_any_key; refresh_status_cache ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

menu_maintenance() {
    select_option "Maintenance" 0 0 \
        "Clear Transliteration Cache|Delete local SQLite cache and temporary Akshar runtime files.|1" \
        "Sync Accent Colour Theme|Apply current desktop accent colour to Fcitx 5 themes.|2" \
        "Restart Fcitx 5 Daemon|Stop and relaunch the Fcitx 5 background input service.|3" \
        "Run System Diagnostics|Verify GTK 4 runtime, core library, Trie dict, and Fcitx 5.|4" \
        "View Deployed Files|Inspect installed file paths, sizes, and component status.|5" \
        "Back|Return to the main menu.|b"

    case "$MENU_RESULT" in
        1)
            if select_installed_language "Clear Cache — Select Language" 1 "all"; then
                clear_cache "$SELECTED_LANG_CODE" || true
                pause_any_key
                refresh_status_cache
            fi
            ;;
        2) sync_accent_color || true; pause_any_key; refresh_status_cache ;;
        3) restart_fcitx || true; pause_any_key; refresh_status_cache ;;
        4)
            if select_installed_language "Diagnostics — Select Language" 1 "all"; then
                run_diagnostics "$SELECTED_LANG_CODE" || true
                pause_any_key
                refresh_status_cache
            fi
            ;;
        5)
            if select_installed_language "View Deployed Files — Select Language" 1 "deployed"; then
                if [[ "$SELECTED_LANG_CODE" == "all" ]]; then
                    ui_header "Deployed Files (All Languages)"
                    show_all_deployments
                else
                    ui_header "Deployed Files (${SELECTED_LANG_CODE^^})"
                    show_language_deployments "$SELECTED_LANG_CODE"
                fi
                pause_any_key
            fi
            ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

menu_source() {
    select_option "Source Build" 0 0 \
        "Compile Trie Dictionary|Rebuild MARISA Trie dictionary for an installed language.|1" \
        "Compile Emoji Dictionary|Rebuild AKSHAR5 emoji dictionary (installed or all 24).|2" \
        "Build Native C++20 Core|Compile libakshar.so and install it to ~/.local/lib.|3" \
        "Build Fcitx 5 Plugin|Compile core and libakshar-fcitx5.so into ~/.local/lib/fcitx5.|4" \
        "Clean Build Artifacts|Remove compiled objects, binaries, __pycache__, and temp logs.|5" \
        "Back|Return to the main menu.|b"

    case "$MENU_RESULT" in
        1)
            local _rc=0
            select_installed_language "Build Dictionary — Select Language" 0 "dict" || _rc=$?
            if (( _rc == 0 )); then
                build_dict "$SELECTED_LANG_CODE" || true
                pause_any_key
                refresh_status_cache
            elif (( _rc == 2 )); then
                pause_any_key
            fi
            ;;
        2)
            if select_installed_language "Build Emoji Dictionary — Select Language" 1 "emoji"; then
                build_emoji "$SELECTED_LANG_CODE" || true
                pause_any_key
                refresh_status_cache
            fi
            ;;
        3)
            build_core "all" || true
            pause_any_key
            refresh_status_cache
            ;;
        4)
            build_fcitx "all" || true
            pause_any_key
            refresh_status_cache
            ;;
        5) clean_build || true; pause_any_key; refresh_status_cache ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

show_language_status() {
    local filter_code="${1:-}"
    local interactive="${2:-0}"
    local inline_mode="${3:-}"

    local raw_tsv gtk_csv="" fcitx_csv=""
    if [[ -f "$CONFIG_DIR/config.json" ]]; then
        gtk_csv="$(_resolve_saved_langs gtk)"
    fi
    if [[ -f "$CONFIG_DIR/ime.conf" ]] || _has_any_akshar_im_conf; then
        fcitx_csv="$(_resolve_saved_langs fcitx)"
    fi
    raw_tsv="$(_query_languages_tsv)"

    if [[ -z "$raw_tsv" ]]; then
        printf '%s%s! Unable to read language status.%s\n' "$UI_PAD" "$C_YELLOW" "$C_RESET"
        return 1
    fi

    local -a codes=() names=() readiness=()
    local -a p_cache=() p_dict=() p_rules=() p_google=() p_ai=() p_features=()
    local c sh nm rd cs csym clbl cdet ds dsym dlbl ddet rs rsym rlbl rdet gs gsym glbl gdet as asym albl adet fs fsym flbl fdet
    if [[ -n "$filter_code" ]]; then
        filter_code="$(_normalize_lang_code "$filter_code")"
    fi
    while IFS=$'\x1e' read -r c sh nm rd \
        cs csym clbl cdet \
        ds dsym dlbl ddet \
        rs rsym rlbl rdet \
        gs gsym glbl gdet \
        as asym albl adet \
        fs fsym flbl fdet; do
        [[ -n "$c" ]] || continue
        if [[ -n "$filter_code" && "$c" != "$filter_code" ]]; then
            continue
        fi
        codes+=("$c"); names+=("$nm"); readiness+=("$rd")
        p_cache+=("${cs}"$'\x1f'"${csym}"$'\x1f'"${clbl}"$'\x1f'"${cdet}")
        p_dict+=("${ds}"$'\x1f'"${dsym}"$'\x1f'"${dlbl}"$'\x1f'"${ddet}")
        p_rules+=("${rs}"$'\x1f'"${rsym}"$'\x1f'"${rlbl}"$'\x1f'"${rdet}")
        p_google+=("${gs}"$'\x1f'"${gsym}"$'\x1f'"${glbl}"$'\x1f'"${gdet}")
        p_ai+=("${as}"$'\x1f'"${asym}"$'\x1f'"${albl}"$'\x1f'"${adet}")
        p_features+=("${fs}"$'\x1f'"${fsym}"$'\x1f'"${flbl}"$'\x1f'"${fdet}")
    done <<< "$raw_tsv"

    local total=${#codes[@]}
    if (( total == 0 )); then
        printf '%s%s! Unknown language code: %s%s\n' "$UI_PAD" "$C_YELLOW" "$filter_code" "$C_RESET"
        return 1
    fi

    _lang_in_csv() {
        local needle="$1" csv="$2"
        [[ ",${csv}," == *",${needle},"* ]]
    }

    _print_pillar_detail() {
        local idx="$1"
        local code="${codes[$idx]}"
        local gtk_yn="No" ime_yn="No"
        local gtk_col="$C_MUTED" ime_col="$C_MUTED"
        if _lang_in_csv "$code" "$gtk_csv"; then gtk_yn="Yes"; gtk_col="$C_GREEN"; fi
        if _lang_in_csv "$code" "$fcitx_csv"; then ime_yn="Yes"; ime_col="$C_GREEN"; fi

        printf '%s  %s%s%s  %s(%s readiness)%s\n' "$UI_PAD" "$C_ACCENT$C_BOLD" "${names[$idx]}" "$C_RESET" "$C_MUTED" "${readiness[$idx]}" "$C_RESET"
        local -a p_labels=("Recents Cache" "Dictionary" "Syllable Rules" "Google API" "AI Model" "Features")
        local -a p_vals=("${p_cache[$idx]}" "${p_dict[$idx]}" "${p_rules[$idx]}" "${p_google[$idx]}" "${p_ai[$idx]}" "${p_features[$idx]}")
        local p_idx st sym lbl det pcol plbl_pad slbl_pad
        for (( p_idx = 0; p_idx < 6; p_idx++ )); do
            IFS=$'\x1f' read -r st sym lbl det <<< "${p_vals[$p_idx]}"
            pcol="$C_MUTED"
            [[ "$st" == "yes" ]] && pcol="$C_GREEN"
            printf -v plbl_pad '%-15s' "${p_labels[$p_idx]}"
            printf -v slbl_pad '%-5s' "$lbl"
            printf '%s  %s%s%s %s%s%s %s%s%s %s%s%s\n' \
                "$UI_PAD" "$pcol" "$sym" "$C_RESET" \
                "$C_WHITE" "$plbl_pad" "$C_RESET" \
                "$pcol" "$slbl_pad" "$C_RESET" \
                "$C_MUTED" "$det" "$C_RESET"
        done
        printf '%s  %sEnabled:%s GTK 4 App: %s%s%s  ·  Fcitx 5 IME: %s%s%s\n' \
            "$UI_PAD" "$C_MUTED" "$C_RESET" "$gtk_col" "$gtk_yn" "$C_RESET" "$ime_col" "$ime_yn" "$C_RESET"
    }

    if (( interactive == 1 )) && [[ -t 0 && "$IS_TTY" -eq 1 && -z "$filter_code" ]]; then
        local cursor=0 scroll_top=0 key="" rest="" i=0 status_msg=""

        _toggle_lang_module() {
            local mod="$1"
            local code="${codes[$cursor]}"
            local lang_label="${names[$cursor]%% (*}"
            local cur_csv other_csv mod_label
            if [[ "$mod" == "gtk" ]]; then
                cur_csv="$gtk_csv"; other_csv="$fcitx_csv"; mod_label="GTK 4 App"
            else
                cur_csv="$fcitx_csv"; other_csv="$gtk_csv"; mod_label="Fcitx 5 IME"
            fi

            local -a cur_arr=() new_arr=()
            IFS=',' read -ra cur_arr <<< "$cur_csv"
            local item present=0
            for item in "${cur_arr[@]}"; do
                item="${item// /}"
                [[ -z "$item" ]] && continue
                if [[ "$item" == "$code" ]]; then
                    present=1
                else
                    new_arr+=("$item")
                fi
            done

            if (( present == 1 )); then
                if (( ${#new_arr[@]} == 0 )); then
                    status_msg="! At least one language must remain enabled in ${mod_label}."
                    return 0
                fi
                local new_csv
                new_csv="$(IFS=','; echo "${new_arr[*]}")"

                local do_delete=0
                local asset_names=""
                local other_uses=0
                _lang_in_csv "$code" "$other_csv" && other_uses=1
                if (( other_uses == 0 )); then
                    local keep_en_fb=0
                    if [[ "$code" == "en" ]] && [[ -n "${new_csv}" || -n "${other_csv}" ]]; then
                        local _c _combined="${new_csv},${other_csv}"
                        local -a _arr=()
                        IFS=',' read -ra _arr <<< "$_combined"
                        for _c in "${_arr[@]}"; do
                            _c="${_c// /}"
                            if [[ -n "$_c" && "$_c" != "en" ]]; then
                                keep_en_fb=1
                                break
                            fi
                        done
                    fi
                    asset_names="$(python3 "$SRC_DIR/lang_manager.py" list-assets "$code" 2>/dev/null | python3 -c '
import json, os, sys
keep_en = (sys.argv[1] == "1")
try:
    d = json.load(sys.stdin)
    names = [os.path.basename(p) for p in d.get("paths", [])]
    if keep_en:
        names = [n for n in names if n != "emoji_en.bin"]
    print(", ".join(names))
except Exception:
    pass
' "$keep_en_fb" 2>/dev/null || true)"
                    if [[ -n "$asset_names" ]]; then
                        printf '\033[?25h\n%s%sNeither GTK 4 App nor Fcitx 5 IME uses %s now.%s\n' \
                            "$UI_PAD" "$C_YELLOW" "$lang_label" "$C_RESET"
                        printf '%sDelete shared file(s) (%s)? [y/N]: ' "$UI_PAD" "$asset_names"
                        local ans=""
                        read -r ans || true
                        if [[ "$ans" == "y" || "$ans" == "Y" ]]; then
                            do_delete=1
                        fi
                        printf '\033[?25l'
                    fi
                fi

                if [[ "$mod" == "gtk" ]]; then
                    gtk_csv="$(python3 "$SRC_DIR/lang_manager.py" set-gtk "$new_csv" 2>/dev/null || echo "$new_csv")"
                else
                    fcitx_csv="$(python3 "$SRC_DIR/lang_manager.py" set-fcitx "$new_csv" 2>/dev/null || echo "$new_csv")"
                    python3 "$SRC_DIR/lang_manager.py" apply-fcitx --langs "$fcitx_csv" >/dev/null 2>&1 || true
                fi

                if (( do_delete == 1 )); then
                    local del_names=""
                    del_names="$(python3 "$SRC_DIR/lang_manager.py" delete-assets-if-unused "$code" --gtk "$gtk_csv" --fcitx "$fcitx_csv" 2>/dev/null | python3 -c '
import json, os, sys
try:
    d = json.load(sys.stdin)
    print(", ".join(os.path.basename(p) for p in d.get("deleted", [])))
except Exception:
    pass
' 2>/dev/null || true)"
                    if [[ -n "$del_names" ]]; then
                        status_msg="✓ Removed ${lang_label} from ${mod_label} & deleted ${del_names}"
                    else
                        status_msg="✓ Removed ${lang_label} from ${mod_label} (shared fallback files kept)"
                    fi
                elif (( other_uses == 1 )); then
                    local other_lbl="Fcitx 5 IME"
                    [[ "$mod" == "fcitx" ]] && other_lbl="GTK 4 App"
                    status_msg="✓ Removed ${lang_label} from ${mod_label} (shared files kept — still used by ${other_lbl})"
                else
                    status_msg="✓ Removed ${lang_label} from ${mod_label}"
                fi
            else
                new_arr+=("$code")
                local new_csv
                new_csv="$(IFS=','; echo "${new_arr[*]}")"
                if [[ "$mod" == "gtk" ]]; then
                    gtk_csv="$(python3 "$SRC_DIR/lang_manager.py" set-gtk "$new_csv" 2>/dev/null || echo "$new_csv")"
                else
                    fcitx_csv="$(python3 "$SRC_DIR/lang_manager.py" set-fcitx "$new_csv" 2>/dev/null || echo "$new_csv")"
                    python3 "$SRC_DIR/lang_manager.py" apply-fcitx --langs "$fcitx_csv" >/dev/null 2>&1 || true
                fi

                local -a asset_notes=()
                local dict_dst="$DATA_DIR/akshar/dicts/${code}.bin"
                local emoji_dst="$DATA_DIR/akshar/emoji/emoji_${code}.bin"
                local dict_buildable=0
                if _has_dict_dataset "$code" && [[ "$code" == "hi" ]]; then
                    dict_buildable=1
                fi
                if [[ "$code" != "en" ]]; then
                    if ! _is_akshar5_bin "$dict_dst"; then
                        if (( dict_buildable == 1 )); then
                            mkdir -p "$DATA_DIR/akshar/dicts"
                            if [[ ! -f "$BUILD_DIR/data/dicts/${code}.bin" ]] || ! _is_akshar5_bin "$BUILD_DIR/data/dicts/${code}.bin"; then
                                if python3 "$SCRIPT_DIR/tools/build_dictionary.py" --lang "$code" >/dev/null 2>&1; then
                                    install -m 644 "$BUILD_DIR/data/dicts/${code}.bin" "$dict_dst"
                                    asset_notes+=("dict built")
                                else
                                    asset_notes+=("dict build failed — run Source Build")
                                fi
                            else
                                install -m 644 "$BUILD_DIR/data/dicts/${code}.bin" "$dict_dst"
                                asset_notes+=("dict deployed")
                            fi
                        else
                            asset_notes+=("no local word dict yet")
                        fi
                    fi
                fi
                if ! _is_akshar5_bin "$emoji_dst" && [[ -f "$SCRIPT_DIR/data/emoji/raw/${code}/emoji.tsv" ]]; then
                    mkdir -p "$DATA_DIR/akshar/emoji"
                    local em_src="$BUILD_DIR/data/emoji/emoji_${code}.bin"
                    if ! _is_akshar5_bin "$em_src"; then
                        if python3 "$SCRIPT_DIR/tools/build_emoji_dict.py" --lang "$code" >/dev/null 2>&1; then
                            install -m 644 "$em_src" "$emoji_dst"
                            asset_notes+=("emoji built")
                        else
                            asset_notes+=("emoji build failed — run Source Build")
                        fi
                    else
                        install -m 644 "$em_src" "$emoji_dst"
                        asset_notes+=("emoji deployed")
                    fi
                fi
                if (( ${#asset_notes[@]} > 0 )); then
                    local note_str
                    note_str="$(IFS='; '; echo "${asset_notes[*]}")"
                    status_msg="✓ Enabled ${lang_label} in ${mod_label} (${note_str})"
                else
                    status_msg="✓ Enabled ${lang_label} in ${mod_label}"
                fi
            fi
        }

        printf '\033[?25l'
        while true; do
            _refresh_ui_padding
            local max_visible=$(( TERM_ROWS - 15 ))
            (( max_visible < 5 )) && max_visible=5
            (( max_visible > total )) && max_visible=$total
            if (( cursor < scroll_top )); then
                scroll_top=$cursor
            elif (( cursor >= scroll_top + max_visible )); then
                scroll_top=$(( cursor - max_visible + 1 ))
            fi
            local end_idx=$(( scroll_top + max_visible ))
            (( end_idx > total )) && end_idx=$total

            local buf=""
            buf+="${ESC_HOME}"
            buf+="${UI_PAD}${C_WHITE}${C_BOLD}◆ AKSHAR INPUT TOOLS${C_RESET}   ${C_MUTED}Language Manager · v${INSTALLER_VERSION}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            buf+="${UI_PAD}${C_MUTED}${UI_RULE_DRAW}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            buf+="${UI_PAD}${C_MUTED}↑/↓ Move  ·  g Toggle GTK  ·  i Toggle IME  ·  Esc / b Back  ·  q Quit${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            if (( scroll_top > 0 )); then
                buf+="${UI_PAD}${C_MUTED}  ↑ ${scroll_top} more above${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            else
                buf+="${ESC_CLEAR_EOL}"$'\n'
            fi

            for (( i = scroll_top; i < end_idx; i++ )); do
                local code="${codes[$i]}"
                local badges=""
                _lang_in_csv "$code" "$gtk_csv" && badges+=" [GTK]"
                _lang_in_csv "$code" "$fcitx_csv" && badges+=" [IME]"
                local row_prefix="  " row_style=""
                if (( i == cursor )); then
                    row_prefix="▸ "
                    row_style="${C_SEL_BG}${C_WHITE}${C_BOLD}"
                fi
                local nm_pad="" rd_pad=""
                local disp_name="${names[$i]%% (*} (${code})"
                printf -v nm_pad '%-24s' "$(_truncate_str "$disp_name" 24)"
                printf -v rd_pad '%4s' "${readiness[$i]}"
                buf+="${UI_PAD}${row_style}${row_prefix}${nm_pad} ${C_CYAN}${rd_pad}${C_RESET}${row_style}${C_GREEN}${badges}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            done
            if (( end_idx < total )); then
                buf+="${UI_PAD}${C_MUTED}  ↓ $(( total - end_idx )) more below${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            fi

            buf+="${UI_PAD}${C_MUTED}${UI_RULE_DRAW}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            local detail_block
            detail_block="$(_print_pillar_detail "$cursor")"
            local dl
            while IFS= read -r dl; do
                buf+="${dl}${ESC_CLEAR_EOL}"$'\n'
            done <<< "$detail_block"
            if [[ -n "$status_msg" ]]; then
                local scol="$C_GREEN"
                [[ "$status_msg" == !* ]] && scol="$C_YELLOW"
                buf+="${UI_PAD}  ${scol}${status_msg}${C_RESET}${ESC_CLEAR_EOL}"$'\n'
            else
                buf+="${ESC_CLEAR_EOL}"$'\n'
            fi
            buf+="${ESC_CLEAR_EOS}"
            printf '%s' "$buf"

            IFS= read -rsn1 key || break
            if [[ "$key" == $'\x1b' ]]; then
                read -rsn2 -t 0.02 rest || true
                if [[ -z "$rest" ]]; then
                    printf '\033[?25h'
                    return 0
                fi
                key+="$rest"
            fi
            case "$key" in
                $'\x1b[A'|k|K) cursor=$(( cursor > 0 ? cursor - 1 : total - 1 )) ;;
                $'\x1b[B'|j|J) cursor=$(( cursor < total - 1 ? cursor + 1 : 0 )) ;;
                g|G) _toggle_lang_module gtk ;;
                i|I) _toggle_lang_module fcitx ;;
                b|B) printf '\033[?25h'; return 0 ;;
                q|Q) printf '\033[?25h'; quit_and_close_terminal ;;
            esac
        done
        printf '\033[?25h'
        return 0
    fi

    if [[ "$inline_mode" != "--inline" ]]; then
        ui_header "Language Manager"
        printf '%s  %sGTK 4 App enabled:%s %s  ·  %sFcitx 5 IME enabled:%s %s\n\n' \
            "$UI_PAD" "$C_MUTED" "$C_RESET" "$gtk_csv" "$C_MUTED" "$C_RESET" "$fcitx_csv"
    fi

    if [[ -n "$filter_code" ]]; then
        _print_pillar_detail 0
        return 0
    fi

    printf '%s  %-22s %-5s %-6s %-5s %-6s %-5s %-4s %-5s %-4s %-4s\n' \
        "$UI_PAD" "Language" "Ready" "Cache" "Dict" "Rules" "API" "AI" "Feat" "GTK" "IME"
    ui_rule
    local i=0 st sym clbl dlbl rlbl glbl albl flbl det gtk_yn ime_yn disp_name
    for (( i = 0; i < total; i++ )); do
        IFS=$'\x1f' read -r st sym clbl det <<< "${p_cache[$i]}"
        IFS=$'\x1f' read -r st sym dlbl det <<< "${p_dict[$i]}"
        IFS=$'\x1f' read -r st sym rlbl det <<< "${p_rules[$i]}"
        IFS=$'\x1f' read -r st sym glbl det <<< "${p_google[$i]}"
        IFS=$'\x1f' read -r st sym albl det <<< "${p_ai[$i]}"
        IFS=$'\x1f' read -r st sym flbl det <<< "${p_features[$i]}"
        gtk_yn="No"; _lang_in_csv "${codes[$i]}" "$gtk_csv" && gtk_yn="Yes"
        ime_yn="No"; _lang_in_csv "${codes[$i]}" "$fcitx_csv" && ime_yn="Yes"
        disp_name="${names[$i]%% (*} (${codes[$i]})"
        printf '%s  %-22s %-5s %-6s %-5s %-6s %-5s %-4s %-5s %-4s %-4s\n' \
            "$UI_PAD" "$(_truncate_str "$disp_name" 22)" "${readiness[$i]}" "$clbl" "$dlbl" "$rlbl" "$glbl" "$albl" "$flbl" "$gtk_yn" "$ime_yn"
    done
}

menu_language_status() {
    show_language_status "" 1
}

main_menu() {
    refresh_status_cache
    local idx=0
    while true; do
        select_option "Actions" 1 "$idx" \
            "Install|Install GTK 4 desktop app, Fcitx 5 IME, or full suite.|1" \
            "Uninstall|Remove GTK 4 app, Fcitx 5 IME, or perform full cleanup.|2" \
            "Maintenance|Clear cache, sync accent, restart daemon, or run health check.|3" \
            "Source Build|Compile Trie/emoji dictionaries, C++20 core, or Fcitx 5 plugin.|4" \
            "Language Manager|Manage supported languages (GTK/IME), readiness % & 6-pillar status.|5" \
            "Refresh Status|Re-scan installed components, packages, and Fcitx 5 daemon.|s" \
            "Quit|Close Akshar Input Tools setup and exit terminal.|q"
        idx="$MENU_INDEX"

        case "$MENU_RESULT" in
            1) menu_install ;;
            2) menu_uninstall ;;
            3) menu_maintenance ;;
            4) menu_source ;;
            5) menu_language_status ;;
            s|S) refresh_status_cache ;;
            b|B) continue ;;
            q|Q) quit_and_close_terminal ;;
        esac
    done
}

# ==============================================================================
# HELP, ROOT GUARD & CLI ENTRYPOINT
# ==============================================================================

show_help() {
    cat <<EOF
Akshar Input Tools — Setup Utility v${INSTALLER_VERSION}

Usage:
  ./setup.sh [OPTIONS] [ACTION]

Actions:
  --install-all              Install GTK 4 app and Fcitx 5 IME
  --install-gtk              Install only the GTK 4 desktop app
  --install-fcitx            Install only the Fcitx 5 input method
  --uninstall-all            Remove the complete Akshar suite
  --uninstall-gtk            Remove the GTK 4 desktop app
  --uninstall-fcitx          Remove the Fcitx 5 integration
  --uninstall-system-fcitx   Remove Fcitx 5 system packages
  --status                   Show live component status
  --lang-status [code]       Show readiness % and Yes/No 6-pillar status for all or one language
  --diagnostics              Run system health checks
  --clear-cache              Clear transliteration cache
  --sync-accent              Sync desktop accent colour to Fcitx 5 themes
  --restart-fcitx            Restart Fcitx 5 daemon
  --view-deployed, --table   Show deployed files report
  --view-uninstalled         Show uninstallation paths report
  --build-dict               Compile MARISA Trie dictionary (--lang code|all)
  --build-emoji              Compile AKSHAR5 emoji dictionary (--lang code|all)
  --build-core               Build native C++20 core engine
  --build-fcitx              Build Fcitx 5 IME plugin
  --clean                    Remove repository build artifacts

Modifiers:
  -y, --yes                  Non-interactive mode (use in-script defaults)
  --summary / --no-summary           Show or hide post-run file tables
  --clean-build / --no-clean-build   Clean build artifacts after install (default: on)
  --hide-fcitx-config                Hide Fcitx 5 Configuration in app menu (default: on)
  --no-hide-fcitx-config             Keep Fcitx 5 Configuration visible in app menu
  --with-sys-pkgs                    Enable system package install & removal
  --no-sys-pkgs                      Skip system package install & removal
  --purge-data                       Purge app cache & config on uninstall
  --gtk-langs <csv>                  Languages for GTK 4 app (e.g. hi,mr,ur)
  --fcitx-langs <csv>                Languages for Fcitx 5 IME (e.g. hi,bn)
  --lang <code>                      Target installed language for build/maintenance actions

General:
  -h, --help                 Display this help
  --version                  Display installer version
EOF
}

guard_root() {
    if [[ "$(id -u)" -eq 0 && -n "${SUDO_USER:-}" ]]; then
        ui_header "Privilege Check"
        ui_section "Root Execution Warning"
        printf '%s  %sRun as your regular user (%s) without sudo:%s ./setup.sh\n' \
            "$UI_PAD" "$C_YELLOW" "$SUDO_USER" "$C_RESET"
        printf '%s  %sSudo is requested automatically only when system packages are modified.%s\n\n' \
            "$UI_PAD" "$C_MUTED" "$C_RESET"
        if [[ -t 0 && "$NON_INTERACTIVE" -eq 0 ]]; then
            local ans="no"
            prompt_yes_no_var ans "Continue as root anyway" "no"
            [[ "$ans" == "yes" ]] || exit 1
        else
            exit 1
        fi
    fi
}

main() {
    local action=""
    while (( $# > 0 )); do
        case "$1" in
            -h|--help)               show_help; exit 0 ;;
            --version)               printf 'Akshar Input Tools setup v%s\n' "$INSTALLER_VERSION"; exit 0 ;;
            -y|--yes)                NON_INTERACTIVE=1 ;;
            --summary)               CLI_SUMMARY="yes" ;;
            --no-summary)            CLI_SUMMARY="no" ;;
            --clean-build)           CLI_CLEAN_BUILD="yes" ;;
            --no-clean-build)        CLI_CLEAN_BUILD="no" ;;
            --hide-fcitx-config)     CLI_HIDE_FCITX_CONFIG="yes" ;;
            --no-hide-fcitx-config)  CLI_HIDE_FCITX_CONFIG="no" ;;
            --with-sys-pkgs)         CLI_INSTALL_SYS_PKGS="yes"; CLI_REMOVE_SYS_PKGS="yes" ;;
            --no-sys-pkgs)           CLI_INSTALL_SYS_PKGS="no"; CLI_REMOVE_SYS_PKGS="no" ;;
            --purge-data)            CLI_PURGE_DATA="yes" ;;
            --gtk-langs)
                if (( $# < 2 )); then
                    printf 'Option --gtk-langs requires a comma-separated value (e.g. hi,mr,ur)\n' >&2
                    exit 1
                fi
                CLI_GTK_LANGS="$2"
                shift
                ;;
            --gtk-langs=*)           CLI_GTK_LANGS="${1#--gtk-langs=}" ;;
            --fcitx-langs)
                if (( $# < 2 )); then
                    printf 'Option --fcitx-langs requires a comma-separated value (e.g. hi,bn)\n' >&2
                    exit 1
                fi
                CLI_FCITX_LANGS="$2"
                shift
                ;;
            --fcitx-langs=*)         CLI_FCITX_LANGS="${1#--fcitx-langs=}" ;;
            --lang)
                if (( $# < 2 )); then
                    printf 'Option --lang requires a language code (e.g. hi, mr, all)\n' >&2
                    exit 1
                fi
                CLI_TARGET_LANG="$2"
                shift
                ;;
            --lang=*)                CLI_TARGET_LANG="${1#--lang=}" ;;
            --lang-status)
                action="--lang-status"
                if (( $# >= 2 )) && [[ "$2" != -* ]]; then
                    CLI_LANG_STATUS_CODE="$2"
                    shift
                fi
                ;;
            --lang-status=*)
                action="--lang-status"
                CLI_LANG_STATUS_CODE="${1#--lang-status=}"
                ;;
            --status|--install-all|--install-gtk|--install-fcitx|\
            --uninstall-all|--uninstall-gtk|--uninstall-fcitx|--uninstall-system-fcitx|\
            --clear-cache|--sync-accent|--build-dict|--build-emoji|--build-core|--build-fcitx|\
            --clean|--restart-fcitx|--diagnostics|--view-deployed|--table|\
            --view-uninstalled)
                action="$1"
                ;;
            *)
                printf 'Unknown option: %s\n\n' "$1" >&2
                show_help >&2
                exit 1
                ;;
        esac
        shift
    done

    guard_root
    apply_cli_preferences

    if [[ -z "$action" ]]; then
        main_menu
        exit 0
    fi

    case "$action" in
        --status)                 FORCE_FULL_STATUS=1; ui_header "System Status"; refresh_status_cache; printf '%s\n' "$CACHED_STATUS_BLOCK" ;;
        --lang-status)            show_language_status "${CLI_LANG_STATUS_CODE:-}" 0 ;;
        --install-all)            install_all ;;
        --install-gtk)            install_gtk ;;
        --install-fcitx)          install_fcitx ;;
        --uninstall-all)          uninstall_all ;;
        --uninstall-gtk)          uninstall_gtk ;;
        --uninstall-fcitx)        uninstall_fcitx ;;
        --uninstall-system-fcitx) uninstall_system_fcitx5_packages ;;
        --clear-cache)            clear_cache ;;
        --sync-accent)            sync_accent_color ;;
        --build-dict)             build_dict ;;
        --build-emoji)            build_emoji ;;
        --build-core)             build_core ;;
        --build-fcitx)            build_fcitx ;;
        --clean)                  clean_build ;;
        --restart-fcitx)          restart_fcitx ;;
        --diagnostics)            run_diagnostics ;;
        --view-deployed|--table)
            if [[ -n "${CLI_TARGET_LANG:-}" && "$CLI_TARGET_LANG" != "all" ]]; then
                ui_header "Deployed Files (${CLI_TARGET_LANG^^})"
                show_language_deployments "$CLI_TARGET_LANG"
            else
                ui_header "Deployed Files (All Languages)"
                show_all_deployments
            fi
            ;;
        --view-uninstalled)       ui_header "Uninstalled Paths"; show_all_uninstallation_table ;;
    esac
}

main "$@"
