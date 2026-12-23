# Akshar Input Tools for Fcitx 5 (अक्षर इनपुट टूल्स - Fcitx5)

A native, lightweight system-wide **Fcitx 5 Input Method Engine** for phonetic transliteration in Hindi and other Indic languages across Linux applications (browsers, text editors, chat apps, terminals, office suites, etc.).

Powered by the shared C++20 `libakshar.so` core library: local SQLite recents cache, per-language MARISA Trie dictionaries (`dicts/<code>.bin`, currently `hi.bin` for Hindi), per-language syllable rules (`core/src/rules/hi_rules.cpp`), and optional debounced Google Input Tools API suggestions (toggleable in the GTK 4 app Preferences).

---

## ✨ Features

- **System-Wide Floating Suggestion Box**: As you type English phonetics anywhere on Linux (e.g. `namaste`), Fcitx 5's native vertical candidate popup appears right at your cursor.
- **Keyboard Shortcuts**:
  - **`Space`**: Commits the highlighted candidate (default #1) + space.
  - **`1` – `9` / `0`**: Commits candidates #1–#10 directly + space.
  - **`Down / Up Arrow`**: Highlights and navigates candidates in the suggestion box.
  - **`Enter`**: Commits the currently selected candidate + space (and triggers emoji suggestions).
  - **`Escape`**: Dismisses the suggestions and commits the raw English word + space.
  - **`Ctrl + G` or `F12`**: Instant toggle between Transliteration Mode and regular English typing.
- **Shared SQLite Recents Cache**:
  - Uses `~/.cache/akshar-input-tools/cache.sqlite3` (or `$XDG_CACHE_HOME/akshar-input-tools/cache.sqlite3`), shared with the GTK 4 desktop app.
- **Wayland & X11 Native**: Uses Fcitx 5's native C++ plugin architecture with accent-synced `akshar-light` and `akshar-dark` vertical candidate themes.

---

## 🚀 Installation

Recommended: use the unified root installer from the repository root:

```bash
./setup.sh --install-fcitx
# or complete suite (GTK 4 app + Fcitx 5 IME):
./setup.sh --install-all
```

Manual build from the repository root (after installing Fcitx 5, `libcurl`, `sqlite3`, and `marisa` dev packages):

```bash
make -C core
mkdir -p ~/.local/lib ~/.local/share/akshar/dicts ~/.local/share/akshar/emoji
install -m 755 build/core/libakshar.so ~/.local/lib/libakshar.so
python3 tools/build_dictionary.py --lang hi
install -m 644 build/data/dicts/hi.bin ~/.local/share/akshar/dicts/hi.bin
python3 tools/build_emoji_dict.py --lang all
install -m 644 build/data/emoji/emoji_*.bin ~/.local/share/akshar/emoji/
make -C fcitx5 && make -C fcitx5 install
```

`setup.sh` automatically configures `~/.config/fcitx5/profile` (preserving existing input methods), deploys `akshar-light` / `akshar-dark` themes, and starts Fcitx 5.

---

## ⌨️ How to Use

1. Click into any text field or application.
2. Switch to **Akshar (Hindi)** with **`Super + Space`** (or your configured Fcitx 5 trigger key).
3. Type English phonetics (e.g. `namaste`, `bharat`, `kya haal hai`) and press **`Space`**, **`Enter`**, or **`1`–`9`/`0`** to commit.
4. Use **`Ctrl + G`** or **`F12`** to toggle Akshar transliteration ON/OFF temporarily.

---

## 📁 File Structure

```text
fcitx5/
├── addon/
│   └── akshar.conf               # Fcitx 5 addon registration
├── headers/
│   ├── akshar_engine.h           # Fcitx 5 InputMethodEngineV2 header
│   └── akshar_state.h            # Per-window composition state header
├── inputmethod/
│   └── akshar-hi.conf            # Hindi input method definition (plugin registers 24 languages)
├── src/
│   ├── akshar_state.cpp          # Per-window composition state, debouncing, candidate & emoji bar
│   └── akshar_engine.cpp         # Fcitx 5 InputMethodEngineV2 lifecycle & hooks
├── themes/
│   ├── akshar-dark/              # Obsidian dark vertical candidate theme
│   └── akshar-light/             # Clean light vertical candidate theme
├── Makefile                      # Builds ../build/fcitx5/libakshar-fcitx5.so
└── README.md                     # Documentation
```
