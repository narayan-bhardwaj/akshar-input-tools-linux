# Akshar Input Tools for Fcitx 5 (अक्षर इनपुट टूल्स - Fcitx5)

A native, lightweight system-wide **Fcitx 5 Input Method Engine** for phonetic transliteration in Hindi and other Indic languages. It brings Google Input Tools transliteration and real-time floating **Suggestion Box** directly into every application on Linux (browsers, text editors, chat apps, terminals, office suites, etc.).

Powered by local SQLite offline caching shared with the standalone Akshar GTK app.

---

## ✨ Features

- **System-Wide Floating Suggestion Box**: As you type English phonetics anywhere on Linux (e.g. `namaste`), Fcitx 5's native candidate popup window appears right at your cursor with 5 candidates (e.g. `1. नमस्ते  2. नमसते  3. नामस्ते ...`).
- **Identical Keyboard Shortcuts**:
  - **`Space`**: Commits candidate #1 (default) + space.
  - **`1` - `5`**: Commits that numbered candidate directly.
  - **`Down / Up Arrow`**: Highlights and navigates candidates in the suggestion box.
  - **`Enter`**: Commits the currently selected candidate.
  - **`Escape`**: Dismisses the suggestions and keeps the raw English word.
  - **`Ctrl + G` or `F12`**: Instant in-engine toggle between Transliteration Mode and Normal English typing.
- **Shared Zero-Latency SQLite Cache**:
  - Uses the same cache database at `~/.cache/akshar-input-tools/cache.sqlite3` as the Akshar GTK app.
  - Previously typed words transliterate instantaneously with zero network latency, even completely offline.
- **13 Indic Languages Supported**:
  - Hindi (हिंदी), Marathi (मराठी), Gujarati (ગુજરાતી), Bengali (বাংলা), Punjabi (ਪੰਜਾਬੀ), Tamil (தமிழ்), Telugu (తెలుగు), Kannada (ಕನ್ನಡ), Malayalam (മലയാളം), Urdu (اردو), Nepali (नेपाली), Sanskrit (संस्कृतम्), Odia (ଓଡ଼ିଆ).
- **Wayland & X11 Native**: Built upon Fcitx 5's native C++ architecture, rendering seamlessly across all Wayland compositors (GNOME, KDE Plasma, Sway, Hyprland) and X11 desktop environments.

---

## 🚀 Installation

### 1. Ensure Fcitx 5 is installed

If you don't have Fcitx 5 installed on your Linux system yet, install it via your distribution package manager:

- **Arch Linux / CachyOS / Manjaro**:
  ```bash
  sudo pacman -S fcitx5 fcitx5-gtk fcitx5-qt
  ```

- **Ubuntu / Debian / Linux Mint**:
  ```bash
  sudo apt install fcitx5 fcitx5-frontend-gtk4 fcitx5-frontend-gtk3 fcitx5-frontend-qt5
  ```

- **Fedora**:
  ```bash
  sudo dnf install fcitx5 fcitx5-gtk fcitx5-qt
  ```

### 2. Configure Environment Variables (if not already set)

Make sure applications route input through Fcitx. Add the following to `~/.profile`, `~/.bashrc`, or `/etc/environment`:

```bash
export GTK_IM_MODULE=fcitx
export QT_IM_MODULE=fcitx
export XMODIFIERS=@im=fcitx
```

### 3. Build & Install Akshar Fcitx 5

Run the automated installer script:

```bash
cd fcitx5
./install.sh
```

*(Or manually with `make && make install`. It installs directly to `~/.local/lib/fcitx5/` and `~/.local/share/fcitx5/` without needing root).*

### 4. Enable in Fcitx 5

Running `./setup.sh --install-fcitx` (or `./setup.sh --install-all`) automatically adds **Akshar (`akshar-hi`)** to `~/.config/fcitx5/profile` and activates it via D-Bus.

---

## ⌨️ How to Use

1. Click into any text field or app (Firefox, Chrome, VS Code, LibreOffice, Discord, etc.).
2. Switch to Akshar using your Fcitx trigger shortcut (default: **`Ctrl + Space`** or **`Super + Space`**).
3. Type English phonetics (e.g., `kya haal hai`):
   - Typing `kya` pops up:
     ```
     1. क्या  2. क्याा  3. किया  4. क्याे  5. kya
     ```
   - Press **`Space`** -> commits `क्या `.
   - Type `haal` -> pops up:
     ```
     1. हाल  2. हल  3. हाल़  4. हाला  5. haal
     ```
   - Press **`Space`** -> commits `हाल `.
   - Type `hai` -> pops up:
     ```
     1. है  2. हैं  3. हाई  4. हाय  5. hai
     ```
   - Press **`Space`** -> commits `है `.
   - Result: **क्या हाल है **!

---

## 📁 File Structure

```text
fcitx5/
├── addon/
│   └── akshar.conf               # Fcitx 5 addon registration
├── inputmethod/
│   ├── akshar-hi.conf            # Hindi
│   ├── akshar-mr.conf            # Marathi
│   ├── akshar-gu.conf            # Gujarati
│   └── ... (13 languages)
├── src/
│   ├── akshar_cache.h/.cpp       # SQLite offline cache (shared with GTK app)
│   ├── akshar_fetcher.h/.cpp     # Google Input Tools HTTPS client (libcurl)
│   ├── akshar_state.h/.cpp       # Per-window composition state & suggestion box
│   └── akshar_engine.h/.cpp      # Fcitx 5 InputMethodEngineV2 lifecycle & hooks
├── Makefile                      # Standard Makefile
├── build.sh                      # One-click build script
├── install.sh                    # One-click installer & Fcitx reload script
└── README.md                     # Documentation
```
