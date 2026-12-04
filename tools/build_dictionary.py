#!/usr/bin/env python3
"""
Akshar Input Tools - High Performance Dictionary Compiler
Builds MARISA Trie (hindi_dict.bin) from 2.4 Lakh Hindi Word Dataset.
"""

import os
import sys
import re
import struct
import unicodedata
import argparse
from pathlib import Path
from collections import defaultdict
from typing import List

DEV_VOWELS = {
    'अ': 'a', 'आ': 'aa', 'इ': 'i', 'ई': 'ee', 'उ': 'u', 'ऊ': 'oo',
    'ऋ': 'ri', 'ए': 'e', 'ऐ': 'ai', 'ओ': 'o', 'औ': 'au'
}

DEV_MATRAS = {
    'ा': 'a', 'ि': 'i', 'ी': 'ee', 'ु': 'u', 'ू': 'oo',
    'ृ': 'ri', 'े': 'e', 'ै': 'ai', 'ो': 'o', 'ौ': 'au'
}

DEV_CONSONANTS = {
    'क': 'k', 'ख': 'kh', 'ग': 'g', 'घ': 'gh', 'ङ': 'ng',
    'च': 'ch', 'छ': 'chh', 'ज': 'j', 'झ': 'jh', 'ञ': 'ny',
    'ट': 't', 'ठ': 'th', 'ड': 'd', 'ढ': 'dh', 'ण': 'n',
    'त': 't', 'थ': 'th', 'द': 'd', 'ध': 'dh', 'न': 'n',
    'प': 'p', 'फ': 'ph', 'ब': 'b', 'भ': 'bh', 'म': 'm',
    'य': 'y', 'र': 'r', 'ल': 'l', 'व': 'v',
    'श': 'sh', 'ष': 'sh', 'स': 's', 'ह': 'h',
    'ड़': 'd', 'ढ़': 'dh', 'ज़': 'z', 'फ़': 'f', 'ख़': 'kh', 'ग़': 'gh', 'क़': 'q'
}


def romanize_hindi_words(word: str) -> List[str]:
    """
    Phonologically convert a Devanagari Hindi word to Roman transliteration keys.
    Returns primary key and common spelling variants.
    """
    norm_word = unicodedata.normalize('NFC', word.strip())
    if not norm_word:
        return []

    chars = list(norm_word)
    n = len(chars)
    primary = []

    # Handle special prefixes/compounds
    i = 0
    while i < n:
        c = chars[i]

        # Sanskrit retroflex cluster: 'ष्ठ' -> 'shth'
        if i + 2 < n and c in ('ष', 'श') and chars[i + 1] == '्' and chars[i + 2] == 'ठ':
            primary.append('shth')
            i += 3
            continue
        # Sanskrit retroflex cluster: 'ष्ट' -> 'sht'
        if i + 2 < n and c in ('ष', 'श') and chars[i + 1] == '्' and chars[i + 2] == 'ट':
            primary.append('sht')
            i += 3
            continue
        # Sanskrit cluster: 'श्र' -> 'shr'
        if i + 2 < n and c == 'श' and chars[i + 1] == '्' and chars[i + 2] == 'र':
            primary.append('shr')
            i += 3
            continue
        # 'ज्ञ' -> 'gy'
        if i + 2 < n and c == 'ज' and chars[i + 1] == '्' and chars[i + 2] == 'ञ':
            primary.append('gy')
            i += 3
            continue
        if c == 'ज्ञ':
            primary.append('gy')
            i += 1
            continue
        # 'क्ष' -> 'ksh'
        if i + 2 < n and c == 'क' and chars[i + 1] == '्' and chars[i + 2] == 'ष':
            primary.append('ksh')
            i += 3
            continue
        if c == 'क्ष':
            primary.append('ksh')
            i += 1
            continue

        if c in DEV_VOWELS:
            primary.append(DEV_VOWELS[c])
            i += 1
        elif c in DEV_CONSONANTS:
            cons = DEV_CONSONANTS[c]
            if i + 1 < n:
                nxt = chars[i + 1]
                if nxt == '्':  # Halant
                    primary.append(cons)
                    i += 2
                elif nxt in DEV_MATRAS:
                    primary.append(cons)
                    primary.append(DEV_MATRAS[nxt])
                    i += 2
                elif nxt in ('ं', 'ँ'):
                    primary.append(cons + 'a')
                    primary.append('n')
                    i += 2
                elif nxt in DEV_CONSONANTS or nxt in DEV_VOWELS:
                    # Inherent Hindi schwa
                    primary.append(cons + 'a')
                    i += 1
                else:
                    primary.append(cons)
                    i += 1
            else:
                # Word-final consonant (Hindi schwa deletion)
                primary.append(cons)
                i += 1
        elif c in DEV_MATRAS:
            primary.append(DEV_MATRAS[c])
            i += 1
        elif c == '्':
            i += 1
        elif c in ('ं', 'ँ'):
            primary.append('n')
            i += 1
        elif c == 'ः':
            primary.append('h')
            i += 1
        else:
            if not unicodedata.combining(c):
                primary.append(c)
            i += 1

    base_key = ''.join(primary).lower()
    if not base_key:
        return []

    variants = {base_key}

    # 1. 'ee' <-> 'i' (e.g. kee <-> ki, bhee <-> bhi)
    if 'ee' in base_key:
        variants.add(base_key.replace('ee', 'i'))
    # 2. 'oo' <-> 'u' (e.g. roop <-> rup)
    if 'oo' in base_key:
        variants.add(base_key.replace('oo', 'u'))
    # 3. 'v' <-> 'w' (e.g. swagat <-> svagat, vande <-> wande)
    if 'v' in base_key:
        variants.add(base_key.replace('v', 'w'))
    elif 'w' in base_key:
        variants.add(base_key.replace('w', 'v'))
    # 4. 'men' <-> 'mein' <-> 'me'
    if base_key.endswith('en'):
        variants.add(base_key[:-2] + 'ein')
        variants.add(base_key[:-2] + 'e')
    # 5. 'naheen' <-> 'nahin' <-> 'nahi'
    if 'naheen' in base_key or 'nahin' in base_key:
        variants.add('nahin')
        variants.add('nahi')
    # 6. 'j' <-> 'z' (e.g. jindagi <-> zindagi, jyada <-> zyada, jarurat <-> zarurat)
    if 'j' in base_key:
        variants.add(base_key.replace('j', 'z'))
    elif 'z' in base_key:
        variants.add(base_key.replace('z', 'j'))
    # 7. 'ph' <-> 'f' (e.g. saaf <-> saaph)
    if 'ph' in base_key:
        variants.add(base_key.replace('ph', 'f'))
    elif 'f' in base_key:
        variants.add(base_key.replace('f', 'ph'))
    # 8. 'shth' <-> 'sth' / 'srehstha' / 'shreshtha'
    if 'shth' in base_key:
        variants.add(base_key.replace('shth', 'sth'))
        variants.add(base_key.replace('shth', 'shtha'))
        variants.add(base_key.replace('shth', 'stha'))
        if 'shr' in base_key:
            variants.add(base_key.replace('shr', 'sr').replace('shth', 'stha'))
            variants.add(base_key.replace('shr', 'sr').replace('shth', 'srehstha'))
            variants.add(base_key.replace('shr', 'sr').replace('shth', 'shtha'))
            variants.add(base_key.replace('shth', 'hsth'))
            variants.add(base_key.replace('shth', 'rehstha'))
    # 9. Hindi Medial Schwa Deletion (e.g. kulashreshth -> kulshreshth, chamatakar -> chamatkar)
    for v in list(variants):
        m = re.sub(r'([aeiou][b-df-hj-np-tv-z])a([b-df-hj-np-tv-z])', r'\1\2', v)
        if m != v:
            variants.add(m)
            if 'sh' in m:
                variants.add(m.replace('sh', 's'))
            if 'shth' in m:
                variants.add(m.replace('shth', 'stha'))
                variants.add(m.replace('shth', 'rehstha'))
                variants.add(m.replace('shth', 'srehstha'))

    # 10. Secondary pass across all variants (j <-> z, srehstha metathesis)
    for v in list(variants):
        if 'j' in v:
            variants.add(v.replace('j', 'z'))
        if 'z' in v:
            variants.add(v.replace('z', 'j'))
        if 'shreshth' in v:
            variants.add(v.replace('shreshth', 'srehstha'))
            variants.add(v.replace('shreshth', 'sreshtha'))
            variants.add(v.replace('shreshth', 'sreshth'))
            variants.add(v.replace('shreshth', 'shrestha'))
    # 10. Word-final 'a' additions for Sanskrit stems (e.g. yog -> yoga, dharm -> dharma, shiv -> shiva)
    if len(base_key) >= 3 and base_key[-1] not in 'aeiou':
        variants.add(base_key + 'a')

    # Filter invalid characters (only lowercase ASCII letters)
    clean_variants = []
    for var in variants:
        cleaned = ''.join(c for c in var if 'a' <= c <= 'z')
        if len(cleaned) >= 1:
            clean_variants.append(cleaned)

    return list(dict.fromkeys(clean_variants))


def compile_marisa_binary(roman_to_words: dict, output_path: str):
    """Compile sorted Roman key -> candidate list into AKSHAR2 MARISA binary trie via C++ compiler."""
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
        subprocess.run(
            ["g++", "-O2", "-std=c++17", str(compiler_src), "-lmarisa", "-o", str(compiler_bin)],
            check=True,
        )

    with tempfile.NamedTemporaryFile("w", encoding="utf-8", suffix=".tsv", delete=False) as tmp:
        tmp_path = tmp.name
        for rk in sorted(roman_to_words.keys()):
            cands = roman_to_words[rk]
            dedup = {}
            for w, freq in cands:
                if w not in dedup or freq > dedup[w]:
                    dedup[w] = freq
            sorted_cands = sorted(dedup.items(), key=lambda x: x[1], reverse=True)[:10]
            payload = "\x1e".join(f"{w}\x1f{min(freq, 65535)}" for w, freq in sorted_cands)
            tmp.write(f"{rk}\t{payload}\n")

    try:
        subprocess.run([str(compiler_bin), tmp_path, str(output_path)], check=True)
    finally:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)


def main():
    repo_root = Path(__file__).resolve().parent.parent
    default_dataset = repo_root / "data" / "raw" / "hindi_words_with_freq.tsv"
    default_output_dir = repo_root / "build" / "data"

    parser = argparse.ArgumentParser(description="Akshar Dictionary Compiler (MARISA Trie)")
    parser.add_argument(
        "--dataset",
        default=str(default_dataset),
        help="Path to hindi_words_with_freq.tsv"
    )
    parser.add_argument(
        "--output-dir",
        default=str(default_output_dir),
        help="Directory to output compiled MARISA trie binary (default: build/data)"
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
        help="Also write human-readable hindi_lexicon.tsv debug dump into output-dir"
    )
    args = parser.parse_args()

    dataset_path = Path(args.dataset)
    if not dataset_path.exists():
        print(f"Error: Dataset file not found at {dataset_path}")
        sys.exit(1)

    out_dir = Path(args.output_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    bin_path = out_dir / "hindi_dict.bin"

    print(f">> Parsing Hindi dataset: {dataset_path}")

    roman_to_words = defaultdict(list)
    line_count = 0
    unique_hindi_words = 0

    with open(dataset_path, 'r', encoding='utf-8') as f:
        first_line = f.readline()
        if not first_line.startswith("word"):
            f.seek(0)

        for line in f:
            parts = line.strip().split('\t')
            if not parts or not parts[0]:
                continue

            hindi_word = parts[0].strip()
            try:
                freq = int(parts[1]) if len(parts) > 1 else 100
            except ValueError:
                freq = 100

            unique_hindi_words += 1
            line_count += 1

            roman_keys = romanize_hindi_words(hindi_word)
            for rk in roman_keys:
                roman_to_words[rk].append((hindi_word, freq))

            if args.max_words > 0 and line_count >= args.max_words:
                break

    print(f">> Processed {unique_hindi_words:,} unique Hindi words across {len(roman_to_words):,} distinct Roman phonetic keys.")

    print(f">> Compiling MARISA Trie...")
    compile_marisa_binary(roman_to_words, str(bin_path))

    if args.write_tsv:
        tsv_lexicon_path = out_dir / "hindi_lexicon.tsv"
        print(f">> Writing clean Lexicon TSV to {tsv_lexicon_path}...")
        with open(tsv_lexicon_path, 'w', encoding='utf-8') as out_f:
            out_f.write("# Akshar Input Tools Hindi Lexicon (2.4 Lakh Words)\n")
            out_f.write("# latin_key\tcandidates\tfrequency\n")
            for rk, cands in sorted(roman_to_words.items()):
                cands.sort(key=lambda x: x[1], reverse=True)
                top_words = [w for w, _ in cands[:10]]
                top_freq = cands[0][1]
                out_f.write(f"{rk}\t{','.join(top_words)}\t{top_freq}\n")

        tsv_size_mb = os.path.getsize(tsv_lexicon_path) / (1024 * 1024)
        print(f"✓ Lexicon TSV written ({tsv_size_mb:.2f} MB)")

    print("\n🎉 MARISA Dictionary compilation complete!")


if __name__ == "__main__":
    main()
