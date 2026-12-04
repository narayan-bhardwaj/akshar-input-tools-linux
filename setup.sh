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

readonly INSTALLER_VERSION="3.11"
readonly SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
readonly BUILD_DIR="$SCRIPT_DIR/build"
readonly CORE_DIR="$SCRIPT_DIR/core"
readonly FCITX5_DIR="$SCRIPT_DIR/fcitx5"
readonly ASSETS_DIR="$SCRIPT_DIR/assets"
readonly BIN_DIR="$SCRIPT_DIR/bin"

readonly CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/akshar-input-tools"
readonly CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/akshar-input-tools"

# Runtime state
SUDO_KEEPALIVE_PID=""
ACTIVE_CHILD_PID=""
ACTIVE_LOG_FILE=""
NON_INTERACTIVE=0
MENU_RESULT=""
MENU_INDEX=0
CACHED_STATUS_BLOCK=""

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

# CLI overrides (empty = use in-script default/prompted value)
CLI_SUMMARY=""
CLI_INSTALL_SYS_PKGS=""
CLI_REMOVE_SYS_PKGS=""
CLI_PURGE_DATA=""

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

cleanup() {
    if [[ -n "${ACTIVE_CHILD_PID:-}" ]] && kill -0 "$ACTIVE_CHILD_PID" 2>/dev/null; then
        kill "$ACTIVE_CHILD_PID" 2>/dev/null || true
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
    printf '\n  %sInterrupted. Terminal restored.%s\n' "$C_YELLOW" "$C_RESET"
    exit "$code"
}

quit_and_close_terminal() {
    cleanup
    clear_screen
    if [[ -n "${PPID:-}" && "$PPID" -gt 1 && -r "/proc/$PPID/comm" ]]; then
        local parent_comm=""
        parent_comm="$(<"/proc/$PPID/comm")"
        case "$parent_comm" in
            bash|fish|zsh|sh|dash|ash|ksh|mksh|tcsh|csh|nu|elvish|xonsh)
                kill -HUP "$PPID" 2>/dev/null || true
                ;;
        esac
    fi
    exit 0
}

trap 'cleanup' EXIT
trap 'handle_signal 130' INT
trap 'handle_signal 143' TERM
trap 'handle_signal 129' HUP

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

    if [[ "$combined" =~ (arch|cachyos|manjaro|endeavouros|garuda|artix) ]] || command -v pacman >/dev/null 2>&1; then
        printf 'arch'
    elif [[ "$combined" =~ (debian|ubuntu|mint|pop|elementary|kali|raspbian) ]] || command -v apt-get >/dev/null 2>&1; then
        printf 'debian'
    elif [[ "$combined" =~ (fedora|rhel|centos|almalinux|rocky) ]] || command -v dnf >/dev/null 2>&1; then
        printf 'fedora'
    elif [[ "$combined" =~ (suse|opensuse) ]] || command -v zypper >/dev/null 2>&1; then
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
    local width="${1:-68}"
    local line
    printf -v line '%*s' "$width" ''
    printf '%s' "${line// /─}"
}

readonly UI_RULE_LINE="$(_make_rule 68)"
readonly UI_TABLE_RULE_PATH="$(_make_rule 68)"
readonly UI_TABLE_RULE_ROLE="$(_make_rule 38)"
readonly UI_TABLE_FULL_RULE="$(_make_rule 126)"

clear_screen() {
    if (( IS_TTY == 1 )); then
        printf '\033[2J\033[H'
    fi
}

ui_rule() {
    printf '  %s%s%s\n' "$C_MUTED" "$UI_RULE_LINE" "$C_RESET"
}

ui_header() {
    local subtitle="${1:-Setup & Maintenance}"
    clear_screen
    printf '\n  %s◆ AKSHAR INPUT TOOLS%s   %s%s · v%s%s\n' \
        "$C_WHITE$C_BOLD" "$C_RESET" \
        "$C_MUTED" "$subtitle" "$INSTALLER_VERSION" "$C_RESET"
    ui_rule
}

ui_section() {
    printf '\n  %s%s%s\n' "$C_ACCENT$C_BOLD" "$1" "$C_RESET"
}

ui_kv() {
    printf '    %s%-24s%s %s\n' "$C_MUTED" "$1" "$C_RESET" "$2"
}

pause_any_key() {
    if [[ -t 0 && "$NON_INTERACTIVE" -eq 0 ]]; then
        printf '\n  %sPress any key to return to main menu...%s' "$C_MUTED" "$C_RESET"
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

_snapshot_removal_sizes() {
    PRE_REMOVE_SIZES=()
    local -a targets=(
        "~/.local/bin/akshar-input-tools"
        "~/.local/share/applications/akshar-input-tools.desktop"
        "~/.local/share/icons/hicolor/scalable/apps/akshar-input-tools.svg"
        "~/.config/akshar-input-tools/config.json"
        "~/.cache/akshar-input-tools"
        "~/.local/lib/fcitx5/libakshar-fcitx5.so"
        "~/.local/share/fcitx5/addon/akshar.conf"
        "~/.local/share/fcitx5/inputmethod/akshar-hi.conf"
        "~/.local/share/fcitx5/themes/akshar-light"
        "~/.local/share/fcitx5/themes/akshar-dark"
        "~/.config/environment.d/fcitx.conf"
        "~/.config/autostart/fcitx5.desktop"
        "~/.config/fcitx5/config"
        "~/.config/fcitx5/conf/classicui.conf"
        "~/.config/fcitx5/profile"
        "~/.local/lib/libakshar.so"
        "~/.local/share/akshar/hindi_dict.bin"
        "~/.local/share/akshar"
    )

    local p full
    for p in "${targets[@]}"; do
        full="${p/#\~/$HOME}"
        if [[ -e "$full" || -L "$full" ]]; then
            PRE_REMOVE_SIZES["$p"]="$(_get_path_bytes "$full")"
        fi
    done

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
    return 0
}

prompt_yes_no_var() {
    local var_name="$1"
    local label="$2"
    local current="$3"
    local hint="[Y/n]"
    if [[ "$current" == "no" ]]; then
        hint="[y/N]"
    fi

    printf '    %s%-48s%s %s%s%s ' "$C_WHITE" "$label" "$C_RESET" "$C_MUTED" "$hint" "$C_RESET"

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
        printf '    %sPress Y / N (or Enter to use current default)%s\n\n' \
            "$C_MUTED" "$C_RESET"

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
                        "Uninstall system packages ($DISTRO_SHORT)" \
                        "$PREF_REMOVE_SYS_PKGS"
                    ;;
                sync_accent)
                    prompt_yes_no_var PREF_SYNC_ACCENT \
                        "Sync desktop accent colour to Fcitx 5 theme" \
                        "$PREF_SYNC_ACCENT"
                    ;;
                purge_data)
                    prompt_yes_no_var PREF_PURGE_USER_DATA \
                        "Purge app cache & user config on removal" \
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
    if python3 -c "import gi; gi.require_version('Gtk', '4.0')" >/dev/null 2>&1; then
        return 0
    fi
    ui_header "Missing Dependency"
    printf '\n  %s✖ Missing GTK 4 / PyGObject runtime.%s\n' "$C_RED$C_BOLD" "$C_RESET"
    case "$DISTRO_FAMILY" in
        arch)   printf '    %sInstall:%s sudo pacman -S --needed gtk4 libadwaita python-gobject\n' "$C_MUTED" "$C_RESET" ;;
        debian) printf '    %sInstall:%s sudo apt install -y python3-gi python3-gi-cairo gir1.2-gtk-4.0 gir1.2-adw-1\n' "$C_MUTED" "$C_RESET" ;;
        fedora) printf '    %sInstall:%s sudo dnf install -y python3-gobject gtk4 libadwaita\n' "$C_MUTED" "$C_RESET" ;;
        suse)   printf '    %sInstall:%s sudo zypper install -y python3-gobject typelib-1_0-Gtk-4_0 typelib-1_0-Adw-1\n' "$C_MUTED" "$C_RESET" ;;
        *)      printf '    %sInstall GTK 4, Libadwaita, and PyGObject via your package manager.%s\n' "$C_MUTED" "$C_RESET" ;;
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

    if ! sudo -n true 2>/dev/null; then
        if [[ ! -t 0 ]]; then
            printf '\n    %s✖ Sudo privileges required in non-interactive mode.%s\n' "$C_RED" "$C_RESET" >&2
            return 1
        fi

        local current_user
        current_user="$(id -un)"
        ui_section "Authentication"
        printf '    %s%s%s\n\n' "$C_WHITE" "$reason" "$C_RESET"
        if ! sudo -v -p "    [sudo] password for ${current_user}: "; then
            printf '\n    %s✖ Authentication cancelled.%s\n' "$C_RED" "$C_RESET"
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
    local width=30
    local filled=$(( pct * width / 100 ))
    local empty=$(( width - filled ))
    local bar_fill bar_empty

    printf -v bar_fill  '%*s' "$filled" ''
    printf -v bar_empty '%*s' "$empty"  ''
    bar_fill="${bar_fill// /━}"
    bar_empty="${bar_empty// /─}"

    printf '\r  %s%s%s  %s%s%s%s%s  %s%3d%%%s  %s%-36.36s%s%s' \
        "$icon_color" "$icon" "$C_RESET" \
        "$bar_color" "$bar_fill" "$C_MUTED" "$bar_empty" "$C_RESET" \
        "$C_WHITE$C_BOLD" "$pct" "$C_RESET" \
        "$C_MUTED" "$label" "$C_RESET" "$ESC_CLEAR_EOL"
}

run_pipeline() {
    local title="$1"
    local done_label="$2"
    shift 2
    local -a steps=("$@")
    local total=${#steps[@]}
    local log_file
    log_file="$(mktemp /tmp/akshar-setup.XXXXXX.log)"
    ACTIVE_LOG_FILE="$log_file"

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
                printf '  ✖  %3d%%  Failed: %s\n' "$cur_pct" "$label"
            fi
            printf '\n  %sError log:%s %s\n\n' "$C_MUTED" "$C_RESET" "$log_file"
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
        printf '  ✓  100%%  %s\n' "$done_label"
    fi

    rm -f "$log_file"
    ACTIVE_LOG_FILE=""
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

_step_build_dict() {
    python3 "$SCRIPT_DIR/tools/build_dictionary.py"
    mkdir -p "$HOME/.local/share/akshar"
    install -m 644 "$BUILD_DIR/data/hindi_dict.bin" "$HOME/.local/share/akshar/hindi_dict.bin"
}

_step_ensure_dict() {
    if [[ ! -f "$BUILD_DIR/data/hindi_dict.bin" ]]; then
        python3 "$SCRIPT_DIR/tools/build_dictionary.py"
    fi
    mkdir -p "$HOME/.local/share/akshar"
    install -m 644 "$BUILD_DIR/data/hindi_dict.bin" "$HOME/.local/share/akshar/hindi_dict.bin"
}

_step_build_fcitx_plugin() {
    make -s -C "$FCITX5_DIR" clean >/dev/null 2>&1 || true
    make -s -C "$FCITX5_DIR"
    mkdir -p "$HOME/.local/lib/fcitx5"
    install -m 755 "$BUILD_DIR/fcitx5/libakshar-fcitx5.so" "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so"
}

_step_deploy_gtk_app() {
    mkdir -p "$HOME/.local/bin" "$HOME/.local/share/icons/hicolor/scalable/apps" "$HOME/.local/share/applications"
    ln -sf "$BIN_DIR/akshar-input-tools" "$HOME/.local/bin/akshar-input-tools"
    chmod +x "$BIN_DIR/akshar-input-tools"
    install -m 644 "$ASSETS_DIR/icon.svg" "$HOME/.local/share/icons/hicolor/scalable/apps/akshar-input-tools.svg"

    cat > "$HOME/.local/share/applications/akshar-input-tools.desktop" <<EOF
[Desktop Entry]
Name=Akshar Input Tools
GenericName=Indian Language Input
Comment=Transliteration and text editor for Indian languages with instant Syllabic Engine and Google suggestions
Exec=$HOME/.local/bin/akshar-input-tools
Icon=akshar-input-tools
Terminal=false
Type=Application
Categories=Utility;TextEditor;GTK;
Keywords=Hindi;Devanagari;Transliteration;Input;IME;Language;
StartupNotify=true
EOF
    chmod +x "$HOME/.local/share/applications/akshar-input-tools.desktop"

    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$HOME/.local/share/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" || true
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

    _apply_accent_to_theme_file "$HOME/.local/share/fcitx5/themes/akshar-light/theme.conf" "$accent_hex" "$accent_hex" 0
    _apply_accent_to_theme_file "$HOME/.local/share/fcitx5/themes/akshar-dark/theme.conf"  "$accent_hex" "$comment_hex" 1
    _apply_accent_to_theme_file "$FCITX5_DIR/themes/akshar-light/theme.conf" "$accent_hex" "$accent_hex" 0
    _apply_accent_to_theme_file "$FCITX5_DIR/themes/akshar-dark/theme.conf"  "$accent_hex" "$comment_hex" 1
}

_step_deploy_fcitx_configs() {
    # System fcitx5 package already provides libFcitx5Core/Utils/Config in /usr/lib; remove any legacy bundled copies
    rm -f "$HOME/.local/lib/libFcitx5"* 2>/dev/null || true
    mkdir -p "$HOME/.local/share/fcitx5/addon" "$HOME/.local/share/fcitx5/inputmethod" "$HOME/.local/share/fcitx5/themes"
    install -m 644 "$FCITX5_DIR/addon/akshar.conf" "$HOME/.local/share/fcitx5/addon/"
    rm -f "$HOME/.local/share/fcitx5/inputmethod/akshar-"*.conf
    install -m 644 "$FCITX5_DIR/inputmethod/akshar-hi.conf" "$HOME/.local/share/fcitx5/inputmethod/"
    cp -r "$FCITX5_DIR/themes/akshar-light" "$HOME/.local/share/fcitx5/themes/"
    cp -r "$FCITX5_DIR/themes/akshar-dark" "$HOME/.local/share/fcitx5/themes/"

    if [[ "$PREF_SYNC_ACCENT" == "yes" ]]; then
        _step_sync_accent
    fi
}

_step_deploy_fcitx_env() {
    mkdir -p "$HOME/.config/environment.d" "$HOME/.config/autostart" "$HOME/.config/fcitx5/conf"

    cat > "$HOME/.config/environment.d/fcitx.conf" <<EOF
GTK_IM_MODULE=fcitx
QT_IM_MODULE=fcitx
XMODIFIERS=@im=fcitx
FCITX_ADDON_DIRS=$HOME/.local/lib/fcitx5:/usr/lib/fcitx5
LD_LIBRARY_PATH=$HOME/.local/lib:\$LD_LIBRARY_PATH
EOF

    export GTK_IM_MODULE=fcitx
    export QT_IM_MODULE=fcitx
    export XMODIFIERS=@im=fcitx
    export FCITX_ADDON_DIRS="$HOME/.local/lib/fcitx5:/usr/lib/fcitx5"
    export LD_LIBRARY_PATH="$HOME/.local/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

    if command -v systemctl >/dev/null 2>&1; then
        systemctl --user import-environment GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS LD_LIBRARY_PATH || true
    fi
    if command -v dbus-update-activation-environment >/dev/null 2>&1; then
        dbus-update-activation-environment --systemd GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS LD_LIBRARY_PATH || true
    fi

    cat > "$HOME/.config/autostart/fcitx5.desktop" <<'EOF'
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

    local cfg="$HOME/.config/fcitx5/config"
    if [[ -f "$cfg" ]]; then
        sed -i '/^\[Hotkey\/TriggerKeys\]/,/^\[/{ /^\[Hotkey\/TriggerKeys\]/d; /^\[/!d; }' "$cfg" || true
        sed -i '/^\[Behavior\/DisabledAddons\]/,/^\[/{ /^\[Behavior\/DisabledAddons\]/d; /^\[/!d; }' "$cfg" || true
    fi
    cat >> "$cfg" <<'EOF'

[Hotkey/TriggerKeys]
0=Super+space

[Behavior/DisabledAddons]
0=notificationitem
EOF

    cat > "$HOME/.config/fcitx5/conf/classicui.conf" <<'EOF'
Vertical Candidate List=True
Theme=akshar-light
DarkTheme=akshar-dark
UseDarkTheme=True
UseAccentColor=True
Font=Noto Sans 11
EOF
}

_step_start_fcitx_daemon() {
    if pgrep -x fcitx5 >/dev/null 2>&1; then
        pkill -x fcitx5 2>/dev/null || true
        sleep 0.4
    fi

    cat > "$HOME/.config/fcitx5/profile" <<'EOF'
[Groups/0]
Name=Default
Default Layout=us
DefaultIM=keyboard-us

[Groups/0/Items/0]
Name=keyboard-us

[Groups/0/Items/1]
Name=akshar-hi

[GroupOrder]
0=Default
EOF

    if command -v fcitx5 >/dev/null 2>&1; then
        FCITX_ADDON_DIRS="$HOME/.local/lib/fcitx5:/usr/lib/fcitx5" \
            fcitx5 -d </dev/null >/tmp/fcitx5_start.log 2>&1 || true
        sleep 0.7
    fi

    python3 - <<'PYEOF' || true
try:
    from gi.repository import Gio, GLib
    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    args = GLib.Variant('(ssa(ss))', ('Default', 'us', [('keyboard-us', ''), ('akshar-hi', '')]))
    bus.call_sync('org.fcitx.Fcitx5', '/controller', 'org.fcitx.Fcitx.Controller1', 'SetInputMethodGroupInfo', args, None, Gio.DBusCallFlags.NONE, 2000, None)
    args_addons = GLib.Variant('(a(sb))', ([('notificationitem', False)],))
    bus.call_sync('org.fcitx.Fcitx5', '/controller', 'org.fcitx.Fcitx.Controller1', 'SetAddonsState', args_addons, None, Gio.DBusCallFlags.NONE, 2000, None)
    bus.call_sync('org.fcitx.Fcitx5', '/controller', 'org.fcitx.Fcitx.Controller1', 'Save', None, None, Gio.DBusCallFlags.NONE, 2000, None)
except Exception:
    pass
PYEOF
}

_step_stop_fcitx() {
    pkill -x fcitx5 2>/dev/null || true
    sleep 0.5
    pkill -9 -x fcitx5 2>/dev/null || true
}

_step_restart_fcitx() {
    pkill -x fcitx5 2>/dev/null || true
    sleep 0.4
    if command -v fcitx5 >/dev/null 2>&1; then
        fcitx5 -d --replace </dev/null >/tmp/fcitx5_start.log 2>&1 || true
        sleep 0.6
    fi
}

_step_remove_gtk_files() {
    rm -f \
        "$HOME/.local/bin/akshar-input-tools" \
        "$HOME/.local/share/applications/akshar-input-tools.desktop" \
        "$HOME/.local/share/icons/hicolor/scalable/apps/akshar-input-tools.svg"
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$HOME/.local/share/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then
        gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
    fi
}

_step_remove_fcitx_files() {
    rm -f \
        "$HOME/.local/lib/libFcitx5"* \
        "$HOME/.local/share/fcitx5/addon/akshar.conf" \
        "$HOME/.local/share/fcitx5/inputmethod/akshar-hi.conf" \
        "$HOME/.local/share/fcitx5/inputmethod/akshar-"*.conf \
        "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" \
        "$HOME/.config/autostart/fcitx5.desktop" \
        "$HOME/.config/environment.d/fcitx.conf" \
        "$HOME/.config/fcitx5/config" \
        "$HOME/.config/fcitx5/conf/classicui.conf" \
        "$HOME/.config/fcitx5/profile" \
        /tmp/fcitx5_start.log
    rm -rf \
        "$HOME/.local/share/fcitx5/themes/akshar-light" \
        "$HOME/.local/share/fcitx5/themes/akshar-dark"

    if [[ "$PREF_REMOVE_SYS_PKGS" == "yes" ]] || ! command -v fcitx5 >/dev/null 2>&1; then
        rm -rf "$HOME/.config/fcitx5"
        rm -f "$HOME/.local/share/applications/fcitx5-configtool.desktop"
        if command -v systemctl >/dev/null 2>&1; then
            systemctl --user unset-environment GTK_IM_MODULE QT_IM_MODULE XMODIFIERS FCITX_ADDON_DIRS LD_LIBRARY_PATH 2>/dev/null || true
        fi
    fi

    rmdir "$HOME/.local/lib/fcitx5" 2>/dev/null || true
    rmdir "$HOME/.local/share/fcitx5/addon" "$HOME/.local/share/fcitx5/inputmethod" \
          "$HOME/.local/share/fcitx5/themes" "$HOME/.local/share/fcitx5" 2>/dev/null || true
    rmdir "$HOME/.config/fcitx5/conf" "$HOME/.config/fcitx5" 2>/dev/null || true
    rmdir "$HOME/.config/environment.d" "$HOME/.config/autostart" 2>/dev/null || true
}

_step_clean_shared_runtime() {
    local gtk_present=0 fcitx_present=0
    if [[ -f "$HOME/.local/bin/akshar-input-tools" || -f "$HOME/.local/share/applications/akshar-input-tools.desktop" ]]; then
        gtk_present=1
    fi
    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" || -f "$HOME/.local/share/fcitx5/addon/akshar.conf" ]]; then
        fcitx_present=1
    fi

    if (( gtk_present == 0 && fcitx_present == 0 )); then
        rm -f "$HOME/.local/lib/libakshar.so" "$HOME/.local/lib/libFcitx5"*
        rm -rf "$HOME/.local/share/akshar"
        rmdir "$HOME/.local/lib" 2>/dev/null || true
    fi
}

_step_purge_user_data() {
    rm -rf "$CACHE_DIR" "$HOME/.local/share/akshar-input-tools" /tmp/akshar_*
    rm -f "$CONFIG_DIR/config.json" "$CONFIG_DIR/setup.conf"
    rmdir "$CONFIG_DIR" 2>/dev/null || true
}

_step_clear_cache() {
    rm -rf "$CACHE_DIR" "$HOME/.local/share/akshar-input-tools" /tmp/akshar_*
}

_step_clean_repo() {
    make -s -C "$CORE_DIR" clean >/dev/null 2>&1 || true
    make -s -C "$FCITX5_DIR" clean >/dev/null 2>&1 || true
    rm -rf "$BUILD_DIR"
    rm -f "$CORE_DIR"/src/*.o "$CORE_DIR"/*.o "$CORE_DIR"/libakshar.so \
          "$FCITX5_DIR"/src/*.o "$FCITX5_DIR"/*.so "$SCRIPT_DIR/tools/marisa_dict_compiler"
    find "$SCRIPT_DIR" -name "__pycache__" -type d -exec rm -rf {} + 2>/dev/null || true
    rm -f /tmp/akshar_*_build.log /tmp/akshar_step.log 2>/dev/null || true
}

_step_noop_audit() {
    sleep 0.2
}

# ==============================================================================
# WIDE, PROPERLY ALIGNED SUMMARY REPORTING TABLES WITH TOTAL SIZES
# ==============================================================================

_print_deploy_header() {
    TABLE_BYTES=0
    printf '    %s%-6s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED$C_BOLD" "STATUS" "SIZE" "DEPLOYED PATH" "ROLE" "$C_RESET"
    printf '    %s%-6s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED" "──────" "────────" "$UI_TABLE_RULE_PATH" "$UI_TABLE_RULE_ROLE" "$C_RESET"
}

_print_deploy_row() {
    local path="$1" role="$2" is_runtime="${3:-0}" is_shared="${4:-0}"
    local full="${path/#\~/$HOME}"
    local display_path="$path"
    if [[ "$is_shared" == "1" ]]; then
        display_path="$path *"
    fi
    if [[ -e "$full" || -L "$full" ]]; then
        local bytes sz
        bytes="$(_get_path_bytes "$full")"
        sz="$(_format_bytes "$bytes")"
        TABLE_BYTES=$(( TABLE_BYTES + bytes ))
        if [[ -z "${SEEN_TOTAL_PATHS[$path]:-}" ]]; then
            SEEN_TOTAL_PATHS["$path"]=1
            GRAND_BYTES=$(( GRAND_BYTES + bytes ))
        fi
        printf '      %s●%s     %s%-8s%s  %s%-68s%s  %s%s%s\n' \
            "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
            "$C_WHITE" "$display_path" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
    elif [[ "$is_runtime" == "1" ]]; then
        printf '      %s○%s     %s%-8s  %-68s  %s (created on first run)%s\n' \
            "$C_YELLOW" "$C_RESET" "$C_MUTED" "-" "$display_path" "$role" "$C_RESET"
    else
        printf '      %s○%s     %s%-8s  %-68s  %s (missing)%s\n' \
            "$C_RED" "$C_RESET" "$C_MUTED" "-" "$display_path" "$role" "$C_RESET"
    fi
}

_print_deploy_footer() {
    local label="${1:-Total Size}"
    printf '    %s%s%s\n' "$C_MUTED" "$UI_TABLE_FULL_RULE" "$C_RESET"
    printf '    %s%-16s%s%s%s\n' \
        "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET"
}

_print_remove_header() {
    TABLE_BYTES=0
    TABLE_KEPT_BYTES=0
    printf '    %s%-9s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED$C_BOLD" "STATUS" "SIZE" "TARGET PATH" "CLEANUP RESULT" "$C_RESET"
    printf '    %s%-9s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED" "─────────" "────────" "$UI_TABLE_RULE_PATH" "$UI_TABLE_RULE_ROLE" "$C_RESET"
}

_print_remove_row() {
    local path="$1" role="$2" is_shared="${3:-0}"
    local full="${path/#\~/$HOME}"
    local display_path="$path"
    if [[ "$is_shared" == "1" ]]; then
        display_path="$path *"
    fi
    if [[ ! -e "$full" && ! -L "$full" ]]; then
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
        printf '    %s✓ Removed%s  %s%-8s%s  %s%-68s%s  %s%s%s\n' \
            "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
            "$C_WHITE" "$display_path" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
    else
        local bytes sz
        bytes="$(_get_path_bytes "$full")"
        sz="$(_format_bytes "$bytes")"
        TABLE_KEPT_BYTES=$(( TABLE_KEPT_BYTES + bytes ))
        if [[ -z "${SEEN_TOTAL_PATHS[$path]:-}" ]]; then
            SEEN_TOTAL_PATHS["$path"]=1
            GRAND_KEPT_BYTES=$(( GRAND_KEPT_BYTES + bytes ))
        fi
        printf '    %s▲ Kept   %s  %s%-8s%s  %s%-68s%s  %s%s%s\n' \
            "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
            "$C_MUTED" "$display_path" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
    fi
}

_print_remove_footer() {
    local label="${1:-Total Freed Size}"
    printf '    %s%s%s\n' "$C_MUTED" "$UI_TABLE_FULL_RULE" "$C_RESET"
    if (( TABLE_KEPT_BYTES > 0 )); then
        printf '    %s%-19s%s%s%s   %s(Retained: %s)%s\n' \
            "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET" \
            "$C_YELLOW" "$(_format_bytes "$TABLE_KEPT_BYTES")" "$C_RESET"
    else
        printf '    %s%-19s%s%s%s\n' \
            "$C_WHITE$C_BOLD" "${label}:" "$C_GREEN$C_BOLD" "$(_format_bytes "$TABLE_BYTES")" "$C_RESET"
    fi
}

_print_shared_legend() {
    printf '\n  %s* Shared files used by both GTK 4 App and Fcitx 5 Input Method.%s\n' \
        "$C_MUTED" "$C_RESET"
}

show_gtk_deployment_table() {
    ui_section "GTK 4 Application — Deployed Files"
    _print_deploy_header
    _print_deploy_row "~/.local/bin/akshar-input-tools" "Executable launcher"
    _print_deploy_row "~/.local/lib/libakshar.so" "Native C++20 core library" 0 1
    _print_deploy_row "~/.local/share/akshar/hindi_dict.bin" "2.4L-word MARISA Trie dictionary" 0 1
    _print_deploy_row "~/.local/share/applications/akshar-input-tools.desktop" "XDG desktop entry"
    _print_deploy_row "~/.local/share/icons/hicolor/scalable/apps/akshar-input-tools.svg" "Scalable SVG icon"
    _print_deploy_row "~/.config/akshar-input-tools/config.json" "Application preferences" 1
    _print_deploy_row "~/.cache/akshar-input-tools/cache.sqlite3" "Local SQLite cache" 1 1
    _print_deploy_footer "Total Size"
}

show_fcitx_deployment_table() {
    ui_section "Fcitx 5 Input Method — Deployed Files"
    _print_deploy_header
    _print_deploy_row "~/.local/lib/fcitx5/libakshar-fcitx5.so" "Fcitx 5 IME plugin"
    _print_deploy_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 0 1
    _print_deploy_row "~/.local/share/akshar/hindi_dict.bin" "2.4L-word MARISA Trie dictionary" 0 1
    _print_deploy_row "~/.cache/akshar-input-tools/cache.sqlite3" "Local SQLite cache" 1 1
    _print_deploy_row "~/.local/share/fcitx5/addon/akshar.conf" "Addon registration"
    _print_deploy_row "~/.local/share/fcitx5/inputmethod/akshar-hi.conf" "Hindi phonetic engine config"
    _print_deploy_row "~/.local/share/fcitx5/themes/akshar-light" "Light candidate theme"
    _print_deploy_row "~/.local/share/fcitx5/themes/akshar-dark" "Dark candidate theme"
    _print_deploy_row "~/.config/environment.d/fcitx.conf" "Session IME environment"
    _print_deploy_row "~/.config/autostart/fcitx5.desktop" "Autostart daemon entry"
    _print_deploy_row "~/.config/fcitx5/config" "Hotkey config (Super+Space)"
    _print_deploy_row "~/.config/fcitx5/conf/classicui.conf" "Vertical UI & accent config"
    _print_deploy_row "~/.config/fcitx5/profile" "Active profile (US + Akshar Hindi)"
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
    ui_section "System Packages ($DISTRO_SHORT) — Installed"
    TABLE_BYTES=0
    printf '    %s%-6s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED$C_BOLD" "STATUS" "SIZE" "PACKAGE NAME" "ROLE" "$C_RESET"
    printf '    %s%-6s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED" "──────" "────────" "$UI_TABLE_RULE_PATH" "$UI_TABLE_RULE_ROLE" "$C_RESET"

    local -a pkgs=()
    mapfile -t pkgs < <(_get_scope_pkgs "$scope")

    local pkg role bytes sz ver display_pkg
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
            printf '      %s●%s     %s%-8s%s  %s%-68s%s  %s%s%s\n' \
                "$C_GREEN" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_WHITE" "$display_pkg" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
        else
            printf '      %s○%s     %s%-8s  %-68s  %s (not installed)%s\n' \
                "$C_RED" "$C_RESET" "$C_MUTED" "-" "$pkg" "$role" "$C_RESET"
        fi
    done
    _print_deploy_footer "Packages Size"
}

show_gtk_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_gtk_deployment_table
    show_sys_pkgs_deployment_table "gtk"
    printf '\n  %sTotal Deployed Size (Files & Packages):%s %s%s%s\n' \
        "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_fcitx_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_fcitx_deployment_table
    show_sys_pkgs_deployment_table "fcitx"
    printf '\n  %sTotal Deployed Size (Files & Packages):%s %s%s%s\n' \
        "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_all_deployments() {
    SEEN_TOTAL_PATHS=()
    GRAND_BYTES=0
    show_gtk_deployment_table
    show_fcitx_deployment_table
    show_sys_pkgs_deployment_table
    printf '\n  %sTotal Deployed Size (Unique Files & Packages):%s %s%s%s\n' \
        "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
    _print_shared_legend
}

show_gtk_uninstallation_table() {
    ui_section "GTK 4 Application — Removal Summary"
    _print_remove_header
    _print_remove_row "~/.local/bin/akshar-input-tools" "Executable launcher"
    _print_remove_row "~/.local/share/applications/akshar-input-tools.desktop" "XDG desktop entry"
    _print_remove_row "~/.local/share/icons/hicolor/scalable/apps/akshar-input-tools.svg" "Scalable SVG icon"
    _print_remove_row "~/.config/akshar-input-tools/config.json" "Application preferences"
    _print_remove_row "~/.cache/akshar-input-tools" "Local SQLite & runtime cache" 1
    _print_remove_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 1
    _print_remove_row "~/.local/share/akshar/hindi_dict.bin" "2.4L-word MARISA Trie dictionary" 1
    _print_remove_footer "Total Freed Size"
}

show_fcitx_uninstallation_table() {
    ui_section "Fcitx 5 Input Method — Removal Summary"
    _print_remove_header
    _print_remove_row "~/.local/lib/fcitx5/libakshar-fcitx5.so" "Fcitx 5 IME plugin"
    _print_remove_row "~/.local/lib/libakshar.so" "Shared native C++20 core library" 1
    _print_remove_row "~/.local/share/akshar/hindi_dict.bin" "2.4L-word MARISA Trie dictionary" 1
    _print_remove_row "~/.cache/akshar-input-tools" "Local SQLite & runtime cache" 1
    _print_remove_row "~/.local/share/fcitx5/addon/akshar.conf" "Addon registration"
    _print_remove_row "~/.local/share/fcitx5/inputmethod/akshar-hi.conf" "Hindi phonetic engine config"
    _print_remove_row "~/.local/share/fcitx5/themes/akshar-light" "Light candidate theme"
    _print_remove_row "~/.local/share/fcitx5/themes/akshar-dark" "Dark candidate theme"
    _print_remove_row "~/.config/environment.d/fcitx.conf" "Session IME environment"
    _print_remove_row "~/.config/autostart/fcitx5.desktop" "Autostart daemon entry"
    _print_remove_row "~/.config/fcitx5/config" "Hotkey config (Super+Space)"
    _print_remove_row "~/.config/fcitx5/conf/classicui.conf" "Vertical UI & accent config"
    _print_remove_row "~/.config/fcitx5/profile" "Active input profile"
    _print_remove_footer "Total Freed Size"
}

show_sys_pkgs_uninstallation_table() {
    local scope="${1:-all}"
    ui_section "System Packages ($DISTRO_SHORT) — Removal Summary"
    TABLE_BYTES=0
    TABLE_KEPT_BYTES=0
    printf '    %s%-9s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED$C_BOLD" "STATUS" "SIZE" "TARGET PACKAGE" "CLEANUP RESULT" "$C_RESET"
    printf '    %s%-9s  %-8s  %-68s  %s%s\n' \
        "$C_MUTED" "─────────" "────────" "$UI_TABLE_RULE_PATH" "$UI_TABLE_RULE_ROLE" "$C_RESET"

    local -a pkgs=()
    mapfile -t pkgs < <(_get_scope_pkgs "$scope")

    local pkg role bytes sz
    for pkg in "${pkgs[@]}"; do
        role="$(_get_pkg_role "$pkg")"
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
            printf '    %s✓ Removed%s  %s%-8s%s  %s%-68s%s  %s%s%s\n' \
                "$C_GREEN" "$C_RESET" "$C_CYAN" "$sz" "$C_RESET" \
                "$C_WHITE" "$pkg" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
        else
            bytes="$(_get_pkg_bytes "$pkg")"
            sz="$(_format_bytes "$bytes")"
            TABLE_KEPT_BYTES=$(( TABLE_KEPT_BYTES + bytes ))
            if [[ -z "${SEEN_TOTAL_PATHS[pkg:$pkg]:-}" ]]; then
                SEEN_TOTAL_PATHS["pkg:$pkg"]=1
                GRAND_KEPT_BYTES=$(( GRAND_KEPT_BYTES + bytes ))
            fi
            printf '    %s▲ Kept   %s  %s%-8s%s  %s%-68s%s  %s%s%s\n' \
                "$C_YELLOW" "$C_RESET" "$C_YELLOW" "$sz" "$C_RESET" \
                "$C_MUTED" "$pkg" "$C_RESET" "$C_MUTED" "$role" "$C_RESET"
        fi
    done
    _print_remove_footer "Packages Freed"
}

_print_grand_remove_total() {
    if (( GRAND_KEPT_BYTES > 0 )); then
        printf '\n  %sTotal Freed Space (Unique Files & Packages):%s %s%s%s   %s(Retained: %s)%s\n' \
            "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET" \
            "$C_YELLOW" "$(_format_bytes "$GRAND_KEPT_BYTES")" "$C_RESET"
    else
        printf '\n  %sTotal Freed Space (Unique Files & Packages):%s %s%s%s\n' \
            "$C_ACCENT$C_BOLD" "$C_RESET" "$C_GREEN$C_BOLD" "$(_format_bytes "$GRAND_BYTES")" "$C_RESET"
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
        collect_preferences "Install GTK 4 Desktop Application" install_sys_pkgs summary
    else
        collect_preferences "Install GTK 4 Desktop Application" summary
    fi

    local -a steps=()
    if [[ -n "$missing_marisa" && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi

    steps+=(
        "Building native C++20 core library::_step_build_core"
        "Verifying 2.4L-word MARISA Trie dictionary::_step_ensure_dict"
        "Deploying launcher, icon & desktop entry::_step_deploy_gtk_app"
    )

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
        collect_preferences "Install Fcitx 5 Input Method" install_sys_pkgs sync_accent summary
    else
        collect_preferences "Install Fcitx 5 Input Method" sync_accent summary
    fi

    local -a steps=()
    if [[ ( -n "$missing_marisa" || -n "$missing_fcitx" ) && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to install system packages (${missing_marisa:+$missing_marisa }${missing_fcitx}):" || return 1
        if [[ -n "$missing_marisa" ]]; then
            steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
        fi
        if [[ -n "$missing_fcitx" ]]; then
            steps+=("Installing Fcitx 5 packages ($DISTRO_SHORT)::_step_install_sys_fcitx5")
        fi
    fi

    steps+=(
        "Building native C++20 core library::_step_build_core"
        "Verifying 2.4L-word MARISA Trie dictionary::_step_ensure_dict"
        "Building Fcitx 5 IME plugin::_step_build_fcitx_plugin"
        "Deploying configs & candidate themes::_step_deploy_fcitx_configs"
        "Configuring session environment & autostart::_step_deploy_fcitx_env"
        "Activating input profile & Fcitx 5 daemon::_step_start_fcitx_daemon"
    )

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
        collect_preferences "Complete Akshar Suite Installation" install_sys_pkgs sync_accent summary
    else
        collect_preferences "Complete Akshar Suite Installation" sync_accent summary
    fi

    local -a steps=()
    if [[ ( -n "$missing_marisa" || -n "$missing_fcitx" ) && "$PREF_INSTALL_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to install system packages (${missing_marisa:+$missing_marisa }${missing_fcitx}):" || return 1
        if [[ -n "$missing_marisa" ]]; then
            steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
        fi
        if [[ -n "$missing_fcitx" ]]; then
            steps+=("Installing Fcitx 5 packages ($DISTRO_SHORT)::_step_install_sys_fcitx5")
        fi
    fi

    steps+=(
        "Building native C++20 core library::_step_build_core"
        "Verifying 2.4L-word MARISA Trie dictionary::_step_ensure_dict"
        "Deploying GTK 4 launcher, icon & entry::_step_deploy_gtk_app"
        "Building Fcitx 5 IME plugin::_step_build_fcitx_plugin"
        "Deploying Fcitx 5 configs & themes::_step_deploy_fcitx_configs"
        "Configuring environment & autostart::_step_deploy_fcitx_env"
        "Activating input profile & Fcitx 5 daemon::_step_start_fcitx_daemon"
    )

    run_pipeline "Complete Installation" "Akshar Input Tools suite installed" "${steps[@]}" || return 1

    if [[ "$PREF_SHOW_SUMMARY" == "yes" ]]; then
        show_all_deployments
    fi
    return 0
}

uninstall_gtk() {
    local fcitx_installed=0
    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" || -f "$HOME/.local/share/fcitx5/addon/akshar.conf" ]]; then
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
        steps+=("Purging app cache & user config::_step_purge_user_data")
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
    if [[ -f "$HOME/.local/bin/akshar-input-tools" || -f "$HOME/.local/share/applications/akshar-input-tools.desktop" ]]; then
        gtk_installed=1
    fi
    if (( gtk_installed == 0 )); then
        installed_marisa="$(_get_installed_marisa_packages)"
    fi

    if [[ -n "$installed_fcitx" || -n "$installed_marisa" ]]; then
        collect_preferences "Uninstall Fcitx 5 Input Method" remove_sys_pkgs summary
    else
        collect_preferences "Uninstall Fcitx 5 Input Method" summary
    fi

    _snapshot_removal_sizes

    local -a steps=(
        "Stopping Fcitx 5 daemon::_step_stop_fcitx"
    )

    # Remove system packages first so compositor/autostart cannot respawn fcitx5 during config cleanup
    if [[ ( -n "$installed_fcitx" || -n "$installed_marisa" ) && "$PREF_REMOVE_SYS_PKGS" == "yes" ]]; then
        authenticate_sudo "Password required to remove system packages (${installed_fcitx:+$installed_fcitx }${installed_marisa}):" || return 1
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
        authenticate_sudo "Password required to remove system packages (${installed_fcitx:+$installed_fcitx }${installed_marisa}):" || return 1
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
        show_sys_pkgs_uninstallation_table
    fi
}

# ==============================================================================
# MAINTENANCE & SOURCE BUILD ROUTINES
# ==============================================================================

clear_cache() {
    run_pipeline "Clear Cache" "Transliteration cache cleared" \
        "Purging SQLite & temporary caches::_step_clear_cache"
}

sync_accent_color() {
    run_pipeline "Accent Sync" "Desktop accent colour synced" \
        "Updating Fcitx 5 light & dark themes::_step_sync_accent"
}

restart_fcitx() {
    if ! command -v fcitx5 >/dev/null 2>&1; then
        ui_header "Restart Fcitx 5"
        printf '\n  %s! fcitx5 binary not found. Install Fcitx 5 IME first.%s\n' "$C_YELLOW" "$C_RESET"
        return 0
    fi
    run_pipeline "Restart Fcitx 5" "Fcitx 5 daemon restarted" \
        "Restarting background Fcitx 5 service::_step_restart_fcitx"
}

build_dict() {
    local -a steps=()
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -n "$missing_marisa" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi
    steps+=("Compiling & installing hindi_dict.bin::_step_build_dict")
    run_pipeline "Build Dictionary" "2.4L-word MARISA Trie compiled" "${steps[@]}"
}

build_core() {
    local -a steps=()
    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -n "$missing_marisa" ]]; then
        authenticate_sudo "Password required to install MARISA Trie packages ($missing_marisa):" || return 1
        steps+=("Installing MARISA Trie library ($DISTRO_SHORT)::_step_install_sys_marisa")
    fi
    steps+=(
        "Compiling libakshar.so::_step_build_core"
        "Verifying MARISA Trie dictionary::_step_ensure_dict"
    )
    run_pipeline "Build Core Engine" "Native C++20 core deployed" "${steps[@]}"
}

build_fcitx() {
    local -a steps=()
    local missing_marisa missing_fcitx
    missing_marisa="$(_get_missing_marisa_packages)"
    missing_fcitx="$(_get_missing_fcitx5_packages)"
    if [[ -n "$missing_marisa" || -n "$missing_fcitx" ]]; then
        authenticate_sudo "Password required to install system packages (${missing_marisa:+$missing_marisa }${missing_fcitx}):" || return 1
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
    run_pipeline "Build Fcitx 5 Plugin" "Fcitx 5 plugin deployed" "${steps[@]}"
}

clean_build() {
    run_pipeline "Clean Repository" "Build artifacts cleaned" \
        "Removing objects, binaries & caches::_step_clean_repo"
}

run_diagnostics() {
    run_pipeline "System Diagnostics" "System health audit complete" \
        "Checking runtime, binaries & daemon::_step_noop_audit" || return 1

    local issues=0
    ui_section "Diagnostic Report"
    ui_kv "Host distribution" "${C_CYAN}${DISTRO_DISPLAY}${C_RESET}"

    if python3 -c "import gi; gi.require_version('Gtk', '4.0')" >/dev/null 2>&1; then
        ui_kv "GTK 4 / PyGObject" "${C_GREEN}● Pass${C_RESET}"
    else
        ui_kv "GTK 4 / PyGObject" "${C_RED}✖ Missing${C_RESET}  ${C_MUTED}(gtk4 / python-gobject)${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -f "$HOME/.local/lib/libakshar.so" ]]; then
        ui_kv "Core C++ library" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}(~/.local/lib/libakshar.so)${C_RESET}"
    else
        ui_kv "Core C++ library" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -f "$HOME/.local/share/akshar/hindi_dict.bin" ]]; then
        local sz
        sz="$(_format_bytes "$(_get_path_bytes "$HOME/.local/share/akshar/hindi_dict.bin")")"
        ui_kv "MARISA Trie dictionary" "${C_GREEN}● Pass${C_RESET}  ${C_MUTED}($sz)${C_RESET}"
    else
        ui_kv "MARISA Trie dictionary" "${C_RED}✖ Missing${C_RESET}"
        issues=$((issues + 1))
    fi

    if [[ -x "$HOME/.local/bin/akshar-input-tools" && -f "$HOME/.local/share/applications/akshar-input-tools.desktop" ]]; then
        ui_kv "GTK 4 launcher" "${C_GREEN}● Pass${C_RESET}"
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

    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" && -f "$HOME/.local/share/fcitx5/inputmethod/akshar-hi.conf" ]]; then
        ui_kv "Fcitx 5 Akshar plugin" "${C_GREEN}● Pass${C_RESET}"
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

    printf '\n'
    if (( issues == 0 )); then
        printf '  %s✓ All checks passed.%s\n' "$C_GREEN$C_BOLD" "$C_RESET"
    else
        printf '  %s! %d issue(s) found.%s Run Install to repair.\n' "$C_YELLOW$C_BOLD" "$issues" "$C_RESET"
    fi
}

# ==============================================================================
# CACHED STATUS & ZERO-FLICKER BUFFERED MENU ENGINE
# ==============================================================================

_append_status_kv() {
    local k="$1" v="$2" row=""
    printf -v row '    %s%-24s%s %s%s\n' "$C_MUTED" "$k" "$C_RESET" "$v" "$ESC_CLEAR_EOL"
    CACHED_STATUS_BLOCK+="$row"
}

refresh_status_cache() {
    local header_row=""
    printf -v header_row '\n  %sStatus%s%s\n' "$C_ACCENT$C_BOLD" "$C_RESET" "$ESC_CLEAR_EOL"
    CACHED_STATUS_BLOCK="$header_row"

    _append_status_kv "Distribution" "${C_CYAN}${DISTRO_DISPLAY}${C_RESET}"

    if [[ -x "$HOME/.local/bin/akshar-input-tools" && -f "$HOME/.local/share/applications/akshar-input-tools.desktop" ]]; then
        _append_status_kv "GTK 4 Desktop App" "${C_GREEN}● Installed${C_RESET}"
    else
        _append_status_kv "GTK 4 Desktop App" "${C_MUTED}○ Not installed${C_RESET}"
    fi

    local missing_marisa
    missing_marisa="$(_get_missing_marisa_packages)"
    if [[ -z "$missing_marisa" ]]; then
        _append_status_kv "MARISA Trie Library" "${C_GREEN}● Installed${C_RESET}"
    else
        _append_status_kv "MARISA Trie Library" "${C_YELLOW}○ Missing${C_RESET}  ${C_MUTED}($missing_marisa)${C_RESET}"
    fi

    local missing_sys
    missing_sys="$(_get_missing_fcitx5_packages)"
    if [[ -z "$missing_sys" ]]; then
        _append_status_kv "Fcitx 5 Packages" "${C_GREEN}● Installed${C_RESET}"
    else
        _append_status_kv "Fcitx 5 Packages" "${C_YELLOW}○ Missing${C_RESET}  ${C_MUTED}($missing_sys)${C_RESET}"
    fi

    local plug_ok=0
    if [[ -f "$HOME/.local/lib/fcitx5/libakshar-fcitx5.so" && \
          -f "$HOME/.local/share/fcitx5/addon/akshar.conf" && \
          -f "$HOME/.local/share/fcitx5/inputmethod/akshar-hi.conf" ]]; then
        plug_ok=1
    fi

    if (( plug_ok == 1 )) && [[ -z "$missing_sys" ]]; then
        _append_status_kv "Fcitx 5 Akshar IME" "${C_GREEN}● Installed${C_RESET}  ${C_MUTED}(Super+Space)${C_RESET}"
    elif (( plug_ok == 1 )); then
        _append_status_kv "Fcitx 5 Akshar IME" "${C_YELLOW}◐ Plugin ready${C_RESET}  ${C_MUTED}(packages missing)${C_RESET}"
    else
        _append_status_kv "Fcitx 5 Akshar IME" "${C_MUTED}○ Not installed${C_RESET}"
    fi

    local fcitx_pid=""
    fcitx_pid="$(pgrep -ox fcitx5 2>/dev/null || true)"
    if [[ -n "$fcitx_pid" ]]; then
        _append_status_kv "Fcitx 5 Daemon" "${C_GREEN}● Running${C_RESET}  ${C_MUTED}(PID $fcitx_pid)${C_RESET}"
    else
        _append_status_kv "Fcitx 5 Daemon" "${C_MUTED}○ Stopped${C_RESET}"
    fi

    if [[ -f "$BUILD_DIR/data/hindi_dict.bin" ]]; then
        local dsz
        dsz="$(_format_bytes "$(_get_path_bytes "$BUILD_DIR/data/hindi_dict.bin")")"
        _append_status_kv "Hindi Trie Dictionary" "${C_GREEN}● Ready${C_RESET}  ${C_MUTED}($dsz · 2.4L words)${C_RESET}"
    else
        _append_status_kv "Hindi Trie Dictionary" "${C_YELLOW}○ Not built${C_RESET}"
    fi
}

select_option() {
    local title="$1"
    local is_main="$2"
    local selected="$3"
    shift 3
    local -a items=("$@")
    local total=${#items[@]}
    local i label desc shortcut key rest

    if (( selected < 0 || selected >= total )); then
        selected=0
    fi

    if [[ ! -t 0 || "$IS_TTY" -eq 0 ]]; then
        ui_section "$title"
        for i in "${!items[@]}"; do
            IFS='|' read -r label desc shortcut <<< "${items[$i]}"
            printf '    [%s] %-34s %s\n' "$shortcut" "$label" "$desc"
        done
        printf '\n    Select: '
        read -r MENU_RESULT || MENU_RESULT="q"
        MENU_INDEX=0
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

    local frame="" line="" nav_tail=""
    if [[ "$is_main" == "1" ]]; then
        printf -v nav_tail '%sq%s Quit' "$C_WHITE" "$C_MUTED"
    else
        printf -v nav_tail '%sEsc%s Back   %sq%s Quit' "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED"
    fi

    while true; do
        frame="${ESC_HOME}"
        printf -v line '\n  %s◆ AKSHAR INPUT TOOLS%s   %sSetup & Maintenance · v%s%s%s\n' \
            "$C_WHITE$C_BOLD" "$C_RESET" "$C_MUTED" "$INSTALLER_VERSION" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"
        printf -v line '  %s%s%s%s\n' "$C_MUTED" "$UI_RULE_LINE" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"

        if [[ "$is_main" == "1" ]]; then
            frame+="$CACHED_STATUS_BLOCK"
        fi

        printf -v line '\n  %s%s%s%s\n' "$C_ACCENT$C_BOLD" "$title" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"

        for i in "${!labels[@]}"; do
            if (( i == selected )); then
                printf -v line '  %s ❯ %s%-2s%s  %-59.59s %s%s\n' \
                    "$C_SEL_BG$C_ACCENT$C_BOLD" "$C_CYAN" "${shortcuts[$i]}" \
                    "$C_WHITE$C_BOLD" "${labels[$i]}" "$C_RESET" "$ESC_CLEAR_EOL"
            else
                printf -v line '     %s%-2s%s  %-59.59s%s%s\n' \
                    "$C_MUTED" "${shortcuts[$i]}" "$C_WHITE" "${labels[$i]}" "$C_RESET" "$ESC_CLEAR_EOL"
            fi
            frame+="$line"
        done

        printf -v line '\n  %sDescription%s%s\n' "$C_ACCENT$C_BOLD" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"
        printf -v line '    %s%s%s%s\n' "$C_WHITE" "${descs[$selected]}" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"

        printf -v line '\n  %s%s%s%s\n' "$C_MUTED" "$UI_RULE_LINE" "$C_RESET" "$ESC_CLEAR_EOL"
        frame+="$line"
        printf -v line '  %s↑/↓%s Move   %sEnter%s Select   %sKey%s Shortcut   %s%s%s%s\n%s' \
            "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED" "$C_WHITE" "$C_MUTED" \
            "$nav_tail" "$C_RESET" "$ESC_CLEAR_EOL" "$ESC_CLEAR_EOS"
        frame+="$line"

        printf '%s' "$frame"

        key=""
        rest=""
        IFS= read -rsn1 key || { printf '\033[?25h'; MENU_RESULT="q"; MENU_INDEX="$selected"; return 0; }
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
        "Complete Akshar Suite|Install both GTK 4 desktop app and Fcitx 5 Hindi IME together.|3" \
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
        1) clear_cache || true; pause_any_key; refresh_status_cache ;;
        2) sync_accent_color || true; pause_any_key; refresh_status_cache ;;
        3) restart_fcitx || true; pause_any_key; refresh_status_cache ;;
        4) run_diagnostics || true; pause_any_key; refresh_status_cache ;;
        5) ui_header "Deployed Files"; show_all_deployments; pause_any_key ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

menu_source() {
    select_option "Source Build" 0 0 \
        "Compile Hindi Trie Dictionary|Rebuild 2.4L-word hindi_dict.bin and deploy to ~/.local/share.|1" \
        "Build Native C++20 Core|Compile libakshar.so and install it to ~/.local/lib.|2" \
        "Build Fcitx 5 Plugin|Compile core and libakshar-fcitx5.so into ~/.local/lib/fcitx5.|3" \
        "Clean Build Artifacts|Remove compiled objects, binaries, __pycache__, and temp logs.|4" \
        "Back|Return to the main menu.|b"

    case "$MENU_RESULT" in
        1) build_dict || true; pause_any_key; refresh_status_cache ;;
        2) build_core || true; pause_any_key; refresh_status_cache ;;
        3) build_fcitx || true; pause_any_key; refresh_status_cache ;;
        4) clean_build || true; pause_any_key; refresh_status_cache ;;
        b|B) return 0 ;;
        q|Q) quit_and_close_terminal ;;
    esac
}

main_menu() {
    refresh_status_cache
    local idx=0
    while true; do
        select_option "Actions" 1 "$idx" \
            "Install|Install GTK 4 desktop app, Fcitx 5 Hindi IME, or full suite.|1" \
            "Uninstall|Remove GTK 4 app, Fcitx 5 IME, or perform full cleanup.|2" \
            "Maintenance|Clear cache, sync accent, restart daemon, or run health check.|3" \
            "Source Build|Compile Hindi Trie dictionary, C++20 core, or Fcitx 5 plugin.|4" \
            "Refresh Status|Re-scan installed components, packages, and Fcitx 5 daemon.|s" \
            "Quit|Close Akshar Input Tools setup and exit terminal.|q"
        idx="$MENU_INDEX"

        case "$MENU_RESULT" in
            1) menu_install ;;
            2) menu_uninstall ;;
            3) menu_maintenance ;;
            4) menu_source ;;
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
  --install-all              Install GTK 4 app and Fcitx 5 Hindi IME
  --install-gtk              Install only the GTK 4 desktop app
  --install-fcitx            Install only the Fcitx 5 input method
  --uninstall-all            Remove the complete Akshar suite
  --uninstall-gtk            Remove the GTK 4 desktop app
  --uninstall-fcitx          Remove the Fcitx 5 integration
  --uninstall-system-fcitx   Remove Fcitx 5 system packages
  --status                   Show live component status
  --diagnostics              Run system health checks
  --clear-cache              Clear transliteration cache
  --sync-accent              Sync desktop accent colour to Fcitx 5 themes
  --restart-fcitx            Restart Fcitx 5 daemon
  --view-deployed, --table   Show deployed files report
  --view-uninstalled         Show uninstallation paths report
  --build-dict               Compile Hindi Trie dictionary
  --build-core               Build native C++20 core engine
  --build-fcitx              Build Fcitx 5 IME plugin
  --clean                    Remove repository build artifacts

Modifiers:
  -y, --yes                  Non-interactive mode (use in-script defaults)
  --summary / --no-summary   Show or hide post-run file tables
  --with-sys-pkgs            Enable system package install & removal
  --no-sys-pkgs              Skip system package install & removal
  --purge-data               Purge app cache & config on uninstall

General:
  -h, --help                 Display this help
  --version                  Display installer version
EOF
}

guard_root() {
    if [[ "$(id -u)" -eq 0 && -n "${SUDO_USER:-}" ]]; then
        ui_header "Privilege Check"
        ui_section "Root Execution Warning"
        printf '    %sRun as your regular user (%s) without sudo:%s ./setup.sh\n' \
            "$C_YELLOW" "$SUDO_USER" "$C_RESET"
        printf '    %sSudo is requested automatically only when system packages are modified.%s\n\n' \
            "$C_MUTED" "$C_RESET"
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
            --with-sys-pkgs)         CLI_INSTALL_SYS_PKGS="yes"; CLI_REMOVE_SYS_PKGS="yes" ;;
            --no-sys-pkgs)           CLI_INSTALL_SYS_PKGS="no"; CLI_REMOVE_SYS_PKGS="no" ;;
            --purge-data)            CLI_PURGE_DATA="yes" ;;
            --status|--install-all|--install-gtk|--install-fcitx|\
            --uninstall-all|--uninstall-gtk|--uninstall-fcitx|--uninstall-system-fcitx|\
            --clear-cache|--sync-accent|--build-dict|--build-core|--build-fcitx|\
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
        --status)                 ui_header "System Status"; refresh_status_cache; printf '%s\n' "$CACHED_STATUS_BLOCK" ;;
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
        --build-core)             build_core ;;
        --build-fcitx)            build_fcitx ;;
        --clean)                  clean_build ;;
        --restart-fcitx)          restart_fcitx ;;
        --diagnostics)            run_diagnostics ;;
        --view-deployed|--table)  ui_header "Deployed Files"; show_all_deployments ;;
        --view-uninstalled)       ui_header "Uninstalled Paths"; show_all_uninstallation_table ;;
    esac
}

main "$@"