# Akshar Input Tools (अक्षर इनपुट टूल्स)

Phonetic transliteration engine and input suite for Indian languages on Linux. Akshar Input Tools provides real-time candidate suggestions and is available in two distinct modes:

1. **System-Wide Fcitx 5 Input Method (`fcitx5/`)**:
   - Type in Hindi across any Linux application (browsers, LibreOffice, IDEs, chat apps, terminals).
   - **Exclusively Hindi (`akshar-hi`)** — **100% Offline & Private**.
   - Powered by a local **2.4 Lakh word MARISA Trie dictionary** and a pure algorithmic **Syllabic Engine** (Barahkhadi rules). Zero internet connection required.
   - Real-time floating vertical candidate box with accent-synced light and dark themes.

2. **Standalone GTK 4 Desktop Application (`src/`)**:
   - A dedicated transliteration editor and writing notepad for desktop Linux.
   - **Hindi**: Powered by the full offline engine (2.4L Trie + Syllabic Rules + Learned Recents) with optional Google API suggestions.
   - **12 Other Indic Languages**: Marathi, Gujarati, Bengali, Punjabi, Tamil, Telugu, Kannada, Malayalam, Urdu, Nepali, Sanskrit, and Odia (powered by Google Input Tools API with local SQLite caching).
   - One-click clipboard copy (`Ctrl + Shift + C`) and visual candidate engine badges (`[R]`, `[D]`, `[S]`, `[G]`).

---

## 🏛 Architecture & How It Works

### Language Architecture Scope

| Component | Scope & Language Coverage | Offline / Online | Engine Mechanism |
| :--- | :--- | :---: | :--- |
| **Fcitx 5 IME** | **Hindi Only (`akshar-hi`)** | **100% Offline** | 2.4L MARISA Trie + C++ Syllabic Engine + Local SQLite Cache |
| **GTK 4 App** | **Hindi** | Offline + Online | MARISA Trie + Syllabic Rules + SQLite Recents + Google API |
| **GTK 4 App** | **12 Regional Languages** (Marathi, Gujarati, Bengali, Punjabi, Tamil, Telugu, Kannada, Malayalam, Urdu, Nepali, Sanskrit, Odia) | Online (Cached) | Google Input Tools API + Local SQLite Recents Cache |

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

2. **Tier 2 — 2.4 Lakh Word MARISA Trie (`~/.local/share/akshar/hindi_dict.bin`) · ~3µs**:
   - Serialized memory-mapped MARISA succinct LOUDS Trie compiled from 240,000+ distinct Hindi vocabulary words (7.4L+ phonetic keys in ~1.8 MB) with precomputed frequency weights.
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
├── bin/                        # Binary launchers
│   └── akshar-input-tools      # Dynamic environment loader & app launcher
├── core/                       # Native C++20 Core Engine (libakshar.so)
│   ├── include/akshar.h        # C API header
│   ├── src/barahkhadi.cpp      # Devanagari Syllabic state machine
│   ├── src/cache.cpp           # SQLite3 caching layer
│   ├── src/dictionary.cpp      # Memory-mapped MARISA Trie search engine
│   ├── src/engine.cpp          # Candidate aggregator
│   ├── src/fetcher.cpp         # Async cURL API client
│   └── Makefile                # Core compilation -> build/core/
├── data/                       # Dictionary source datasets
│   └── raw/                    # Raw Hindi vocabulary & frequency lists
├── build/                      # Out-of-source build outputs (ignored by Git)
│   ├── core/                   # Compiled libakshar.so & objects
│   ├── data/                   # Compiled hindi_dict.bin MARISA Trie (~28.5 MB)
│   ├── fcitx5/                 # Compiled libakshar-fcitx5.so & objects
│   └── tools/                  # Compiled marisa_dict_compiler binary
├── fcitx5/                     # Native Fcitx 5 C++ Plugin
│   ├── addon/akshar.conf       # Fcitx 5 addon definition
│   ├── inputmethod/            # Hindi input method configuration
│   ├── src/                    # Fcitx 5 engine & state C++ sources
│   ├── themes/                 # Vertical candidate themes (Light & Dark)
│   └── Makefile                # Plugin build rules -> build/fcitx5/
├── src/                        # GTK 4 Desktop Application (Python 3)
│   ├── app.py                  # GTK Application entry & style loader
│   ├── engine.py               # Ctypes bridge to libakshar.so
│   ├── languages.py            # 13 Indic language definitions
│   ├── popover.py              # Real-time floating suggestion box
│   └── window.py               # Editor window & controls
├── tools/                      # Offline build tools
│   ├── build_dictionary.py     # Compiles raw dataset -> build/data/hindi_dict.bin
│   └── marisa_dict_compiler.cpp# MARISA binary trie serializer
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
- **Arrow-Key Navigation**: Use `↑` / `↓` or `k` / `j` to browse, `Enter` to select, or press shortcut keys directly (`1`, `2`, `3`, `4`, `s`, `q`).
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

# Uninstallation:
./setup.sh --uninstall-all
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
| **`1` – `5`** | Candidate Box | Commit that numbered candidate directly |
| **`↓` / `↑`** | Candidate Box | Navigate through suggestions |
| **`Enter`** | Candidate Box | Commit highlighted candidate |
| **`Escape`** | Candidate Box | Dismiss suggestions & keep raw English word |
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
- **Debian / Ubuntu / Linux Mint / Pop!_OS** (`apt`)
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
