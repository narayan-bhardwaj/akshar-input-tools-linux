# AGENTS.md — Akshar Input Tools (Linux)

Always-on repository rules for coding agents working in `akshar-input-tools-linux`.
For detailed architecture, `AKSHAR5` binary layout, scoring formulas, UI/IME contracts, and `setup.sh` references, read [SKILL.md](.agents/skills/akshar-input-tools/SKILL.md).

## Project Snapshot
- **C++20 Core (`core/`):** Builds `build/core/libakshar.so` with public C ABI in `core/include/akshar.h`.
- **Fcitx 5 IME (`fcitx5/`):** Builds `build/fcitx5/libakshar-fcitx5.so` (registers all 24 languages, hot-reloads `ime.conf`).
- **GTK 4 Desktop App (`src/`):** Python 3 + PyGObject + Libadwaita (`app.py`, `window.py`, `popover.py`, `engine.py`, `lang_manager.py`, `languages.py`).
- **Offline Tools (`tools/`):** `build_dictionary.py`, `build_emoji_dict.py`, and `marisa_dict_compiler.cpp` (`build/tools/marisa_dict_compiler`).
- **Datasets (`data/`):** 24 per-language folders under `data/words/raw/<code>/` and `data/emoji/raw/<code>/`.
- **Deployer (`setup.sh` v3.11):** Unified installer, updater, uninstaller, diagnostics, and Language Manager TUI/CLI.

## Hard Invariants (Never Violate)
1. **Strict `AKSHAR5` binary format:** Validate full 8-byte `"AKSHAR5\0"` magic, `version == 5`, and 64-byte header across `dictionary.cpp`, `marisa_dict_compiler.cpp`, `lang_manager.py`, and `setup.sh` (`_is_akshar5_bin`). Reject `AKSHAR2`/`3`/`4`.
2. **24 separate rule files:** Maintain one `core/src/rules/<code>_rules.cpp` per language even for shared scripts. Keep `core/src/rules/en_rules.cpp` at **0 bytes** (`tests/test_python.py` asserts this).
3. **Language parity:** Keep the 24-language table and 13 `GOOGLE_SUPPORTED_CODES` identical between `core/src/languages.cpp` and `src/languages.py`.
4. **English (`en`) exclusions:** Skip cache/learn/Google API calls for `en`, exclude `cache`/`rules`/`google`/`native_digits` from `en`'s readiness denominator (denominator = `60`), and never delete `emoji_en.bin` while any other language stays enabled.
5. **C ABI / `ctypes` parity:** Any change to structs or signatures in `core/include/akshar.h` must be mirrored identically in `src/engine.py` (`ctypes.Structure`, `required_syms`, `argtypes`, `restype`).
6. **Candidate caps, hidden scores & clean IME:** `max_suggestion_box_size` (`0..10`, default `10`) and `max_emoji_suggestion_size` (`0..10`, default `6`) are strict upper limits (never pad fewer matches). Keep numeric candidate scores hidden in both UIs. Do not show `+N` consensus comments in Fcitx 5 (GTK 4 keeps e.g. `Dict +2`).
7. **Emoji UX & VS16 dedup:** Collapse `\uFE0E`/`\uFE0F` duplicates preferring `FE0F > plain > FE0E` across `build_emoji_dict.py`, `core/src/engine.cpp`, `src/popover.py`, `src/window.py`, and `fcitx5/src/akshar_state.cpp`. In emoji mode, plain `Space`/`Enter`/`Tab` insert selected emoji + 1 space; `Shift+Space`/`Shift+Enter`, letters, digits, and `Esc` dismiss cleanly with no extra space.
8. **GTK 4 corner radii override:** Keep `HARDCODED_SUGGESTION_RADIUS_CSS` at `Gtk.STYLE_PROVIDER_PRIORITY_USER + 1` (`801`) in `src/app.py` (`4px` outer / `2px` inner) and `FALLBACK_ACCENT_CSS` at `PRIORITY_FALLBACK`.
9. **Cache safety:** Never let Google network backfill overwrite learned user picks (`hits > 0`) — use `CacheManager::mergeNetwork()`. Keep `CacheManager::learn()` wrapped in `BEGIN IMMEDIATE` / `COMMIT` / `ROLLBACK`.
10. **`setup.sh` XDG & launcher safety:** Honor `DATA_DIR` (`XDG_DATA_HOME`), `CONFIG_DIR` (`XDG_CONFIG_HOME`), and `CACHE_DIR` (`XDG_CACHE_HOME`) inside `setup.sh`. Inside the single-quoted standalone launcher heredoc, **always** use `APP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/akshar/app"` (never `$DATA_DIR`).
11. **Shared asset & user data safety:** Never delete `dicts/<code>.bin`, `emoji/emoji_<code>.bin`, or per-language models while either GTK 4 App or Fcitx 5 IME uses that language (check live `ime.conf`, `akshar-*.conf`, and `fcitx5/profile`). Never delete user `models/` on uninstall unless `PREF_PURGE_USER_DATA=yes`. Guard `fcitx5-configtool.desktop` removal with `# Managed by Akshar Input Tools`.
12. **Do not touch live installs or branding:** Leave `$HOME/.local/*` and `assets/icon.svg` untouched during routine code edits unless explicitly requested. Keep `setup.sh` edits strictly anchored (never unanchored substring replacements).

## Quick Verification
Run from repo root after edits (expect 0 errors and 0 warnings):

```bash
bash -n setup.sh && bash -n bin/akshar-input-tools
python3 -m py_compile src/*.py tools/*.py tests/test_python.py
mkdir -p build/tools build/tests
make -s -C core clean && make -s -C core
make -s -C fcitx5 clean && make -s -C fcitx5
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wpedantic tools/marisa_dict_compiler.cpp -o build/tools/marisa_dict_compiler -lmarisa
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wpedantic tests/test_core.cpp -o build/tests/test_core -Lbuild/core -Wl,-rpath,"$PWD/build/core" -lakshar -lsqlite3 -lmarisa -pthread
LD_LIBRARY_PATH="$PWD/build/core" ./build/tests/test_core
LD_LIBRARY_PATH="$PWD/build/core" python3 -m unittest -v tests/test_python.py
```

Note: `src/engine.py` searches `~/.local/lib/libakshar.so` before `build/core/libakshar.so`. When testing un-deployed changes to `core/`, run Python with an isolated `HOME` / `XDG_DATA_HOME` if a live install exists.
