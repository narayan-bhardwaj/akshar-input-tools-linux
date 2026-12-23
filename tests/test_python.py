#!/usr/bin/env python3
"""Unit and integration tests for build_dictionary.py, src/engine.py fallback, and setup.sh."""

import contextlib
import io
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))
sys.path.insert(0, str(REPO_ROOT))

import build_dictionary as bd  # noqa: E402
from src import engine as engine_mod  # noqa: E402
from src import lang_manager as lm  # noqa: E402


class TestBuildDictionary(unittest.TestCase):
    def test_nukta_preserves_schwa_and_variants(self):
        self.assertIn("ghazal", bd.romanize_hindi_words("ग़ज़ल"))
        self.assertIn("gazal", bd.romanize_hindi_words("ग़ज़ल"))
        self.assertIn("khabar", bd.romanize_hindi_words("ख़बर"))
        self.assertIn("qadam", bd.romanize_hindi_words("क़दम"))
        self.assertIn("kadam", bd.romanize_hindi_words("क़दम"))
        self.assertIn("fark", bd.romanize_hindi_words("फ़र्क"))
        self.assertIn("phark", bd.romanize_hindi_words("फ़र्क"))
        self.assertIn("zindagi", bd.romanize_hindi_words("ज़िंदगी"))

    def test_shth_no_garbled_double_prefix(self):
        for word in ("श्रेष्ठ", "कुलश्रेष्ठ"):
            keys = bd.romanize_hindi_words(word)
            for k in keys:
                self.assertNotIn("sresreh", k, msg=f"garbled key {k!r} for {word}")
                self.assertNotIn("shrereh", k, msg=f"garbled key {k!r} for {word}")
        self.assertIn("shreshtha", bd.romanize_hindi_words("श्रेष्ठ"))
        self.assertIn("srehstha", bd.romanize_hindi_words("श्रेष्ठ"))

    def test_nahin_not_injected_for_other_words(self):
        self.assertIn("nahi", bd.romanize_hindi_words("नहीं"))
        self.assertNotIn("nahi", bd.romanize_hindi_words("इनाहीं"))

    def test_digraph_schwa_and_marathi_vowels(self):
        self.assertIn("padhna", bd.romanize_hindi_words("पढ़ना"))
        self.assertIn("khel", bd.romanize_hindi_words("खेळ"))
        self.assertIn("ofis", bd.romanize_hindi_words("ऑफ़िस"))
        self.assertIn("epal", bd.romanize_hindi_words("ऍपल"))

    def test_deterministic_ordering(self):
        self.assertEqual(bd.romanize_hindi_words("कुलश्रेष्ठ"), bd.romanize_hindi_words("कुलश्रेष्ठ"))
        self.assertEqual(bd.romanize_hindi_words("123"), [])
        self.assertEqual(bd.romanize_hindi_words("१२३"), [])

    def test_visarga_conjunct_schwa_and_labial_nasal(self):
        self.assertIn("pratah", bd.romanize_hindi_words("प्रातः"))
        self.assertIn("namah", bd.romanize_hindi_words("नमः"))
        self.assertIn("punah", bd.romanize_hindi_words("पुनः"))
        self.assertIn("swatah", bd.romanize_hindi_words("स्वतः"))
        self.assertIn("atah", bd.romanize_hindi_words("अतः"))
        self.assertIn("kramashah", bd.romanize_hindi_words("क्रमशः"))
        sambh = bd.romanize_hindi_words("संभवतः")
        self.assertIn("sambhavatah", sambh)
        self.assertIn("sanbhavatah", sambh)
        self.assertIn("shravan", bd.romanize_hindi_words("श्रवण"))
        self.assertIn("kshama", bd.romanize_hindi_words("क्षमा"))
        self.assertIn("kshatriya", bd.romanize_hindi_words("क्षत्रिय"))

        # alt_nasal receives basic spelling variants (oo -> u)
        samp = bd.romanize_hindi_words("संपूर्ण")
        self.assertIn("sampurn", samp)
        self.assertIn("sanpurn", samp)

        # gh -> g triggers only for ग़, not unrelated nukta elsewhere in the word
        gharfon = bd.romanize_hindi_words("घरफ़ोन")
        self.assertNotIn("garfon", gharfon)
        self.assertNotIn("garafon", gharfon)
        self.assertIn("gazal", bd.romanize_hindi_words("ग़ज़ल"))

        # Visarga & -ah endings do not generate noisy schwa-deleted / final-'a' keys
        self.assertNotIn("prath", bd.romanize_hindi_words("प्रातः"))
        self.assertNotIn("prataha", bd.romanize_hindi_words("प्रातः"))
        self.assertNotIn("namh", bd.romanize_hindi_words("नमः"))
        self.assertNotIn("namaha", bd.romanize_hindi_words("नमः"))
        self.assertNotIn("ath", bd.romanize_hindi_words("अतः"))
        self.assertNotIn("ataha", bd.romanize_hindi_words("अतः"))
        self.assertNotIn("subh", bd.romanize_hindi_words("सुबह"))
        self.assertIn("kramshah", bd.romanize_hindi_words("क्रमशः"))

    def test_marisa_compiler_dedup_and_negative_freq(self):
        compiler = REPO_ROOT / "build" / "tools" / "marisa_dict_compiler"
        if not compiler.exists():
            self.skipTest("marisa_dict_compiler not built")
        with tempfile.TemporaryDirectory() as tmp:
            tsv = Path(tmp) / "dup.tsv"
            out_bin = Path(tmp) / "dup.bin"
            tsv.write_text(
                "namaste\tनमस्ते\x1f-1\n"
                "namaste\tनमस्ते\x1f50\x1eनामस्ते\x1f20\n",
                encoding="utf-8",
            )
            res = subprocess.run([str(compiler), str(tsv), str(out_bin)], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=res.stderr)
            self.assertIn("Total Entries: 2", res.stdout)
            self.assertIn("MARISA Keys: 1", res.stdout)

    def test_per_language_raw_layout_and_builder_paths(self):
        for code in lm.VALID_LANG_CODES:
            self.assertTrue((REPO_ROOT / "data" / "words" / "raw" / code).is_dir(), f"missing data/words/raw/{code}")
            self.assertTrue((REPO_ROOT / "core" / "src" / "rules" / f"{code}_rules.cpp").is_file(), f"missing {code}_rules.cpp")
        self.assertGreater((REPO_ROOT / "core" / "src" / "rules" / "hi_rules.cpp").stat().st_size, 0)
        for code in lm.VALID_LANG_CODES:
            size = (REPO_ROOT / "core" / "src" / "rules" / f"{code}_rules.cpp").stat().st_size
            if code == "en":
                self.assertEqual(size, 0)
            else:
                self.assertGreater(size, 0)
        self.assertTrue((REPO_ROOT / "core" / "src" / "lexicons" / "hi_lexicon.cpp").is_file())
        self.assertFalse((REPO_ROOT / "core" / "src" / "barahkhadi.cpp").exists())
        hi_ds = bd.find_raw_dataset(REPO_ROOT, "hi")
        self.assertEqual(hi_ds, REPO_ROOT / "data" / "words" / "raw" / "hi" / "hindi_words_with_freq.tsv")
        self.assertIsNone(bd.find_raw_dataset(REPO_ROOT, "mr"))
        self.assertIsNone(bd.find_raw_dataset(REPO_ROOT, "../hi"))
        self.assertTrue(lm._can_build_dict("hi"))
        self.assertFalse(lm._can_build_dict("mr"))
        self.assertTrue(lm._can_build_rules("hi"))
        self.assertFalse(lm._can_build_rules("ur"))
        self.assertFalse(lm._can_build_rules("mr"))

        compiler = REPO_ROOT / "build" / "tools" / "marisa_dict_compiler"
        if compiler.exists():
            with tempfile.TemporaryDirectory() as tmp:
                tmp_tsv = Path(tmp) / "hi.tsv"
                tmp_tsv.write_text("word\tfreq\nनमस्ते\t500\n", encoding="utf-8")
                out_bin = bd.build_language_dict("hi", tmp_tsv, Path(tmp) / "dicts")
                self.assertEqual(out_bin, Path(tmp) / "dicts" / "hi.bin")
                self.assertTrue(out_bin.is_file())
                with self.assertRaises(ValueError):
                    bd.build_language_dict("mr", tmp_tsv, Path(tmp) / "dicts")


class TestPythonEngineFallback(unittest.TestCase):
    def test_fallback_cache_and_recents_and_xdg(self):
        with tempfile.TemporaryDirectory() as tmp:
            old_lib = engine_mod.libakshar
            old_xdg = os.environ.get("XDG_CACHE_HOME")
            try:
                engine_mod.libakshar = None
                os.environ["XDG_CACHE_HOME"] = tmp
                self.assertEqual(
                    engine_mod._default_cache_path(),
                    Path(tmp) / "akshar-input-tools" / "cache.sqlite3",
                )

                eng = engine_mod.TransliterationEngine()
                try:
                    eng.record_selection("namaste", "नमस्ते", "hi")
                    eng.record_selection("namaste", "नामस्ते", "hi")
                    eng.record_selection("namaste", "english", "hi")
                    eng.record_selection("", "नमस्ते", "hi")
                    self.assertEqual(eng.get_cached_suggestions("namaste", "hi", 5), ["नामस्ते", "नमस्ते"])
                    self.assertEqual(eng.fetch_suggestions_sync("namaste", "hi", 1), ["नामस्ते"])
                    # Partial cache hit must merge fallback rules instead of short-circuiting
                    eng.clear_cache()
                    eng.record_selection("namaste", "नामस्ते", "hi")
                    with mock.patch.object(eng, "_fetch_google_fallback", return_value=[]):
                        self.assertEqual(eng.fetch_suggestions_sync("namaste", "hi", 5), ["नामस्ते", "नमस्ते", "नमस्तें"])
                    # Numeric ASCII learning allowed for purely numeric word
                    eng.record_selection("123", "123", "hi")
                    self.assertEqual(eng.get_cached_suggestions("123", "hi", 5), ["123"])
                    self.assertEqual(eng.get_barahkhadi_suggestions("namaste", "mr", 5), [])
                    self.assertTrue(eng.clear_cache())
                    self.assertEqual(eng.get_cached_suggestions("namaste", "hi", 5), [])
                finally:
                    eng.close()
            finally:
                engine_mod.libakshar = old_lib
                if old_xdg is None:
                    os.environ.pop("XDG_CACHE_HOME", None)
                else:
                    os.environ["XDG_CACHE_HOME"] = old_xdg

    def test_close_waits_for_in_flight_worker_before_destroy(self):
        events = []
        started = threading.Event()
        release = threading.Event()

        class FakeLib:
            def akshar_engine_create(self, _path):
                return 12345

            def akshar_engine_destroy(self, _handle):
                events.append("destroy")

            def akshar_fetch_google_api(self, _handle, _lang, _word, _num):
                started.set()
                release.wait(timeout=2.0)
                time.sleep(0.05)
                events.append("worker_done")
                return None

        old_lib = engine_mod.libakshar
        try:
            engine_mod.libakshar = FakeLib()
            eng = engine_mod.TransliterationEngine()
            eng.fetch_google_suggestions_async("namaste", "hi", 1, lambda *_: None, 5)
            self.assertTrue(started.wait(timeout=2.0))

            closer = threading.Thread(target=eng.close)
            closer.start()
            time.sleep(0.05)
            release.set()
            closer.join(timeout=2.0)
            self.assertFalse(closer.is_alive())
            self.assertEqual(events, ["worker_done", "destroy"])
        finally:
            engine_mod.libakshar = old_lib

    def test_malformed_google_json_shape_ignored(self):
        with tempfile.TemporaryDirectory() as tmp:
            old_lib = engine_mod.libakshar
            old_xdg = os.environ.get("XDG_CACHE_HOME")
            try:
                engine_mod.libakshar = None
                os.environ["XDG_CACHE_HOME"] = tmp
                eng = engine_mod.TransliterationEngine()
                try:
                    fake_resp = mock.MagicMock()
                    fake_resp.status = 200
                    fake_resp.__enter__.return_value = io.BytesIO(b'["SUCCESS", []]')
                    with mock.patch("urllib.request.urlopen", return_value=fake_resp):
                        self.assertEqual(eng._fetch_google_fallback("namaste", "hi", 5), [])

                    fake_non_str = mock.MagicMock()
                    fake_non_str.status = 200
                    fake_non_str.__enter__.return_value = io.BytesIO(
                        b'["SUCCESS", [["123", [456, null, true, "\xe0\xa5\xa7\xe0\xa5\xa8\xe0\xa5\xa9"], [], {}]]]'
                    )
                    with mock.patch("urllib.request.urlopen", return_value=fake_non_str):
                        self.assertEqual(eng._fetch_google_fallback("123", "hi", 5), ["१२३"])
                finally:
                    eng.close()
            finally:
                engine_mod.libakshar = old_lib
                if old_xdg is None:
                    os.environ.pop("XDG_CACHE_HOME", None)
                else:
                    os.environ["XDG_CACHE_HOME"] = old_xdg

    def test_bounded_async_pool_and_partial_init_close(self):
        pool = engine_mod._BoundedAsyncPool(max_workers=1, max_pending=2)
        started = threading.Event()
        gate = threading.Event()
        cancelled = []
        ran = []
        try:
            pool.submit(lambda: (started.set(), gate.wait(timeout=2.0)))
            self.assertTrue(started.wait(timeout=2.0))
            for idx in range(4):
                pool.submit(lambda i=idx: ran.append(i), lambda i=idx: cancelled.append(i))
            self.assertEqual(cancelled, [0, 1])
            gate.set()
        finally:
            pool.shutdown(wait=True, cancel_futures=False)
        self.assertEqual(ran, [2, 3])

        partial = engine_mod.TransliterationEngine.__new__(engine_mod.TransliterationEngine)
        partial.close()  # must not raise AttributeError

    def test_python_fallback_weighted_ranking_and_locked_first(self):
        with tempfile.TemporaryDirectory() as tmp:
            old_lib = engine_mod.libakshar
            old_xdg = os.environ.get("XDG_CACHE_HOME")
            try:
                engine_mod.libakshar = None
                os.environ["XDG_CACHE_HOME"] = tmp
                eng = engine_mod.TransliterationEngine()
                try:
                    eng.record_selection("namaste", "नामस्ते", "hi")
                    ranked = eng.rank_candidates_for_word(
                        "namaste",
                        "hi",
                        use_cache=True,
                        use_dict=False,
                        use_rules=True,
                        google_candidates=["नमस्ते", "नामस्ते"],
                        locked_first="नमस्ते",
                        max_candidates=5,
                    )
                    self.assertGreaterEqual(len(ranked), 2)
                    self.assertEqual(ranked[0]["text"], "नमस्ते")
                    by_text = {r["text"]: r for r in ranked}
                    self.assertEqual(by_text["नामस्ते"]["source"], "recent")
                    self.assertGreaterEqual(by_text["नामस्ते"]["agree_count"], 2)
                finally:
                    eng.close()
            finally:
                engine_mod.libakshar = old_lib
                if old_xdg is None:
                    os.environ.pop("XDG_CACHE_HOME", None)
                else:
                    os.environ["XDG_CACHE_HOME"] = old_xdg

    def test_numeric_filter_consistency(self):
        self.assertFalse(engine_mod.is_disallowed_ascii_candidate("123", "123"))
        self.assertTrue(engine_mod.is_disallowed_ascii_candidate("123", "ek"))
        self.assertTrue(engine_mod.is_disallowed_ascii_candidate("hello", "hello"))
        self.assertFalse(engine_mod.is_disallowed_ascii_candidate("नमस्ते", "namaste"))

    def test_window_post_destroy_guard(self):
        try:
            from src import window as window_mod
        except Exception as exc:
            self.skipTest(f"GTK window module unavailable: {exc}")

        stub = mock.MagicMock()
        stub._destroyed = True
        stub.enable_google_suggestions = True
        stub.request_seq = 1
        stub.current_word = "namaste"
        with mock.patch.object(window_mod.GLib, "idle_add") as idle_add:
            window_mod.MainWindow._on_suggestions_ready(stub, "namaste", ["नमस्ते"], 1)
            idle_add.assert_not_called()
        res = window_mod.MainWindow._apply_suggestions_on_ui(stub, "namaste", ["नमस्ते"], 1)
        self.assertFalse(res)
        stub.popover.set_ranked_suggestions.assert_not_called()

        # Verify _on_window_destroy marks destroyed and disconnects both signal handlers
        destroy_stub = mock.MagicMock()
        destroy_stub._destroyed = False
        destroy_stub.debounce_timer_id = None
        destroy_stub._copy_reset_timer_id = None
        destroy_stub._gnome_settings_handler_id = 42
        destroy_stub._style_manager_handler_id = 99
        window_mod.MainWindow._on_window_destroy(destroy_stub, None)
        self.assertTrue(destroy_stub._destroyed)
        destroy_stub._gnome_settings.disconnect.assert_called_once_with(42)
        destroy_stub.style_manager.disconnect.assert_called_once_with(99)
        self.assertIsNone(destroy_stub._gnome_settings_handler_id)
        self.assertIsNone(destroy_stub._style_manager_handler_id)
        destroy_stub.engine.close.assert_called_once()

        # Verify _sync_fcitx5_accent respects XDG_DATA_HOME and updates theme.conf atomically
        with tempfile.TemporaryDirectory() as tmp_data:
            theme_conf = Path(tmp_data) / "fcitx5" / "themes" / "akshar-light" / "theme.conf"
            theme_conf.parent.mkdir(parents=True)
            theme_conf.write_text(
                "HighlightBackgroundColor=#3584e4\nCandidateCommentColor=#3584e4\n"
                "[InputPanel/Highlight]\nColor=#3584e4\n",
                encoding="utf-8",
            )
            with mock.patch.dict(os.environ, {"XDG_DATA_HOME": tmp_data}):
                window_mod.MainWindow._sync_fcitx5_accent(mock.MagicMock(
                    _replace_section_key=window_mod.MainWindow._replace_section_key,
                    _atomic_write_text=window_mod.MainWindow._atomic_write_text,
                ), "teal")
            updated = theme_conf.read_text(encoding="utf-8")
            self.assertIn("HighlightBackgroundColor=#2190a4", updated)
            self.assertIn("Color=#2190a4", updated)


class TestSetupScript(unittest.TestCase):
    def test_bash_syntax(self):
        res = subprocess.run(["bash", "-n", str(REPO_ROOT / "setup.sh")], capture_output=True, text=True)
        self.assertEqual(res.returncode, 0, msg=res.stderr)
        bin_launcher = REPO_ROOT / "bin" / "akshar-input-tools"
        res_bin = subprocess.run(["bash", "-n", str(bin_launcher)], capture_output=True, text=True)
        self.assertEqual(res_bin.returncode, 0, msg=res_bin.stderr)
        bin_text = bin_launcher.read_text(encoding="utf-8")
        self.assertIn("set -euo pipefail", bin_text)
        self.assertNotIn("LD_LIBRARY_PATH", bin_text)

    def test_isolated_gtk_deploy_profile_preserve_and_uninstall(self):
        with tempfile.TemporaryDirectory() as tmp_home:
            env = os.environ.copy()
            env["HOME"] = tmp_home
            env["XDG_CONFIG_HOME"] = f"{tmp_home}/.custom-config"
            env["XDG_CACHE_HOME"] = f"{tmp_home}/.custom-cache"
            env["XDG_DATA_HOME"] = f"{tmp_home}/.custom-data"
            env["DBUS_SESSION_BUS_ADDRESS"] = ""
            env["NO_COLOR"] = "1"

            lib_setup = Path(tmp_home) / "setup_lib.sh"
            lines = (REPO_ROOT / "setup.sh").read_text(encoding="utf-8").splitlines()
            patched = []
            for ln in lines:
                if ln == 'main "$@"':
                    continue
                if ln.startswith("readonly SCRIPT_DIR="):
                    patched.append(f'readonly SCRIPT_DIR="{REPO_ROOT}"')
                else:
                    patched.append(ln)
            lib_setup.write_text("\n".join(patched) + "\n", encoding="utf-8")

            bin_dir = Path(tmp_home) / ".local" / "bin"
            bin_dir.mkdir(parents=True)
            (bin_dir / "akshar-input-tools").symlink_to("/nonexistent/repo/bin/akshar-input-tools")

            fcitx_dir = Path(tmp_home) / ".custom-config" / "fcitx5"
            fcitx_dir.mkdir(parents=True)
            (fcitx_dir / "config").write_text(
                "[Hotkey/TriggerKeys]\n0=Control+space\n", encoding="utf-8"
            )
            (fcitx_dir / "profile").write_text(
                "[Groups/0]\nName=Default\nDefault Layout=us\nDefaultIM=mozc\n\n"
                "[Groups/0/Items/0]\nName=keyboard-us\n\n"
                "[Groups/0/Items/1]\nName=mozc\n\n"
                "[Groups/1]\nName=Extra\nDefault Layout=de\nDefaultIM=keyboard-de\n\n"
                "[GroupOrder]\n0=Default\n1=Extra\n",
                encoding="utf-8",
            )

            script = (
                f'set -euo pipefail; source "{lib_setup}"; '
                '_step_stop_fcitx() { return 0; }; fcitx5() { return 0; }; '
                '_step_deploy_gtk_app >/dev/null 2>&1; '
                'test ! -L "$HOME/.local/bin/akshar-input-tools"; '
                'test -f "$HOME/.local/bin/akshar-input-tools"; '
                'test -x "$HOME/.local/bin/akshar-input-tools"; '
                'bash -n "$HOME/.local/bin/akshar-input-tools"; '
                '! grep -q "\\$DATA_DIR" "$HOME/.local/bin/akshar-input-tools"; '
                'grep -q "XDG_DATA_HOME" "$HOME/.local/bin/akshar-input-tools"; '
                'test -f "$XDG_DATA_HOME/akshar/app/src/main.py"; '
                'grep -q "StartupWMClass=org.narayan.akshar_input_tools" "$XDG_DATA_HOME/applications/akshar-input-tools.desktop"; '
                '_step_deploy_fcitx_env >/dev/null 2>&1; '
                '_step_deploy_fcitx_env >/dev/null 2>&1; '
                'test ! -e "$HOME/.config/fcitx5"; '
                '! grep -q "^LD_LIBRARY_PATH=" "$XDG_CONFIG_HOME/environment.d/fcitx.conf"; '
                'grep -q "0=Control+space" "$XDG_CONFIG_HOME/fcitx5/config"; '
                '! grep -q "0=Super+space" "$XDG_CONFIG_HOME/fcitx5/config"; '
                'mkdir -p "$XDG_DATA_HOME/fcitx5/themes/akshar-light"; '
                'touch "$XDG_DATA_HOME/fcitx5/themes/akshar-light/stale.txt"; '
                'PREF_SYNC_ACCENT=no _step_deploy_fcitx_configs >/dev/null 2>&1; '
                'test ! -e "$XDG_DATA_HOME/fcitx5/themes/akshar-light/stale.txt"; '
                'PATH=/nonexistent:/usr/bin:/bin _step_start_fcitx_daemon >/dev/null 2>&1 || true; '
                'grep -q "^DefaultIM=mozc$" "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'grep -q "^\\[Groups/1\\]$" "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'grep -q "^1=Extra$" "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'grep -q "Name=akshar-hi" "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'test -f "$XDG_CONFIG_HOME/fcitx5/profile.bak.akshar"; '
                'TBL="$(show_gtk_deployment_table)"; '
                'grep -q "~/.custom-config/akshar-input-tools/config.json" <<< "$TBL"; '
                'grep -q "~/.custom-cache/akshar-input-tools/cache.sqlite3" <<< "$TBL"; '
                'grep -q "~/.custom-data/akshar/app" <<< "$TBL"; '
                '_step_clear_cache >/dev/null 2>&1; '
                'test -f "$XDG_DATA_HOME/akshar/app/src/main.py"; '
                'mkdir -p "$XDG_DATA_HOME/akshar/models"; '
                'echo "user_model" > "$XDG_DATA_HOME/akshar/models/hi.onnx"; '
                'PREF_REMOVE_SYS_PKGS=yes _step_remove_fcitx_files >/dev/null 2>&1; '
                'test -f "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'grep -q "^DefaultIM=mozc$" "$XDG_CONFIG_HOME/fcitx5/profile"; '
                '_step_remove_gtk_files >/dev/null 2>&1; '
                '_step_clean_shared_runtime >/dev/null 2>&1; '
                'test ! -e "$HOME/.local/bin/akshar-input-tools"; '
                'test -f "$XDG_DATA_HOME/akshar/models/hi.onnx"; '
                'mkdir -p "$XDG_DATA_HOME/fcitx5/inputmethod"; '
                'echo "stub" > "$XDG_DATA_HOME/fcitx5/inputmethod/akshar-hi.conf"; '
                'GLOB_REM="$(_print_remove_row "$DATA_DIR/fcitx5/inputmethod/akshar-*.conf" "Phonetic IM configs")"; '
                'grep -q "Kept" <<< "$GLOB_REM"; '
                'rm -f "$XDG_DATA_HOME/fcitx5/inputmethod/akshar-hi.conf"; '
                'mkdir -p "$XDG_CONFIG_HOME/environment.d" "$XDG_CONFIG_HOME/autostart" "$XDG_CONFIG_HOME/fcitx5/conf" '
                '"$XDG_DATA_HOME/applications" "$CONFIG_DIR"; '
                'echo "user" > "$XDG_CONFIG_HOME/environment.d/fcitx.conf"; '
                'echo "bak" > "$XDG_CONFIG_HOME/environment.d/fcitx.conf.bak.akshar"; '
                'echo "user" > "$XDG_CONFIG_HOME/autostart/fcitx5.desktop"; '
                'echo "user" > "$XDG_CONFIG_HOME/fcitx5/config"; '
                'echo "bak" > "$XDG_CONFIG_HOME/fcitx5/config.bak.akshar"; '
                'echo "user" > "$XDG_CONFIG_HOME/fcitx5/conf/classicui.conf"; '
                'echo "user" > "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'echo "bak" > "$XDG_CONFIG_HOME/fcitx5/profile.bak.akshar"; '
                'echo "ovr" > "$XDG_DATA_HOME/applications/fcitx5-configtool.desktop"; '
                'echo "ime" > "$CONFIG_DIR/ime.conf"; '
                'echo "{}" > "$CONFIG_DIR/config.json"; '
                'PREF_PURGE_USER_DATA=yes _step_remove_fcitx_files >/dev/null 2>&1; '
                'test ! -e "$XDG_CONFIG_HOME/environment.d/fcitx.conf"; '
                'test ! -e "$XDG_CONFIG_HOME/environment.d/fcitx.conf.bak.akshar"; '
                'test ! -e "$XDG_CONFIG_HOME/autostart/fcitx5.desktop"; '
                'test ! -e "$XDG_CONFIG_HOME/fcitx5/config"; '
                'test ! -e "$XDG_CONFIG_HOME/fcitx5/config.bak.akshar"; '
                'test ! -e "$XDG_CONFIG_HOME/fcitx5/conf/classicui.conf"; '
                'test ! -e "$XDG_CONFIG_HOME/fcitx5/profile"; '
                'test ! -e "$XDG_CONFIG_HOME/fcitx5/profile.bak.akshar"; '
                'test ! -e "$XDG_DATA_HOME/applications/fcitx5-configtool.desktop"; '
                'test ! -e "$CONFIG_DIR/ime.conf"; '
                'test -f "$CONFIG_DIR/config.json"'
            )
            res = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")

    def test_setup_no_unnecessary_config_backup_and_exec_escape_and_kill_tree(self):
        with tempfile.TemporaryDirectory() as tmp_base:
            special_home = Path(tmp_base) / 'h"$`%x'
            special_home.mkdir()
            env = os.environ.copy()
            env["HOME"] = str(special_home)
            env["DBUS_SESSION_BUS_ADDRESS"] = ""
            env["NO_COLOR"] = "1"

            lib_setup = Path(tmp_base) / "setup_lib.sh"
            lines = (REPO_ROOT / "setup.sh").read_text(encoding="utf-8").splitlines()
            patched = [
                f'readonly SCRIPT_DIR="{REPO_ROOT}"' if ln.startswith("readonly SCRIPT_DIR=") else ln
                for ln in lines[:-1]
            ]
            lib_setup.write_text("\n".join(patched) + "\n", encoding="utf-8")

            fcitx_dir = special_home / ".config" / "fcitx5"
            fcitx_dir.mkdir(parents=True)
            (fcitx_dir / "config").write_text(
                "[Hotkey/TriggerKeys]\n0=Control+space\n\n[Behavior/DisabledAddons]\n0=notificationitem\n",
                encoding="utf-8",
            )
            (fcitx_dir / "conf").mkdir()
            (fcitx_dir / "conf" / "custom.conf").write_text("CustomKey=1\n", encoding="utf-8")
            (fcitx_dir / "profile").write_text(
                "[Groups/0]\nName=Default\nDefault Layout=in\nDefaultIM=keyboard-in\n\n"
                "[Groups/0/Items/0]\nName=keyboard-in\n\n"
                "[GroupOrder]\n0=Default\n",
                encoding="utf-8",
            )
            envd_dir = special_home / ".config" / "environment.d"
            envd_dir.mkdir(parents=True)
            (envd_dir / "fcitx.conf").write_text("USER_ENV=1\n", encoding="utf-8")
            local_lib = special_home / ".local" / "lib"
            local_lib.mkdir(parents=True)
            (local_lib / "libFcitx5Core.so").write_text("userlib", encoding="utf-8")

            script = (
                f'set -euo pipefail; source "{lib_setup}"; '
                '_step_stop_fcitx() { return 0; }; fcitx5() { return 0; }; '
                '_step_deploy_fcitx_env >/dev/null 2>&1; '
                'test ! -e "$HOME/.config/fcitx5/config.bak.akshar"; '
                'test -f "$HOME/.config/environment.d/fcitx.conf.bak.akshar"; '
                'grep -q "0=Control+space" "$HOME/.config/fcitx5/config"; '
                '_step_deploy_gtk_app >/dev/null 2>&1; '
                '! grep -q "LD_LIBRARY_PATH" "$HOME/.local/bin/akshar-input-tools"; '
                'cat "$HOME/.local/share/applications/akshar-input-tools.desktop"; '
                'PATH=/nonexistent:/usr/bin:/bin _step_start_fcitx_daemon >/dev/null 2>&1 || true; '
                '! grep -q "Name=keyboard-us" "$HOME/.config/fcitx5/profile"; '
                'grep -q "Name=keyboard-in" "$HOME/.config/fcitx5/profile"; '
                'PREF_REMOVE_SYS_PKGS=yes _step_remove_fcitx_files >/dev/null 2>&1; '
                'test -f "$HOME/.config/fcitx5/config"; '
                'test -f "$HOME/.config/fcitx5/conf/custom.conf"; '
                'grep -q "USER_ENV=1" "$HOME/.config/environment.d/fcitx.conf"; '
                'test -f "$HOME/.local/lib/libFcitx5Core.so"; '
                'test -f "$HOME/.local/share/akshar/app/src/main.py"; '
                'bash -c \'sleep 30 & echo $! > "$1"; wait\' _ "$HOME/gc.pid" & '
                'parent=$!; '
                'for _ in $(seq 1 20); do [[ -s "$HOME/gc.pid" ]] && break; sleep 0.05; done; '
                'gc="$(cat "$HOME/gc.pid")"; '
                'kill -0 "$gc"; '
                '_kill_tree "$parent"; '
                'wait "$parent" 2>/dev/null || true; '
                'sleep 0.1; '
                '! kill -0 "$gc" 2>/dev/null'
            )
            res = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")
            expected_exec = f'Exec="{tmp_base}/h\\"\\$\\`%%x/.local/bin/akshar-input-tools"'
            self.assertIn(expected_exec, res.stdout)

    def test_setup_multi_lang_deploy_separate_gtk_and_fcitx(self):
        with tempfile.TemporaryDirectory() as tmp_home:
            env = os.environ.copy()
            env["HOME"] = tmp_home
            env["XDG_CONFIG_HOME"] = f"{tmp_home}/.config"
            env["XDG_DATA_HOME"] = f"{tmp_home}/.local/share"
            env["XDG_CACHE_HOME"] = f"{tmp_home}/.cache"
            env["DBUS_SESSION_BUS_ADDRESS"] = ""
            env["NO_COLOR"] = "1"

            lib_setup = Path(tmp_home) / "setup_lib.sh"
            lines = (REPO_ROOT / "setup.sh").read_text(encoding="utf-8").splitlines()
            patched = [
                f'readonly SCRIPT_DIR="{REPO_ROOT}"' if ln.startswith("readonly SCRIPT_DIR=") else ln
                for ln in lines[:-1]
            ]
            lib_setup.write_text("\n".join(patched) + "\n", encoding="utf-8")

            script = (
                f'set -euo pipefail; source "{lib_setup}"; '
                '_step_stop_fcitx() { return 0; }; fcitx5() { return 0; }; '
                'CLI_GTK_LANGS="hi,ur"; CLI_FCITX_LANGS="hi,bn"; '
                'apply_cli_preferences; '
                '_step_deploy_gtk_langs >/dev/null 2>&1; '
                'PREF_SYNC_ACCENT=no _step_deploy_fcitx_configs >/dev/null 2>&1; '
                'PATH=/nonexistent:/usr/bin:/bin _step_start_fcitx_daemon >/dev/null 2>&1 || true; '
                'test -f "$HOME/.local/share/fcitx5/inputmethod/akshar-hi.conf"; '
                'test -f "$HOME/.local/share/fcitx5/inputmethod/akshar-bn.conf"; '
                'test ! -e "$HOME/.local/share/fcitx5/inputmethod/akshar-ur.conf"; '
                'grep -q "Name=akshar-hi" "$HOME/.config/fcitx5/profile"; '
                'grep -q "Name=akshar-bn" "$HOME/.config/fcitx5/profile"; '
                '! grep -q "Name=akshar-ur" "$HOME/.config/fcitx5/profile"; '
                'grep -q "enabled_languages=hi,bn" "$HOME/.config/akshar-input-tools/ime.conf"; '
                'grep -q "\\"ur\\"" "$HOME/.config/akshar-input-tools/config.json"; '
                'FORCE_FULL_STATUS=1 refresh_status_cache; '
                'grep -q "Distribution" <<< "$CACHED_STATUS_BLOCK"; '
                'grep -q "Deployed Modules" <<< "$CACHED_STATUS_BLOCK"; '
                'grep -q "GTK 4 App" <<< "$CACHED_STATUS_BLOCK"; '
                'grep -q "Fcitx 5 IME" <<< "$CACHED_STATUS_BLOCK"; '
                'grep -q "Not installed" <<< "$CACHED_STATUS_BLOCK"; '
                '! grep -qE "(Symlink|Enabled Languages|Codebase Build|Daemon)" <<< "$CACHED_STATUS_BLOCK"; '
                'LS_OUT="$(show_language_status hi 0)"; '
                'grep -q "Yes" <<< "$LS_OUT"; '
                'grep -q "No" <<< "$LS_OUT"; '
                'grep -q "Features" <<< "$LS_OUT"; '
                'grep -qE "[0-9]+% readiness" <<< "$LS_OUT"; '
                '! grep -qE "\\b(Ready|Basic|Planned)\\b" <<< "$LS_OUT"; '
                'LS_ALL="$(show_language_status "" 0)"; '
                'grep -q "Ready" <<< "$LS_ALL"; '
                'grep -q "Feat" <<< "$LS_ALL"; '
                'grep -qE "[0-9]+%" <<< "$LS_ALL"; '
                'CORRUPT_BIN="$HOME/corrupt.bin"; '
                'printf "AKSHAR5X" > "$CORRUPT_BIN"; '
                '! _is_akshar5_bin "$CORRUPT_BIN"; '
                'mkdir -p "$XDG_DATA_HOME/akshar/emoji"; '
                'printf "AKSHAR5X" > "$XDG_DATA_HOME/akshar/emoji/emoji_hi.bin"; '
                'PREF_FCITX_LANGS="hi" _step_ensure_emoji >/dev/null 2>&1; '
                '_is_akshar5_bin "$XDG_DATA_HOME/akshar/emoji/emoji_hi.bin"; '
                'mkdir -p "$HOME/.local/share/akshar/dicts"; '
                'echo "d" > "$HOME/.local/share/akshar/dicts/hi.bin"; '
                'echo "m" > "$HOME/.local/share/akshar/dicts/mr.bin"; '
                'DEP_HI="$(show_language_deployments hi)"; '
                'grep -q "Common / Shared Files" <<< "$DEP_HI"; '
                'grep -q "dicts/hi.bin" <<< "$DEP_HI"; '
                '! grep -q "dicts/mr.bin" <<< "$DEP_HI"; '
                'DEP_MR="$(show_language_deployments mr)"; '
                'grep -q "Common / Shared Files" <<< "$DEP_MR"; '
                'grep -q "dicts/mr.bin" <<< "$DEP_MR"; '
                '! grep -q "dicts/hi.bin" <<< "$DEP_MR"; '
                'rm -f "$HOME/.local/bin/akshar-input-tools"; '
                'mkdir -p "$HOME/.local/bin"; '
                'ln -s /nonexistent "$HOME/.local/bin/akshar-input-tools"; '
                'FORCE_FULL_STATUS=1 refresh_status_cache; '
                'grep -q "GTK 4 App: .*Not installed" <<< "$CACHED_STATUS_BLOCK"; '
                '! grep -q "Symlink" <<< "$CACHED_STATUS_BLOCK"; '
                'mkdir -p "$GTK_APP_DIR/src"; '
                'echo "old" > "$GTK_APP_DIR/src/marker.txt"; '
                'old_app_dir="${GTK_APP_DIR}.old.test"; '
                '( '
                "  trap 'if [[ -n \"${old_app_dir:-}\" && -e \"$old_app_dir\" && ! -e \"$GTK_APP_DIR\" && ! -L \"$GTK_APP_DIR\" ]]; then mv \"$old_app_dir\" \"$GTK_APP_DIR\" 2>/dev/null || true; else rm -rf \"${old_app_dir:-}\"; fi; rm -rf \"${tmp_app_dir:-}\" \"${tmp_launcher:-}\"' EXIT; "
                '  mv "$GTK_APP_DIR" "$old_app_dir"; '
                '  exit 143 '
                ') || true; '
                'test -f "$GTK_APP_DIR/src/marker.txt"; '
                'grep -qx "old" "$GTK_APP_DIR/src/marker.txt"'
            )
            res = subprocess.run(["bash", "-c", script], env=env, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")


class TestLangManager(unittest.TestCase):
    def test_normalize_and_config_roundtrip(self):
        self.assertEqual(len(lm.LANGUAGES), 24)
        self.assertEqual(
            lm.normalize_lang_codes("HI-t-i0-und, brx, gom, sat, si, en, ur, hi, zz, mr"),
            ["hi", "brx", "gom", "sat", "si", "en", "ur", "mr"],
        )
        self.assertEqual(lm.normalize_lang_codes(["", "bad"]), ["hi"])

        with tempfile.TemporaryDirectory() as tmp:
            env = {
                "HOME": tmp,
                "XDG_CONFIG_HOME": f"{tmp}/cfg",
                "XDG_DATA_HOME": f"{tmp}/data",
                "XDG_CACHE_HOME": f"{tmp}/cache",
            }
            with mock.patch.dict(os.environ, env, clear=False):
                # Preserve unrelated config.json keys
                cfg = lm.config_json_path()
                cfg.parent.mkdir(parents=True)
                cfg.write_text('{"max_suggestion_box_size": 7}\n', encoding="utf-8")
                self.assertEqual(lm.save_gtk_languages(["hi", "ur"], active_code="ur"), ["hi", "ur"])
                self.assertEqual(lm.load_gtk_languages(), ["hi", "ur"])
                self.assertEqual(lm.load_gtk_active_language(), "ur")
                self.assertIn('"max_suggestion_box_size": 7', cfg.read_text(encoding="utf-8"))

                # Preserve unrelated ime.conf keys
                ime = lm.ime_conf_path()
                ime.write_text("enable_google_suggestions=false\n", encoding="utf-8")
                self.assertEqual(lm.save_fcitx_languages(["hi", "bn"]), ["hi", "bn"])
                self.assertEqual(lm.load_fcitx_languages(), ["hi", "bn"])
                self.assertIn("enable_google_suggestions=false", ime.read_text(encoding="utf-8"))

    def test_pillar_status_fallback_and_apply_fcitx(self):
        with tempfile.TemporaryDirectory() as tmp:
            env = {
                "HOME": tmp,
                "XDG_CONFIG_HOME": f"{tmp}/cfg",
                "XDG_DATA_HOME": f"{tmp}/data",
                "XDG_CACHE_HOME": f"{tmp}/cache",
            }
            with mock.patch.dict(os.environ, env, clear=False):
                os.environ.pop("AKSHAR_DICT_PATH", None)
                # Without native lib: Hindi still shows Yes in repo when source rules/dataset exist
                hi_py = lm.get_pillar_status("hi", has_native_lib=False)
                bn_py = lm.get_pillar_status("bn", has_native_lib=False)
                self.assertTrue(hi_py["has_local_support"])
                self.assertEqual(hi_py["pillars"]["dict"]["state"], "yes")
                self.assertEqual(hi_py["pillars"]["rules"]["state"], "yes")
                self.assertFalse(bn_py["has_local_support"])
                self.assertEqual(bn_py["pillars"]["dict"]["state"], "no")
                self.assertEqual(bn_py["pillars"]["rules"]["state"], "no")

                # With native lib: only Hindi currently has local fallback lexicon & rules
                hi_nat = lm.get_pillar_status("hi", has_native_lib=True)
                ur_nat = lm.get_pillar_status("ur", has_native_lib=True)
                mr_nat = lm.get_pillar_status("mr", has_native_lib=True)
                self.assertEqual(hi_nat["pillars"]["rules"]["state"], "yes")
                self.assertEqual(hi_nat["pillars"]["rules"]["state_label"], "Yes")
                self.assertEqual(hi_nat["pillars"]["dict"]["state"], "yes")
                self.assertEqual(ur_nat["pillars"]["dict"]["state"], "no")
                self.assertEqual(ur_nat["pillars"]["dict"]["state_label"], "No")
                self.assertEqual(ur_nat["pillars"]["rules"]["state"], "no")
                self.assertEqual(mr_nat["pillars"]["rules"]["state"], "no")
                self.assertEqual(mr_nat["pillars"]["rules"]["raw_state"], "missing")
                self.assertFalse(ur_nat["has_local_support"])
                self.assertFalse(mr_nat["has_local_support"])
                self.assertEqual(hi_nat["pillars"]["ai"]["state"], "no")
                self.assertEqual(hi_nat["pillars"]["ai"]["state_label"], "No")

                en_nat = lm.get_pillar_status("en", has_native_lib=True)
                sat_nat = lm.get_pillar_status("sat", has_native_lib=True)
                brx_nat = lm.get_pillar_status("brx", has_native_lib=True)
                self.assertEqual(en_nat["pillars"]["cache"]["state"], "no")
                self.assertEqual(en_nat["pillars"]["google"]["state"], "no")
                self.assertFalse(en_nat["has_local_support"])
                self.assertEqual(sat_nat["pillars"]["google"]["state"], "no")
                self.assertEqual(brx_nat["pillars"]["rules"]["raw_state"], "missing")
                self.assertEqual(brx_nat["pillars"]["rules"]["state"], "no")

                # 6th Features pillar and readiness % (with en N/A denominator exclusion)
                self.assertEqual(len(lm.PILLAR_ORDER), 6)
                self.assertIn("features", hi_nat["pillars"])
                self.assertTrue(hi_nat["readiness_label"].endswith("%"))
                self.assertGreater(hi_nat["readiness_score"], mr_nat["readiness_score"])
                self.assertEqual(en_nat["pillar_scores"]["cache"]["max"], 0)
                self.assertEqual(en_nat["pillar_scores"]["rules"]["max"], 0)
                self.assertEqual(en_nat["pillar_scores"]["google"]["max"], 0)
                self.assertEqual(en_nat["pillar_scores"]["features"]["max"], 5)
                self.assertEqual(hi_nat["pillar_scores"]["features"]["max"], 10)
                self.assertEqual(
                    sum(v["max"] for v in en_nat["pillar_scores"].values()),
                    60,
                )

                # Add dummy model -> ai still No because inference runtime is not integrated yet
                model_path = Path(tmp) / "data" / "akshar" / "models" / "multilingual.onnx"
                model_path.parent.mkdir(parents=True)
                model_path.write_text("stub", encoding="utf-8")
                self.assertEqual(lm.get_pillar_status("mr", has_native_lib=True)["pillars"]["ai"]["state"], "no")

                # apply_fcitx_languages prunes stale akshar-bn.conf, preserves keyboard-in, Groups/1, mozc, DefaultIM
                im_dir = lm.fcitx_im_dir()
                im_dir.mkdir(parents=True)
                (im_dir / "akshar-bn.conf").write_text("old", encoding="utf-8")
                prof = lm.fcitx_profile_path()
                prof.parent.mkdir(parents=True)
                prof.write_text(
                    "[Groups/0]\nName=Default\nDefault Layout=in\nDefaultIM=akshar-bn\n\n"
                    "[Groups/0/Items/0]\nName=keyboard-in\n\n"
                    "[Groups/0/Items/1]\nName=mozc\n\n"
                    "[Groups/0/Items/2]\nName=akshar-bn\n\n"
                    "[Groups/1]\nName=Extra\nDefault Layout=de\nDefaultIM=keyboard-de\n\n"
                    "[GroupOrder]\n0=Default\n1=Extra\n",
                    encoding="utf-8",
                )
                res = lm.apply_fcitx_languages(["hi", "ur"], reload_dbus=False)
                self.assertTrue(res["conf_changed"])
                self.assertTrue((im_dir / "akshar-hi.conf").is_file())
                self.assertTrue((im_dir / "akshar-ur.conf").is_file())
                self.assertFalse((im_dir / "akshar-bn.conf").exists())
                prof_text = prof.read_text(encoding="utf-8")
                self.assertIn("DefaultIM=keyboard-in", prof_text)
                self.assertIn("Name=mozc", prof_text)
                self.assertIn("Name=akshar-hi", prof_text)
                self.assertIn("Name=akshar-ur", prof_text)
                self.assertNotIn("Name=akshar-bn", prof_text)
                self.assertNotIn("Name=keyboard-us", prof_text)
                self.assertIn("[Groups/1]", prof_text)
                self.assertIn("1=Extra", prof_text)

                # installed-langs returns union of GTK + Fcitx + deployed confs in canonical order
                lm.save_gtk_languages(["hi", "mr"])
                lm.save_fcitx_languages(["hi", "ur"])
                self.assertEqual(lm.get_installed_lang_codes(), ["hi", "mr", "ur"])

                # Per-language cache clear deletes only the chosen language
                cache_dir = Path(tmp) / "cache" / "akshar-input-tools"
                cache_dir.mkdir(parents=True)
                import sqlite3
                db = cache_dir / "cache.sqlite3"
                with contextlib.closing(sqlite3.connect(str(db))) as conn:
                    with conn:
                        conn.execute("CREATE TABLE cache (lang TEXT, word TEXT, candidates TEXT, PRIMARY KEY (lang, word))")
                        conn.execute("INSERT INTO cache VALUES ('hi-t-i0-und', 'namaste', '[\"नमस्ते\"]')")
                        conn.execute("INSERT INTO cache VALUES ('mr-t-i0-und', 'namaskar', '[\"नमस्कार\"]')")
                with mock.patch.dict(os.environ, {"XDG_CACHE_HOME": f"{tmp}/cache"}):
                    self.assertEqual(lm.clear_cache_for_lang("mr"), 1)
                with contextlib.closing(sqlite3.connect(str(db))) as conn:
                    rows = conn.execute("SELECT lang FROM cache").fetchall()
                self.assertEqual(rows, [("hi-t-i0-und",)])

    def test_delete_language_assets_reference_checked(self):
        with tempfile.TemporaryDirectory() as tmp:
            env = {
                "HOME": tmp,
                "XDG_CONFIG_HOME": f"{tmp}/cfg",
                "XDG_DATA_HOME": f"{tmp}/data",
                "XDG_CACHE_HOME": f"{tmp}/cache",
            }
            with mock.patch.dict(os.environ, env, clear=False):
                dicts = Path(tmp) / "data" / "akshar" / "dicts"
                models = Path(tmp) / "data" / "akshar" / "models"
                dicts.mkdir(parents=True)
                models.mkdir(parents=True)
                hi_bin = dicts / "hi.bin"
                legacy_bin = Path(tmp) / "data" / "akshar" / "hindi_dict.bin"
                hi_model = models / "hi.onnx"
                multi_model = models / "multilingual.onnx"
                for p in (hi_bin, legacy_bin, hi_model, multi_model):
                    p.write_bytes(b"stub")

                # Still used by GTK -> kept
                r1 = lm.delete_language_assets_if_unused("hi", gtk_langs=["hi"], fcitx_langs=["mr"])
                self.assertEqual(r1["kept_reason"], "in_use_by_gtk")
                self.assertTrue(hi_bin.is_file() and legacy_bin.is_file() and hi_model.is_file())

                # Still used by Fcitx 5 -> kept
                r2 = lm.delete_language_assets_if_unused("hi", gtk_langs=["mr"], fcitx_langs=["hi"])
                self.assertEqual(r2["kept_reason"], "in_use_by_fcitx")
                self.assertTrue(hi_bin.is_file())

                # Used by both -> kept
                r3 = lm.delete_language_assets_if_unused("hi", gtk_langs=["hi"], fcitx_langs=["hi"])
                self.assertEqual(r3["kept_reason"], "in_use_by_both")
                self.assertTrue(hi_bin.is_file())

                # Neither uses hi (and Fcitx 5 not configured on disk) -> deletes hi assets, keeps multilingual
                r4 = lm.delete_language_assets_if_unused("hi", gtk_langs=["mr"], fcitx_langs=None)
                self.assertEqual(r4["kept_reason"], "none")
                self.assertFalse(hi_bin.exists())
                self.assertFalse(legacy_bin.exists())
                self.assertFalse(hi_model.exists())
                self.assertTrue(multi_model.is_file())

    def test_window_dropdown_resolution_and_css(self):
        try:
            from src import window as window_mod
            import gi
            gi.require_version("Gtk", "4.0")
            from gi.repository import Gtk
        except Exception as exc:
            self.skipTest(f"GTK unavailable: {exc}")

        # 1 enabled lang -> single item (header dropdown hidden)
        usable, locked = window_mod.MainWindow._resolve_dropdown_codes(["hi"], True, lambda _: True)
        self.assertEqual(usable, ["hi"])
        self.assertEqual(locked, [])

        # Google OFF with local support for both hi & ur -> both remain usable
        usable, locked = window_mod.MainWindow._resolve_dropdown_codes(
            ["hi", "ur"], False, lambda c: c in ("hi", "ur")
        )
        self.assertEqual(usable, ["hi", "ur"])
        self.assertEqual(locked, [])

        # Google OFF without native lib -> only hi remains usable, bn locked out
        usable, locked = window_mod.MainWindow._resolve_dropdown_codes(
            ["hi", "bn"], False, lambda c: c == "hi"
        )
        self.assertEqual(usable, ["hi"])
        self.assertEqual(locked, ["bn"])

        # CSS parses cleanly
        errors = []
        provider = Gtk.CssProvider()
        provider.connect("parsing-error", lambda _p, _sec, err: errors.append(err.message))
        provider.load_from_path(str(REPO_ROOT / "assets" / "style.css"))
        self.assertEqual(errors, [])

        # Emoji grapheme counting (ZWJ, flag pair, skin tone, keycap, VS16, VS15, Indic ZWJ safe)
        count_e = window_mod.MainWindow._count_emojis
        self.assertEqual(count_e("नमस्ते 123 © ✓"), 0)
        self.assertEqual(count_e("❤\ufe0e"), 0)  # VS15 text presentation is not an emoji
        self.assertEqual(count_e("र्‍य"), 0)  # Indic ZWJ is not an emoji
        self.assertEqual(count_e("🙏"), 1)
        self.assertEqual(count_e("⬅️ ⬆️ ⬇️"), 3)
        self.assertEqual(count_e("नमस्ते 🙏 👨‍🚒 🇮🇳 👍🏽 1️⃣ ❤️ ©️"), 7)

    def test_native_orchestrator_pillar_status_via_ctypes(self):
        repo_lib = REPO_ROOT / "build" / "core" / "libakshar.so"
        if not repo_lib.exists():
            self.skipTest("build/core/libakshar.so not built")
        import ctypes
        lib = ctypes.CDLL(str(repo_lib))
        self.assertTrue(hasattr(lib, "akshar_get_pillar_status"))

        class PillarInfo(ctypes.Structure):
            _fields_ = [("state", ctypes.c_int), ("detail", ctypes.c_char_p)]

        class LangStatus(ctypes.Structure):
            _fields_ = [
                ("lang_code", ctypes.c_char_p),
                ("cache", PillarInfo),
                ("dict", PillarInfo),
                ("rules", PillarInfo),
                ("google", PillarInfo),
                ("ai", PillarInfo),
            ]

        class LangMetrics(ctypes.Structure):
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

        lib.akshar_engine_create.restype = ctypes.c_void_p
        lib.akshar_engine_create.argtypes = [ctypes.c_char_p]
        lib.akshar_engine_destroy.argtypes = [ctypes.c_void_p]
        lib.akshar_get_pillar_status.restype = ctypes.c_bool
        lib.akshar_get_pillar_status.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(LangStatus)]
        lib.akshar_get_language_metrics.restype = ctypes.c_bool
        lib.akshar_get_language_metrics.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(LangMetrics)]

        handle = lib.akshar_engine_create(b":memory:")
        self.assertTrue(handle)
        try:
            st = LangStatus()
            self.assertTrue(lib.akshar_get_pillar_status(handle, b"hi", ctypes.byref(st)))
            self.assertEqual(st.lang_code, b"hi")
            self.assertEqual(st.rules.state, 2)  # READY
            self.assertEqual(st.cache.state, 2)
            self.assertEqual(st.google.state, 2)
            mt = LangMetrics()
            self.assertTrue(lib.akshar_get_language_metrics(handle, b"hi", ctypes.byref(mt)))
            self.assertEqual(mt.rule_detail_tier, 3)
            self.assertEqual(mt.has_native_digits, 1)
            self.assertEqual(mt.emoji_tier, 2)
        finally:
            lib.akshar_engine_destroy(handle)


if __name__ == "__main__":
    unittest.main()
