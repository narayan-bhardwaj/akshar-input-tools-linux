#!/usr/bin/env python3
"""
Akshar Input Tools - Per-Language AKSHAR5 MARISA Trie Dictionary Compiler
Reads raw word frequency TSVs from data/words/raw/<code>/, generates deterministic
Roman phonetic variants, and compiles AKSHAR5 binaries -> build/data/dicts/<code>.bin
via tools/marisa_dict_compiler.cpp.
"""

import os
import sys
import re
import unicodedata
import argparse
from pathlib import Path
from collections import defaultdict
from typing import Callable, Dict, List, Optional

_REPO_ROOT = Path(__file__).resolve().parent.parent
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))
from src.languages import VALID_LANG_CODES  # noqa: E402

DEV_VOWELS = {
    'अ': 'a', 'आ': 'aa', 'इ': 'i', 'ई': 'ee', 'उ': 'u', 'ऊ': 'oo',
    'ऋ': 'ri', 'ए': 'e', 'ऐ': 'ai', 'ओ': 'o', 'औ': 'au',
    'ऑ': 'o', 'ऍ': 'e',
}

DEV_MATRAS = {
    'ा': 'a', 'ि': 'i', 'ी': 'ee', 'ु': 'u', 'ू': 'oo',
    'ृ': 'ri', 'े': 'e', 'ै': 'ai', 'ो': 'o', 'ौ': 'au',
    'ॉ': 'o', 'ॅ': 'e',
}

DEV_CONSONANTS = {
    'क': 'k', 'ख': 'kh', 'ग': 'g', 'घ': 'gh', 'ङ': 'ng',
    'च': 'ch', 'छ': 'chh', 'ज': 'j', 'झ': 'jh', 'ञ': 'ny',
    'ट': 't', 'ठ': 'th', 'ड': 'd', 'ढ': 'dh', 'ण': 'n',
    'त': 't', 'थ': 'th', 'द': 'd', 'ध': 'dh', 'न': 'n',
    'प': 'p', 'फ': 'ph', 'ब': 'b', 'भ': 'bh', 'म': 'm',
    'य': 'y', 'र': 'r', 'ल': 'l', 'व': 'v',
    'श': 'sh', 'ष': 'sh', 'स': 's', 'ह': 'h', 'ळ': 'l',
}

NUKTA_CHAR = '\u093c'
NUKTA_MAP = {
    'क': 'q',
    'ख': 'kh',
    'ग': 'gh',
    'ज': 'z',
    'ड': 'd',
    'ढ': 'dh',
    'फ': 'f',
}


LABIAL_CONSONANTS = ('प', 'फ', 'ब', 'भ', 'म')


def _romanize_primary(chars: List[str], labial_nasal: str = 'm') -> str:
    n = len(chars)
    primary = []

    i = 0
    while i < n:
        c = chars[i]
        cons = None
        next_idx = i + 1

        # Multi-codepoint conjunct consonants (share post-consonant matra/halant/visarga/schwa logic)
        if i + 2 < n and c in ('ष', 'श') and chars[i + 1] == '्' and chars[i + 2] == 'ठ':
            cons = 'shth'
            next_idx = i + 3
        elif i + 2 < n and c in ('ष', 'श') and chars[i + 1] == '्' and chars[i + 2] == 'ट':
            cons = 'sht'
            next_idx = i + 3
        elif i + 2 < n and c == 'श' and chars[i + 1] == '्' and chars[i + 2] == 'र':
            cons = 'shr'
            next_idx = i + 3
        elif i + 2 < n and c == 'ज' and chars[i + 1] == '्' and chars[i + 2] == 'ञ':
            cons = 'gy'
            next_idx = i + 3
        elif i + 2 < n and c == 'क' and chars[i + 1] == '्' and chars[i + 2] == 'ष':
            cons = 'ksh'
            next_idx = i + 3
        elif c in DEV_CONSONANTS:
            if i + 1 < n and chars[i + 1] == NUKTA_CHAR and c in NUKTA_MAP:
                cons = NUKTA_MAP[c]
                next_idx = i + 2
            elif i + 1 < n and chars[i + 1] == NUKTA_CHAR:
                cons = DEV_CONSONANTS[c]
                next_idx = i + 2
            else:
                cons = DEV_CONSONANTS[c]
                next_idx = i + 1

        if cons is not None:
            if next_idx < n:
                nxt = chars[next_idx]
                if nxt == '्':  # Halant
                    primary.append(cons)
                    i = next_idx + 1
                elif nxt in DEV_MATRAS:
                    primary.append(cons)
                    primary.append(DEV_MATRAS[nxt])
                    i = next_idx + 1
                elif nxt in ('ं', 'ँ'):
                    nasal = labial_nasal if (
                        nxt == 'ं' and next_idx + 1 < n and chars[next_idx + 1] in LABIAL_CONSONANTS
                    ) else 'n'
                    primary.append(cons + 'a')
                    primary.append(nasal)
                    i = next_idx + 1
                elif nxt == 'ः':
                    primary.append(cons + 'a')
                    primary.append('h')
                    i = next_idx + 1
                elif nxt in DEV_CONSONANTS or nxt in DEV_VOWELS:
                    # Inherent Hindi schwa
                    primary.append(cons + 'a')
                    i = next_idx
                else:
                    primary.append(cons)
                    i = next_idx
            else:
                # Word-final consonant (Hindi schwa deletion)
                primary.append(cons)
                i = next_idx
        elif c in DEV_VOWELS:
            primary.append(DEV_VOWELS[c])
            i += 1
        elif c in DEV_MATRAS:
            primary.append(DEV_MATRAS[c])
            i += 1
        elif c in ('्', NUKTA_CHAR):
            i += 1
        elif c in ('ं', 'ँ'):
            nasal = labial_nasal if (
                c == 'ं' and i + 1 < n and chars[i + 1] in LABIAL_CONSONANTS
            ) else 'n'
            primary.append(nasal)
            i += 1
        elif c == 'ः':
            primary.append('h')
            i += 1
        else:
            if not unicodedata.combining(c):
                primary.append(c)
            i += 1

    return ''.join(primary).lower()


def _add_basic_variants(key: str, variants: set) -> None:
    if not key:
        return
    variants.add(key)
    # 1. 'ee' <-> 'i' (e.g. kee <-> ki, bhee <-> bhi)
    if 'ee' in key:
        variants.add(key.replace('ee', 'i'))
    # 2. 'oo' <-> 'u' (e.g. roop <-> rup)
    if 'oo' in key:
        variants.add(key.replace('oo', 'u'))
    # 3. 'v' <-> 'w' (e.g. swagat <-> svagat, vande <-> wande)
    if 'v' in key:
        variants.add(key.replace('v', 'w'))
    # 4. 'men' <-> 'mein' <-> 'me'
    if key == 'men':
        variants.add('mein')
        variants.add('me')


def romanize_hindi_words(word: str) -> List[str]:
    """
    Phonologically convert a Devanagari Hindi word to Roman transliteration keys.
    Returns primary key first followed by deterministic common spelling variants.
    """
    norm_word = unicodedata.normalize('NFC', word.strip())
    if not norm_word:
        return []

    chars = list(norm_word)
    base_key = _romanize_primary(chars, labial_nasal='m')
    if not base_key:
        return []
    clean_base = ''.join(c for c in base_key if 'a' <= c <= 'z')
    if not clean_base:
        return []

    variants = set()
    _add_basic_variants(base_key, variants)
    alt_nasal = _romanize_primary(chars, labial_nasal='n')
    if alt_nasal and alt_nasal != base_key:
        _add_basic_variants(alt_nasal, variants)

    # 5. Exact whole-word 'naheen' / 'nahin' -> 'nahi'
    if base_key in ('naheen', 'nahin'):
        variants.add('nahin')
        variants.add('nahi')
    # 6. Nukta/loanword consonant equivalences (j <-> z, ph <-> f, q <-> k, gh <-> g only for ग़)
    has_gh_nukta = ('ग' + NUKTA_CHAR) in norm_word
    for v in list(variants):
        if 'j' in v:
            variants.add(v.replace('j', 'z'))
        if 'z' in v:
            variants.add(v.replace('z', 'j'))
        if 'ph' in v:
            variants.add(v.replace('ph', 'f'))
        if 'f' in v:
            variants.add(v.replace('f', 'ph'))
        if 'q' in v:
            variants.add(v.replace('q', 'k'))
        if 'gh' in v and has_gh_nukta:
            variants.add(v.replace('gh', 'g'))
    # 7. 'shth' cluster spelling variants (avoid doubling trailing 'a' on words like श्रेष्ठा)
    for v in list(variants):
        if 'shth' in v:
            variants.add(v.replace('shth', 'sth'))
            variants.add(re.sub(r'shth(?!a)', 'shtha', v))
            variants.add(re.sub(r'shth(?!a)', 'stha', v))
            variants.add(v.replace('shth', 'hsth'))
        if 'shr' in v:
            variants.add(v.replace('shr', 'sr'))
    # 8. Hindi Medial Schwa Deletion (supports digraphs like padhana -> padhna; keeps -ah endings intact)
    for v in list(variants):
        m = re.sub(
            r'([aeiou](?:kh|gh|chh|ch|jh|th|dh|ph|bh|sh|[b-df-hj-np-tv-z]))a((?:kh|gh|chh|ch|jh|th|dh|ph|bh|sh|[b-df-hj-np-tv-z])(?!$)|(?:kh|gh|chh|ch|jh|th|dh|ph|bh|sh|[b-df-gj-np-tv-z])$)',
            r'\1\2',
            v,
        )
        if m != v:
            variants.add(m)
            if 'shr' in m:
                variants.add(m.replace('shr', 'sr'))
            if 'shth' in m:
                variants.add(re.sub(r'shth(?!a)', 'stha', m))
                variants.add(m.replace('shth', 'sth'))
    # 9. 'shreshth' metathesis & common spellings (avoid doubling trailing 'a')
    for v in list(variants):
        if 'shreshth' in v:
            variants.add(re.sub(r'shreshth(?!a)', 'srehstha', v))
            variants.add(re.sub(r'shreshth(?!a)', 'sreshtha', v))
            variants.add(v.replace('shreshth', 'sreshth'))
            variants.add(re.sub(r'shreshth(?!a)', 'shrestha', v))
            variants.add(v.replace('shreshth', 'srehsth'))
            variants.add(re.sub(r'shreshth(?!a)', 'shreshtha', v))
    # 10. Word-final 'a' additions for Sanskrit stems (skip visarga words like प्रातः / अतः / नमः)
    if len(base_key) >= 3 and base_key[-1] not in 'aeiou' and not norm_word.endswith('ः'):
        variants.add(base_key + 'a')

    # Keep only lowercase ASCII keys in deterministic order with primary key first
    clean_base = ''.join(c for c in base_key if 'a' <= c <= 'z')
    cleaned_set = set()
    for var in variants:
        cleaned = ''.join(c for c in var if 'a' <= c <= 'z')
        if cleaned:
            cleaned_set.add(cleaned)

    ordered = []
    if clean_base and clean_base in cleaned_set:
        ordered.append(clean_base)
        cleaned_set.remove(clean_base)
    ordered.extend(sorted(cleaned_set))
    return ordered


def compile_marisa_binary(roman_to_words: dict, output_path: str):
    """Compile sorted Roman key -> candidate list into AKSHAR5 MARISA binary trie via C++ compiler."""
    import subprocess
    import tempfile

    tools_dir = Path(__file__).resolve().parent
    repo_dir = tools_dir.parent
    compiler_src = tools_dir / "marisa_dict_compiler.cpp"
    compiler_dir = repo_dir / "build" / "tools"
    compiler_bin = compiler_dir / "marisa_dict_compiler"

    if not compiler_bin.exists() or compiler_src.stat().st_mtime > compiler_bin.stat().st_mtime:
        compiler_dir.mkdir(parents=True, exist_ok=True)
        print(">> Building C++ MARISA Trie compiler tool...")
        tmp_bin = compiler_dir / f"marisa_dict_compiler.tmp.{os.getpid()}"
        try:
            subprocess.run(
                ["g++", "-O2", "-std=c++20", "-Wall", "-Wextra", str(compiler_src), "-lmarisa", "-o", str(tmp_bin)],
                check=True,
            )
            os.replace(tmp_bin, compiler_bin)
        finally:
            if tmp_bin.exists():
                tmp_bin.unlink()

    def _sanitize_field(val: str) -> str:
        return val.replace("\x00", "").replace("\t", " ").replace("\r", " ").replace("\n", " ").replace("\x1e", " ").replace("\x1f", " ").strip()

    with tempfile.NamedTemporaryFile("w", encoding="utf-8", suffix=".tsv", delete=False) as tmp:
        tmp_path = tmp.name
        for rk in sorted(roman_to_words.keys()):
            clean_rk = _sanitize_field(str(rk))
            if not clean_rk:
                continue
            cands = roman_to_words[rk]
            dedup = {}
            for w, freq in cands:
                clean_w = _sanitize_field(str(w))
                if not clean_w:
                    continue
                if clean_w not in dedup or freq > dedup[clean_w]:
                    dedup[clean_w] = freq
            sorted_cands = sorted(dedup.items(), key=lambda x: (-x[1], x[0]))[:10]
            if not sorted_cands:
                continue
            payload = "\x1e".join(f"{w}\x1f{min(max(freq, 0), 0xFFFFFFFF)}" for w, freq in sorted_cands)
            tmp.write(f"{clean_rk}\t{payload}\n")

    try:
        subprocess.run([str(compiler_bin), tmp_path, str(output_path)], check=True)
    finally:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)


ROMANIZERS: Dict[str, Callable[[str], List[str]]] = {
    "hi": romanize_hindi_words,
}


def find_raw_dataset(repo_root: Path, lang_code: str) -> Optional[Path]:
    """Locate the raw frequency TSV inside data/words/raw/<lang_code>/."""
    clean = lang_code.strip().lower().split("-", 1)[0]
    if not clean or "/" in clean or "\\" in clean or ".." in clean:
        return None
    lang_dir = repo_root / "data" / "words" / "raw" / clean
    candidates = [
        lang_dir / f"{clean}_words_with_freq.tsv",
        lang_dir / "words_with_freq.tsv",
    ]
    if clean == "hi":
        candidates.insert(0, lang_dir / "hindi_words_with_freq.tsv")
    for path in candidates:
        if path.is_file():
            return path
    return None


def build_language_dict(
    lang_code: str,
    dataset_path: Path,
    out_dir: Path,
    max_words: int = 0,
    write_tsv: bool = False,
) -> Path:
    """Compile a single language's raw TSV into out_dir/<lang_code>.bin."""
    romanizer = ROMANIZERS.get(lang_code)
    if romanizer is None:
        supported = ", ".join(sorted(ROMANIZERS.keys()))
        raise ValueError(
            f'No romanizer registered for language "{lang_code}" yet (currently supported: {supported}).'
        )
    if not dataset_path.is_file():
        raise FileNotFoundError(f"Dataset file not found at {dataset_path}")

    out_dir.mkdir(parents=True, exist_ok=True)
    bin_path = out_dir / f"{lang_code}.bin"

    print(f">> [{lang_code}] Parsing dataset: {dataset_path}")

    roman_to_words = defaultdict(list)
    line_count = 0
    unique_words = set()

    with open(dataset_path, 'r', encoding='utf-8') as f:
        first_line = f.readline()
        if not first_line.lstrip("\ufeff").strip().lower().startswith("word\t"):
            f.seek(0)

        for line in f:
            parts = line.strip().split('\t')
            if not parts or not parts[0]:
                continue

            word = parts[0].strip()
            try:
                freq = int(parts[1]) if len(parts) > 1 else 100
            except ValueError:
                freq = 100

            unique_words.add(word)
            line_count += 1

            for rk in romanizer(word):
                roman_to_words[rk].append((word, freq))

            if max_words > 0 and line_count >= max_words:
                break

    print(
        f">> [{lang_code}] Processed {len(unique_words):,} unique words "
        f"across {len(roman_to_words):,} distinct Roman phonetic keys."
    )

    print(f">> [{lang_code}] Compiling MARISA Trie -> {bin_path}")
    compile_marisa_binary(roman_to_words, str(bin_path))

    if write_tsv:
        tsv_lexicon_path = out_dir / f"{lang_code}_lexicon.tsv"
        print(f">> [{lang_code}] Writing clean Lexicon TSV to {tsv_lexicon_path}...")
        with open(tsv_lexicon_path, 'w', encoding='utf-8') as out_f:
            out_f.write(f"# Akshar Input Tools Lexicon ({lang_code})\n")
            out_f.write("# latin_key\tcandidates\tfrequency\n")
            for rk, cands in sorted(roman_to_words.items()):
                dedup = {}
                for w, freq in cands:
                    if w not in dedup or freq > dedup[w]:
                        dedup[w] = freq
                sorted_cands = sorted(dedup.items(), key=lambda x: (-x[1], x[0]))[:10]
                if not sorted_cands:
                    continue
                top_words = [w for w, _ in sorted_cands]
                top_freq = min(max(sorted_cands[0][1], 0), 0xFFFFFFFF)
                out_f.write(f"{rk}\t{','.join(top_words)}\t{top_freq}\n")

        tsv_size_mb = os.path.getsize(tsv_lexicon_path) / (1024 * 1024)
        print(f"✓ [{lang_code}] Lexicon TSV written ({tsv_size_mb:.2f} MB)")

    return bin_path


def main():
    repo_root = Path(__file__).resolve().parent.parent
    default_output_dir = repo_root / "build" / "data" / "dicts"

    parser = argparse.ArgumentParser(description="Akshar Per-Language Dictionary Compiler (MARISA Trie)")
    parser.add_argument(
        "--lang",
        default="hi",
        help="Target language ISO code (e.g. hi) or 'all' to build every ready folder under data/words/raw/<code>/"
    )
    parser.add_argument(
        "--dataset",
        default="",
        help="Optional explicit path to raw frequency TSV (only for single-language builds)"
    )
    parser.add_argument(
        "--output-dir",
        default=str(default_output_dir),
        help="Directory to output compiled <lang>.bin MARISA tries (default: build/data/dicts)"
    )
    parser.add_argument(
        "--max-words",
        type=int,
        default=0,
        help="Limit word count for testing (0 = process all words)"
    )
    parser.add_argument(
        "--write-tsv",
        action="store_true",
        help="Also write human-readable <lang>_lexicon.tsv debug dump into output-dir"
    )
    args = parser.parse_args()

    out_dir = Path(args.output_dir)
    lang_arg = args.lang.strip().lower().split("-", 1)[0]

    if lang_arg == "all":
        if args.dataset:
            print("Error: --dataset cannot be combined with --lang all")
            sys.exit(1)
        built = 0
        for code in VALID_LANG_CODES:
            dataset = find_raw_dataset(repo_root, code)
            if dataset is None:
                continue
            if code not in ROMANIZERS:
                print(f"! [{code}] Skipping dataset {dataset}: no romanizer registered yet.")
                continue
            build_language_dict(code, dataset, out_dir, args.max_words, args.write_tsv)
            built += 1
        if built == 0:
            print("Error: No buildable raw language datasets found under data/words/raw/<code>/.")
            sys.exit(1)
        print(f"\n🎉 MARISA Dictionary compilation complete ({built} language(s))!")
        return

    if lang_arg not in VALID_LANG_CODES:
        print(f'Error: Unknown language code "{args.lang}"')
        sys.exit(1)

    dataset_path = Path(args.dataset) if args.dataset else find_raw_dataset(repo_root, lang_arg)
    if dataset_path is None:
        print(
            f'Error: No raw dataset found for language "{lang_arg}" '
            f"(expected data/words/raw/{lang_arg}/{lang_arg}_words_with_freq.tsv or words_with_freq.tsv)."
        )
        sys.exit(1)

    try:
        build_language_dict(lang_arg, dataset_path, out_dir, args.max_words, args.write_tsv)
    except (FileNotFoundError, ValueError) as exc:
        print(f"Error: {exc}")
        sys.exit(1)

    print("\n🎉 MARISA Dictionary compilation complete!")


if __name__ == "__main__":
    main()
