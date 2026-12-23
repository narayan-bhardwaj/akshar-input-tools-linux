# Per-Language Raw Dictionary Data

Each supported language has its own subdirectory `data/words/raw/<code>/`:

- `hi/` — Hindi raw dataset (`hindi_words_with_freq.tsv`, `distinct_hindi_words.txt`)
- Other 23 language folders (`as/`, `bn/`, `brx/`, `doi/`, `en/`, `gu/`, `kn/`, `ks/`, `gom/`, `mai/`, `ml/`, `mni/`, `mr/`, `ne/`, `or/`, `pa/`, `sa/`, `sat/`, `sd/`, `si/`, `ta/`, `te/`, `ur/`) are ready for future datasets.

## Expected Dataset Format
Drop `<lang>_words_with_freq.tsv` or `words_with_freq.tsv` inside `data/words/raw/<code>/` (tab-separated UTF-8: `word<TAB>frequency`, optional header `word<TAB>freq`).

## Compiling Per-Language MARISA Tries
```bash
python3 tools/build_dictionary.py --lang hi     # -> build/data/dicts/hi.bin
python3 tools/build_dictionary.py --lang all    # -> builds every ready language folder
```

Currently only Hindi (`hi`) has raw data and a native-script romanizer registered in `tools/build_dictionary.py`.
