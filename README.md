# Akshar Input Tools (अक्षर इनपुट टूल्स)

Phonetic transliteration engine and input suite for Indian languages on Linux. Akshar Input Tools provides real-time candidate suggestions and is available in two distinct modes:

1. **System-Wide Fcitx 5 Input Method (`fcitx5/`)**:
   - Type in Hindi (and additional Indic languages registered by the engine plugin) across any Linux application (browsers, LibreOffice, IDEs, chat apps, terminals).
   - **Offline-first** — powered by a local **2.4 Lakh word MARISA Trie dictionary**, algorithmic **Syllabic Engine** (Barahkhadi rules), and shared SQLite recents cache. Optional Google Input Tools API suggestions are enabled by default and can be toggled off anytime in the GTK 4 app Preferences (`Fcitx 5 Input Method`).
   - Real-time floating vertical candidate box with accent-synced light and dark themes.

2. **Standalone GTK 4 Desktop Application (`src/`)**:
   - A dedicated transliteration editor and writing notepad for desktop Linux.
   - **Hindi**: Powered by the full offline engine (`AKSHAR5` MARISA Trie + Syllabic Rules + Learned Recents) with optional Google API suggestions.
   - **23 Other Languages**: Full 24-language support across GTK 4 App and Fcitx 5 IME (12 Indic languages with Google Input Tools API + local SQLite recents cache, 22 languages with native digits, and 24 languages with emoji predictions).
   - One-click clipboard copy (`Ctrl + Shift + C`) and visual source badges (`Recent`, `Dict`, `Rule`, `API`, `AI`, plus `+N` consensus count in GTK 4).

---

## 🏛 Architecture & How It Works

### Language Architecture Scope

| Component | Scope & Language Coverage | Offline / Online | Engine Mechanism |
| :--- | :--- | :---: | :--- |
| **Fcitx 5 IME** | **Selected languages deployed by `setup.sh`** (plugin registers all 24 languages) | Offline-first + Optional Online | 2.4L MARISA Trie + C++ Syllabic Engine + Local SQLite Cache + toggleable Google API |
| **GTK 4 App** | **Selected languages** (24 supported) | Offline + Online | `AKSHAR5` MARISA Trie + Syllable Rules + SQLite Recents + toggleable Google API + Emoji |
| **GTK 4 App** | **24 Languages** (13 Google-supported incl. `hi`) | Hybrid / Cached | Weighted multi-pillar scorer + Language Readiness `%` (6-pillar UI) |

---

### The Offline Hindi Engine Pipeline (`core/`)

For Hindi, keystrokes are processed locally on the CPU in microseconds through a 3-tier offline pipeline implemented in native C++20 (`libakshar.so`):

```
                        [ Keystroke (e.g. "namaste") ]
                                       │
                                       ▼
                       ┌───────────────────────────────┐
                       │    libakshar.so (C++ Core)    │
                       └───────────────────────────────┘
                                       │
            ┌──────────────────────────┼──────────────────────────┐
            │                          │                          │
            ▼                          ▼                          ▼
   ┌─────────────────┐        ┌──────────────────┐       ┌─────────────────┐
   │ Learned Recents │        │  2.4L Word Trie  │       │ Syllabic Engine │
   │ (SQLite, ~0ms)  │        │ (MARISA, ~3µs)   │       │ (Rules, ~1µs)   │
   └─────────────────┘        └──────────────────┘       └─────────────────┘
            │                          │                          │
            └──────────────────────────┼──────────────────────────┘
                                       ▼
                       ┌───────────────────────────────┐
                       │     Deduplicated Candidates   │
                       │    1. नमस्ते   2. नमसते ...   │
                       └───────────────────────────────┘
                                       │
                 ┌─────────────────────┴─────────────────────┐
                 ▼                                           ▼
   [ Fcitx 5 Candidate Window ]                 [ GTK 4 Suggestion Popover ]
```

1. **Tier 1 — Learned Recents Cache (`~/.cache/akshar-input-tools/cache.sqlite3`) · ~0ms**:
   - Remembers previously chosen words and elevates frequently used words to Candidate #1 automatically.
   - Shared between both the Fcitx 5 IME and the GTK app.

2. **Tier 2 — Per-Language MARISA Trie (`~/.local/share/akshar/dicts/<code>.bin`, e.g. `hi.bin`) · ~3µs**:
   - Serialized memory-mapped MARISA succinct LOUDS Trie (Hindi currently compiled from 240,000+ distinct vocabulary words) with precomputed frequency weights.
   - Performs exact and prefix lookups in microseconds with zero network calls.

3. **Tier 3 — Algorithmic Syllabic Engine (Barahkhadi Rules) · ~1µs**:
   - Pure mathematical finite-state machine in C++ implementing Devanagari phonetics.
   - Generates exact vowel matras (ा, ि, ी, ु, ू, े, ै, ो, ौ), halants (्), anusvara (ं), visarga (ः), nuktas (़), and conjunct consonants (e.g., `ksha` ➔ `क्ष`, `gya` ➔ `ज्ञ`, `shrr` ➔ `श्रृ`).
   - Guarantees correct transliteration even for words, names, or slang not present in the dictionary.

*(In the GTK 4 application, a background libcurl worker also fetches Google API suggestions for non-Hindi languages or as an optional 4th tier for Hindi).*

---

### Project Structure

```
akshar-input-tools-linux/
├── assets/                     # SVG icons & GTK 4 CSS styling
│   ├── icon.svg                # Application vector icon
│   └── style.css               # GTK 4 suggestion box theme
├── bin/                        # In-repo development launcher
│   └── akshar-input-tools      # Repo-relative launcher (setup.sh installs a standalone copy to ~/.local/share/akshar/app)
├── core/                       # Native C++20 Core Engine (libakshar.so)
│   ├── include/akshar.h        # Public C API header
│   ├── headers/                # Internal .h headers (mirrors src/)
│   ├── src/engine.cpp          # Public C API & pipeline orchestrator
│   ├── src/language_registry.cpp # Lazy per-language LanguagePack loader
│   ├── src/languages.cpp       # 24-language metadata
│   ├── src/pillars/            # Shared infra: cache, dictionary, fetcher, rule_provider
│   ├── src/lexicons/           # Per-language fallback lexicons (hi_lexicon.cpp only for now)
│   ├── src/rules/              # 24 per-language rule files (hi_rules.cpp active; 22 digit rules; en_rules.cpp empty)
│   └── Makefile                # Core compilation -> build/core/
├── data/                       # Dictionary & emoji source datasets
│   ├── words/raw/              # 24 per-language word dataset folders (hi/ currently populated)
│   └── emoji/raw/              # 24 per-language emoji TSV folders (16 CLDR + 8 core starter)
├── build/                      # Out-of-source build outputs (ignored by Git)
│   ├── core/                   # Compiled libakshar.so & objects
│   ├── data/dicts/             # Compiled per-language <lang>.bin MARISA Tries (e.g. hi.bin)
│   ├── data/emoji/             # Compiled per-language emoji_<lang>.bin AKSHAR5 tries
│   ├── fcitx5/                 # Compiled libakshar-fcitx5.so & objects
│   └── tools/                  # Compiled marisa_dict_compiler binary
├── fcitx5/                     # Native Fcitx 5 C++ Plugin
│   ├── addon/akshar.conf       # Fcitx 5 addon definition
│   ├── headers/                # Fcitx 5 plugin .h headers
│   ├── inputmethod/            # Input method configuration
│   ├── src/                    # Fcitx 5 engine & state .cpp sources
│   ├── themes/                 # Vertical candidate themes (Light & Dark)
│   └── Makefile                # Plugin build rules -> build/fcitx5/
├── src/                        # GTK 4 Desktop Application (Python 3)
│   ├── __init__.py
│   ├── app.py                  # GTK Application entry & style loader
│   ├── engine.py               # Ctypes bridge to libakshar.so
│   ├── lang_manager.py         # Multi-language config, pillar status & safe asset cleanup
│   ├── languages.py            # 24 language definitions
│   ├── main.py                 # App launcher module
│   ├── popover.py              # Floating suggestion list & horizontal emoji bar
│   └── window.py               # Editor window, Preferences & per-language controls
├── tests/                      # C++ core & Python unit tests
├── tools/                      # Offline build tools
│   ├── build_dictionary.py     # Compiles data/words/raw/<code>/ -> build/data/dicts/<code>.bin
│   ├── build_emoji_dict.py     # Compiles data/emoji/raw/<code>/ -> build/data/emoji/emoji_<code>.bin
│   └── marisa_dict_compiler.cpp# AKSHAR5 MARISA binary trie serializer
├── main.py                     # Thin repository launcher delegating to src.main
├── Containerfile               # Ubuntu 24.04 dev/test container definition
├── akshar-input-tools.desktop  # Desktop entry template
├── LICENSE
└── setup.sh                    # Unified setup & maintenance suite (v3.11)
```

---

## 🚀 Installation & Setup

Akshar Input Tools comes with a unified setup script (`setup.sh`) that manages installation, dependencies, and configuration.

### 1. Interactive Setup Menu

```bash
chmod +x setup.sh
./setup.sh
```

The interactive menu features:
- **Arrow-Key Navigation**: Use `↑` / `↓` or `k` / `j` to browse, `Enter` to select, or press shortcut keys directly (`1`, `2`, `3`, `4`, `5`, `s`, `q`).
- **Upfront Preferences**: Asks preferences (package removal, cache purge, summary tables) **before** execution starts.
- **Single Continuous Progress Bar**: All operations run quietly on a single animated line from 0% to 100%.
- **Live Status Dashboard**: Displays real-time status of installed components, Fcitx 5 daemon, and dictionary health.

### 2. Direct CLI Commands

You can run any operation directly using CLI flags:

```bash
# Complete Suite (GTK 4 App + Fcitx 5 Hindi IME):
./setup.sh --install-all

# Install only Fcitx 5 Hindi Input Method:
./setup.sh --install-fcitx

# Install only the standalone GTK 4 Desktop Application:
./setup.sh --install-gtk

# System health audit & component status:
./setup.sh --status
./setup.sh --diagnostics

# View installed files table with disk sizes:
./setup.sh --view-deployed

# Sync desktop accent color to Fcitx 5 vertical theme:
./setup.sh --sync-accent

# Clear transliteration SQLite cache:
./setup.sh --clear-cache

# Manage language readiness % & 6-pillar status:
./setup.sh --lang-status
./setup.sh --lang-status hi

# Build dictionary / emoji dictionaries / core / plugin:
./setup.sh --build-dict --lang hi
./setup.sh --build-emoji --lang all
./setup.sh --build-core
./setup.sh --build-fcitx

# Uninstallation / cleanup:
./setup.sh --uninstall-gtk
./setup.sh --uninstall-fcitx
./setup.sh --uninstall-system-fcitx
./setup.sh --uninstall-all
./setup.sh --restart-fcitx
./setup.sh --clean

# Run `./setup.sh --help` for all flags (`--gtk-langs`, `--fcitx-langs`, `--purge-data`, `-y`, etc.).
```

---

## ⌨️ How to Use

### Mode 1: Typing with Fcitx 5 (System-Wide)

1. Open any text field or application (Chrome, VS Code, LibreOffice, Terminal, Discord, etc.).
2. Switch input method to **Akshar (Hindi)** using **`Super + Space`** (or **`Ctrl + Space`**).
3. Type English phonetics:
   - Type `namaste` ➔ The candidate popup appears:
     ```text
     1. नमस्ते   2. नमसते   3. नामस्ते   4. namaste
     ```
   - Press **`Space`** ➔ Commits **`नमस्ते `** and adds a space.
   - Type `bharat` ➔
     ```text
     1. भारत    2. भरत    3. भारता    4. bharat
     ```
   - Press **`Space`** ➔ Commits **`भारत `**.
4. Press **`Ctrl + G`** or **`F12`** to temporarily toggle between Hindi transliteration and regular English typing.

### Mode 2: Standalone GTK 4 Application

1. Open **Akshar Input Tools** from your application launcher or run `akshar-input-tools` in a terminal.
2. Select your desired language from the dropdown (Hindi, Marathi, Gujarati, etc.).
3. Type in the editor. Suggestions pop up under your cursor in real time.
4. Press **`Ctrl + Shift + C`** to copy the entire text to your system clipboard.

---

## 🎹 Keyboard Shortcuts

| Shortcut | Context | Action |
| :--- | :--- | :--- |
| **`Super + Space`** | System-Wide | Switch between US Keyboard & Akshar Hindi IME |
| **`Ctrl + G` / `F12`** | System-Wide & App | Toggle Transliteration ON / OFF |
| **`Space`** | Candidate Box | Commit Candidate #1 and insert space |
| **`1` – `9` / `0`** | Candidate Box | Commit candidates #1–#10 directly |
| **`↓` / `↑`** | Candidate Box | Navigate through suggestions |
| **`Enter`** | Candidate Box | Commit highlighted candidate + space (triggers inline emoji bar; no newline) |
| **`Escape`** | Candidate Box | Dismiss suggestions & keep raw English word (+ trailing space) |
| **`Ctrl + Shift + C`** | GTK 4 App | Copy all editor text to clipboard |

---

## 🌐 Supported Languages Breakdown

| Language | Script | Fcitx 5 IME | GTK 4 App | Transliteration Engine |
| :--- | :--- | :---: | :---: | :--- |
| **Hindi (हिंदी)** | Devanagari | ✔ (`akshar-hi`) | ✔ | **100% Offline** (2.4L MARISA Trie + Syllabic Engine + Recents Cache) + Google API |
| **Marathi (मराठी)** | Devanagari | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Gujarati (ગુજરાતી)** | Gujarati | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Bengali (বাংলা)** | Bengali | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Punjabi (ਪੰਜਾਬੀ)** | Gurmukhi | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Tamil (தமிழ்)** | Tamil | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Telugu (తెలుగు)** | Telugu | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Kannada (ಕನ್ನಡ)** | Kannada | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Malayalam (മലയാളം)** | Malayalam | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Urdu (اردو)** | Nastaliq/Arabic | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Nepali (नेपाली)** | Devanagari | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Sanskrit (संस्कृतम्)** | Devanagari | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |
| **Odia (ଓଡ଼ିଆ)** | Odia | — | ✔ | Google Input Tools API + Local SQLite Recents Cache |

---

## 📦 System Dependencies

### Supported Distributions:
- **Arch Linux / Manjaro / CachyOS / EndeavourOS** (`pacman`)
- **Debian 13+ / Ubuntu 24.04+ / Linux Mint 22+ / Pop!_OS 24.04+** (`apt` — GTK 4 Preferences/About dialogs require Libadwaita >= 1.5)
- **Fedora / RHEL / AlmaLinux / Rocky** (`dnf`)
- **openSUSE Tumbleweed / Leap** (`zypper`)

### Runtime Dependencies:
- **Fcitx 5**: `fcitx5`, `fcitx5-gtk`, `fcitx5-qt`
- **GTK 4 Application**: Python 3, `gtk4`, `libadwaita`, `python-gobject` (PyGObject)

### Build Dependencies (Source Compilation):
- `g++` (C++20 compliant), `make`, `pkg-config`
- `libcurl`, `sqlite3`, and `marisa` (`libmarisa-dev` / `marisa-devel` / `marisa`) development libraries
- **Fcitx 5 development headers** (`fcitx5` on Arch; `libfcitx5core-dev`, `libfcitx5utils-dev`, `libfcitx5config-dev` on Debian/Ubuntu; `fcitx5-devel` on Fedora/openSUSE) — only needed when compiling the Fcitx 5 plugin

---

## 📜 License & Credits

- **Author**: Narayan Bhardwaj
- **License**: GNU Affero General Public License v3.0 (AGPLv3)
- **Dedication**: Dedicated with devotion at the Lotus Feet of Pujya Gurudev Sant Shri Asharamji Bapu.
