# Per-Language Syllable Rules (24 Languages)

Every supported language has its own independent rule file `<code>_rules.cpp` — even when languages share the same script.

- **Implemented (`READY`):** `hi_rules.cpp` (header: `core/headers/rules/hi_rules.h`) — Hindi Devanagari Barahkhadi rules (includes Hindustani/Urdu-loanword nukta mappings `q/z/f/kh/gh/d/dh`).
- **Native digits only (`BASIC`, 22 languages):** `as`, `bn`, `brx`, `doi`, `gu`, `kn`, `ks`, `gom`, `mai`, `ml`, `mni`, `mr`, `ne`, `or`, `pa`, `sa`, `sat`, `sd`, `si`, `ta`, `te`, `ur`.
- **Empty (`MISSING`, 1 language):** `en` (`en_rules.cpp` stays 0 bytes — Roman script).

To implement rules for a language, add `core/headers/rules/<code>_rules.h`, populate `core/src/rules/<code>_rules.cpp`, register it in `core/src/pillars/rule_provider.cpp`, and add its code to `READY_RULE_LANGS` in `src/lang_manager.py`.
