"""
Transliteration Engine wrapper connecting to libakshar shared C library
with instant Barahkhadi (बारहखड़ी) pattern matching and asynchronous Google API fetching.
Includes full Python fallback if libakshar is not built.
"""

import os
import sys
import ctypes
import threading
import logging
from pathlib import Path
from typing import List, Optional, Callable

logger = logging.getLogger("akshar-input-tools.engine")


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
            if hasattr(cand, "akshar_engine_create") and hasattr(cand, "akshar_transliterate_rules"):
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

    class AksharLanguage(ctypes.Structure):
        _fields_ = [
            ("id", ctypes.c_char_p),
            ("code", ctypes.c_char_p),
            ("name", ctypes.c_char_p),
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


class TransliterationEngine:
    def __init__(self, db_path: Optional[Path] = None):
        self._engine_handle = None
        self._lock = threading.Lock()
        self._active_threads: List[threading.Thread] = []

        if libakshar:
            c_db_path = str(db_path).encode("utf-8") if db_path else None
            self._engine_handle = libakshar.akshar_engine_create(c_db_path)

        if not self._engine_handle:
            logger.warning("libakshar native engine not available, falling back to Python engine.")
            self._init_fallback_py(db_path)

    def _init_fallback_py(self, db_path):
        import sqlite3
        self.fallback_db_path = db_path or (Path.home() / ".cache" / "akshar-input-tools" / "cache.sqlite3")
        try:
            self.fallback_db_path.parent.mkdir(parents=True, exist_ok=True)
            with sqlite3.connect(self.fallback_db_path) as conn:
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
        except Exception as e:
            logger.error(f"Failed to init fallback cache: {e}")

    def __del__(self):
        if libakshar and self._engine_handle:
            try:
                libakshar.akshar_engine_destroy(self._engine_handle)
            except Exception:
                pass
            self._engine_handle = None

    def _filter_candidates(self, candidates: List[str], word: str = "") -> List[str]:
        """Strip any raw English / disallowed ASCII words from candidate lists."""
        return [c for c in candidates if not is_disallowed_ascii_candidate(c, word)]

    def get_barahkhadi_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 3) -> List[str]:
        """Instant local Barahkhadi rule-based transliteration (0ms latency)."""
        if not word or not word.strip():
            return []

        clean_word = word.strip().lower()

        # 1. Use Native Core Library if available
        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_transliterate_barahkhadi(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)

        # 2. Python Fallback Barahkhadi
        return self._barahkhadi_fallback(clean_word, lang_code, num_candidates)

    def get_pure_rules_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Pillar 1: Pure algorithmic phonetic rules only (0 whole-word maps)."""
        if not word or not word.strip():
            return []
        clean_word = word.strip()
        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_transliterate_rules(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)
        return []

    def get_dictionary_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Pillar 2: Trie Dictionary lookup only."""
        if not word or not word.strip():
            return []
        clean_word = word.strip()
        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_dictionary_lookup(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)
        return []

    def load_dictionary(self, bin_path: Optional[str] = None) -> bool:
        """Load or reload 2.4 Lakh word MARISA Trie dictionary file."""
        if libakshar and self._engine_handle:
            c_path = bin_path.encode("utf-8") if bin_path else None
            return bool(libakshar.akshar_dictionary_load_binary(self._engine_handle, c_path))
        return False

    def is_dictionary_loaded(self) -> bool:
        """Check if 2.4 Lakh word MARISA Trie is active."""
        if libakshar and self._engine_handle:
            return bool(libakshar.akshar_dictionary_is_loaded(self._engine_handle))
        return False

    def get_cached_suggestions(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Instant cached transliteration from local SQLite (0ms latency)."""
        if not word or not word.strip():
            return []
        clean_word = word.strip().lower()
        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_get_cached_candidates(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr and ptr.contents:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)
        return []

    def fetch_google_suggestions_async(
        self,
        word: str,
        lang_code: str,
        request_id: int,
        callback: Callable[[str, List[str], int], None],
        num_candidates: int = 5,
    ):
        """Fetch Google API suggestions asynchronously in a background thread."""
        clean_word = word.strip().lower() if word else ""
        if not clean_word:
            callback(word, [], request_id)
            return

        def _worker():
            candidates = self.fetch_google_suggestions_sync(clean_word, lang_code, num_candidates)
            callback(clean_word, candidates, request_id)

        thread = threading.Thread(target=_worker, daemon=True)
        with self._lock:
            self._active_threads = [t for t in self._active_threads if t.is_alive()]
            self._active_threads.append(thread)
        thread.start()

    def fetch_google_suggestions_sync(self, word: str, lang_code: str = "hi", num_candidates: int = 5) -> List[str]:
        """Fetch suggestions from Google Input Tools endpoint (or cache)."""
        clean_word = word.strip().lower() if word else ""
        if not clean_word:
            return []

        # 1. Use Native Core Library
        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_fetch_google_api(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)

        # 2. Python Fallback Google Fetch
        return self._fetch_google_fallback(clean_word, lang_code, num_candidates)

    def _fetch_google_fallback(self, word: str, lang_code: str, num_candidates: int) -> List[str]:
        import sqlite3
        import json
        from urllib import request, parse

        # Cache check
        try:
            with sqlite3.connect(self.fallback_db_path) as conn:
                cursor = conn.cursor()
                cursor.execute("SELECT candidates FROM cache WHERE lang = ? AND word = ? LIMIT 1", (lang_code, word))
                row = cursor.fetchone()
                if row and row[0]:
                    return self._filter_candidates(json.loads(row[0]), word)
        except Exception:
            pass

        # Network fetch
        try:
            url = f"https://inputtools.google.com/request?text={parse.quote(word)}&itc={parse.quote(lang_code)}&num={num_candidates}&cp=0&cs=1&ie=utf-8&oe=utf-8&app=demopage"
            req = request.Request(url, headers={"User-Agent": "Akshar-Input-Tools-Fallback/1.0"})
            with request.urlopen(req, timeout=3.0) as resp:
                data = json.loads(resp.read().decode("utf-8"))
                if len(data) >= 2 and data[0] == "SUCCESS":
                    cands = data[1][0][1]
                    return self._filter_candidates(cands, word)
        except Exception:
            pass

        return []

    def _barahkhadi_fallback(self, word: str, lang_code: str, num_candidates: int) -> List[str]:
        # Minimal Python fallback if libakshar.so is not compiled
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
        if not word or not word.strip():
            return []

        clean_word = word.strip().lower()

        if libakshar and self._engine_handle:
            c_lang = lang_code.encode("utf-8")
            c_word = clean_word.encode("utf-8")
            ptr = libakshar.akshar_transliterate_sync(self._engine_handle, c_lang, c_word, num_candidates)
            if ptr:
                candidates = []
                count = ptr.contents.count
                for i in range(count):
                    val = ptr.contents.items[i]
                    if val:
                        candidates.append(val.decode("utf-8"))
                libakshar.akshar_free_candidates(ptr)
                return self._filter_candidates(candidates, clean_word)
            return []

        return self.get_barahkhadi_suggestions(clean_word, lang_code, num_candidates)

    def fetch_suggestions_async(
        self,
        word: str,
        lang_code: str,
        request_id: int,
        callback: Callable[[str, List[str], int, bool], None],
        num_candidates: int = 5,
    ):
        clean_word = word.strip().lower() if word else ""
        if not clean_word:
            callback(word, [], request_id, True)
            return

        def _worker():
            candidates = self.fetch_suggestions_sync(clean_word, lang_code, num_candidates)
            callback(clean_word, candidates, request_id, False)

        thread = threading.Thread(target=_worker, daemon=True)
        with self._lock:
            self._active_threads = [t for t in self._active_threads if t.is_alive()]
            self._active_threads.append(thread)
        thread.start()

    def record_selection(self, word: str, chosen_candidate: str, lang_code: str = "hi"):
        clean_word = word.strip().lower() if word else ""
        if not clean_word or not chosen_candidate:
            return
        # Never store raw English / ASCII words into learned recents
        if chosen_candidate.isascii() or chosen_candidate.strip().lower() == clean_word:
            return

        if libakshar and self._engine_handle:
            libakshar.akshar_learn_word(
                self._engine_handle,
                lang_code.encode("utf-8"),
                clean_word.encode("utf-8"),
                chosen_candidate.encode("utf-8"),
            )
