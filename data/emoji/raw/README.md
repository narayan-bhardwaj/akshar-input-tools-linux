# Per-Language Raw Emoji Data

Each supported language has its own folder `data/emoji/raw/<code>/`:

- **CLDR-supported languages (16):** `as`, `bn`, `en`, `gu`, `hi`, `kn`, `ml`, `mr`, `ne`, `or`, `pa`, `sd`, `si`, `ta`, `te`, `ur`.
  - Pre-populated from official Unicode CLDR annotations (plus curated Hinglish/starter keywords for `hi` and `en`).
  - Run `python3 tools/build_emoji_dict.py --lang all --cldr-dir <path>` to re-merge updated Unicode CLDR annotations JSON files when needed.
- **Non-CLDR languages (8):** `brx`, `doi`, `gom`, `ks`, `mai`, `mni`, `sa`, `sat`.
  - **Note:** *Not much optimized — curated core emojis only; falls back to `emoji_en.bin` for full Unicode coverage.*

## TSV Format
UTF-8 tab-separated: `keyword<TAB>emoji<TAB>frequency` (lines starting with `#` are ignored).

## Compile
```bash
python3 tools/build_emoji_dict.py --lang hi     # -> build/data/emoji/emoji_hi.bin
python3 tools/build_emoji_dict.py --lang all    # -> builds every populated folder
```
