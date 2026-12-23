#!/usr/bin/env python3
"""
Akshar Input Tools - Per-Language Emoji Dictionary Compiler (AKSHAR5)
Reads data/emoji/raw/<code>/emoji.tsv (and optional Unicode CLDR annotations JSON)
and compiles compact AKSHAR5 binaries -> build/data/emoji/emoji_<code>.bin.
"""

import argparse
import json
import re
import sys
import unicodedata
from collections import defaultdict
from pathlib import Path
from typing import Dict, List, Optional

_REPO_ROOT = Path(__file__).resolve().parent.parent
if str(_REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(_REPO_ROOT))
from src.languages import VALID_LANG_CODES  # noqa: E402
from tools.build_dictionary import compile_marisa_binary  # noqa: E402

_CTRL_RE = re.compile(r"[\x00\t\r\n\x1e\x1f]+")
_SPACE_RE = re.compile(r"\s+")

_BMP_EMOJI_CODEPOINTS = frozenset({
    0x00A9, 0x00AE, 0x203C, 0x2049, 0x2122, 0x2139,
    0x21A9, 0x21AA, 0x231A, 0x231B, 0x2328, 0x23CF,
    0x24C2, 0x25AA, 0x25AB, 0x25B6, 0x25C0,
    0x2934, 0x2935, 0x2B05, 0x2B06, 0x2B07,
    0x2B1B, 0x2B1C, 0x2B50, 0x2B55,
    0x3030, 0x303D, 0x3297, 0x3299,
})


def _is_emoji_target(text: str) -> bool:
    """Filter out CLDR non-emoji punctuation, math operators, dashes, and box-drawing shapes."""
    if not text:
        return False
    if "\u20e3" in text or "\ufe0f" in text or "\u200d" in text:
        return True
    for ch in text:
        cp = ord(ch)
        if cp >= 0x1F000:
            return True
        if cp in _BMP_EMOJI_CODEPOINTS:
            return True
        if (
            0x2194 <= cp <= 0x2199
            or 0x23E9 <= cp <= 0x23F3
            or 0x23F8 <= cp <= 0x23FA
            or 0x25FB <= cp <= 0x25FE
            or 0x2600 <= cp <= 0x27BF
        ):
            return True
    return False


def _normalize_keyword(raw_kw: str) -> str:
    kw = unicodedata.normalize("NFC", str(raw_kw))
    kw = _CTRL_RE.sub(" ", kw)
    kw = _SPACE_RE.sub(" ", kw).strip().lower()
    return kw


def _expand_keywords(raw_kw: str) -> List[str]:
    norm = _normalize_keyword(raw_kw)
    if not norm:
        return []
    # Preserve descriptive CLDR names such as "family: adult, adult, child"
    if "," in norm and ": " not in norm:
        parts = [_normalize_keyword(p) for p in norm.split(",")]
        return [p for p in parts if p]
    return [norm]


def _load_tsv_entries(tsv_path: Path, key_to_emojis: Dict[str, List[tuple]]) -> int:
    count = 0
    if not tsv_path.is_file():
        return 0
    with open(tsv_path, "r", encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 2:
                continue
            emoji = _CTRL_RE.sub("", parts[1]).strip()
            if not _is_emoji_target(emoji):
                continue
            try:
                freq = int(parts[2]) if len(parts) > 2 else 100
            except ValueError:
                freq = 100
            for keyword in _expand_keywords(parts[0]):
                key_to_emojis[keyword].append((emoji, max(freq, 1)))
                count += 1
    return count


def _load_cldr_annotations(cldr_dir: Path, lang_code: str, key_to_emojis: Dict[str, List[tuple]]) -> int:
    """Optionally import Unicode CLDR annotations JSON (cldr-annotations-full/annotations/<lang>/annotations.json)."""
    candidates = [
        cldr_dir / lang_code / "annotations.json",
        cldr_dir / "annotations" / lang_code / "annotations.json",
    ]
    json_path = next((p for p in candidates if p.is_file()), None)
    if json_path is None:
        return 0
    count = 0
    data = json.loads(json_path.read_text(encoding="utf-8"))
    annotations = data.get("annotations", {}).get("annotations", {})
    if not isinstance(annotations, dict):
        return 0
    for emoji, info in annotations.items():
        if not isinstance(info, dict):
            continue
        clean_emoji = _CTRL_RE.sub("", str(emoji)).strip()
        if not _is_emoji_target(clean_emoji):
            continue
        tts = info.get("tts", [])
        defaults = info.get("default", [])
        if isinstance(tts, list):
            for kw in tts:
                if not isinstance(kw, str):
                    continue
                for k in _expand_keywords(kw):
                    key_to_emojis[k].append((clean_emoji, 100))
                    count += 1
        if isinstance(defaults, list):
            for kw in defaults:
                if not isinstance(kw, str):
                    continue
                for k in _expand_keywords(kw):
                    key_to_emojis[k].append((clean_emoji, 60))
                    count += 1
    return count


def _dedup_vs16(entries: Dict[str, List[tuple]]) -> Dict[str, List[tuple]]:
    """Collapse VS15/VS16 duplicates (e.g. ❤ vs ❤️) per key, preferring FE0F > plain > FE0E."""
    def _rank(em: str) -> int:
        if "\ufe0f" in em:
            return 2
        if "\ufe0e" in em:
            return 0
        return 1

    deduped: Dict[str, List[tuple]] = {}
    for key, cands in entries.items():
        best: Dict[str, tuple] = {}
        for emoji, freq in cands:
            base = emoji.replace("\ufe0f", "").replace("\ufe0e", "")
            rk = _rank(emoji)
            if base not in best:
                best[base] = (emoji, freq, rk)
            else:
                prev_emoji, prev_freq, prev_rk = best[base]
                best_freq = max(prev_freq, freq)
                chosen_emoji = emoji if rk > prev_rk else prev_emoji
                best[base] = (chosen_emoji, best_freq, max(rk, prev_rk))
        deduped[key] = [(em, fr) for em, fr, _ in best.values()]
    return deduped


def build_emoji_dict(
    lang_code: str,
    repo_root: Path,
    out_dir: Path,
    cldr_dir: Optional[Path] = None,
) -> Optional[Path]:
    clean = lang_code.strip().lower().split("-", 1)[0]
    if clean not in VALID_LANG_CODES:
        raise ValueError(f'Unknown language code "{lang_code}"')

    key_to_emojis: Dict[str, List[tuple]] = defaultdict(list)
    tsv_path = repo_root / "data" / "emoji" / "raw" / clean / "emoji.tsv"
    tsv_count = _load_tsv_entries(tsv_path, key_to_emojis)
    cldr_count = _load_cldr_annotations(cldr_dir, clean, key_to_emojis) if cldr_dir else 0

    if not key_to_emojis:
        return None

    key_to_emojis = _dedup_vs16(key_to_emojis)
    out_dir.mkdir(parents=True, exist_ok=True)
    bin_path = out_dir / f"emoji_{clean}.bin"
    print(f">> [{clean}] Emoji entries: {tsv_count} TSV + {cldr_count} CLDR -> {len(key_to_emojis)} keys")
    compile_marisa_binary(key_to_emojis, str(bin_path))
    return bin_path


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Akshar Per-Language Emoji Dictionary Compiler (AKSHAR5)")
    parser.add_argument("--lang", default="hi", help="Language ISO code (e.g. hi, en) or 'all'")
    parser.add_argument(
        "--output-dir",
        default=str(repo_root / "build" / "data" / "emoji"),
        help="Output directory for emoji_<code>.bin (default: build/data/emoji)",
    )
    parser.add_argument(
        "--cldr-dir",
        default="",
        help="Optional path to Unicode CLDR annotations directory",
    )
    args = parser.parse_args()

    out_dir = Path(args.output_dir)
    cldr_dir = Path(args.cldr_dir) if args.cldr_dir else None
    lang_arg = args.lang.strip().lower().split("-", 1)[0]

    if lang_arg == "all":
        built = 0
        for code in VALID_LANG_CODES:
            res = build_emoji_dict(code, repo_root, out_dir, cldr_dir)
            if res is not None:
                built += 1
        if built == 0:
            print("Error: No emoji raw TSV/CLDR entries found.")
            return 1
        print(f"✓ Built {built} emoji dictionary file(s).")
        return 0

    res = build_emoji_dict(lang_arg, repo_root, out_dir, cldr_dir)
    if res is None:
        print(f'Error: No emoji data found for "{lang_arg}" (expected data/emoji/raw/{lang_arg}/emoji.tsv).')
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
