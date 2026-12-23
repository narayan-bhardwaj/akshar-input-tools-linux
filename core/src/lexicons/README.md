# Per-Language Fallback Lexicons

Hardcoded seed lexicons live here — separate from the generic MARISA trie loader (`core/headers/pillars/dictionary.h` + `core/src/pillars/dictionary.cpp`).

- `hi_lexicon.cpp` (header: `core/headers/lexicons/hi_lexicon.h`) — 583-word Hindi fallback lexicon (used when `hi.bin` is absent).

To add a fallback lexicon for another language (e.g. `mr`, `ur`, `bn`), add `core/headers/lexicons/<code>_lexicon.h` and `core/src/lexicons/<code>_lexicon.cpp`, add the `.cpp` file to `LEXICON_SRCS` in `core/Makefile`, and wire it up in `core/src/language_registry.cpp`.
