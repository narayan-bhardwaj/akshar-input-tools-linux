"""
ctypes bridge to libakshar.so (AKSHAR5 tries, weighted multi-pillar ranker,
readiness metrics, emoji prediction, SQLite cache, and async Google API fetcher).
Includes a pure-Python fallback matching core ranking weights when libakshar.so
is unavailable or missing required symbols.
"""

import contextlib
import ctypes
import json
import logging
import os
import sqlite3
import threading
from collections import deque
from pathlib import Path
from typing import Callable, Dict, List, Optional
from urllib import parse, request

logger = logging.getLogger("akshar-input-tools.engine")

MAX_PENDING_ASYNC_TASKS = 16
ASYNC_WORKER_COUNT = 2


class _BoundedAsyncPool:
    """Bounded worker pool matching core AsyncWorkerPool (drops oldest stale queued tasks)."""

    def __init__(
        self,
        max_workers: int = ASYNC_WORKER_COUNT,
        max_pending: int = MAX_PENDING_ASYNC_TASKS,
        name_prefix: str = "akshar-worker",
    ):
        self._max_workers = max_workers
        self._max_pending = max_pending
        self._name_prefix = name_prefix
        self._cond = threading.Condition()
        self._queue: deque = deque()
        self._workers: List[threading.Thread] = []
        self._stopping = False

    def submit(self, fn: Callable[[], None], cancel_fn: Optional[Callable[[], None]] = None):
        dropped_cancel = None
        with self._cond:
            if self._stopping:
                dropped_cancel = cancel_fn
            else:
                if not self._workers:
                    for i in range(self._max_workers):
                        t = threading.Thread(
                            target=self._worker_loop,
                            name=f"{self._name_prefix}-{i}",
                            daemon=True,
                        )
                        t.start()
                        self._workers.append(t)
                if len(self._queue) >= self._max_pending:
                    _, dropped_cancel = self._queue.popleft()
                self._queue.append((fn, cancel_fn))
                self._cond.notify()
        if dropped_cancel is not None:
            try:
                dropped_cancel()
            except Exception:
                pass

    def _worker_loop(self):
        while True:
            with self._cond:
                while not self._stopping and not self._queue:
                    self._cond.wait()
                if self._stopping and not self._queue:
                    return
                fn, _ = self._queue.popleft()
            try:
                fn()
            except Exception:
                pass

    def shutdown(self, wait: bool = True, cancel_futures: bool = True):
        remaining = []
        workers = []
        with self._cond:
            if not self._stopping:
                self._stopping = True
                if cancel_futures:
                    remaining = list(self._queue)
                    self._queue.clear()
                workers = list(self._workers)
                self._cond.notify_all()
        if wait:
            for t in workers:
                t.join()
        for _, cancel_fn in remaining:
            if cancel_fn is not None:
                try:
                    cancel_fn()
                except Exception:
                    pass


def _default_cache_path() -> Path:
    xdg_cache = os.environ.get("XDG_CACHE_HOME", "").strip()
    base = Path(xdg_cache) if xdg_cache else (Path.home() / ".cache")
    return base / "akshar-input-tools" / "cache.sqlite3"


def is_disallowed_ascii_candidate(candidate: str, word: str = "") -> bool:
    """Return True if candidate is pure ASCII English/symbols that must never be suggested or learned."""
    if not candidate:
        return True
    if not candidate.isascii():
        return False
    # Allow pure numeric digits only when typing a purely numeric word
    return not (candidate.isdigit() and word.strip().isdigit())


# Locate libakshar.so
POSSIBLE_LIB_PATHS = [
    Path.home() / ".local" / "lib" / "libakshar.so",
    Path(__file__).resolve().parent.parent / "build" / "core" / "libakshar.so",
    Path(__file__).resolve().parent.parent / "core" / "libakshar.so",
    Path("/usr/local/lib/libakshar.so"),
    Path("/usr/lib/libakshar.so"),
]

libakshar = None
for p in POSSIBLE_LIB_PATHS:
    if p.exists():
        try:
            cand = ctypes.CDLL(str(p))
            required_syms = (
                "akshar_engine_create",
                "akshar_engine_destroy",
                "akshar_transliterate_barahkhadi",
                "akshar_transliterate_rules",
                "akshar_dictionary_lookup",
                "akshar_dictionary_load_binary",
                "akshar_dictionary_is_loaded",
                "akshar_get_cached_candidates",
                "akshar_fetch_google_api",
                "akshar_transliterate_sync",
                "akshar_free_candidates",
                "akshar_learn_word",
                "akshar_clear_cache",
            )
            if all(hasattr(cand, sym) for sym in required_syms):
                libakshar = cand
                logger.info(f"Loaded native core library: {p}")
                break
            else:
                logger.warning(f"Skipping {p}: missing required engine symbols (stale library)")
        except Exception as e:
            logger.warning(f"Failed to load {p}: {e}")

if libakshar:
    class AksharCandidates(ctypes.Structure):
        _fields_ = [
            ("items", ctypes.POINTER(ctypes.c_char_p)),
            ("count", ctypes.c_size_t),
        ]

    class AksharPillarInfo(ctypes.Structure):
        _fields_ = [
            ("state", ctypes.c_int),
            ("detail", ctypes.c_char_p),
        ]

    class AksharLanguageStatus(ctypes.Structure):
        _fields_ = [
            ("lang_code", ctypes.c_char_p),
            ("cache", AksharPillarInfo),
            ("dict", AksharPillarInfo),
            ("rules", AksharPillarInfo),
            ("google", AksharPillarInfo),
            ("ai", AksharPillarInfo),
        ]

    class AksharLanguageMetrics(ctypes.Structure):
        _fields_ = [
            ("cache_word_count", ctypes.c_uint32),
            ("dict_word_count", ctypes.c_uint32),
            ("dict_is_binary", ctypes.c_uint8),
            ("rule_detail_tier", ctypes.c_uint8),
            ("google_supported", ctypes.c_uint8),
            ("ai_tier", ctypes.c_uint8),
            ("emoji_tier", ctypes.c_uint8),
            ("has_native_digits", ctypes.c_uint8),
        ]

    class AksharRankedCandidate(ctypes.Structure):
        _fields_ = [
            ("text", ctypes.c_char_p),
            ("primary_source", ctypes.c_char_p),
            ("agree_count", ctypes.c_uint32),
        ]

    class AksharRankedCandidates(ctypes.Structure):
        _fields_ = [
            ("items", ctypes.POINTER(AksharRankedCandidate)),
            ("count", ctypes.c_size_t),
        ]

    # Function signatures
    libakshar.akshar_engine_create.restype = ctypes.c_void_p
    libakshar.akshar_engine_create.argtypes = [ctypes.c_char_p]

    libakshar.akshar_engine_destroy.argtypes = [ctypes.c_void_p]

    libakshar.akshar_transliterate_barahkhadi.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_transliterate_barahkhadi.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_transliterate_rules.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_transliterate_rules.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_dictionary_lookup.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_dictionary_lookup.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_dictionary_load_binary.restype = ctypes.c_bool
    libakshar.akshar_dictionary_load_binary.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
    ]

    libakshar.akshar_dictionary_is_loaded.restype = ctypes.c_bool
    libakshar.akshar_dictionary_is_loaded.argtypes = [
        ctypes.c_void_p,
    ]

    libakshar.akshar_get_cached_candidates.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_get_cached_candidates.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_fetch_google_api.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_fetch_google_api.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_transliterate_sync.restype = ctypes.POINTER(AksharCandidates)
    libakshar.akshar_transliterate_sync.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_int,
    ]

    libakshar.akshar_free_candidates.argtypes = [ctypes.POINTER(AksharCandidates)]

    libakshar.akshar_learn_word.argtypes = [
        ctypes.c_void_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
        ctypes.c_char_p,
    ]

    libakshar.akshar_clear_cache.restype = ctypes.c_bool
    libakshar.akshar_clear_cache.argtypes = [ctypes.c_void_p]

    if hasattr(libakshar, "akshar_get_pillar_status"):
        libakshar.akshar_get_pillar_status.restype = ctypes.c_bool
        libakshar.akshar_get_pillar_status.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.POINTER(AksharLanguageStatus),
        ]

    if hasattr(libakshar, "akshar_get_language_metrics"):
        libakshar.akshar_get_language_metrics.restype = ctypes.c_bool
        libakshar.akshar_get_language_metrics.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.POINTER(AksharLanguageMetrics),
        ]

    if hasattr(libakshar, "akshar_rank_candidates_for_word") and hasattr(libakshar, "akshar_free_ranked_candidates"):
        libakshar.akshar_rank_candidates_for_word.restype = ctypes.POINTER(AksharRankedCandidates)
        libakshar.akshar_rank_candidates_for_word.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_bool,
            ctypes.c_bool,
            ctypes.c_bool,
            ctypes.POINTER(ctypes.c_char_p),
            ctypes.c_size_t,
            ctypes.c_char_p,
            ctypes.c_int,
        ]
        libakshar.akshar_free_ranked_candidates.argtypes = [ctypes.POINTER(AksharRankedCandidates)]

    if hasattr(libakshar, "akshar_dictionary_is_loaded_for_lang"):
        libakshar.akshar_dictionary_is_loaded_for_lang.restype = ctypes.c_bool
        libakshar.akshar_dictionary_is_loaded_for_lang.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
        ]
    if hasattr(libakshar, "akshar_get_emoji_suggestions"):
        libakshar.akshar_get_emoji_suggestions.restype = ctypes.POINTER(AksharCandidates)
        libakshar.akshar_get_emoji_suggestions.argtypes = [
            ctypes.c_void_p,
            ctypes.c_char_p,
            ctypes.c_char_p,
            ctypes.c_int,
        ]


def _normalize_lang_id(lang_code: str) -> str:
    if not lang_code:
        return ""
    if "-t-i0-und" in lang_code:
        return lang_code
    base = lang_code.split("-", 1)[0]
    return f"{base}-t-i0-und"


class TransliterationEngine:
    def __init__(self, db_path: Optional[Path] = None):
        self._lib = libakshar
        self._engine_handle = None
        self._closing = False
        self._lock = threading.Lock()
        self._executor = _BoundedAsyncPool(
            max_workers=ASYNC_WORKER_COUNT,
            max_pending=MAX_PENDING_ASYNC_TASKS,
            name_prefix="akshar-worker",
        )
        self.fallback_db_path = Path(db_path) if db_path else _default_cache_path()

        if self._lib:
            c_db_path = str(self.fallback_db_path).encode("utf-8") if db_path else None
            self._engine_handle = self._lib.akshar_engine_create(c_db_path)

        if not self._engine_handle:
            logger.warning("libakshar native engine not available, falling back to Python engine.")
            self._init_fallback_py()

    def _connect_fallback_db(self) -> sqlite3.Connection:
        self.fallback_db_path.parent.mkdir(parents=True, exist_ok=True)
        conn = sqlite3.connect(self.fallback_db_path, timeout=5.0)
        conn.execute("PRAGMA journal_mode = WAL;")
        conn.execute("PRAGMA busy_timeout = 5000;")
        return conn

    def _init_fallback_py(self):
        try:
            with contextlib.closing(self._connect_fallback_db()) as conn:
                with conn:
                    conn.execute("""
                        CREATE TABLE IF NOT EXISTS cache (
                            lang TEXT,
                            word TEXT,
                            candidates TEXT,
                            hit_count INTEGER DEFAULT 1,
                            updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
                            PRIMARY KEY (lang, word)
                        )
                    """)
                    conn.execute("CREATE INDEX IF NOT EXISTS idx_cache_lookup ON cache(lang, word);")
        except Exception as e:
            logger.error(f"Failed to init fallback cache: {e}")

    def close(self):
        lock = getattr(self, "_lock", None)
        if lock is None:
            return
        with lock:
            self._closing = True
            executor = self._executor
            self._executor = None
        if executor is not None:
            in_worker = threading.current_thread().name.startswith("akshar-worker")
            try:
                executor.shutdown(wait=not in_worker, cancel_futures=True)
            except Exception:
                pass
        with lock:
            handle = self._engine_handle
            self._engine_handle = None
        if self._lib and handle:
            try:
                self._lib.akshar_engine_destroy(handle)
            except Exception:
                pass

    def __del__(self):
        self.close()

    def _filter_candidates(self, candidates: List[str], word: str = "") -> List[str]:
        """Strip any raw English / disallowed ASCII words from candidate lists."""
        return [c for c in candidates if not is_disallowed_ascii_candidate(c, word)]

    def _extract_ptr(self, ptr, word: str) -> List[str]:
        candidates: List[str] = []
        if ptr:
            try:
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8", errors="replace"))
            finally:
                self._lib.akshar_free_candidates(ptr)
        return self._filter_candidates(candidates, word)

    def _submit_async(self, fn, cancel_fn=None):
        with self._lock:
            executor = self._executor
        if executor is None:
            if cancel_fn is not None:
                try:
                    cancel_fn()
                except Exception:
                    pass
            return
        executor.submit(fn, cancel_fn)

    def _read_fallback_cache(self, lang_code: str, word: str, num_candidates: int) -> List[str]:
        full_lang = _normalize_lang_id(lang_code)
        try:
            with contextlib.closing(self._connect_fallback_db()) as conn:
                row = conn.execute(
                    "SELECT candidates FROM cache WHERE lang = ? AND word = ? LIMIT 1",
                    (full_lang, word),
                ).fetchone()
                if row and row[0]:
                    parsed = json.loads(row[0])
                    if isinstance(parsed, list):
                        filtered = self._filter_candidates([str(x) for x in parsed], word)
                        return filtered[:num_candidates] if num_candidates > 0 else []
        except Exception:
            pass
        return []

    def _write_fallback_cache(self, lang_code: str, word: str, candidates: List[str]):
        full_lang = _normalize_lang_id(lang_code)
        filtered = list(dict.fromkeys(self._filter_candidates(candidates, word)))
        if not filtered:
            return
        try:
            payload = json.dumps(filtered, ensure_ascii=False)
            with contextlib.closing(self._connect_fallback_db()) as conn:
                with conn:
                    conn.execute("""
                        INSERT INTO cache (lang, word, candidates, hit_count, updated_at)
                        VALUES (?, ?, ?, 1, CURRENT_TIMESTAMP)
                        ON CONFLICT(lang, word) DO UPDATE SET
                            candidates = excluded.candidates,
                            hit_count = hit_count + 1,
                            updated_at = CURRENT_TIMESTAMP
                    """, (full_lang, word, payload))
        except Exception as e:
            logger.error(f"Failed to write fallback SQLite cache: {e}")

    def get_barahkhadi_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 3) -> List[str]:
        """Instant local Barahkhadi rule-based transliteration (0ms latency)."""
        if not word or not word.strip() or num_candidates <= 0:
            return []

        clean_word = word.strip().lower()
        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_transliterate_barahkhadi(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)

        return self._barahkhadi_fallback(clean_word, lang_code, num_candidates)

    def get_pure_rules_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Pillar 1: Pure algorithmic phonetic rules only (0 whole-word maps)."""
        if not word or not word.strip() or num_candidates <= 0:
            return []
        clean_word = word.strip().lower()
        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_transliterate_rules(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)
        return self._barahkhadi_fallback(clean_word, lang_code, num_candidates)

    def get_emoji_suggestions(self, word: str, lang_code: str = "hi", max_candidates: int = 6) -> List[str]:
        """Query per-language AKSHAR5 emoji dictionary (with emoji_en.bin fallback)."""
        if not word or max_candidates <= 0:
            return []
        clean_word = word.strip().lower()
        if not clean_word:
            return []
        if self._lib and self._engine_handle and hasattr(self._lib, "akshar_get_emoji_suggestions"):
            ptr = self._lib.akshar_get_emoji_suggestions(
                self._engine_handle,
                lang_code.encode("utf-8"),
                clean_word.encode("utf-8"),
                max_candidates,
            )
            if not ptr:
                return []
            try:
                struct = ptr.contents
                return [
                    struct.items[i].decode("utf-8", errors="replace")
                    for i in range(struct.count)
                    if struct.items[i]
                ]
            finally:
                self._lib.akshar_free_candidates(ptr)
        return []

    def get_language_metrics(self, lang_code: str) -> Optional[dict]:
        """Return quantitative pillar metrics from libakshar.so for Language Readiness Score."""
        if not (self._lib and self._engine_handle and hasattr(self._lib, "akshar_get_language_metrics")):
            return None
        metrics = AksharLanguageMetrics()
        ok = self._lib.akshar_get_language_metrics(
            self._engine_handle,
            lang_code.encode("utf-8"),
            ctypes.byref(metrics),
        )
        if not ok:
            return None
        return {
            "cache_word_count": int(metrics.cache_word_count),
            "dict_word_count": int(metrics.dict_word_count),
            "dict_is_binary": bool(metrics.dict_is_binary),
            "rule_detail_tier": int(metrics.rule_detail_tier),
            "google_supported": bool(metrics.google_supported),
            "ai_tier": int(metrics.ai_tier),
            "emoji_tier": int(metrics.emoji_tier),
            "has_native_digits": bool(metrics.has_native_digits),
        }

    def rank_candidates_for_word(
        self,
        word: str,
        lang_code: str = "hi",
        use_cache: bool = True,
        use_dict: bool = True,
        use_rules: bool = True,
        google_candidates: Optional[List[str]] = None,
        locked_first: Optional[str] = None,
        max_candidates: int = 10,
    ) -> List[dict]:
        """Rank multi-pillar suggestions via shared libakshar.so weighted scorer (score kept internal)."""
        if not word or not word.strip() or max_candidates <= 0:
            return []
        clean_word = word.strip().lower()
        g_list = [g for g in (google_candidates or []) if g]
        if (
            self._lib
            and self._engine_handle
            and hasattr(self._lib, "akshar_rank_candidates_for_word")
            and hasattr(self._lib, "akshar_free_ranked_candidates")
        ):
            g_arr = (ctypes.c_char_p * len(g_list))(*[g.encode("utf-8") for g in g_list]) if g_list else None
            ptr = self._lib.akshar_rank_candidates_for_word(
                self._engine_handle,
                lang_code.encode("utf-8"),
                clean_word.encode("utf-8"),
                bool(use_cache),
                bool(use_dict),
                bool(use_rules),
                g_arr,
                len(g_list),
                locked_first.encode("utf-8") if locked_first else None,
                int(max_candidates),
            )
            if not ptr:
                return []
            try:
                struct = ptr.contents
                out: List[dict] = []
                for i in range(struct.count):
                    item = struct.items[i]
                    if not item.text:
                        continue
                    txt = item.text.decode("utf-8", errors="replace")
                    if is_disallowed_ascii_candidate(txt, clean_word):
                        continue
                    src = item.primary_source.decode("utf-8", errors="replace") if item.primary_source else "rule"
                    out.append({"text": txt, "source": src, "agree_count": int(item.agree_count)})
                return out
            finally:
                self._lib.akshar_free_ranked_candidates(ptr)

        # Python fallback scorer matching core weights when libakshar.so is unavailable
        weights = {"recent": 0.35, "ai": 0.30, "dict": 0.22, "google": 0.20, "rule": 0.13}
        buckets = []
        if use_cache:
            buckets.append(("recent", self.get_cached_suggestions(clean_word, lang_code, max_candidates)))
        if use_dict:
            buckets.append(("dict", self.get_dictionary_suggestions(clean_word, lang_code, max_candidates)))
        if use_rules:
            buckets.append(("rule", self.get_pure_rules_suggestions(clean_word, lang_code, max_candidates)))
        if g_list:
            buckets.append(("google", g_list))
        acc: Dict[str, dict] = {}
        seq = 0
        for src, items in buckets:
            w = weights[src]
            seen = set()
            for idx, txt in enumerate(items):
                if not txt or txt in seen or is_disallowed_ascii_candidate(txt, clean_word):
                    continue
                seen.add(txt)
                prior = 1.0 / (1.0 + 0.35 * idx)
                contrib = w * prior
                if txt not in acc:
                    acc[txt] = {"text": txt, "base": contrib, "source": src, "bw": w, "agree": 1, "seq": seq}
                    seq += 1
                else:
                    acc[txt]["base"] += contrib
                    acc[txt]["agree"] += 1
                    if w > acc[txt]["bw"]:
                        acc[txt]["bw"] = w
                        acc[txt]["source"] = src
        ranked = sorted(
            acc.values(),
            key=lambda a: (-(a["base"] * (1.0 + 0.15 * (a["agree"] - 1))), -a["agree"], -a["bw"], a["seq"]),
        )
        if locked_first:
            for i, item in enumerate(ranked):
                if item["text"] == locked_first:
                    if i > 0:
                        ranked.insert(0, ranked.pop(i))
                    break
        return [
            {"text": r["text"], "source": r["source"], "agree_count": r["agree"]}
            for r in ranked[:max_candidates]
        ]

    def get_dictionary_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Pillar 2: Trie Dictionary lookup only."""
        if not word or not word.strip() or num_candidates <= 0:
            return []
        clean_word = word.strip().lower()
        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_dictionary_lookup(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)
        return []

    def load_dictionary(self, bin_path: Optional[str] = None) -> bool:
        """Load or reload 2.4 Lakh word MARISA Trie dictionary file."""
        if self._lib and self._engine_handle:
            c_path = bin_path.encode("utf-8") if bin_path else None
            return bool(self._lib.akshar_dictionary_load_binary(self._engine_handle, c_path))
        return False

    def is_dictionary_loaded(self, lang_code: Optional[str] = None) -> bool:
        """Check if a MARISA Trie dictionary is active (Hindi by default or specified language)."""
        if self._lib and self._engine_handle:
            if lang_code and hasattr(self._lib, "akshar_dictionary_is_loaded_for_lang"):
                return bool(
                    self._lib.akshar_dictionary_is_loaded_for_lang(
                        self._engine_handle, lang_code.encode("utf-8")
                    )
                )
            return bool(self._lib.akshar_dictionary_is_loaded(self._engine_handle))
        return False

    def has_native_engine(self) -> bool:
        return bool(self._lib and self._engine_handle)

    def get_pillar_status(self, lang_code: str) -> Optional[dict]:
        """Query live 6-pillar readiness from libakshar orchestrator when available."""
        if not (self._lib and self._engine_handle and hasattr(self._lib, "akshar_get_pillar_status")):
            return None
        state_names = {0: "missing", 1: "basic", 2: "ready"}
        symbols = {"missing": "○", "basic": "◐", "ready": "●"}
        status = AksharLanguageStatus()
        ok = self._lib.akshar_get_pillar_status(
            self._engine_handle, lang_code.encode("utf-8"), ctypes.byref(status)
        )
        if not ok:
            return None
        out = {}
        for key in ("cache", "dict", "rules", "google", "ai"):
            info = getattr(status, key)
            st = state_names.get(int(info.state), "missing")
            detail = info.detail.decode("utf-8", errors="replace") if info.detail else ""
            out[key] = {"state": st, "symbol": symbols[st], "detail": detail}
        return out

    def get_cached_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Instant cached transliteration from local SQLite (0ms latency)."""
        if not word or not word.strip() or num_candidates <= 0:
            return []
        clean_word = word.strip().lower()
        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_get_cached_candidates(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)
        return self._read_fallback_cache(lang_code, clean_word, num_candidates)

    def fetch_google_suggestions_async(
        self,
        word: str,
        lang_code: str,
        request_id: int,
        callback: Callable[[str, List[str], int], None],
        num_candidates: int = 5,
    ):
        """Fetch Google API suggestions asynchronously on a bounded worker pool."""
        clean_word = word.strip().lower() if word else ""
        if not clean_word or num_candidates <= 0:
            callback(clean_word, [], request_id)
            return

        def _worker():
            candidates = self.fetch_google_suggestions_sync(clean_word, lang_code, num_candidates)
            callback(clean_word, candidates, request_id)

        self._submit_async(_worker, lambda: callback(clean_word, [], request_id))

    def fetch_google_suggestions_sync(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Fetch suggestions from Google Input Tools endpoint (or cache)."""
        clean_word = word.strip().lower() if word else ""
        if not clean_word or num_candidates <= 0:
            return []

        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_fetch_google_api(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)

        return self._fetch_google_fallback(clean_word, lang_code, num_candidates)

    def _fetch_google_fallback(self, word: str, lang_code: str, num_candidates: int) -> List[str]:
        if getattr(self, "_closing", False):
            return []
        clean_code = (lang_code or "").strip().lower().split("-", 1)[0]
        from .languages import GOOGLE_SUPPORTED_CODES
        if clean_code == "en" or clean_code not in GOOGLE_SUPPORTED_CODES:
            return []
        cached = self._read_fallback_cache(lang_code, word, num_candidates)
        if cached:
            return cached

        full_lang = _normalize_lang_id(lang_code)
        try:
            url = (
                f"https://inputtools.google.com/request?text={parse.quote(word)}"
                f"&itc={parse.quote(full_lang)}&num={num_candidates}"
                f"&cp=0&cs=1&ie=utf-8&oe=utf-8&app=demopage"
            )
            req = request.Request(url, headers={"User-Agent": "Akshar-Input-Tools-Fallback/1.0"})
            with request.urlopen(req, timeout=1.5) as resp:
                status = getattr(resp, "status", 200)
                if not (200 <= status < 300):
                    return []
                data = json.loads(resp.read(1024 * 1024).decode("utf-8"))
                if (
                    isinstance(data, list)
                    and len(data) >= 2
                    and data[0] == "SUCCESS"
                    and isinstance(data[1], list)
                    and data[1]
                    and isinstance(data[1][0], list)
                    and len(data[1][0]) >= 2
                    and isinstance(data[1][0][1], list)
                ):
                    raw_cands = [x for x in data[1][0][1] if isinstance(x, str)]
                    cands = self._filter_candidates(raw_cands, word)[:num_candidates]
                    if cands:
                        self._write_fallback_cache(full_lang, word, cands)
                    return cands
        except Exception:
            pass

        return []

    def _barahkhadi_fallback(self, word: str, lang_code: str, num_candidates: int) -> List[str]:
        # Minimal Python fallback if libakshar.so is not compiled (Hindi only)
        if not (lang_code == "hi" or lang_code.startswith("hi-")):
            return []
        COMMON = {
            'namaste': ['नमस्ते', 'नमस्तें'], 'bharat': ['भारत', 'भरत'],
            'kya': ['क्या'], 'kyun': ['क्यों'], 'hai': ['है', 'हैं'],
            'hain': ['हैं', 'है'], 'main': ['मैं'], 'nahi': ['नहीं'],
            'aap': ['आप'], 'mera': ['मेरा'], 'dost': ['दोस्त'],
            'desh': ['देश'], 'shanti': ['शांति'], 'school': ['स्कूल'],
            'pyar': ['प्यार'], 'ghar': ['घर'], 'sab': ['सब']
        }
        if word in COMMON:
            return COMMON[word][:num_candidates]
        return []

    def fetch_suggestions_sync(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        if not word or not word.strip() or num_candidates <= 0:
            return []

        clean_word = word.strip().lower()
        if self._lib and self._engine_handle:
            ptr = self._lib.akshar_transliterate_sync(
                self._engine_handle, lang_code.encode("utf-8"), clean_word.encode("utf-8"), num_candidates
            )
            return self._extract_ptr(ptr, clean_word)

        results = list(self._read_fallback_cache(lang_code, clean_word, num_candidates))
        if len(results) < num_candidates:
            for cand in self.get_barahkhadi_suggestions(clean_word, lang_code, num_candidates):
                if cand not in results:
                    results.append(cand)
        if len(results) < num_candidates:
            for cand in self._fetch_google_fallback(clean_word, lang_code, num_candidates):
                if cand not in results:
                    results.append(cand)
        return results[:num_candidates]

    def fetch_suggestions_async(
        self,
        word: str,
        lang_code: str,
        request_id: int,
        callback: Callable[[str, List[str], int, bool], None],
        num_candidates: int = 5,
    ):
        clean_word = word.strip().lower() if word else ""
        if not clean_word or num_candidates <= 0:
            callback(clean_word, [], request_id, True)
            return

        def _worker():
            candidates = self.fetch_suggestions_sync(clean_word, lang_code, num_candidates)
            callback(clean_word, candidates, request_id, False)

        self._submit_async(_worker, lambda: callback(clean_word, [], request_id, True))

    def record_selection(self, word: str, chosen_candidate: str, lang_code: str = "hi"):
        clean_word = word.strip().lower() if word else ""
        if not clean_word or not chosen_candidate:
            return
        # Never store raw English / disallowed ASCII words into learned recents
        if is_disallowed_ascii_candidate(chosen_candidate, clean_word):
            return
        if not clean_word.isdigit() and chosen_candidate.strip().lower() == clean_word:
            return

        if self._lib and self._engine_handle:
            self._lib.akshar_learn_word(
                self._engine_handle,
                lang_code.encode("utf-8"),
                clean_word.encode("utf-8"),
                chosen_candidate.encode("utf-8"),
            )
            return

        full_lang = _normalize_lang_id(lang_code)
        try:
            with contextlib.closing(self._connect_fallback_db()) as conn:
                with conn:
                    row = conn.execute(
                        "SELECT candidates FROM cache WHERE lang = ? AND word = ? LIMIT 1",
                        (full_lang, clean_word),
                    ).fetchone()
                    existing: List[str] = []
                    if row and row[0]:
                        parsed = json.loads(row[0])
                        if isinstance(parsed, list):
                            existing = [
                                str(x)
                                for x in parsed
                                if not is_disallowed_ascii_candidate(str(x), clean_word)
                            ]
                    reordered = [chosen_candidate] + [c for c in existing if c != chosen_candidate]
                    payload = json.dumps(reordered, ensure_ascii=False)
                    conn.execute("""
                        INSERT INTO cache (lang, word, candidates, hit_count, updated_at)
                        VALUES (?, ?, ?, 1, CURRENT_TIMESTAMP)
                        ON CONFLICT(lang, word) DO UPDATE SET
                            candidates = excluded.candidates,
                            hit_count = hit_count + 1,
                            updated_at = CURRENT_TIMESTAMP
                    """, (full_lang, clean_word, payload))
        except Exception as e:
            logger.error(f"Failed to record selection in fallback SQLite cache: {e}")

    def clear_cache(self) -> bool:
        """Clear all learned recents & cached suggestions from the shared SQLite cache."""
        if self._lib and self._engine_handle:
            return bool(self._lib.akshar_clear_cache(self._engine_handle))

        if self.fallback_db_path and self.fallback_db_path.exists():
            try:
                with contextlib.closing(self._connect_fallback_db()) as conn:
                    with conn:
                        conn.execute("DELETE FROM cache;")
                return True
            except Exception as e:
                logger.error(f"Failed to clear fallback SQLite cache: {e}")
        return False
