---
name: akshar-input-tools
description: >-
  Detailed architecture, AKSHAR5 binary layout, weighted scoring & readiness %
  formulas, emoji/VS16 contracts, GTK 4 & Fcitx 5 UI/key rules, setup.sh CLI
  reference, build/test commands, and troubleshooting guide for Akshar Input
  Tools Linux. Use when modifying transliteration pillars, dictionaries, emoji
  prediction, scoring/readiness, GTK 4 UI, Fcitx 5 plugin, tools, tests, or
  setup.sh in this repository.
---

# Akshar Input Tools — Detailed Project Skill

See root [AGENTS.md](../../../AGENTS.md) for concise always-on rules.

## 1. Repository Map
- `core/` — Native C++20 engine (`build/core/libakshar.so`):
  - `core/include/akshar.h` — Public C ABI shared by Python (`ctypes`) and Fcitx 5.
  - `core/headers/languages.h`, `core/src/languages.cpp` — 24-language table, Google support check, `normalizeLangId()` (suffix check `-t-i0-und`), `stripLangSubtag()`.
  - `core/headers/language_registry.h`, `core/src/language_registry.cpp` — Lazy per-language `LanguagePack` cache (`dict`, `emojiDict`, `rules`, `ai`). Disk I/O runs **outside** `mutex_`; write lock guards only `packs_.emplace()`.
  - `core/headers/scorer.h`, `core/src/scorer.cpp` — Weighted multi-pillar candidate ranker & `#1` lock.
  - `core/headers/pillars/`:
    - `cache.h` / `core/src/pillars/cache.cpp` — Shared SQLite cache (WAL mode, `candidate_hits` JSON column, automatic migration, `BEGIN IMMEDIATE` transactions, `mergeNetwork()`, escaped `LIKE` in `countForLang()`).
    - `dictionary.h` / `core/src/pillars/dictionary.cpp` — In-memory fallback trie + zero-copy `mmap` (`MAP_PRIVATE`, RAII `MmapGuard`) `AKSHAR5` reader (`lookup()`, `lookupScored()`, `predict()`, `binaryWordCount()`, `fallbackKeyCount()`).
    - `fetcher.h` / `core/src/pillars/fetcher.cpp` — Thread-local `libcurl` Google Input Tools HTTP client with 1 MiB response cap and atomic cancel flag.
    - `rule_provider.h` / `core/src/pillars/rule_provider.cpp` — Factory mapping `hi` (`tier=3`), 22 Indic/Sinhala digit providers (`tier=1`), and `en` (`nullptr`).
    - `ai_provider.h` — `IAiProvider` interface + `probeAiModelPath()` (runtime inference planned in Phase 4).
  - `core/headers/rules/digit_util.h` — Shared `mapAsciiDigits()` helper used by 22 non-Hindi rule files.
  - `core/src/rules/<code>_rules.cpp` — 24 isolated per-language files (`hi_rules.cpp` uses lazy `addLazy()` lambdas + exact `swastik`/`swastika`/`svastik`/`svastika` match; `en_rules.cpp` is **0 bytes**).
  - `core/src/lexicons/hi_lexicon.cpp` — Built-in 583-word Hindi fallback lexicon when `hi.bin` is absent.
  - `core/headers/util/json_util.h` — Strict UTF-8 JSON parser/serializer (surrogate pairs, rejects embedded NULs, `serializeStringUintMap()` / `parseStringUintMap()`).
- `fcitx5/` — Native Fcitx 5 C++ plugin (`build/fcitx5/libakshar-fcitx5.so`):
  - `fcitx5/headers/akshar_engine.h`, `fcitx5/src/akshar_engine.cpp` — Registers all 24 `akshar-<code>` IMs and owns `aliveFlag_` + `coreHandle_`.
  - `fcitx5/headers/akshar_state.h`, `fcitx5/src/akshar_state.cpp` — Per-IC buffer, `ime.conf` hot-reload (`mtime_ns`, `inode`, `size`), single-pass `akshar_rank_candidates_for_word()` ranking, async Google API updates with `lockedFirst`, clean vertical candidate list (no `+N` badges), and Option B horizontal emoji mode.
  - `fcitx5/themes/akshar-{light,dark}/` — Vertical candidate themes synced to desktop accent color.
- `src/` — GTK 4 / Libadwaita Python frontend:
  - `src/app.py` — `AksharApplication`, `FALLBACK_ACCENT_CSS` (`PRIORITY_FALLBACK`), `assets/style.css` (`PRIORITY_APPLICATION`), and `HARDCODED_SUGGESTION_RADIUS_CSS` (`PRIORITY_USER + 1`).
  - `src/engine.py` — `ctypes` bridge (`required_syms` checked at import), `_BoundedAsyncPool` (`MAX_PENDING=16`, `WORKERS=2`), `_closing` flag + `1.5s` `urllib` timeout, and pure-Python fallback scorer matching core weights.
  - `src/lang_manager.py` — Config paths (`XDG_*`), 6-pillar status (`PILLAR_ORDER`), `compute_readiness_score()`, `_configured_fcitx_lang_codes()` (unions `ime.conf`, `akshar-*.conf`, `fcitx5/profile`), safe reference-checked asset cleanup, and CLI (`list-json`, `get-gtk`, `set-gtk`, `get-fcitx`, `set-fcitx`, `apply-fcitx`, `installed-langs`, `clear-cache`).
  - `src/languages.py` — 24 languages + 13 `GOOGLE_SUPPORTED_CODES` (`hi`, `mr`, `gu`, `bn`, `pa`, `ta`, `te`, `kn`, `ml`, `ur`, `ne`, `sa`, `or`).
  - `src/popover.py` — `SuggestionBox` (`Gtk.Box` overlay): vertical word list (`set_ranked_suggestions()`, `selected_text`, measured width, `Dict +2` badges, hidden scores) and horizontal emoji bar (strictly right of cursor line, drops below or flips above if bottom clips).
  - `src/window.py` — `MainWindow`: editor card, 3-zone status bar (`words · chars · emojis` with grapheme-aware `_count_emojis()` skipping VS15), keyboard handler (`_NUMBER_KEYS`, plain `Ctrl+G`/`F12`, modifier guards, `begin_user_action`/`end_user_action`), per-language Preferences subpages (5 toggleable pillar switches + native digits + emoji + clear recents with live readiness `%` refresh), background `apply_fcitx_languages()`.
- `tools/`:
  - `build_dictionary.py` — Raw TSV (`data/words/raw/<code>/`) → deterministic Roman keys → `AKSHAR5` `<code>.bin` (`ROMANIZERS` currently has `"hi"`).
  - `build_emoji_dict.py` — Raw TSV (`data/emoji/raw/<code>/emoji.tsv`) + optional `--cldr-dir` JSON → VS16 dedup (`FE0F > plain > FE0E`) → `AKSHAR5` `emoji_<code>.bin`.
  - `marisa_dict_compiler.cpp` — Atomic `mkstemp` + `fchmod(0644)` + `rename()` compiler outputting `AKSHAR5` binary tries.
- `data/`:
  - `data/words/raw/<code>/` — 24 language folders (`hi/hindi_words_with_freq.tsv`: 239,709 words).
  - `data/emoji/raw/<code>/emoji.tsv` — All 24 languages (16 CLDR-based + 8 starter TSVs: `brx`, `doi`, `gom`, `ks`, `mai`, `mni`, `sa`, `sat`).
- `assets/` — `ai.svg`, `api.svg`, `dictionary.svg`, `recents.svg`, `rule.svg`, `icon.svg`, `style.css`.
- `tests/` — `test_core.cpp` (unique temp dirs via `makeUniqueTempPath()`) and `test_python.py` (24 tests covering builder, fallback engine, lang_manager, GTK CSS/emoji count, and isolated `setup.sh` runs).
- `akshar-input-tools.desktop` — Template used by `setup.sh` (substitutes `Exec=`).
- `bin/akshar-input-tools` — Repo launcher script (`src/main.py` or `python3 -m src.app`).
- `Containerfile` — Ubuntu 24.04 dev/test container (handles pre-existing UID/GID `1000` `ubuntu` user).

## 2. `AKSHAR5` Binary Format
- **64-byte header (`AksharMarisaHeader`, packed LE):**
  - `magic[8]` = `"AKSHAR5\0"`, `version` = `5`
  - `num_keys`, `num_words` (`<= 0x00FFFFFF`), `total_entries` (max 10/key), `marisa_size`
  - 4-byte aligned offsets: `key_offsets_offset`, `key_freqs_offset`, `cand_pool_offset`, `cand_pool_size`, `word_offsets_offset`, `word_pool_offset`, `word_pool_size`, `reserved[8]`
- **Sections:**
  - Serialized `marisa::Trie` of Roman keys (or normalized emoji keywords)
  - `AksharDeltaBlock64` (132 bytes: `uint32_t base` + `uint16_t deltas[64]`) for `num_keys + 1` offsets
  - `uint32_t key_freqs[num_keys]` — exact per-key top-candidate frequency (used by `predict()`)
  - `cand_pool` — per key: `uint8_t count` + `count * (uint24 LE word_id + uint8_t qfreq)`
    - `qfreq = quantizeLogFreq(freq)` using ceiling `1,000,000` (`0` when input `freq == 0`; `lookupScored()` does NOT boost `0` to `1.0`)
  - `AksharDeltaBlock64` for `num_words + 1` offsets
  - Contiguous raw UTF-8 `word_pool` (zero-copy `std::string_view` slicing from `mmap`)
- **Size reference:** Hindi `hi.bin` is **`15.63 MB`** (`16,389,112` bytes, 239,676 unique words, 754,730 keys, 871,988 entries).
- **Strict rejection:** `AKSHAR4`, `AKSHAR3`, `AKSHAR2`, truncated headers, misaligned offsets, overflowing counts, and `AKSHAR5X` are rejected by both C++ and Python/`setup.sh`.

## 3. Weighted Candidate Scoring & Language Readiness `%`
### Runtime Word Ranking (`core/src/scorer.cpp` & `src/engine.py` fallback)
- Pillar weights: `WEIGHT_RECENT=0.35`, `WEIGHT_AI=0.30`, `WEIGHT_DICT=0.22`, `WEIGHT_GOOGLE=0.20`, `WEIGHT_RULES=0.13`.
- Consensus boost: `final = baseSum * (1.0 + 0.15 * (agreeCount - 1))`.
- `normalizeRecentFreq(hits, rankIdx)`:
  - `hits == 0` → `0.15 * rankDecay` (stays below 1 explicit pick `~0.289`)
  - `hits > 0` → `min(1.0, log1p(hits) / log1p(10)) * rankDecay`
- `dict` scores in `core/src/engine.cpp` are normalized relative to the queried key's max `normFreq` so top dictionary entries retain full `0.22` weight vs Google API `0.20`.
- `lockedFirst`: pinned at index `0` during async Google API arrivals so pressing `Space` never commits a surprise swap.
- Tie-breaking: exact `score` → `agreeCount` → `bestWeight` → `firstSeenOrder` (NaN clamped to `0.0`).
- UI display: numeric scores strictly hidden. GTK 4 shows top source badge + extra count (e.g. `Dict +2`); Fcitx 5 shows clean candidate text only.

### Language Readiness `%` (`src/lang_manager.py`)
- Point caps (non-`en` total = **`100`**):
  - `cache`: `5` (`log1p(rows) / log1p(500)`)
  - `dict`: `30` (binary `log1p(words) / log1p(250000)`; fallback capped at `20`, min `5`)
  - `rules`: `20` (tier `0→0`, `1→4`, `2→12`, `3→20`)
  - `google`: `10` (when supported & ready)
  - `ai`: `25` (tier `0→0`, `1→12`, `2→18`, `3→25`)
  - `features` (6th pillar): `10` = CLDR emoji (`0→0`, `1→2`, `2→5`) + native digits (`5`)
- **English (`en`) denominator = `60`:** excludes `cache` (`5`), `rules` (`20`), `google` (`10`), and `native_digits` (`5`). Keeps `dict` (`30`) + `ai` (`25`) + `emoji_cldr` (`5`).
- `emoji_tier` reflects real binary presence (`0` if neither `emoji_<code>.bin` nor `emoji_en.bin` fallback is loaded).
- Language Manager UI (`setup.sh` + GTK/IME Preferences): shows `XX%` next to language names and **6 rows** (`Recents Cache`, `Dictionary`, `Syllable Rules`, `Google API`, `AI Model`, `Features`) with `● Yes` / `○ No` bubbles below.
- Sample baseline scores: `hi ~72%`, `mr 24%`, `sa 21%`, `en 8%`.

## 4. GTK 4 & Fcitx 5 Keyboard / UI Contracts
- **Word suggestion box (`max_suggestion_box_size`, `0..10`, default `10`):**
  - `0` hides popup and silently commits ranked `#1` on `Space`/`Enter`.
  - `Space` / `Enter` (`Return`/`KP_Enter`): commit highlighted candidate + **1 space** (triggers emoji bar if word isn't pure digits).
  - `1–9`, `0`: commit candidates `#1–#10` + 1 space (ignored while typing pure digits so numeric typing works).
  - `↑` / `↓`: navigate. `Esc`: dismiss and keep raw English word + 1 space (not stored in recents).
- **Horizontal emoji bar (`max_emoji_suggestion_size`, `0..10`, default `6`):**
  - `←` / `→`: select (default `#1`).
  - Plain `Space` / `Enter` / `Tab`: insert selected emoji + **1 space** (`"नमस्ते 🙏 "`).
  - `Shift+Space` / `Shift+Enter`, letters (`a–z`), digits (`0–9`), or other keys: dismiss without extra space and pass key through.
  - `Esc`: dismiss and consume key (no extra space).
  - GTK 4 positioning: strictly right of cursor line (`x + cursor_w + 6`, vertically centered); drops below (`y + 4`) on right overflow; flips above if bottom clips. Fcitx 5 uses `CandidateLayoutHint::Horizontal`.
- **Toggle shortcut:** plain `Ctrl+G` (no Shift/Alt/Super) or unmodified `F12`.
- **GTK 4 copy shortcut:** `Ctrl+Shift+C`.
- **GTK 4 hardcoded CSS radii:** `4px` outer box, `2px` inner row/emoji selection loaded at `Gtk.STYLE_PROVIDER_PRIORITY_USER + 1` (`801`).

## 5. `setup.sh` Key Details & CLI
- Honors `DATA_DIR` (`XDG_DATA_HOME`), `CONFIG_DIR` (`XDG_CONFIG_HOME`), `CACHE_DIR` (`XDG_CACHE_HOME`), `TMPDIR`.
- Standalone launcher heredoc **must** stay `APP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/akshar/app"`.
- Shared helpers: `_normalize_lang_code()`, `_detect_fcitx_addon_dirs()` (multiarch/`lib64`/pkg-config), `_query_languages_tsv()` (`\x1e` field separator, `\x1f` pillar sub-separator), `_is_akshar5_bin()` (full 8-byte magic + v5 + 64-byte header).
- Atomic same-FS swaps for standalone GTK app dir, launcher, and Fcitx 5 themes.
- Stops Fcitx 5 **before** deploying configs/themes so daemon shutdown cannot overwrite disk configs.
- `quit_and_close_terminal()` exits cleanly with `0` (never sends `SIGHUP` to `$PPID`).
- Common flags: `--install-all`, `--install-gtk`, `--install-fcitx`, `--uninstall-all`, `--uninstall-gtk`, `--uninstall-fcitx`, `--uninstall-system-fcitx`, `--status`, `--lang-status [code]`, `--diagnostics`, `--clear-cache`, `--sync-accent`, `--restart-fcitx`, `--view-deployed` (`--table`), `--view-uninstalled`, `--build-dict --lang <code>|all`, `--build-emoji --lang <code>|all`, `--build-core`, `--build-fcitx`, `--clean`, `--gtk-langs <csv>`, `--fcitx-langs <csv>`, `--purge-data`, `--with-sys-pkgs`/`--no-sys-pkgs`, `--summary`/`--no-summary`, `--clean-build`/`--no-clean-build`, `-y`/`--yes`, `--help`, `--version`.
- Note: `argparse` `help=` strings in `src/lang_manager.py` must escape `%` (use `"percent"` or `%%`) so Python 3.14 `argparse` never crashes on `list-json --help`!

## 6. Build, Test & Verification Workflow
Run from repository root:

```bash
# 1. Static checks
bash -n setup.sh && bash -n bin/akshar-input-tools
test "$(stat -c '%s' core/src/rules/en_rules.cpp)" -eq 0
python3 -m py_compile src/*.py tools/*.py tests/test_python.py

# 2. Clean builds (expect 0 errors, 0 warnings)
mkdir -p build/tools build/tests
make -s -C core clean && make -s -C core
make -s -C fcitx5 clean && make -s -C fcitx5
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wpedantic tools/marisa_dict_compiler.cpp -o build/tools/marisa_dict_compiler -lmarisa
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wpedantic tests/test_core.cpp -o build/tests/test_core -Lbuild/core -Wl,-rpath,"$PWD/build/core" -lakshar -lsqlite3 -lmarisa -pthread

# 3. Tests & emoji rebuild
LD_LIBRARY_PATH="$PWD/build/core" ./build/tests/test_core
python3 tools/build_emoji_dict.py --lang all
LD_LIBRARY_PATH="$PWD/build/core" python3 -m unittest -v tests/test_python.py

# 4. Optional live-isolated check (when ~/.local/lib/libakshar.so exists)
TMPH="$(mktemp -d)" && HOME="$TMPH" XDG_DATA_HOME="$TMPH/.local/share" LD_LIBRARY_PATH="$PWD/build/core" python3 -c 'from src.engine import TransliterationEngine; e=TransliterationEngine(); print(e._lib._name); e.close()' && rm -rf "$TMPH"
```

## 7. Known Gotchas & Pitfalls
- **`libakshar.so` search order:** `src/engine.py` prefers `~/.local/lib/libakshar.so` before `build/core/libakshar.so`. Always double-check `eng._lib._name` when debugging repo C++ changes on a machine with a live install.
- **No `!important` in GTK 4 CSS:** GTK 4 rejects `!important` (`Junk at end of value`). Use `Gtk.STYLE_PROVIDER_PRIORITY_USER + 1` in `src/app.py` instead.
- **No `outline-radius` in GTK 4 CSS:** Invalid property in GTK 4.
- **Bash `IFS=$'\t'`:** Never use tab as a field delimiter when fields can be empty; use `\x1e` (already used in `_query_languages_tsv()`).
- **VS16 counting & dedup:** `src/window.py:_count_emojis()` must skip explicit `0xFE0E` (VS15) and Indic ZWJ sequences (like `र्‍य`).
