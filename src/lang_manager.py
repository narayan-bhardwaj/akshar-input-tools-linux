#!/usr/bin/env python3
"""
Shared language configuration, 6-pillar readiness probe, and Fcitx 5 IM deployer.
Used directly by the GTK 4 desktop app and invoked as a CLI by setup.sh.
"""

import argparse
import json
import math
import os
import shutil
import sqlite3
import sys
import tempfile
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Tuple

if __package__ is None or __package__ == "":
    _REPO_ROOT = Path(__file__).resolve().parent.parent
    if str(_REPO_ROOT) not in sys.path:
        sys.path.insert(0, str(_REPO_ROOT))
    from src.languages import (
        DEFAULT_LANGUAGE_CODE,
        GOOGLE_SUPPORTED_CODES,
        LANGUAGES,
        LANGUAGES_BY_CODE,
        VALID_LANG_CODES,
        get_language_by_code,
    )
else:
    from .languages import (
        DEFAULT_LANGUAGE_CODE,
        GOOGLE_SUPPORTED_CODES,
        LANGUAGES,
        LANGUAGES_BY_CODE,
        VALID_LANG_CODES,
        get_language_by_code,
    )

MANAGED_MARKER = "# Managed by Akshar Input Tools"
PILLAR_ORDER = ("cache", "dict", "rules", "google", "ai", "features")
PILLAR_LABELS = {
    "cache": "Recents Cache",
    "dict": "Dictionary",
    "rules": "Syllable Rules",
    "google": "Google API",
    "ai": "AI Model",
    "features": "Features",
}
PILLAR_SHORT_LABELS = {
    "cache": "Cache",
    "dict": "Dict",
    "rules": "Rules",
    "google": "API",
    "ai": "AI",
    "features": "Feat",
}
PILLAR_STATE_LABELS = {
    "yes": "Yes",
    "no": "No",
}
PILLAR_SYMBOLS = {
    "yes": "●",
    "no": "○",
}


def config_dir() -> Path:
    xdg = os.environ.get("XDG_CONFIG_HOME", "").strip()
    return (Path(xdg) if xdg else (Path.home() / ".config")) / "akshar-input-tools"


def config_json_path() -> Path:
    return config_dir() / "config.json"


def ime_conf_path() -> Path:
    return config_dir() / "ime.conf"


def data_dir() -> Path:
    xdg = os.environ.get("XDG_DATA_HOME", "").strip()
    return Path(xdg) if xdg else (Path.home() / ".local" / "share")


def fcitx_im_dir() -> Path:
    return data_dir() / "fcitx5" / "inputmethod"


def fcitx_config_dir() -> Path:
    """Return Fcitx 5 config directory honoring XDG_CONFIG_HOME (matches setup.sh)."""
    xdg = os.environ.get("XDG_CONFIG_HOME", "").strip()
    return (Path(xdg) if xdg else (Path.home() / ".config")) / "fcitx5"


def fcitx_profile_path() -> Path:
    return fcitx_config_dir() / "profile"


def atomic_write_text(target: Path, content: str) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    tmp_path: Optional[Path] = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="w",
            encoding="utf-8",
            dir=str(target.parent),
            prefix=f".{target.name}.",
            delete=False,
        ) as tmp_f:
            tmp_path = Path(tmp_f.name)
            tmp_f.write(content)
        tmp_path.replace(target)
    except Exception:
        if tmp_path is not None:
            try:
                tmp_path.unlink()
            except OSError:
                pass
        raise


def normalize_lang_codes(raw: object) -> List[str]:
    """Normalize list or CSV string into ordered unique valid ISO codes (always >= 1)."""
    items: Iterable[object]
    if isinstance(raw, str):
        items = raw.split(",")
    elif isinstance(raw, (list, tuple)):
        items = raw
    else:
        items = []

    result: List[str] = []
    for item in items:
        code = str(item).strip().lower().split("-", 1)[0]
        if code in VALID_LANG_CODES and code not in result:
            result.append(code)
    if not result:
        return [DEFAULT_LANGUAGE_CODE]
    return result


def _read_json_dict(path: Path) -> dict:
    try:
        if path.exists():
            data = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                return data
    except Exception:
        pass
    return {}


def load_gtk_languages() -> List[str]:
    data = _read_json_dict(config_json_path())
    return normalize_lang_codes(data.get("enabled_languages", [DEFAULT_LANGUAGE_CODE]))


def load_gtk_active_language(enabled: Optional[List[str]] = None) -> str:
    allowed = normalize_lang_codes(enabled) if enabled is not None else load_gtk_languages()
    data = _read_json_dict(config_json_path())
    raw = str(data.get("active_language", "")).strip().lower().split("-", 1)[0]
    return raw if raw in allowed else allowed[0]


def save_gtk_languages(codes: object, active_code: Optional[str] = None) -> List[str]:
    normalized = normalize_lang_codes(codes)
    cfg_path = config_json_path()
    data = _read_json_dict(cfg_path)
    data["enabled_languages"] = normalized
    if active_code is not None:
        clean_active = active_code.strip().lower().split("-", 1)[0]
        data["active_language"] = clean_active if clean_active in normalized else normalized[0]
    else:
        existing_active = str(data.get("active_language", "")).strip().lower().split("-", 1)[0]
        data["active_language"] = existing_active if existing_active in normalized else normalized[0]
    atomic_write_text(cfg_path, json.dumps(data, indent=2) + "\n")
    return normalized


def load_fcitx_languages() -> List[str]:
    path = ime_conf_path()
    try:
        if path.exists():
            for raw_line in path.read_text(encoding="utf-8").splitlines():
                line = raw_line.strip()
                if not line or line.startswith("#") or line.startswith("[") or "=" not in line:
                    continue
                key, val = (part.strip() for part in line.split("=", 1))
                if key == "enabled_languages":
                    return normalize_lang_codes(val)
    except Exception:
        pass
    return [DEFAULT_LANGUAGE_CODE]


def save_fcitx_languages(codes: object) -> List[str]:
    normalized = normalize_lang_codes(codes)
    path = ime_conf_path()
    lines: List[str] = []
    replaced = False
    if path.exists():
        try:
            for raw_line in path.read_text(encoding="utf-8").splitlines():
                stripped = raw_line.strip()
                if stripped and not stripped.startswith("#") and not stripped.startswith("[") and "=" in stripped:
                    key = stripped.split("=", 1)[0].strip()
                    if key == "enabled_languages":
                        lines.append(f"enabled_languages={','.join(normalized)}")
                        replaced = True
                        continue
                lines.append(raw_line)
        except Exception:
            lines = []
    if not lines:
        lines = ["# Akshar Fcitx 5 Input Method Preferences (auto-reloaded by libakshar-fcitx5.so)"]
    if not replaced:
        lines.append(f"enabled_languages={','.join(normalized)}")
    atomic_write_text(path, "\n".join(lines) + "\n")
    return normalized


def _candidate_dict_paths(code: str) -> List[Path]:
    paths: List[Path] = []
    if code == "hi":
        env_path = os.environ.get("AKSHAR_DICT_PATH", "").strip()
        if env_path:
            paths.append(Path(env_path))
    xdg = os.environ.get("XDG_DATA_HOME", "").strip()
    if xdg:
        paths.append(Path(xdg) / "akshar" / "dicts" / f"{code}.bin")
    paths.append(Path.home() / ".local" / "share" / "akshar" / "dicts" / f"{code}.bin")
    if code == "hi":
        if xdg:
            paths.append(Path(xdg) / "akshar" / "hindi_dict.bin")
        paths.append(Path.home() / ".local" / "share" / "akshar" / "hindi_dict.bin")
        paths.append(Path("/usr/local/share/akshar/hindi_dict.bin"))
        paths.append(Path("/usr/share/akshar/hindi_dict.bin"))
    paths.append(Path(f"/usr/local/share/akshar/dicts/{code}.bin"))
    paths.append(Path(f"/usr/share/akshar/dicts/{code}.bin"))
    repo_root = Path(__file__).resolve().parent.parent
    paths.append(repo_root / "build" / "data" / "dicts" / f"{code}.bin")
    if code == "hi":
        paths.append(repo_root / "build" / "data" / "hindi_dict.bin")
    return paths


def _has_ai_model(code: str) -> bool:
    dirs: List[Path] = []
    xdg = os.environ.get("XDG_DATA_HOME", "").strip()
    if xdg:
        dirs.append(Path(xdg) / "akshar" / "models")
    dirs.append(Path.home() / ".local" / "share" / "akshar" / "models")
    dirs.append(Path("/usr/local/share/akshar/models"))
    dirs.append(Path("/usr/share/akshar/models"))
    names = (f"{code}.onnx", f"{code}.gguf", "multilingual.onnx", "multilingual.gguf")
    for d in dirs:
        for name in names:
            p = d / name
            if p.is_file():
                return True
    return False


BUILDABLE_DICT_LANGS = frozenset({"hi"})


def _can_build_dict(code: str) -> bool:
    """Return True only when a romanizer and raw dataset exist under data/words/raw/<code>/."""
    if code not in BUILDABLE_DICT_LANGS:
        return False
    repo_root = Path(__file__).resolve().parent.parent
    lang_dir = repo_root / "data" / "words" / "raw" / code
    candidates = [
        lang_dir / f"{code}_words_with_freq.tsv",
        lang_dir / "words_with_freq.tsv",
    ]
    if code == "hi":
        candidates.insert(0, lang_dir / "hindi_words_with_freq.tsv")
    return any(p.is_file() for p in candidates)


READY_RULE_LANGS = frozenset({"hi"})


def _can_build_rules(code: str) -> bool:
    """Return True when a production-ready per-language rule source exists under core/src/rules/."""
    if code not in READY_RULE_LANGS:
        return False
    repo_root = Path(__file__).resolve().parent.parent
    return (repo_root / "core" / "src" / "rules" / f"{code}_rules.cpp").is_file()


def _to_binary_pillar(key: str, raw_state: str, detail: str) -> dict:
    is_yes = (raw_state == "ready")
    state = "yes" if is_yes else "no"
    if not is_yes:
        if key == "dict":
            detail = "Not available"
        elif key == "rules":
            detail = "Not available"
        elif key == "ai":
            detail = "Not available"
    return {
        "state": state,
        "raw_state": raw_state,
        "symbol": PILLAR_SYMBOLS[state],
        "label": PILLAR_LABELS[key],
        "short": PILLAR_SHORT_LABELS[key],
        "state_label": PILLAR_STATE_LABELS[state],
        "detail": detail,
    }


def _fallback_pillar_map(code: str, has_native_lib: bool) -> Dict[str, dict]:
    dict_found = any(p.is_file() for p in _candidate_dict_paths(code))
    if dict_found:
        dict_info = ("ready", "MARISA trie dictionary ready")
    elif _can_build_dict(code):
        dict_info = ("ready", "Buildable from dataset")
    elif not has_native_lib:
        dict_info = ("missing", "Not available")
    elif code == "hi":
        dict_info = ("basic", "Fallback lexicon only")
    else:
        dict_info = ("missing", "Not available")

    if not has_native_lib:
        if _can_build_rules(code):
            rules_info = ("ready", "Dedicated Hindi rules (source available)")
        else:
            rules_info = ("basic", "Minimal Hindi Python fallback") if code == "hi" else ("missing", "Not available")
    elif code == "hi":
        rules_info = ("ready", "Dedicated Hindi rules (hi_rules.cpp)")
    else:
        rules_info = ("missing", "Not available")

    cache_info = (
        ("missing", "Not needed (Roman script)")
        if code == "en"
        else ("ready", "Shared SQLite cache (lang, word)")
    )
    google_info = (
        ("ready", "Google Input Tools API")
        if code in GOOGLE_SUPPORTED_CODES
        else ("missing", "Not available")
    )
    ai_info = ("basic", "Not available") if _has_ai_model(code) else ("missing", "Not available")

    raw = {
        "cache": cache_info,
        "dict": dict_info,
        "rules": rules_info,
        "google": google_info,
        "ai": ai_info,
    }
    return {k: _to_binary_pillar(k, state, detail) for k, (state, detail) in raw.items()}


def format_pillar_dots(pillars: Dict[str, dict]) -> str:
    return "".join(pillars[k]["symbol"] for k in PILLAR_ORDER)


def format_pillar_summary_line(pillars: Dict[str, dict]) -> str:
    return " · ".join(
        f"{PILLAR_SHORT_LABELS[k]}: {pillars[k]['state_label']}" for k in PILLAR_ORDER
    )


def has_local_support(pillars: Dict[str, dict]) -> bool:
    return (
        pillars["dict"]["raw_state"] in ("ready", "basic")
        or pillars["rules"]["raw_state"] in ("ready", "basic")
    )


def _count_cache_rows_for_lang(code: str) -> int:
    xdg_cache = os.environ.get("XDG_CACHE_HOME", "").strip()
    cache_dir = (Path(xdg_cache) if xdg_cache else (Path.home() / ".cache")) / "akshar-input-tools"
    db_path = cache_dir / "cache.sqlite3"
    if not db_path.is_file():
        return 0
    try:
        conn = sqlite3.connect(str(db_path), timeout=2.0)
        try:
            row = conn.execute(
                "SELECT COUNT(*) FROM cache WHERE lang = ? OR lang LIKE ?;",
                (code, f"{code}-%"),
            ).fetchone()
            return int(row[0]) if row and row[0] else 0
        finally:
            conn.close()
    except sqlite3.Error:
        return 0


def _estimate_raw_dict_words(code: str) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    lang_dir = repo_root / "data" / "words" / "raw" / code
    candidates = [
        lang_dir / f"{code}_words_with_freq.tsv",
        lang_dir / "words_with_freq.tsv",
    ]
    if code == "hi":
        candidates.insert(0, lang_dir / "hindi_words_with_freq.tsv")
    for p in candidates:
        if p.is_file():
            try:
                with open(p, "rb") as f:
                    return max(0, sum(buf.count(b"\n") for buf in iter(lambda: f.read(1 << 20), b"")) - 1)
            except OSError:
                return 0
    return 0


def _build_features_pillar(code: str, emoji_tier: int, has_native_digits: bool) -> dict:
    parts = []
    if emoji_tier == 2:
        parts.append("CLDR Emoji (full)")
    elif emoji_tier == 1:
        parts.append("Starter Emoji")
    else:
        parts.append("No Emoji")
    digit_range = NATIVE_DIGIT_RANGES.get(code)
    if has_native_digits and digit_range:
        parts.append(f"Digits ({digit_range})")
    elif code == "en":
        parts.append("Digits N/A")
    else:
        parts.append("No Digits")
    is_ready = (emoji_tier == 2) and (has_native_digits or code == "en")
    state = "yes" if is_ready else "no"
    return {
        "state": state,
        "raw_state": "ready" if is_ready else ("basic" if (emoji_tier >= 1 or has_native_digits) else "missing"),
        "symbol": PILLAR_SYMBOLS[state],
        "label": PILLAR_LABELS["features"],
        "short": PILLAR_SHORT_LABELS["features"],
        "state_label": PILLAR_STATE_LABELS[state],
        "detail": " · ".join(parts),
    }


def compute_readiness_score(code: str, metrics: dict) -> Tuple[int, Dict[str, dict]]:
    """Compute per-language Language Readiness Score (0-100%) and per-pillar breakdown.
    Excludes N/A pillars for English (en) from the denominator so its score stays fair.
    """
    is_en = (code == "en")
    cache_cnt = int(metrics.get("cache_word_count", 0))
    dict_cnt = int(metrics.get("dict_word_count", 0))
    dict_is_bin = bool(metrics.get("dict_is_binary", False))
    rule_tier = int(metrics.get("rule_detail_tier", 0))
    google_ok = bool(metrics.get("google_supported", False))
    ai_tier = int(metrics.get("ai_tier", 0))
    emoji_tier = int(metrics.get("emoji_tier", 0))
    has_digits = bool(metrics.get("has_native_digits", False))

    cache_pts = 0 if (is_en or cache_cnt <= 0) else min(5, round(5.0 * math.log1p(cache_cnt) / math.log1p(500)))
    if dict_is_bin and dict_cnt > 0:
        dict_pts = min(30, round(30.0 * math.log1p(dict_cnt) / math.log1p(250000)))
    elif dict_cnt > 0:
        dict_pts = min(20, max(5, round(20.0 * math.log1p(dict_cnt) / math.log1p(250000))))
    else:
        dict_pts = 0
    rule_pts = {0: 0, 1: 4, 2: 12, 3: 20}.get(rule_tier, 0)
    google_pts = 10 if google_ok else 0
    ai_pts = {0: 0, 1: 12, 2: 18, 3: 25}.get(ai_tier, 0)
    emoji_pts = {0: 0, 1: 2, 2: 5}.get(emoji_tier, 0)
    digit_pts = 5 if has_digits else 0
    feat_pts = emoji_pts + digit_pts

    earned = dict_pts + ai_pts + emoji_pts
    denom = 30 + 25 + 5  # dict + ai + emoji_cldr always applicable
    if not is_en:
        earned += cache_pts + rule_pts + google_pts + digit_pts
        denom += 5 + 20 + 10 + 5

    pct = max(0, min(100, round(100.0 * earned / denom))) if denom > 0 else 0
    breakdown = {
        "cache": {"points": cache_pts, "max": 0 if is_en else 5},
        "dict": {"points": dict_pts, "max": 30},
        "rules": {"points": rule_pts, "max": 0 if is_en else 20},
        "google": {"points": google_pts, "max": 0 if is_en else 10},
        "ai": {"points": ai_pts, "max": 25},
        "features": {"points": feat_pts, "max": 5 if is_en else 10},
    }
    return pct, breakdown


def get_pillar_status(
    code: str,
    engine=None,
    has_native_lib: Optional[bool] = None,
) -> dict:
    lang = get_language_by_code(code) or LANGUAGES_BY_CODE[DEFAULT_LANGUAGE_CODE]
    norm_code = lang["code"]

    native_map = None
    if engine is not None and hasattr(engine, "get_pillar_status"):
        native_map = engine.get_pillar_status(norm_code)

    metrics = None
    if engine is not None and hasattr(engine, "get_language_metrics"):
        metrics = engine.get_language_metrics(norm_code)

    if native_map is not None:
        pillars = {}
        for k in ("cache", "dict", "rules", "google", "ai"):
            entry = native_map[k]
            raw_st = entry["state"]
            detail = entry.get("detail", "")
            if k == "dict" and raw_st != "ready":
                if any(p.is_file() for p in _candidate_dict_paths(norm_code)):
                    raw_st = "ready"
                    detail = "MARISA trie dictionary ready"
                elif _can_build_dict(norm_code):
                    raw_st = "ready"
                    detail = "Buildable from dataset"
            pillars[k] = _to_binary_pillar(k, raw_st, detail)
    else:
        if has_native_lib is None:
            has_native_lib = engine.has_native_engine() if (engine is not None and hasattr(engine, "has_native_engine")) else False
        pillars = _fallback_pillar_map(norm_code, bool(has_native_lib))

    if metrics is None:
        dict_path = next((p for p in _candidate_dict_paths(norm_code) if p.is_file()), None)
        dict_found = dict_path is not None
        dict_words = 0
        if dict_path is not None:
            try:
                import struct
                with dict_path.open("rb") as df:
                    hdr = df.read(64)
                if len(hdr) == 64 and hdr[:8] == b"AKSHAR5\x00":
                    ver, _nk, nwords = struct.unpack_from("<III", hdr, 8)
                    if ver == 5:
                        dict_words = int(nwords)
            except OSError:
                dict_words = 0
            if dict_words == 0 and norm_code == "hi":
                dict_words = 239676
        elif _can_build_dict(norm_code):
            dict_words = _estimate_raw_dict_words(norm_code)
        elif norm_code == "hi":
            dict_words = 583
        emoji_root = data_dir() / "akshar" / "emoji"
        repo_emoji_root = Path(__file__).resolve().parent.parent / "build" / "data" / "emoji"
        has_emoji_bin = (
            (emoji_root / f"emoji_{norm_code}.bin").is_file()
            or (repo_emoji_root / f"emoji_{norm_code}.bin").is_file()
            or (norm_code != "en" and (
                (emoji_root / "emoji_en.bin").is_file()
                or (repo_emoji_root / "emoji_en.bin").is_file()
            ))
        )
        metrics = {
            "cache_word_count": 0 if norm_code == "en" else _count_cache_rows_for_lang(norm_code),
            "dict_word_count": dict_words,
            "dict_is_binary": dict_found,
            "rule_detail_tier": 3 if norm_code == "hi" else (0 if norm_code == "en" else 1),
            "google_supported": norm_code in GOOGLE_SUPPORTED_CODES,
            "ai_tier": 1 if _has_ai_model(norm_code) else 0,
            "emoji_tier": (1 if norm_code in NON_CLDR_EMOJI_LANGS else 2) if has_emoji_bin else 0,
            "has_native_digits": norm_code != "en",
        }
    elif not metrics.get("dict_is_binary") and _can_build_dict(norm_code):
        est = _estimate_raw_dict_words(norm_code)
        if est > metrics.get("dict_word_count", 0):
            metrics["dict_word_count"] = est

    pillars["features"] = _build_features_pillar(
        norm_code,
        int(metrics.get("emoji_tier", 0)),
        bool(metrics.get("has_native_digits", False)),
    )
    readiness_score, pillar_scores = compute_readiness_score(norm_code, metrics)

    return {
        "code": norm_code,
        "id": lang["id"],
        "name": lang["name"],
        "native_name": lang["native_name"],
        "short": lang["short"],
        "pillars": pillars,
        "metrics": metrics,
        "pillar_scores": pillar_scores,
        "readiness_score": readiness_score,
        "readiness_label": f"{readiness_score}%",
        "dots": format_pillar_dots(pillars),
        "summary": format_pillar_summary_line(pillars),
        "has_local_support": has_local_support(pillars),
    }


def list_languages_with_status(engine=None, has_native_lib: Optional[bool] = None) -> List[dict]:
    return [get_pillar_status(lang["code"], engine=engine, has_native_lib=has_native_lib) for lang in LANGUAGES]


def generate_im_conf(code: str) -> str:
    lang = get_language_by_code(code)
    if not lang:
        raise ValueError(f"Unsupported language code: {code}")
    return (
        "[InputMethod]\n"
        f"Name=Akshar ({lang['name']})\n"
        "Icon=akshar-input-tools\n"
        f"LangCode={lang['code']}\n"
        "Addon=akshar\n"
        "Configurable=False\n"
    )


def _backup_if_unmanaged(path: Path) -> None:
    backup = Path(f"{path}.bak.akshar")
    if path.exists() and not backup.exists():
        try:
            if MANAGED_MARKER not in path.read_text(encoding="utf-8", errors="replace"):
                shutil.copy2(path, backup)
        except Exception:
            pass


def _update_fcitx_profile(codes: List[str]) -> Tuple[str, str, List[Tuple[str, str]]]:
    profile = fcitx_profile_path()
    _backup_if_unmanaged(profile)

    group_name = "Default"
    default_layout = "us"
    default_im = ""
    items: List[Tuple[str, str]] = []
    other_sections: List[Tuple[str, List[str]]] = []
    group_order: List[str] = []

    if profile.exists():
        cur_section = ""
        cur_lines: List[str] = []
        sections: List[Tuple[str, List[str]]] = []
        for raw in profile.read_text(encoding="utf-8", errors="replace").splitlines():
            stripped = raw.strip()
            if not stripped or stripped.startswith("#"):
                continue
            if stripped.startswith("[") and stripped.endswith("]"):
                if cur_section:
                    sections.append((cur_section, cur_lines))
                cur_section = stripped[1:-1]
                cur_lines = []
                continue
            if cur_section:
                cur_lines.append(raw)
        if cur_section:
            sections.append((cur_section, cur_lines))

        for sec, slines in sections:
            if sec == "Groups/0":
                for raw in slines:
                    if "=" in raw:
                        k, v = (p.strip() for p in raw.split("=", 1))
                        if k == "Name" and v:
                            group_name = v
                        elif k == "Default Layout" and v:
                            default_layout = v
                        elif k == "DefaultIM" and v:
                            default_im = v
            elif sec.startswith("Groups/0/Items/"):
                cur_item: Dict[str, str] = {}
                for raw in slines:
                    if "=" in raw:
                        k, v = (p.strip() for p in raw.split("=", 1))
                        cur_item[k] = v
                if cur_item.get("Name"):
                    items.append((cur_item["Name"], cur_item.get("Layout", "")))
            elif sec == "GroupOrder":
                group_order = list(slines)
            else:
                other_sections.append((sec, slines))

    wanted_akshar = [f"akshar-{c}" for c in codes]
    wanted_set = set(wanted_akshar)

    # Keep non-akshar items and already-present wanted akshar items in user order
    filtered_items: List[Tuple[str, str]] = []
    seen_names = set()
    for name, layout in items:
        if name.startswith("akshar-") and name not in wanted_set:
            continue
        if name not in seen_names:
            filtered_items.append((name, layout))
            seen_names.add(name)

    if not any(n.startswith("keyboard-") for n, _ in filtered_items):
        filtered_items.insert(0, ("keyboard-us", ""))
        seen_names.add("keyboard-us")

    for im_name in wanted_akshar:
        if im_name not in seen_names:
            filtered_items.append((im_name, ""))
            seen_names.add(im_name)

    all_names = [n for n, _ in filtered_items]
    if not default_im or default_im not in all_names:
        default_im = all_names[0]

    lines = [
        MANAGED_MARKER,
        "[Groups/0]",
        f"Name={group_name}",
        f"Default Layout={default_layout}",
        f"DefaultIM={default_im}",
        "",
    ]
    for idx, (name, layout) in enumerate(filtered_items):
        lines.append(f"[Groups/0/Items/{idx}]")
        lines.append(f"Name={name}")
        if layout:
            lines.append(f"Layout={layout}")
        lines.append("")
    for sec, slines in other_sections:
        lines.append(f"[{sec}]")
        lines.extend(slines)
        lines.append("")
    lines.append("[GroupOrder]")
    lines.extend(group_order if group_order else ["0=Default"])
    lines.append("")

    atomic_write_text(profile, "\n".join(lines))
    return group_name, default_layout, filtered_items


def _is_akshar_config_managed_with_notif_disabled() -> bool:
    cfg = fcitx_config_dir() / "config"
    bak = Path(f"{cfg}.bak.akshar")
    if not cfg.exists() or bak.exists():
        return False
    try:
        text = cfg.read_text(encoding="utf-8", errors="replace")
    except Exception:
        return False
    if MANAGED_MARKER not in text:
        return False
    in_section = False
    for raw in text.splitlines():
        s = raw.strip()
        if s.startswith("[") and s.endswith("]"):
            in_section = (s == "[Behavior/DisabledAddons]")
            continue
        if in_section and s == "0=notificationitem":
            return True
    return False


def apply_fcitx_languages(
    codes: Optional[object] = None,
    reload_dbus: bool = True,
    apply_addon_defaults: bool = False,
) -> dict:
    """Write akshar-*.conf files, sync ${XDG_CONFIG_HOME:-~/.config}/fcitx5/profile, and optionally reload Fcitx 5 via D-Bus."""
    normalized = normalize_lang_codes(codes) if codes is not None else load_fcitx_languages()
    im_dir = fcitx_im_dir()
    im_dir.mkdir(parents=True, exist_ok=True)

    wanted_files = {f"akshar-{c}.conf" for c in normalized}
    existing_files = {p.name for p in im_dir.glob("akshar-*.conf")}
    conf_changed = False

    for old_path in im_dir.glob("akshar-*.conf"):
        if old_path.name not in wanted_files:
            old_path.unlink()
            conf_changed = True

    for code in normalized:
        target = im_dir / f"akshar-{code}.conf"
        expected = generate_im_conf(code)
        try:
            current = target.read_text(encoding="utf-8") if target.exists() else None
        except Exception:
            current = None
        if current != expected:
            atomic_write_text(target, expected)
            conf_changed = True

    if existing_files != wanted_files:
        conf_changed = True

    group_name, default_layout, items = _update_fcitx_profile(normalized)

    dbus_action = "none"
    if reload_dbus:
        try:
            from gi.repository import Gio, GLib

            bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            if conf_changed:
                bus.call_sync(
                    "org.fcitx.Fcitx5",
                    "/controller",
                    "org.fcitx.Fcitx.Controller1",
                    "Restart",
                    None,
                    None,
                    Gio.DBusCallFlags.NONE,
                    2000,
                    None,
                )
                dbus_action = "restart"
            else:
                args = GLib.Variant("(ssa(ss))", (group_name, default_layout, items))
                bus.call_sync(
                    "org.fcitx.Fcitx5",
                    "/controller",
                    "org.fcitx.Fcitx.Controller1",
                    "SetInputMethodGroupInfo",
                    args,
                    None,
                    Gio.DBusCallFlags.NONE,
                    2000,
                    None,
                )
                if apply_addon_defaults and _is_akshar_config_managed_with_notif_disabled():
                    args_addons = GLib.Variant("(a(sb))", ([("notificationitem", False)],))
                    bus.call_sync(
                        "org.fcitx.Fcitx5",
                        "/controller",
                        "org.fcitx.Fcitx.Controller1",
                        "SetAddonsState",
                        args_addons,
                        None,
                        Gio.DBusCallFlags.NONE,
                        2000,
                        None,
                    )
                bus.call_sync(
                    "org.fcitx.Fcitx5",
                    "/controller",
                    "org.fcitx.Fcitx.Controller1",
                    "Save",
                    None,
                    None,
                    Gio.DBusCallFlags.NONE,
                    2000,
                    None,
                )
                dbus_action = "update"
        except Exception:
            dbus_action = "unavailable"

    return {"codes": normalized, "conf_changed": conf_changed, "dbus_action": dbus_action}


def _try_make_probe_engine():
    try:
        if __package__ is None or __package__ == "":
            from src import engine as engine_mod
        else:
            from . import engine as engine_mod
        if engine_mod.libakshar is None:
            return None, False
        if not hasattr(engine_mod.libakshar, "akshar_get_pillar_status"):
            return None, True
        eng = engine_mod.TransliterationEngine(db_path=None)
        return eng, eng.has_native_engine()
    except Exception:
        return None, False


def get_installed_lang_codes() -> List[str]:
    """Return ordered union of GTK-enabled, Fcitx-enabled, and deployed akshar-*.conf language codes."""
    seen = set()
    for c in load_gtk_languages():
        seen.add(c)
    for c in load_fcitx_languages():
        seen.add(c)
    im_dir = fcitx_im_dir()
    if im_dir.is_dir():
        for p in im_dir.glob("akshar-*.conf"):
            stem = p.stem
            if stem.startswith("akshar-"):
                code = stem[len("akshar-"):].strip().lower()
                if code in VALID_LANG_CODES:
                    seen.add(code)
    ordered = [c for c in VALID_LANG_CODES if c in seen]
    return ordered if ordered else [DEFAULT_LANGUAGE_CODE]


PILLAR_PREF_KEYS = (
    "enable_recent_suggestions",
    "enable_dict_suggestions",
    "enable_rule_suggestions",
    "enable_google_suggestions",
)

LANG_PREF_KEYS = PILLAR_PREF_KEYS + ("enable_indic_numerals", "enable_emoji_suggestions")

NON_CLDR_EMOJI_LANGS = frozenset({"brx", "doi", "gom", "ks", "mai", "mni", "sa", "sat"})

NATIVE_DIGIT_RANGES = {
    "hi": "०–९", "mr": "०–९", "ne": "०–९", "sa": "०–९",
    "brx": "०–९", "doi": "०–९", "gom": "०–९", "mai": "०–९",
    "bn": "০–৯", "as": "০–৯",
    "ur": "۰–۹", "ks": "۰–۹", "sd": "۰–۹",
    "gu": "૦–૯", "pa": "੦–੯", "or": "୦–୯",
    "ta": "௦–௯", "te": "౦–౯", "kn": "೦–೯", "ml": "൦–൯",
    "sat": "᱐–᱙", "mni": "꯰–꯹", "si": "෦–෯",
}


def _configured_fcitx_lang_codes() -> set:
    """Return union of Fcitx 5 language codes from ime.conf, deployed akshar-*.conf, and profile."""
    codes = set()
    path = ime_conf_path()
    if path.is_file():
        try:
            for raw_line in path.read_text(encoding="utf-8").splitlines():
                line = raw_line.strip()
                if not line or line.startswith("#") or line.startswith("[") or "=" not in line:
                    continue
                key, val = (part.strip() for part in line.split("=", 1))
                if key == "enabled_languages":
                    codes.update(normalize_lang_codes(val))
        except Exception:
            pass
    im_dir = fcitx_im_dir()
    if im_dir.is_dir():
        for p in im_dir.glob("akshar-*.conf"):
            code = p.stem[len("akshar-"):].strip().lower()
            if code in VALID_LANG_CODES:
                codes.add(code)
    prof = fcitx_profile_path()
    if prof.is_file():
        try:
            for raw_line in prof.read_text(encoding="utf-8").splitlines():
                line = raw_line.strip()
                if line.startswith("Name=akshar-"):
                    code = line[len("Name=akshar-"):].strip().lower()
                    if code in VALID_LANG_CODES:
                        codes.add(code)
        except Exception:
            pass
    return codes


def list_language_asset_paths(code: str, include_fallback_emoji: bool = True) -> List[Path]:
    """Return existing user-owned per-language dict, emoji, and model files (never multilingual models or libs)."""
    clean = str(code).strip().lower().split("-", 1)[0]
    if clean not in VALID_LANG_CODES:
        return []

    root = data_dir() / "akshar"
    candidates: List[Path] = [root / "dicts" / f"{clean}.bin"]
    if include_fallback_emoji or clean != "en":
        candidates.append(root / "emoji" / f"emoji_{clean}.bin")
    if clean == "hi":
        candidates.append(root / "hindi_dict.bin")
    candidates.append(root / "models" / f"{clean}.onnx")
    candidates.append(root / "models" / f"{clean}.gguf")

    found: List[Path] = []
    seen = set()
    for p in candidates:
        if not p.is_file():
            continue
        try:
            key = str(p.resolve())
        except OSError:
            key = str(p)
        if key not in seen:
            seen.add(key)
            found.append(p)
    return found


def delete_language_assets_if_unused(
    code: str,
    gtk_langs: Optional[Iterable[str]] = None,
    fcitx_langs: Optional[Iterable[str]] = None,
) -> dict:
    """Delete per-language dict, emoji, and model files ONLY when neither GTK 4 nor Fcitx 5 uses code."""
    clean = str(code).strip().lower().split("-", 1)[0]
    if clean not in VALID_LANG_CODES:
        return {"code": clean, "deleted": [], "kept_reason": "invalid"}

    if gtk_langs is not None:
        active_gtk = {str(c).strip().lower().split("-", 1)[0] for c in gtk_langs}
    elif config_json_path().is_file():
        try:
            raw = json.loads(config_json_path().read_text(encoding="utf-8"))
            if not isinstance(raw, dict):
                return {"code": clean, "deleted": [], "kept_reason": "config_unreadable"}
        except Exception:
            return {"code": clean, "deleted": [], "kept_reason": "config_unreadable"}
        active_gtk = set(normalize_lang_codes(raw.get("enabled_languages", [DEFAULT_LANGUAGE_CODE])))
    else:
        active_gtk = set()

    if fcitx_langs is not None:
        active_fcitx = {str(c).strip().lower().split("-", 1)[0] for c in fcitx_langs}
    else:
        active_fcitx = _configured_fcitx_lang_codes()

    in_gtk = clean in active_gtk
    in_fcitx = clean in active_fcitx
    if in_gtk and in_fcitx:
        return {"code": clean, "deleted": [], "kept_reason": "in_use_by_both"}
    if in_gtk:
        return {"code": clean, "deleted": [], "kept_reason": "in_use_by_gtk"}
    if in_fcitx:
        return {"code": clean, "deleted": [], "kept_reason": "in_use_by_fcitx"}

    # Preserve emoji_en.bin while any other language remains enabled (universal English emoji fallback)
    other_langs_active = bool((active_gtk | active_fcitx) - {"en"})
    include_fallback_emoji = not (clean == "en" and other_langs_active)

    deleted: List[str] = []
    for path in list_language_asset_paths(clean, include_fallback_emoji=include_fallback_emoji):
        try:
            path.unlink()
            deleted.append(str(path))
        except OSError:
            pass
    return {"code": clean, "deleted": deleted, "kept_reason": "none"}


def clear_cache_for_lang(code: Optional[str] = None) -> int:
    """Clear SQLite cache rows for a specific language (or all rows if code is None)."""
    xdg_cache = os.environ.get("XDG_CACHE_HOME", "").strip()
    cache_dir = (Path(xdg_cache) if xdg_cache else (Path.home() / ".cache")) / "akshar-input-tools"
    db_path = cache_dir / "cache.sqlite3"
    if not db_path.is_file():
        return 0
    conn = sqlite3.connect(str(db_path), timeout=5.0)
    try:
        conn.execute("PRAGMA busy_timeout = 5000;")
        if code:
            clean = code.strip().lower().split("-", 1)[0]
            if clean not in VALID_LANG_CODES:
                return 0
            cur = conn.execute(
                "DELETE FROM cache WHERE lang = ? OR lang LIKE ?;",
                (clean, f"{clean}-%"),
            )
        else:
            cur = conn.execute("DELETE FROM cache;")
        deleted = cur.rowcount if cur.rowcount is not None and cur.rowcount >= 0 else 0
        conn.commit()
        try:
            conn.execute("PRAGMA wal_checkpoint(TRUNCATE);")
        except sqlite3.Error:
            pass
        return deleted
    finally:
        conn.close()


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description="Akshar multi-language manager")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_list = sub.add_parser("list-json", help="Print languages, readiness percent, 6-pillar statuses, and current selections")
    p_list.add_argument("--has-native", choices=("0", "1"), default=None)

    sub.add_parser("get-gtk", help="Print enabled GTK languages as CSV")
    p_set_gtk = sub.add_parser("set-gtk", help="Save enabled GTK languages from CSV")
    p_set_gtk.add_argument("langs")
    p_set_gtk.add_argument("--active", default=None)

    sub.add_parser("get-fcitx", help="Print enabled Fcitx 5 languages as CSV")
    p_set_fcitx = sub.add_parser("set-fcitx", help="Save enabled Fcitx 5 languages from CSV")
    p_set_fcitx.add_argument("langs")

    p_apply = sub.add_parser("apply-fcitx", help="Deploy akshar-*.conf files, update profile, reload D-Bus")
    p_apply.add_argument("--langs", default=None)
    p_apply.add_argument("--no-dbus", action="store_true")
    p_apply.add_argument("--apply-addon-defaults", action="store_true")

    sub.add_parser("installed-langs", help="Print union of enabled/deployed language codes as CSV")

    p_clear = sub.add_parser("clear-cache", help="Clear SQLite cache for one language or all")
    p_clear.add_argument("--lang", default=None)

    p_assets = sub.add_parser("list-assets", help="List existing user-owned per-language dict, emoji, and model files")
    p_assets.add_argument("lang")

    p_del_assets = sub.add_parser("delete-assets-if-unused", help="Delete per-language assets only if unused by both GTK and Fcitx 5")
    p_del_assets.add_argument("lang")
    p_del_assets.add_argument("--gtk", default=None)
    p_del_assets.add_argument("--fcitx", default=None)

    args = parser.parse_args(argv)

    if args.cmd == "list-json":
        probe_eng = None
        try:
            if args.has_native is not None:
                has_native = (args.has_native == "1")
            else:
                probe_eng, has_native = _try_make_probe_engine()
            payload = {
                "languages": list_languages_with_status(engine=probe_eng, has_native_lib=has_native),
                "gtk_languages": load_gtk_languages(),
                "fcitx_languages": load_fcitx_languages(),
                "has_native_lib": bool(has_native),
            }
            print(json.dumps(payload, ensure_ascii=False))
            return 0
        finally:
            if probe_eng is not None:
                probe_eng.close()

    if args.cmd == "get-gtk":
        print(",".join(load_gtk_languages()))
        return 0

    if args.cmd == "set-gtk":
        saved = save_gtk_languages(args.langs, active_code=args.active)
        print(",".join(saved))
        return 0

    if args.cmd == "get-fcitx":
        print(",".join(load_fcitx_languages()))
        return 0

    if args.cmd == "set-fcitx":
        saved = save_fcitx_languages(args.langs)
        print(",".join(saved))
        return 0

    if args.cmd == "apply-fcitx":
        res = apply_fcitx_languages(
            codes=args.langs,
            reload_dbus=not args.no_dbus,
            apply_addon_defaults=args.apply_addon_defaults,
        )
        print(json.dumps(res, ensure_ascii=False))
        return 0

    if args.cmd == "installed-langs":
        print(",".join(get_installed_lang_codes()))
        return 0

    if args.cmd == "clear-cache":
        deleted = clear_cache_for_lang(args.lang)
        print(json.dumps({"lang": args.lang or "all", "deleted": deleted}))
        return 0

    if args.cmd == "list-assets":
        paths = [str(p) for p in list_language_asset_paths(args.lang)]
        print(json.dumps({"lang": args.lang, "paths": paths}, ensure_ascii=False))
        return 0

    if args.cmd == "delete-assets-if-unused":
        gtk_arg = [c for c in args.gtk.split(",") if c.strip()] if args.gtk is not None else None
        fcitx_arg = [c for c in args.fcitx.split(",") if c.strip()] if args.fcitx is not None else None
        res = delete_language_assets_if_unused(args.lang, gtk_langs=gtk_arg, fcitx_langs=fcitx_arg)
        print(json.dumps(res, ensure_ascii=False))
        return 0

    return 1


if __name__ == "__main__":
    sys.exit(main())
