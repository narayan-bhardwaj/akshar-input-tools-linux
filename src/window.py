# ==============================================================================
#  ॥ आकल्पजन्मकोटीनां यज्ञव्रततपःक्रियाः ।
#    ताः सर्वाः सफला देवि गुरोः सन्तोषमात्रतः ॥
#
#  🙏 Dedicated in the Beloved Lotus Feet of My Pujya Gurudev
#     Sant Shri Asharamji Bapu ♥️ 🙇
#
#  ✨ Made with devotion by Narayan Bhardwaj
# ==============================================================================
# Version: 1.0

"""
Main GTK 4 editor window and Libadwaita Preferences UI for Akshar Input Tools.
Hosts real-time transliteration with weighted multi-pillar ranking, #1-candidate
locking on async Google API updates, post-space inline emoji bar (Space/Enter/Tab
insert +1 space), live word/char/emoji status counts, and separate per-language
controls for both the GTK 4 desktop app and Fcitx 5 IME.
"""

import json
import logging
import os
import re
import shutil
import threading
from pathlib import Path
from typing import Callable, Dict, List, Optional
import gi
gi.require_version('Gtk', '4.0')
from gi.repository import Gtk, Gdk, GLib, Gio, Graphene, Pango

from .engine import TransliterationEngine, is_disallowed_ascii_candidate
from .popover import SuggestionBox
from .languages import (
    LANGUAGES,
    DEFAULT_LANGUAGE_CODE,
    DEFAULT_LANGUAGE_ID,
    GOOGLE_SUPPORTED_CODES,
    get_language_by_code,
    get_language_by_id,
)
from . import lang_manager

_NUMBER_KEYS = {
    Gdk.KEY_1: 1, Gdk.KEY_KP_1: 1,
    Gdk.KEY_2: 2, Gdk.KEY_KP_2: 2,
    Gdk.KEY_3: 3, Gdk.KEY_KP_3: 3,
    Gdk.KEY_4: 4, Gdk.KEY_KP_4: 4,
    Gdk.KEY_5: 5, Gdk.KEY_KP_5: 5,
    Gdk.KEY_6: 6, Gdk.KEY_KP_6: 6,
    Gdk.KEY_7: 7, Gdk.KEY_KP_7: 7,
    Gdk.KEY_8: 8, Gdk.KEY_KP_8: 8,
    Gdk.KEY_9: 9, Gdk.KEY_KP_9: 9,
    Gdk.KEY_0: 10, Gdk.KEY_KP_0: 10,
}


class MainWindow(Gtk.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="Akshar Input Tools")
        self.set_default_size(720, 520)
        self.add_css_class("main-window")

        # Load Preferences
        self._load_preferences()

        # Engine & State
        self.engine = TransliterationEngine()
        self._dropdown_langs: List[dict] = []
        self._syncing_lang_dropdown = False
        self.is_active = True
        self.request_seq = 0
        self.debounce_timer_id = None
        self._copy_reset_timer_id = None
        self._syncing_prefs = False
        self._destroyed = False
        self._gnome_settings = None
        self._gnome_settings_handler_id = None
        self._style_manager_handler_id = None
        self.is_committing = False
        self.current_word = ""
        self.hidden_top_candidate: Optional[str] = None
        self.word_start_offset = -1
        self.word_end_offset = -1

        # Setup Gio Actions & UI
        self._setup_actions()
        self._build_header_bar()
        self._build_main_view()
        self._build_status_bar()
        self._sync_language_dropdown_state()
        self._setup_key_controller()

        # System theme sync (Light/Dark mode)
        try:
            gi.require_version('Adw', '1')
            from gi.repository import Adw
            self.style_manager = Adw.StyleManager.get_default()
            self._style_manager_handler_id = self.style_manager.connect("notify::dark", self._on_dark_changed)
            self._apply_dark_mode(self.style_manager.get_dark())
        except Exception:
            self.style_manager = None

        # System accent color sync
        self._init_accent_sync()
        self.connect("destroy", self._on_window_destroy)

    def _on_window_destroy(self, _widget):
        self._destroyed = True
        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None
        if self._copy_reset_timer_id is not None:
            GLib.source_remove(self._copy_reset_timer_id)
            self._copy_reset_timer_id = None
        for tid in list(getattr(self, "_transient_timer_ids", ())):
            try:
                GLib.source_remove(tid)
            except Exception:
                pass
        if hasattr(self, "_transient_timer_ids"):
            self._transient_timer_ids.clear()
        if self._gnome_settings is not None and self._gnome_settings_handler_id is not None:
            try:
                self._gnome_settings.disconnect(self._gnome_settings_handler_id)
            except Exception:
                pass
            self._gnome_settings_handler_id = None
        if getattr(self, "style_manager", None) is not None and self._style_manager_handler_id is not None:
            try:
                self.style_manager.disconnect(self._style_manager_handler_id)
            except Exception:
                pass
            self._style_manager_handler_id = None
        if hasattr(self, "engine") and self.engine is not None:
            self.engine.close()

    def _init_accent_sync(self):
        """Monitor GNOME system accent color and sync Fcitx 5 themes dynamically."""
        try:
            schema_source = Gio.SettingsSchemaSource.get_default()
            if not schema_source:
                self._gnome_settings = None
                return
            schema = schema_source.lookup("org.gnome.desktop.interface", True)
            if not schema or not schema.has_key("accent-color"):
                self._gnome_settings = None
                return
            self._gnome_settings = Gio.Settings.new("org.gnome.desktop.interface")
            self._gnome_settings_handler_id = self._gnome_settings.connect(
                "changed::accent-color", self._on_gnome_accent_changed
            )
            self._sync_fcitx5_accent(self._gnome_settings.get_string("accent-color"))
        except Exception:
            self._gnome_settings = None

    def _on_gnome_accent_changed(self, settings, key):
        try:
            accent = settings.get_string("accent-color")
            self._sync_fcitx5_accent(accent)
        except Exception:
            pass

    @staticmethod
    def _replace_section_key(text: str, section: str, key: str, value: str) -> str:
        pattern = re.compile(rf"(^\[{re.escape(section)}\]\r?\n(?:(?!^\[).*\r?\n)*?)^{re.escape(key)}=.*$", re.MULTILINE)
        return pattern.sub(rf"\1{key}={value}", text)

    def _sync_fcitx5_accent(self, accent_name: str):
        accent_map = {
            "teal": ("#2190a4", "#5bc8af"),
            "green": ("#3a944a", "#62c073"),
            "yellow": ("#c88800", "#e5a50a"),
            "orange": ("#ed5b00", "#ff7800"),
            "red": ("#e62d42", "#ff5a6a"),
            "pink": ("#d56199", "#f085b7"),
            "purple": ("#9141ac", "#c061cb"),
            "slate": ("#6f8396", "#99aab8"),
            "blue": ("#3584e4", "#78aeed"),
        }
        accent_hex, comment_hex = accent_map.get(accent_name, ("#3584e4", "#78aeed"))
        xdg_data = os.environ.get("XDG_DATA_HOME", "").strip()
        data_dir = Path(xdg_data) if xdg_data else (Path.home() / ".local" / "share")
        theme_dir = data_dir / "fcitx5" / "themes"
        for theme_name, c_hex, is_dark in [("akshar-light", accent_hex, False), ("akshar-dark", comment_hex, True)]:
            conf = theme_dir / theme_name / "theme.conf"
            if conf.exists():
                try:
                    orig_text = conf.read_text(encoding="utf-8")
                    text = re.sub(r"^HighlightBackgroundColor=.*", f"HighlightBackgroundColor={accent_hex}", orig_text, flags=re.MULTILINE)
                    text = re.sub(r"^CandidateCommentColor=.*", f"CandidateCommentColor={c_hex}", text, flags=re.MULTILINE)
                    text = self._replace_section_key(text, "InputPanel/Highlight", "Color", accent_hex)
                    text = self._replace_section_key(text, "Menu/Highlight", "Color", accent_hex)
                    text = self._replace_section_key(text, "InputPanel/Background", "BorderColor", accent_hex)
                    text = self._replace_section_key(text, "Menu/Background", "BorderColor", accent_hex)
                    if is_dark:
                        text = self._replace_section_key(text, "InputPanel/Background", "Color", "#000000")
                        text = self._replace_section_key(text, "Menu/Background", "Color", "#000000")
                    if text != orig_text:
                        self._atomic_write_text(conf, text)
                except Exception:
                    pass

    def _on_dark_changed(self, style_manager, pspec):
        self._apply_dark_mode(style_manager.get_dark())

    def _apply_dark_mode(self, is_dark: bool):
        if is_dark:
            self.add_css_class("dark-theme")
            self.remove_css_class("light-theme")
        else:
            self.add_css_class("light-theme")
            self.remove_css_class("dark-theme")

    def _setup_actions(self):
        """Setup Gio actions for application menu and preferences."""
        active_prefs = self._get_gtk_pillar_prefs(self.active_lang_code)
        # 1. Toggle Recent Suggestions action (stateful boolean)
        self.act_recent = Gio.SimpleAction.new_stateful(
            "toggle_recent", None, GLib.Variant.new_boolean(active_prefs["enable_recent_suggestions"])
        )
        self.act_recent.connect("change-state", self._on_action_toggle_recent)
        self.add_action(self.act_recent)

        # 2. Toggle Dictionary Suggestions action (stateful boolean)
        self.act_dict = Gio.SimpleAction.new_stateful(
            "toggle_dict", None, GLib.Variant.new_boolean(active_prefs["enable_dict_suggestions"])
        )
        self.act_dict.connect("change-state", self._on_action_toggle_dict)
        self.add_action(self.act_dict)

        # 3. Toggle Rule-Based Suggestions action (stateful boolean)
        self.act_rule = Gio.SimpleAction.new_stateful(
            "toggle_rule", None, GLib.Variant.new_boolean(active_prefs["enable_rule_suggestions"])
        )
        self.act_rule.connect("change-state", self._on_action_toggle_rule)
        self.add_action(self.act_rule)

        # 4. Toggle Google API action (stateful boolean)
        self.act_google = Gio.SimpleAction.new_stateful(
            "toggle_google", None, GLib.Variant.new_boolean(active_prefs["enable_google_suggestions"])
        )
        self.act_google.connect("change-state", self._on_action_toggle_google)
        self.add_action(self.act_google)

        # 5. Preferences Dialog Action
        act_pref = Gio.SimpleAction.new("preferences", None)
        act_pref.connect("activate", lambda a, p: self.show_preferences_dialog())
        self.add_action(act_pref)

        # 6. About Dialog Action
        act_about = Gio.SimpleAction.new("about", None)
        act_about.connect("activate", lambda a, p: self.show_about_dialog())
        self.add_action(act_about)

        # 7. Clear Text Action
        act_clear = Gio.SimpleAction.new("clear_text", None)
        act_clear.connect("activate", lambda a, p: self._on_clear_clicked(None))
        self.add_action(act_clear)

        # 8. Copy Text Action
        act_copy = Gio.SimpleAction.new("copy_text", None)
        act_copy.connect("activate", lambda a, p: self._on_copy_clicked(None))
        self.add_action(act_copy)

    @staticmethod
    def _clamp_box_size(val, default: int = 10) -> int:
        if isinstance(val, bool):
            return default
        try:
            return max(0, min(10, int(val)))
        except (TypeError, ValueError):
            return default

    def _load_preferences(self):
        """Load GTK Desktop App preferences from ~/.config/akshar-input-tools/config.json."""
        self.enable_recent_suggestions = True
        self.enable_dict_suggestions = True
        self.enable_rule_suggestions = True
        self.enable_google_suggestions = True
        self.enable_indic_numerals = True
        self.enable_emoji_suggestions = True
        self.max_suggestion_box_size = 10
        self.max_emoji_suggestion_size = 6
        self.enabled_gtk_languages: List[str] = [DEFAULT_LANGUAGE_CODE]
        self.active_lang_code: str = DEFAULT_LANGUAGE_CODE
        self.current_lang: str = DEFAULT_LANGUAGE_ID
        self.gtk_lang_prefs: Dict[str, Dict[str, bool]] = {}

        self.pref_row_max_size = None
        self.pref_row_max_emoji_size = None
        self._active_lang_pref_rows: Dict[str, Dict[str, object]] = {}

        try:
            cfg_file = lang_manager.config_json_path()
            if cfg_file.exists():
                with open(cfg_file, "r", encoding="utf-8") as f:
                    data = json.load(f)
                    self.enable_recent_suggestions = bool(
                        data.get("enable_recent_suggestions", data.get("enable_cache_suggestions", True))
                    )
                    self.enable_dict_suggestions = bool(data.get("enable_dict_suggestions", True))
                    self.enable_rule_suggestions = bool(data.get("enable_rule_suggestions", True))
                    self.enable_google_suggestions = bool(data.get("enable_google_suggestions", True))
                    self.enable_indic_numerals = bool(data.get("enable_indic_numerals", True))
                    self.enable_emoji_suggestions = bool(data.get("enable_emoji_suggestions", True))
                    self.max_suggestion_box_size = self._clamp_box_size(
                        data.get("max_suggestion_box_size", 10)
                    )
                    self.max_emoji_suggestion_size = self._clamp_box_size(
                        data.get("max_emoji_suggestion_size", 6), default=6
                    )
                    self.enabled_gtk_languages = lang_manager.normalize_lang_codes(
                        data.get("enabled_languages", [DEFAULT_LANGUAGE_CODE])
                    )
                    raw_active = str(data.get("active_language", "")).strip().lower().split("-", 1)[0]
                    self.active_lang_code = (
                        raw_active if raw_active in self.enabled_gtk_languages else self.enabled_gtk_languages[0]
                    )
                    active_meta = get_language_by_code(self.active_lang_code)
                    self.current_lang = active_meta["id"] if active_meta else DEFAULT_LANGUAGE_ID
                    raw_lang_settings = data.get("language_settings", {})
                    if isinstance(raw_lang_settings, dict):
                        base = {
                            "enable_recent_suggestions": self.enable_recent_suggestions,
                            "enable_dict_suggestions": self.enable_dict_suggestions,
                            "enable_rule_suggestions": self.enable_rule_suggestions,
                            "enable_google_suggestions": self.enable_google_suggestions,
                            "enable_indic_numerals": self.enable_indic_numerals,
                            "enable_emoji_suggestions": self.enable_emoji_suggestions,
                        }
                        for raw_code, raw_vals in raw_lang_settings.items():
                            code = str(raw_code).strip().lower().split("-", 1)[0]
                            if code in lang_manager.VALID_LANG_CODES and isinstance(raw_vals, dict):
                                merged = dict(base)
                                for pkey in lang_manager.LANG_PREF_KEYS:
                                    if pkey in raw_vals:
                                        merged[pkey] = bool(raw_vals[pkey])
                                self.gtk_lang_prefs[code] = merged
        except Exception as e:
            logging.getLogger("akshar").warning(f"Failed to load GTK preferences: {e}")

    def _get_gtk_pillar_prefs(self, code: Optional[str] = None) -> Dict[str, bool]:
        target = (code or self.active_lang_code or DEFAULT_LANGUAGE_CODE).strip().lower().split("-", 1)[0]
        base = {
            "enable_recent_suggestions": self.enable_recent_suggestions,
            "enable_dict_suggestions": self.enable_dict_suggestions,
            "enable_rule_suggestions": self.enable_rule_suggestions,
            "enable_google_suggestions": self.enable_google_suggestions,
            "enable_indic_numerals": self.enable_indic_numerals,
            "enable_emoji_suggestions": self.enable_emoji_suggestions,
        }
        override = self.gtk_lang_prefs.get(target)
        if isinstance(override, dict):
            for pkey in lang_manager.LANG_PREF_KEYS:
                if pkey in override:
                    base[pkey] = bool(override[pkey])
        return base

    def _sync_active_lang_actions(self):
        if not hasattr(self, "act_recent"):
            return
        prefs = self._get_gtk_pillar_prefs(self.active_lang_code)
        self._syncing_prefs = True
        try:
            self.act_recent.set_state(GLib.Variant.new_boolean(prefs["enable_recent_suggestions"]))
            self.act_dict.set_state(GLib.Variant.new_boolean(prefs["enable_dict_suggestions"]))
            self.act_rule.set_state(GLib.Variant.new_boolean(prefs["enable_rule_suggestions"]))
            self.act_google.set_state(GLib.Variant.new_boolean(prefs["enable_google_suggestions"]))
        finally:
            self._syncing_prefs = False

    @staticmethod
    def _atomic_write_text(target: Path, content: str):
        lang_manager.atomic_write_text(target, content)

    def _save_preferences(self):
        """Atomically save GTK Desktop App preferences to ~/.config/akshar-input-tools/config.json."""
        try:
            data = {
                "enable_recent_suggestions": self.enable_recent_suggestions,
                "enable_dict_suggestions": self.enable_dict_suggestions,
                "enable_rule_suggestions": self.enable_rule_suggestions,
                "enable_google_suggestions": self.enable_google_suggestions,
                "enable_indic_numerals": self.enable_indic_numerals,
                "enable_emoji_suggestions": self.enable_emoji_suggestions,
                "max_suggestion_box_size": self.max_suggestion_box_size,
                "max_emoji_suggestion_size": self.max_emoji_suggestion_size,
                "enabled_languages": list(self.enabled_gtk_languages),
                "active_language": self.active_lang_code,
                "language_settings": {
                    code: {k: bool(vals.get(k, True)) for k in lang_manager.LANG_PREF_KEYS}
                    for code, vals in sorted(self.gtk_lang_prefs.items())
                },
            }
            self._atomic_write_text(lang_manager.config_json_path(), json.dumps(data, indent=2) + "\n")
        except Exception as e:
            logging.getLogger("akshar").warning(f"Failed to save GTK preferences: {e}")

    def _load_ime_preferences(self) -> Dict[str, object]:
        """Load Fcitx 5 IME preferences from ~/.config/akshar-input-tools/ime.conf."""
        prefs: Dict[str, object] = {
            "enable_recent_suggestions": True,
            "enable_dict_suggestions": True,
            "enable_rule_suggestions": True,
            "enable_google_suggestions": True,
            "enable_indic_numerals": True,
            "enable_emoji_suggestions": True,
            "max_suggestion_box_size": 10,
            "max_emoji_suggestion_size": 6,
            "enabled_languages": lang_manager.load_fcitx_languages(),
            "language_settings": {},
        }
        raw_lang_overrides: List[tuple] = []
        try:
            ime_file = lang_manager.ime_conf_path()
            if ime_file.exists():
                for raw_line in ime_file.read_text(encoding="utf-8").splitlines():
                    line = raw_line.strip()
                    if not line or line.startswith("#") or line.startswith("[") or "=" not in line:
                        continue
                    key, val = (part.strip() for part in line.split("=", 1))
                    if key == "max_suggestion_box_size":
                        prefs[key] = self._clamp_box_size(val, 10)
                    elif key == "max_emoji_suggestion_size":
                        prefs[key] = self._clamp_box_size(val, 6)
                    elif key == "enabled_languages":
                        prefs[key] = lang_manager.normalize_lang_codes(val)
                    elif key.startswith("lang."):
                        parts = key.split(".", 2)
                        lcode = parts[1].strip().lower() if len(parts) == 3 else ""
                        if len(parts) == 3 and lcode in lang_manager.VALID_LANG_CODES and parts[2] in lang_manager.LANG_PREF_KEYS:
                            raw_lang_overrides.append((lcode, parts[2], val.lower() in ("true", "1", "yes", "on")))
                    elif key in prefs:
                        prefs[key] = val.lower() in ("true", "1", "yes", "on")
        except Exception as e:
            logging.getLogger("akshar").warning(f"Failed to load IME preferences: {e}")

        lang_settings: Dict[str, Dict[str, bool]] = {}
        base = {k: bool(prefs.get(k, True)) for k in lang_manager.LANG_PREF_KEYS}
        for code, pkey, pval in raw_lang_overrides:
            lang_settings.setdefault(code, dict(base))[pkey] = pval
        prefs["language_settings"] = lang_settings
        return prefs

    def _save_ime_preferences(self, prefs: Dict[str, object]):
        """Atomically save Fcitx 5 IME preferences so the running IME daemon reloads immediately."""
        try:
            ime_file = lang_manager.ime_conf_path()
            ime_file.parent.mkdir(parents=True, exist_ok=True)
            enabled_codes = lang_manager.normalize_lang_codes(
                prefs.get("enabled_languages", [DEFAULT_LANGUAGE_CODE])
            )
            lines = [
                "# Akshar Fcitx 5 Input Method Preferences (auto-reloaded by libakshar-fcitx5.so)",
                f"enable_recent_suggestions={'true' if prefs.get('enable_recent_suggestions', True) else 'false'}",
                f"enable_dict_suggestions={'true' if prefs.get('enable_dict_suggestions', True) else 'false'}",
                f"enable_rule_suggestions={'true' if prefs.get('enable_rule_suggestions', True) else 'false'}",
                f"enable_google_suggestions={'true' if prefs.get('enable_google_suggestions', True) else 'false'}",
                f"enable_indic_numerals={'true' if prefs.get('enable_indic_numerals', True) else 'false'}",
                f"enable_emoji_suggestions={'true' if prefs.get('enable_emoji_suggestions', True) else 'false'}",
                f"max_suggestion_box_size={self._clamp_box_size(prefs.get('max_suggestion_box_size', 10))}",
                f"max_emoji_suggestion_size={self._clamp_box_size(prefs.get('max_emoji_suggestion_size', 6), default=6)}",
                f"enabled_languages={','.join(enabled_codes)}",
            ]
            lang_settings = prefs.get("language_settings", {})
            if isinstance(lang_settings, dict):
                base = {k: bool(prefs.get(k, True)) for k in lang_manager.LANG_PREF_KEYS}
                for code in sorted(lang_settings.keys()):
                    if code not in lang_manager.VALID_LANG_CODES or not isinstance(lang_settings[code], dict):
                        continue
                    merged = dict(base)
                    for pkey in lang_manager.LANG_PREF_KEYS:
                        if pkey in lang_settings[code]:
                            merged[pkey] = bool(lang_settings[code][pkey])
                    for pkey in lang_manager.LANG_PREF_KEYS:
                        lines.append(f"lang.{code}.{pkey}={'true' if merged[pkey] else 'false'}")
            self._atomic_write_text(ime_file, "\n".join(lines) + "\n")
        except Exception as e:
            logging.getLogger("akshar").warning(f"Failed to save IME preferences: {e}")

    @staticmethod
    def _resolve_dropdown_codes(
        enabled_codes: List[str],
        enable_google: bool,
        has_local_fn: Callable[[str], bool],
    ):
        enabled = lang_manager.normalize_lang_codes(enabled_codes)
        if enable_google:
            return enabled, []
        usable = [code for code in enabled if has_local_fn(code)]
        locked_out = [code for code in enabled if code not in usable]
        if not usable:
            return enabled[:1], locked_out
        return usable, locked_out

    def _sync_language_dropdown_state(self):
        """Filter header dropdown to enabled GTK languages; hide when only 1 is active."""
        if not hasattr(self, "lang_dropdown"):
            return

        def _has_local(code: str) -> bool:
            return bool(lang_manager.get_pillar_status(code, engine=self.engine)["has_local_support"])

        usable_codes, locked_out = self._resolve_dropdown_codes(
            self.enabled_gtk_languages,
            False,
            lambda c: bool(self._get_gtk_pillar_prefs(c)["enable_google_suggestions"] and c in GOOGLE_SUPPORTED_CODES) or _has_local(c),
        )
        self._dropdown_langs = [get_language_by_code(c) for c in usable_codes if get_language_by_code(c)]
        if not self._dropdown_langs:
            self._dropdown_langs = [LANGUAGES[0]]

        if self.active_lang_code not in [l["code"] for l in self._dropdown_langs]:
            self.active_lang_code = self._dropdown_langs[0]["code"]
            self.current_lang = self._dropdown_langs[0]["id"]

        self._syncing_lang_dropdown = True
        try:
            self.lang_dropdown.set_model(Gtk.StringList.new([l["name"] for l in self._dropdown_langs]))
            sel_idx = next(
                (i for i, l in enumerate(self._dropdown_langs) if l["code"] == self.active_lang_code),
                0,
            )
            self.lang_dropdown.set_selected(sel_idx)
            self.lang_dropdown.set_visible(len(self._dropdown_langs) >= 2)
            self.lang_dropdown.set_sensitive(len(self._dropdown_langs) >= 2)
        finally:
            self._syncing_lang_dropdown = False

        active_meta = get_language_by_code(self.active_lang_code) or LANGUAGES[0]
        self.current_lang = active_meta["id"]
        lang_name = active_meta["name"].split(" ")[0]
        status_info = lang_manager.get_pillar_status(active_meta["code"], engine=self.engine)
        active_google = self._get_gtk_pillar_prefs(active_meta["code"])["enable_google_suggestions"]

        if locked_out:
            missing_str = ", ".join(c.upper() for c in locked_out)
            self.lang_dropdown.set_tooltip_text(
                f"Disabled without Google API: {missing_str}"
            )
        elif not active_google and status_info["pillars"]["rules"]["raw_state"] == "basic":
            self.lang_dropdown.set_tooltip_text(
                f"{lang_name}: Basic offline mode (enable Google API for full accuracy)"
            )
        else:
            self.lang_dropdown.set_tooltip_text("Select Transliteration Language")

        if self.is_active and hasattr(self, "status_mode"):
            suffix = " (offline)" if (not active_google and status_info["pillars"]["rules"]["raw_state"] == "basic") else ""
            self.status_mode.set_label(f"● Active: {lang_name}{suffix}")
        self._sync_active_lang_actions()

    def _apply_bool_action(
        self,
        action,
        value,
        attr_name: str,
        sync_lang: bool = False,
    ):
        val = value.get_boolean()
        action.set_state(value)
        code = self.active_lang_code
        prefs = self._get_gtk_pillar_prefs(code)
        prefs[attr_name] = val
        self.gtk_lang_prefs[code] = prefs
        self._save_preferences()
        prev_lang = self.active_lang_code
        if sync_lang:
            self._sync_language_dropdown_state()
        row = self._active_lang_pref_rows.get(code, {}).get(attr_name)
        if row and row.get_active() != val:
            self._syncing_prefs = True
            try:
                row.set_active(val)
            finally:
                self._syncing_prefs = False
        if self.active_lang_code != prev_lang:
            self._clear_active_word()
        else:
            self._retrigger_active_word()

    def _on_action_toggle_recent(self, action, value):
        self._apply_bool_action(action, value, "enable_recent_suggestions")

    def _on_action_toggle_dict(self, action, value):
        self._apply_bool_action(action, value, "enable_dict_suggestions")

    def _on_action_toggle_rule(self, action, value):
        self._apply_bool_action(action, value, "enable_rule_suggestions")

    def _on_action_toggle_google(self, action, value):
        self._apply_bool_action(action, value, "enable_google_suggestions", sync_lang=True)

    def _on_gtk_pref_changed(self, key: str, val):
        """Apply updated module-level GTK Desktop App preference, persist config, and refresh suggestions."""
        if self._syncing_prefs:
            return
        if key == "max_suggestion_box_size":
            self.max_suggestion_box_size = self._clamp_box_size(val)
        elif key == "max_emoji_suggestion_size":
            self.max_emoji_suggestion_size = self._clamp_box_size(val, default=6)
            if self.max_emoji_suggestion_size <= 0 and self.popover.is_emoji_mode():
                self.popover.hide_suggestions()
        else:
            return
        self._save_preferences()
        self._retrigger_active_word()

    @staticmethod
    def _first_valid_candidate(word: str, *candidate_lists) -> Optional[str]:
        """Return first non-empty candidate allowed in the popup / silent commit."""
        for items in candidate_lists:
            if not items:
                continue
            for text in items:
                if not is_disallowed_ascii_candidate(text, word):
                    return text
        return None

    def _refresh_candidates_for_word(self, word: str, google_debounce_ms: int = 120):
        """Fetch local suggestions and schedule async Google API fetch for active word."""
        if not word or not self.is_active:
            return

        fetch_count = max(1, self.max_suggestion_box_size)
        lang_prefs = self._get_gtk_pillar_prefs(self.active_lang_code)
        use_rules = lang_prefs["enable_rule_suggestions"] or (
            word.isdigit() and lang_prefs["enable_indic_numerals"]
        )

        ranked = self.engine.rank_candidates_for_word(
            word,
            self.current_lang,
            use_cache=lang_prefs["enable_recent_suggestions"],
            use_dict=lang_prefs["enable_dict_suggestions"],
            use_rules=use_rules,
            max_candidates=fetch_count,
        )

        if self.max_suggestion_box_size <= 0:
            # Option B: Keep suggestion box hidden while remembering top-1 candidate for Space/Enter commit
            self.popover.hide_suggestions()
            self.hidden_top_candidate = ranked[0]["text"] if ranked else None
        else:
            self.hidden_top_candidate = None
            if ranked:
                self.popover.set_ranked_suggestions(
                    ranked,
                    max_candidates=self.max_suggestion_box_size,
                    input_word=word,
                )
                self._position_popover()
            else:
                # Clear any stale suggestions from a previous word while waiting on Google API
                self.popover.hide_suggestions()

        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None

        if lang_prefs["enable_google_suggestions"] and self.active_lang_code in GOOGLE_SUPPORTED_CODES:
            self.request_seq += 1
            seq = self.request_seq
            lang_snapshot = self.current_lang
            self.debounce_timer_id = GLib.timeout_add(
                google_debounce_ms, self._trigger_fetch, word, seq, fetch_count, lang_snapshot
            )

    def _retrigger_active_word(self):
        """Refresh suggestions for currently typed word after preference changes."""
        if not self.current_word or not self.is_active:
            return
        if self.current_word.isdigit() and not self._get_gtk_pillar_prefs(self.active_lang_code)["enable_indic_numerals"]:
            self._clear_active_word()
            return
        self._refresh_candidates_for_word(self.current_word, google_debounce_ms=10)

    def _build_language_detail_subpage(
        self,
        Adw,
        dialog,
        module_key: str,
        info: dict,
        lang_prefs: Dict[str, bool],
        on_lang_pref_changed: Callable[[str, str, bool], None],
        on_clear_lang_cache: Optional[Callable[[str], None]] = None,
    ):
        """Build per-language subpage with 5 toggleable pillars, native digits, emoji, and per-language recents clear."""
        code = info["code"]
        lang_name = info["name"].split(" ")[0]
        page = Adw.PreferencesPage()

        group_pillars = Adw.PreferencesGroup(
            title=f"{info['name']} — Suggestion Pillars",
            description=f"Toggle each pillar independently for {lang_name} ({info['readiness_label']} readiness)",
        )

        pillar_meta = (
            ("enable_recent_suggestions", "cache", "Recents", "Instant learned history cache (0ms)"),
            ("enable_dict_suggestions", "dict", "Dictionary", "Offline MARISA Trie lookup"),
            ("enable_rule_suggestions", "rules", "Syllable Rule", "Deterministic phonetic mapping rules"),
            ("enable_google_suggestions", "google", "Google API", "Online Google Input Tools suggestions"),
            ("enable_ai_suggestions", "ai", "AI Model", "On-device AI transliteration model"),
        )
        switch_rows: Dict[str, object] = {}
        for pref_key, pillar_key, label, desc in pillar_meta:
            pinfo = info["pillars"][pillar_key]
            is_available = (pinfo["state"] == "yes")
            row = Adw.SwitchRow(
                title=label,
                subtitle=desc if is_available else f"{desc} · Not available",
            )
            if is_available:
                row.set_active(bool(lang_prefs.get(pref_key, True)))
                row.connect(
                    "notify::active",
                    lambda r, _p, c=code, k=pref_key: on_lang_pref_changed(c, k, r.get_active()),
                )
            else:
                row.set_active(False)
                row.set_sensitive(False)
            group_pillars.add(row)
            switch_rows[pref_key] = row

        digit_range = lang_manager.NATIVE_DIGIT_RANGES.get(code)
        if digit_range:
            row_digits = Adw.SwitchRow(
                title=f"{lang_name} Numeric Digits",
                subtitle=f"Convert digits (0-9) to native script numerals ({digit_range})",
            )
            row_digits.set_active(bool(lang_prefs.get("enable_indic_numerals", True)))
            row_digits.connect(
                "notify::active",
                lambda r, _p, c=code: on_lang_pref_changed(c, "enable_indic_numerals", r.get_active()),
            )
            group_pillars.add(row_digits)
            switch_rows["enable_indic_numerals"] = row_digits

        emoji_sub = (
            "Post-space horizontal emoji bar · Not much optimized (uses core TSV + English fallback)"
            if code in lang_manager.NON_CLDR_EMOJI_LANGS
            else "Post-space horizontal emoji bar (Tab / Left-Right / click; digits never hijacked)"
        )
        row_emoji = Adw.SwitchRow(
            title="Emoji Predictions",
            subtitle=emoji_sub,
        )
        row_emoji.set_active(bool(lang_prefs.get("enable_emoji_suggestions", True)))
        row_emoji.connect(
            "notify::active",
            lambda r, _p, c=code: on_lang_pref_changed(c, "enable_emoji_suggestions", r.get_active()),
        )
        group_pillars.add(row_emoji)
        switch_rows["enable_emoji_suggestions"] = row_emoji

        if module_key == "gtk":
            self._active_lang_pref_rows[code] = switch_rows

        page.add(group_pillars)

        group_cache = Adw.PreferencesGroup(
            title=f"{lang_name} Recents &amp; Cache",
            description="Clears learned words only for this language from the shared SQLite cache",
        )
        row_clear = Adw.ActionRow(
            title=f"Clear {lang_name} Recents",
            subtitle=f"Delete cached entries for {code.upper()} without affecting other languages",
        )
        btn_clear = Gtk.Button(label="Clear Recents")
        btn_clear.add_css_class("destructive-action")
        btn_clear.set_valign(Gtk.Align.CENTER)

        def _on_clear_clicked(_btn):
            try:
                deleted = lang_manager.clear_cache_for_lang(code)
                btn_clear.set_label(f"✓ Cleared ({deleted})" if deleted > 0 else "✓ Empty")
                btn_clear.set_sensitive(False)
                if on_clear_lang_cache is not None:
                    updated_info = on_clear_lang_cache(code)
                    if isinstance(updated_info, dict) and updated_info.get("readiness_label"):
                        group_pillars.set_description(
                            f"Toggle each pillar independently for {lang_name} ({updated_info['readiness_label']} readiness)"
                        )

                if not hasattr(self, "_transient_timer_ids"):
                    self._transient_timer_ids = set()
                tid_box = [None]

                def _restore():
                    if tid_box[0] in self._transient_timer_ids:
                        self._transient_timer_ids.discard(tid_box[0])
                    if not self._destroyed:
                        btn_clear.set_label("Clear Recents")
                        btn_clear.set_sensitive(True)
                    return False

                tid_box[0] = GLib.timeout_add(1500, _restore)
                self._transient_timer_ids.add(tid_box[0])
            except Exception as exc:
                logging.getLogger("akshar").error(f"Error clearing cache for {code}: {exc}")

        btn_clear.connect("clicked", _on_clear_clicked)
        row_clear.add_suffix(btn_clear)
        group_cache.add(row_clear)
        page.add(group_cache)

        toolbar = Adw.ToolbarView()
        toolbar.add_top_bar(Adw.HeaderBar())
        toolbar.set_content(page)
        return Adw.NavigationPage(title=info["name"], tag=f"{module_key}-lang-{code}", child=toolbar)

    def _build_language_selector_group(
        self,
        Adw,
        title: str,
        description: str,
        initial_codes: List[str],
        on_selection_changed: Callable[[List[str]], Optional[str]],
        dialog=None,
        module_key: str = "gtk",
        get_lang_prefs: Optional[Callable[[str], Dict[str, bool]]] = None,
        on_lang_pref_changed: Optional[Callable[[str, str, bool], None]] = None,
        get_other_module_langs: Optional[Callable[[], List[str]]] = None,
        on_clear_lang_cache: Optional[Callable[[str], None]] = None,
    ):
        """Build Add-Language dropdown group and Enabled-Languages menu list with per-language subpages & safe delete."""
        add_group = Adw.PreferencesGroup(title=title, description=description)
        enabled_group = Adw.PreferencesGroup(
            title="Enabled Languages",
            description="Select a language to configure its pillars, digits &amp; emoji, or clear its recents",
        )
        all_infos = lang_manager.list_languages_with_status(engine=self.engine)
        info_by_code = {item["code"]: item for item in all_infos}
        label_to_code = {f"{item['name']} ({item['code']})": item["code"] for item in all_infos}

        selected_codes = lang_manager.normalize_lang_codes(initial_codes)
        sticky_code = [selected_codes[0]]
        available_infos = [info for info in all_infos if info["code"] not in selected_codes]
        updating_dropdown = [False]
        enabled_rows: List[Gtk.Widget] = []

        # 1. Searchable Language Dropdown (only unadded languages) + Add button
        picker_row = Adw.ActionRow(title="Add Language")
        dropdown_model = Gtk.StringList.new(
            [f"{info['name']} ({info['code']})" for info in available_infos]
        )
        lang_picker = Gtk.DropDown(model=dropdown_model)
        lang_picker.set_enable_search(True)
        lang_picker.set_expression(Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        lang_picker.set_valign(Gtk.Align.CENTER)
        lang_picker.set_hexpand(True)

        factory = Gtk.SignalListItemFactory()

        def _on_factory_setup(_factory, list_item):
            lbl = Gtk.Label(xalign=0.0)
            lbl.set_ellipsize(Pango.EllipsizeMode.END)
            motion = Gtk.EventControllerMotion.new()
            motion.connect(
                "enter",
                lambda _m, _x, _y, w=lbl: render_inspector(getattr(w, "_akshar_code", sticky_code[0])),
            )
            lbl.add_controller(motion)
            list_item.set_child(lbl)

        def _on_factory_bind(_factory, list_item):
            lbl = list_item.get_child()
            item = list_item.get_item()
            if lbl is None or item is None:
                return
            code = label_to_code.get(item.get_string())
            if not code:
                return
            info = info_by_code[code]
            lbl._akshar_code = code
            lbl.set_label(f"{info['name']}  {info['readiness_label']}")

        def _on_factory_unbind(_factory, list_item):
            lbl = list_item.get_child()
            if lbl is not None and hasattr(lbl, "_akshar_code"):
                delattr(lbl, "_akshar_code")

        factory.connect("setup", _on_factory_setup)
        factory.connect("bind", _on_factory_bind)
        factory.connect("unbind", _on_factory_unbind)
        lang_picker.set_list_factory(factory)

        action_btn = Gtk.Button(label="Add")
        action_btn.add_css_class("suggested-action")
        action_btn.set_valign(Gtk.Align.CENTER)

        controls_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
        controls_box.set_valign(Gtk.Align.CENTER)
        controls_box.append(lang_picker)
        controls_box.append(action_btn)
        picker_row.add_suffix(controls_box)
        add_group.add(picker_row)

        # 2. Live 6-Pillar Inspector Card
        card = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        card.add_css_class("pillar-card")
        card_title = Gtk.Label(xalign=0.0)
        card_title.add_css_class("pillar-card-title")
        card.append(card_title)

        pillar_widgets: Dict[str, tuple] = {}
        for pkey in lang_manager.PILLAR_ORDER:
            row_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8)
            dot_lbl = Gtk.Label(xalign=0.5)
            dot_lbl.set_width_chars(2)
            name_lbl = Gtk.Label(label=lang_manager.PILLAR_LABELS[pkey], xalign=0.0)
            name_lbl.add_css_class("pillar-row-label")
            name_lbl.set_width_chars(14)
            state_lbl = Gtk.Label(xalign=0.0)
            state_lbl.set_width_chars(6)
            detail_lbl = Gtk.Label(xalign=0.0)
            detail_lbl.add_css_class("pillar-row-detail")
            detail_lbl.set_hexpand(True)
            detail_lbl.set_ellipsize(Pango.EllipsizeMode.END)
            row_box.append(dot_lbl)
            row_box.append(name_lbl)
            row_box.append(state_lbl)
            row_box.append(detail_lbl)
            card.append(row_box)
            pillar_widgets[pkey] = (dot_lbl, state_lbl, detail_lbl)

        status_feedback = Gtk.Label(xalign=0.0)
        status_feedback.add_css_class("lang-sync-status")
        status_feedback.set_visible(False)
        add_group.add(card)
        add_group.add(status_feedback)

        def set_feedback(text: Optional[str]):
            if text:
                status_feedback.set_label(text)
                status_feedback.set_visible(True)
            else:
                status_feedback.set_visible(False)

        def current_picker_code() -> Optional[str]:
            item = lang_picker.get_selected_item()
            if item is None:
                return None
            return label_to_code.get(item.get_string())

        def rebuild_dropdown_model(prefer_code: Optional[str] = None, prefer_idx: int = 0):
            updating_dropdown[0] = True
            try:
                available_infos[:] = [
                    info for info in all_infos if info["code"] not in selected_codes
                ]
                new_labels = [f"{info['name']} ({info['code']})" for info in available_infos]
                dropdown_model.splice(0, dropdown_model.get_n_items(), new_labels)
                if available_infos:
                    avail_codes = [info["code"] for info in available_infos]
                    if prefer_code and prefer_code in avail_codes:
                        target_idx = avail_codes.index(prefer_code)
                    else:
                        target_idx = max(0, min(prefer_idx, len(available_infos) - 1))
                    lang_picker.set_selected(target_idx)
            finally:
                updating_dropdown[0] = False

        def render_inspector(code: str):
            info = info_by_code.get(code)
            if not info:
                return
            card_title.set_label(f"{info['name']}  ·  {info['readiness_label']}")
            for pkey in lang_manager.PILLAR_ORDER:
                pinfo = info["pillars"][pkey]
                dot_lbl, state_lbl, detail_lbl = pillar_widgets[pkey]
                for cls in ("pillar-dot-yes", "pillar-dot-no"):
                    dot_lbl.remove_css_class(cls)
                    state_lbl.remove_css_class(cls)
                cls = f"pillar-dot-{pinfo['state']}"
                dot_lbl.add_css_class(cls)
                state_lbl.add_css_class(cls)
                dot_lbl.set_label(pinfo["symbol"])
                state_lbl.set_label(pinfo["state_label"])
                detail_lbl.set_label(pinfo["detail"])

        def refresh_controls():
            codes_str = ", ".join(c.upper() for c in selected_codes)
            if not available_infos:
                picker_row.set_subtitle(f"All {len(selected_codes)} languages enabled: {codes_str}")
                lang_picker.set_sensitive(False)
                action_btn.set_sensitive(False)
                lang_picker.set_tooltip_text("All languages are already enabled")
                action_btn.set_tooltip_text("All languages are already enabled")
            else:
                picker_row.set_subtitle(f"{len(selected_codes)} enabled: {codes_str}")
                lang_picker.set_sensitive(True)
                cur_code = current_picker_code()
                action_btn.set_sensitive(cur_code is not None)
                lang_picker.set_tooltip_text(None)
                action_btn.set_tooltip_text(
                    f"Enable {cur_code.upper()}" if cur_code else None
                )

        def execute_remove_lang(code: str):
            if len(selected_codes) <= 1 or code not in selected_codes:
                return
            info = info_by_code.get(code)
            lang_name = info["name"].split(" ")[0] if info else code.upper()
            selected_codes.remove(code)
            if sticky_code[0] not in selected_codes:
                sticky_code[0] = selected_codes[0]

            module_feedback = on_selection_changed(list(selected_codes))
            gtk_after = list(selected_codes) if module_key == "gtk" else (
                get_other_module_langs() if get_other_module_langs else None
            )
            fcitx_after = list(selected_codes) if module_key == "fcitx" else (
                get_other_module_langs() if get_other_module_langs else None
            )
            cleanup = lang_manager.delete_language_assets_if_unused(
                code,
                gtk_langs=gtk_after,
                fcitx_langs=fcitx_after,
            )

            rebuild_dropdown_model(prefer_code=code)
            render_enabled_rows()
            refresh_controls()
            render_inspector(current_picker_code() or sticky_code[0])

            deleted_names = [Path(p).name for p in cleanup.get("deleted", [])]
            kept_reason = cleanup.get("kept_reason", "none")
            if deleted_names:
                msg = f"✓ Removed {lang_name} & deleted {', '.join(deleted_names)}"
            elif kept_reason == "in_use_by_fcitx":
                msg = f"✓ Removed {lang_name} (shared files kept — still used by Fcitx 5)"
            elif kept_reason == "in_use_by_gtk":
                msg = f"✓ Removed {lang_name} (shared files kept — still used by GTK 4 App)"
            else:
                msg = module_feedback or f"✓ Removed {lang_name}"
            set_feedback(msg)

        def confirm_remove_lang(code: str):
            if len(selected_codes) <= 1 or code not in selected_codes:
                return
            info = info_by_code.get(code)
            lang_label = info["name"] if info else code.upper()
            this_mod = "GTK 4 App" if module_key == "gtk" else "Fcitx 5 IME"
            other_mod = "Fcitx 5 IME" if module_key == "gtk" else "GTK 4 App"
            other_langs = set(get_other_module_langs() if get_other_module_langs else [])
            remaining_others = (set(selected_codes) - {code} | other_langs) - {"en"}
            include_fallback_emoji = not (code == "en" and bool(remaining_others))
            assets = lang_manager.list_language_asset_paths(code, include_fallback_emoji=include_fallback_emoji)

            if dialog is None or not hasattr(Adw, "AlertDialog"):
                execute_remove_lang(code)
                return

            if code in other_langs:
                body = (
                    f"Remove {lang_label} from {this_mod}?\n\n"
                    f"Shared dictionary/emoji/model files will be kept because {other_mod} still uses this language."
                )
                confirm_label = "Remove"
            elif assets:
                names = ", ".join(p.name for p in assets)
                body = (
                    f"Remove {lang_label} from {this_mod}?\n\n"
                    f"Neither GTK 4 App nor Fcitx 5 IME will use this language, so these shared files will be deleted:\n{names}"
                )
                confirm_label = "Remove & Delete Files"
            else:
                body = f"Remove {lang_label} from {this_mod}?"
                confirm_label = "Remove"

            alert = Adw.AlertDialog(heading=f"Remove {lang_label}?", body=body)
            alert.add_response("cancel", "Cancel")
            alert.add_response("remove", confirm_label)
            alert.set_response_appearance("remove", Adw.ResponseAppearance.DESTRUCTIVE)
            alert.set_default_response("cancel")
            alert.set_close_response("cancel")
            alert.connect("response", lambda _dlg, resp, c=code: execute_remove_lang(c) if resp == "remove" else None)
            alert.present(dialog)

        def _refresh_status_after_clear(cleared_code: str):
            all_infos[:] = lang_manager.list_languages_with_status(engine=self.engine)
            info_by_code.clear()
            for item in all_infos:
                info_by_code[item["code"]] = item
            render_enabled_rows()
            render_inspector(sticky_code[0])
            if on_clear_lang_cache is not None:
                on_clear_lang_cache(cleared_code)
            return info_by_code.get(cleared_code)

        def open_lang_detail(code: str):
            if dialog is None or get_lang_prefs is None or on_lang_pref_changed is None:
                return
            info = info_by_code.get(code)
            if not info:
                return
            detail_page = self._build_language_detail_subpage(
                Adw,
                dialog=dialog,
                module_key=module_key,
                info=info,
                lang_prefs=get_lang_prefs(code),
                on_lang_pref_changed=on_lang_pref_changed,
                on_clear_lang_cache=_refresh_status_after_clear,
            )
            dialog.push_subpage(detail_page)

        def render_enabled_rows():
            for old_row in enabled_rows:
                enabled_group.remove(old_row)
            enabled_rows.clear()
            only_one = len(selected_codes) <= 1
            for code in selected_codes:
                info = info_by_code.get(code)
                if not info:
                    continue
                row = Adw.ActionRow(
                    title=info["name"],
                    subtitle=f"{info['readiness_label']}  ·  {lang_manager.format_pillar_summary_line(info['pillars'])}",
                    activatable=True,
                )
                motion = Gtk.EventControllerMotion.new()
                motion.connect("enter", lambda _m, _x, _y, c=code: render_inspector(c))
                motion.connect("leave", lambda _m: render_inspector(sticky_code[0]))
                row.add_controller(motion)

                del_btn = Gtk.Button.new_from_icon_name("user-trash-symbolic")
                del_btn.add_css_class("flat")
                del_btn.set_valign(Gtk.Align.CENTER)
                del_btn.set_sensitive(not only_one)
                del_btn.set_tooltip_text(
                    "At least one language must remain enabled"
                    if only_one
                    else f"Remove {info['name']}"
                )
                del_btn.connect("clicked", lambda _b, c=code: confirm_remove_lang(c))
                row.add_suffix(del_btn)
                row.add_suffix(Gtk.Image.new_from_icon_name("go-next-symbolic"))
                row.connect("activated", lambda _r, c=code: open_lang_detail(c))
                enabled_group.add(row)
                enabled_rows.append(row)

        def on_picker_changed(_dd, _param):
            if updating_dropdown[0]:
                return
            code = current_picker_code()
            if not code:
                return
            sticky_code[0] = code
            refresh_controls()
            render_inspector(code)

        def on_action_clicked(_btn):
            code = current_picker_code()
            if not code or code in selected_codes:
                return
            prev_idx = lang_picker.get_selected()
            selected_codes.append(code)
            sticky_code[0] = code
            rebuild_dropdown_model(prefer_idx=prev_idx)
            render_enabled_rows()
            refresh_controls()
            render_inspector(code)
            set_feedback(on_selection_changed(list(selected_codes)))

        if available_infos:
            lang_picker.set_selected(0)
        lang_picker.connect("notify::selected", on_picker_changed)
        action_btn.connect("clicked", on_action_clicked)

        render_enabled_rows()
        refresh_controls()
        render_inspector(sticky_code[0])
        return add_group, enabled_group

    def _build_module_settings_subpage(
        self,
        Adw,
        tag: str,
        title: str,
        scope_desc: str,
        prefs: Dict[str, object],
        on_change: Callable[[str, object], None],
        track_gtk_rows: bool = False,
        lang_groups=None,
    ):
        """Build an Adw.NavigationPage with Add Language, Enabled Languages list, and module-level display settings."""
        sub_page = Adw.PreferencesPage()
        if lang_groups is not None:
            for grp in lang_groups:
                sub_page.add(grp)

        group_display = Adw.PreferencesGroup(
            title="Suggestion Box",
            description=scope_desc,
        )

        row_max_size = Adw.SpinRow.new_with_range(0, 10, 1)
        row_max_size.set_title("Maximum Suggestion Box Size")
        row_max_size.set_subtitle("Max shown: 0–10 (shows fewer when fewer match; 0 hides box and commits #1 on Space/Enter)")
        row_max_size.set_numeric(True)
        row_max_size.set_value(self._clamp_box_size(prefs.get("max_suggestion_box_size", 10)))
        row_max_size.connect(
            "notify::value",
            lambda r, _p: on_change("max_suggestion_box_size", self._clamp_box_size(round(r.get_value()))),
        )
        group_display.add(row_max_size)
        if track_gtk_rows:
            self.pref_row_max_size = row_max_size

        row_emoji_size = Adw.SpinRow.new_with_range(0, 10, 1)
        row_emoji_size.set_title("Maximum Emoji Suggestion Box Size")
        row_emoji_size.set_subtitle("Max shown: 0–10 (shows fewer when fewer match; 0 hides the inline emoji bar)")
        row_emoji_size.set_numeric(True)
        row_emoji_size.set_value(self._clamp_box_size(prefs.get("max_emoji_suggestion_size", 6), default=6))
        row_emoji_size.connect(
            "notify::value",
            lambda r, _p: on_change("max_emoji_suggestion_size", self._clamp_box_size(round(r.get_value()), default=6)),
        )
        group_display.add(row_emoji_size)
        if track_gtk_rows:
            self.pref_row_max_emoji_size = row_emoji_size

        sub_page.add(group_display)

        toolbar = Adw.ToolbarView()
        toolbar.add_top_bar(Adw.HeaderBar())
        toolbar.set_content(sub_page)

        return Adw.NavigationPage(title=title, tag=tag, child=toolbar)

    @staticmethod
    def _is_fcitx5_ime_installed() -> bool:
        """Check whether Fcitx 5 binary and the Akshar Fcitx 5 IME plugin are installed."""
        if shutil.which("fcitx5") is None:
            return False

        home = Path.home()
        plugin_candidates = [
            home / ".local" / "lib" / "fcitx5" / "libakshar-fcitx5.so",
            Path("/usr/lib/fcitx5/libakshar-fcitx5.so"),
            Path("/usr/lib64/fcitx5/libakshar-fcitx5.so"),
            Path("/usr/local/lib/fcitx5/libakshar-fcitx5.so"),
        ]
        plugin_candidates.extend(Path("/usr/lib").glob("*/fcitx5/libakshar-fcitx5.so"))

        xdg_data = os.environ.get("XDG_DATA_HOME", "").strip()
        addon_candidates = []
        if xdg_data:
            addon_candidates.append(Path(xdg_data) / "fcitx5" / "addon" / "akshar.conf")
        addon_candidates.extend([
            home / ".local" / "share" / "fcitx5" / "addon" / "akshar.conf",
            Path("/usr/share/fcitx5/addon/akshar.conf"),
            Path("/usr/local/share/fcitx5/addon/akshar.conf"),
        ])

        return any(p.is_file() for p in plugin_candidates) and any(p.is_file() for p in addon_candidates)

    def _clear_gtk_pref_row_refs(self):
        for tid in list(getattr(self, "_transient_timer_ids", ())):
            try:
                GLib.source_remove(tid)
            except Exception:
                pass
        if hasattr(self, "_transient_timer_ids"):
            self._transient_timer_ids.clear()
        self.pref_row_max_size = None
        self.pref_row_max_emoji_size = None
        self._active_lang_pref_rows.clear()

    def show_preferences_dialog(self):
        """Display Preferences Dialog with separate GTK App / Fcitx 5 IME subpages and per-language pillar pages."""
        try:
            from gi.repository import Adw
            dialog = Adw.PreferencesDialog(title="Preferences")
            dialog.connect("closed", lambda _d: self._clear_gtk_pref_row_refs())

            ime_installed = self._is_fcitx5_ime_installed()
            ime_prefs = self._load_ime_preferences() if ime_installed else None

            gtk_prefs = {
                "enable_recent_suggestions": self.enable_recent_suggestions,
                "enable_dict_suggestions": self.enable_dict_suggestions,
                "enable_rule_suggestions": self.enable_rule_suggestions,
                "enable_google_suggestions": self.enable_google_suggestions,
                "enable_indic_numerals": self.enable_indic_numerals,
                "enable_emoji_suggestions": self.enable_emoji_suggestions,
                "max_suggestion_box_size": self.max_suggestion_box_size,
                "max_emoji_suggestion_size": self.max_emoji_suggestion_size,
            }

            def on_gtk_langs_changed(codes: List[str]) -> Optional[str]:
                self.enabled_gtk_languages = lang_manager.normalize_lang_codes(codes)
                if self.active_lang_code not in self.enabled_gtk_languages:
                    self.active_lang_code = self.enabled_gtk_languages[0]
                    meta = get_language_by_code(self.active_lang_code)
                    if meta:
                        self.current_lang = meta["id"]
                self._save_preferences()
                self._sync_language_dropdown_state()
                self._retrigger_active_word()
                if len(self.enabled_gtk_languages) >= 2:
                    return "✓ Header dropdown updated"
                return "✓ Single language active (header dropdown hidden)"

            def on_gtk_lang_pref_changed(code: str, key: str, val: bool):
                if self._syncing_prefs:
                    return
                prev_lang = self.active_lang_code
                cur = self._get_gtk_pillar_prefs(code)
                cur[key] = bool(val)
                self.gtk_lang_prefs[code] = cur
                if code == prev_lang:
                    self._sync_active_lang_actions()
                    if key == "enable_google_suggestions":
                        self._sync_language_dropdown_state()
                    if self.active_lang_code != prev_lang:
                        self._clear_active_word()
                    else:
                        self._retrigger_active_word()
                elif key == "enable_google_suggestions":
                    self._sync_language_dropdown_state()
                    if self.active_lang_code != prev_lang:
                        self._clear_active_word()
                self._save_preferences()

            def get_other_for_gtk() -> List[str]:
                return sorted(lang_manager._configured_fcitx_lang_codes())

            gtk_lang_groups = self._build_language_selector_group(
                Adw,
                title="Languages (GTK 4 App)",
                description="Hover any language to inspect readiness &amp; 6-pillar status; click an enabled language to configure it",
                initial_codes=self.enabled_gtk_languages,
                on_selection_changed=on_gtk_langs_changed,
                dialog=dialog,
                module_key="gtk",
                get_lang_prefs=self._get_gtk_pillar_prefs,
                on_lang_pref_changed=on_gtk_lang_pref_changed,
                get_other_module_langs=get_other_for_gtk,
                on_clear_lang_cache=lambda c: self._retrigger_active_word() if c == self.active_lang_code else None,
            )

            gtk_subpage = self._build_module_settings_subpage(
                Adw,
                tag="gtk-settings",
                title="GTK 4 Desktop App",
                scope_desc="Module-level formatting for the GTK 4 desktop editor (~/.config/akshar-input-tools/config.json)",
                prefs=gtk_prefs,
                on_change=self._on_gtk_pref_changed,
                track_gtk_rows=True,
                lang_groups=gtk_lang_groups,
            )

            ime_subpage = None
            if ime_installed and ime_prefs is not None:
                def on_ime_pref_changed(key: str, val):
                    if key == "max_suggestion_box_size":
                        ime_prefs[key] = self._clamp_box_size(val, 10)
                    elif key == "max_emoji_suggestion_size":
                        ime_prefs[key] = self._clamp_box_size(val, 6)
                    else:
                        ime_prefs[key] = bool(val)
                    self._save_ime_preferences(ime_prefs)

                def on_ime_langs_changed(codes: List[str]) -> Optional[str]:
                    saved = lang_manager.save_fcitx_languages(codes)
                    ime_prefs["enabled_languages"] = saved
                    def _apply_bg():
                        lang_manager.apply_fcitx_languages(saved, reload_dbus=True)
                    threading.Thread(target=_apply_bg, daemon=True).start()
                    return "✓ Saved to ime.conf & applying to Fcitx 5…"

                def get_ime_lang_prefs(code: str) -> Dict[str, bool]:
                    base = {k: bool(ime_prefs.get(k, True)) for k in lang_manager.LANG_PREF_KEYS}
                    ls = ime_prefs.get("language_settings", {})
                    if isinstance(ls, dict) and isinstance(ls.get(code), dict):
                        for k in lang_manager.LANG_PREF_KEYS:
                            if k in ls[code]:
                                base[k] = bool(ls[code][k])
                    return base

                def on_ime_lang_pref_changed(code: str, key: str, val: bool):
                    ls = ime_prefs.setdefault("language_settings", {})
                    cur = get_ime_lang_prefs(code)
                    cur[key] = bool(val)
                    ls[code] = cur
                    self._save_ime_preferences(ime_prefs)

                ime_lang_groups = self._build_language_selector_group(
                    Adw,
                    title="Languages (Fcitx 5 IME)",
                    description="Separate from GTK 4 app; updates akshar-*.conf and Fcitx 5 profile live",
                    initial_codes=lang_manager.normalize_lang_codes(ime_prefs.get("enabled_languages", [DEFAULT_LANGUAGE_CODE])),
                    on_selection_changed=on_ime_langs_changed,
                    dialog=dialog,
                    module_key="fcitx",
                    get_lang_prefs=get_ime_lang_prefs,
                    on_lang_pref_changed=on_ime_lang_pref_changed,
                    get_other_module_langs=lambda: list(self.enabled_gtk_languages),
                )

                ime_subpage = self._build_module_settings_subpage(
                    Adw,
                    tag="ime-settings",
                    title="Fcitx 5 Input Method (IME)",
                    scope_desc="Module-level formatting for the system-wide Fcitx 5 IME (~/.config/akshar-input-tools/ime.conf)",
                    prefs=ime_prefs,
                    on_change=on_ime_pref_changed,
                    track_gtk_rows=False,
                    lang_groups=ime_lang_groups,
                )

            root_page = Adw.PreferencesPage()

            # Group 1: Two clickable menus pushing into dedicated subpages
            group_modules = Adw.PreferencesGroup(
                title="Input Modules Configuration",
                description="Click a module below to configure its own engines, numerals, and popup size",
            )

            row_gtk = Adw.ActionRow(
                title="GTK 4 Desktop App",
                subtitle="Recents, Dictionary, Rules, Google API, AI, Digits, Emoji &amp; Suggestion Box",
                activatable=True,
            )
            row_gtk.add_prefix(Gtk.Image.new_from_icon_name("accessories-text-editor-symbolic"))
            row_gtk.add_suffix(Gtk.Image.new_from_icon_name("go-next-symbolic"))
            row_gtk.connect("activated", lambda _r: dialog.push_subpage(gtk_subpage))
            group_modules.add(row_gtk)

            if ime_installed and ime_subpage is not None:
                row_ime = Adw.ActionRow(
                    title="Fcitx 5 Input Method (IME)",
                    subtitle="System-wide IME settings (auto-applied live without restarting Fcitx 5)",
                    activatable=True,
                )
                row_ime.add_prefix(Gtk.Image.new_from_icon_name("input-keyboard-symbolic"))
                row_ime.add_suffix(Gtk.Image.new_from_icon_name("go-next-symbolic"))
                row_ime.connect("activated", lambda _r: dialog.push_subpage(ime_subpage))
            else:
                row_ime = Adw.ActionRow(
                    title="Fcitx 5 Input Method (IME)",
                    subtitle="Not installed — install Fcitx 5 Input Method to configure system-wide IME",
                    activatable=False,
                )
                row_ime.add_prefix(Gtk.Image.new_from_icon_name("input-keyboard-symbolic"))
                row_ime.set_sensitive(False)

            group_modules.add(row_ime)

            root_page.add(group_modules)

            # Group 2: Common action shared across both GTK App and Fcitx 5 IME
            group_common = Adw.PreferencesGroup(
                title="Shared Recents &amp; Cache Storage",
                description="Shared SQLite cache at ~/.cache/akshar-input-tools/cache.sqlite3 (applies to both GTK App &amp; IME)",
            )
            row_clear = Adw.ActionRow(
                title="Clear Recents History",
                subtitle="Delete learned words and cached rankings for both GTK App and Fcitx 5 IME",
            )
            btn_clear = Gtk.Button(label="Clear History")
            btn_clear.add_css_class("destructive-action")
            btn_clear.set_valign(Gtk.Align.CENTER)
            btn_clear.connect("clicked", lambda _b: self._clear_cache_from_ui(btn_clear))
            row_clear.add_suffix(btn_clear)
            group_common.add(row_clear)

            root_page.add(group_common)
            dialog.add(root_page)
            dialog.present(self)
        except Exception as e:
            logging.getLogger("akshar").warning(f"Failed to show PreferencesDialog: {e}")

    def _clear_cache_from_ui(self, btn):
        """Clear shared local SQLite recents cache live for both GTK App and Fcitx 5 IME."""
        try:
            cleared = self.engine.clear_cache()

            btn.set_label("✓ Cleared!" if cleared else "✓ Empty")
            btn.set_sensitive(False)
            self._retrigger_active_word()

            if not hasattr(self, "_transient_timer_ids"):
                self._transient_timer_ids = set()
            tid_box = [None]

            def _restore_button():
                if tid_box[0] in self._transient_timer_ids:
                    self._transient_timer_ids.discard(tid_box[0])
                if not self._destroyed:
                    btn.set_label("Clear History")
                    btn.set_sensitive(True)
                return False

            tid_box[0] = GLib.timeout_add(1500, _restore_button)
            self._transient_timer_ids.add(tid_box[0])
        except Exception as e:
            logging.getLogger("akshar").error(f"Error clearing cache: {e}")

    def show_about_dialog(self):
        """Display modern About dialog with sacred dedication, author credits and social links."""
        dedication_text = (
            "॥ आकल्पजन्मकोटीनां यज्ञव्रततपःक्रियाः ।\n"
            "   ताः सर्वाः सफला देवि गुरोः सन्तोषमात्रतः ॥\n\n"
            "🙏 Dedicated in the Beloved Lotus Feet of My Pujya Gurudev\n"
            "    Sant Shri Asharamji Bapu ♥️ 🙇\n\n"
            "✨ Made with devotion by Narayan Bhardwaj\n\n"
            "High-performance transliteration editor and input method for Indian languages on Linux."
        )
        try:
            from gi.repository import Adw
            about = Adw.AboutDialog(
                application_name="Akshar Input Tools",
                application_icon="akshar-input-tools",
                developer_name="Narayan Bhardwaj",
                version="1.0",
                comments=dedication_text,
                developers=["Narayan Bhardwaj"],
                artists=["Narayan Bhardwaj"],
                copyright="© 2026 Narayan Bhardwaj",
                license_type=Gtk.License.AGPL_3_0
            )
            about.add_link("GitHub: narayan-bhardwaj", "https://github.com/narayan-bhardwaj")
            about.add_link("LinkedIn: narayan-bhardwaj", "https://www.linkedin.com/in/narayan-bhardwaj")
            about.present(self)
        except Exception:
            about = Gtk.AboutDialog()
            about.set_transient_for(self)
            about.set_modal(True)
            about.set_program_name("Akshar Input Tools")
            about.set_logo_icon_name("akshar-input-tools")
            about.set_version("1.0")
            about.set_comments(dedication_text)
            about.set_authors(["Narayan Bhardwaj"])
            about.set_copyright("© 2026 Narayan Bhardwaj")
            about.set_license_type(Gtk.License.AGPL_3_0)
            about.present()

    def _build_header_bar(self):
        """Construct the top header bar with language selector and action controls."""
        header = Gtk.HeaderBar()
        self.set_titlebar(header)

        # 1. Language Dropdown (shown only when 2+ GTK languages are enabled)
        self.lang_dropdown = Gtk.DropDown()
        self.lang_dropdown.set_model(Gtk.StringList.new([LANGUAGES[0]["name"]]))
        self.lang_dropdown.set_selected(0)
        self.lang_dropdown.set_visible(False)
        self.lang_dropdown.connect("notify::selected", self._on_language_changed)
        self.lang_dropdown.set_tooltip_text("Select Transliteration Language")
        header.pack_start(self.lang_dropdown)

        # 2. Toggle Transliteration Active/Inactive Switch
        toggle_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=6)
        toggle_box.set_margin_start(10)

        self.toggle_switch = Gtk.Switch()
        self.toggle_switch.set_active(True)
        self.toggle_switch.set_valign(Gtk.Align.CENTER)
        self.toggle_switch.connect("state-set", self._on_toggle_switched)
        self.toggle_switch.set_tooltip_text("Enable / Disable Transliteration (Ctrl+G or F12)")

        toggle_label = Gtk.Label(label="Translit")
        toggle_label.set_valign(Gtk.Align.CENTER)

        toggle_box.append(toggle_label)
        toggle_box.append(self.toggle_switch)
        header.pack_start(toggle_box)

        # Right side actions: Hamburger Menu, Copy button, Clear button
        self.menu_button = Gtk.MenuButton()
        self.menu_button.set_icon_name("open-menu-symbolic")
        self.menu_button.set_tooltip_text("Main Menu")
        self.menu_button.set_valign(Gtk.Align.CENTER)

        menu = Gio.Menu()

        # 1. Preferences Section
        pref_section = Gio.Menu()
        pref_section.append("Preferences", "win.preferences")
        menu.append_section(None, pref_section)

        # 2. Text Actions Section
        text_section = Gio.Menu()
        text_section.append("Copy All Text", "win.copy_text")
        text_section.append("Clear All Text", "win.clear_text")
        menu.append_section(None, text_section)

        # 3. About Section
        about_section = Gio.Menu()
        about_section.append("About Akshar Input Tools", "win.about")
        menu.append_section(None, about_section)

        self.menu_button.set_menu_model(menu)
        header.pack_end(self.menu_button)

        self.copy_btn = Gtk.Button(label="📋 Copy All")
        self.copy_btn.set_tooltip_text("Copy all text to clipboard (Ctrl+Shift+C)")
        self.copy_btn.connect("clicked", self._on_copy_clicked)
        header.pack_end(self.copy_btn)

        self.clear_btn = Gtk.Button(label="🗑 Clear")
        self.clear_btn.set_tooltip_text("Clear all text")
        self.clear_btn.connect("clicked", self._on_clear_clicked)
        header.pack_end(self.clear_btn)

    def _build_main_view(self):
        """Construct the central editor card and overlay for the floating suggestion box."""
        # Root box
        self.root_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.set_child(self.root_box)

        # Outer padded shell framing a clean rounded editor card
        editor_shell = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        editor_shell.add_css_class("editor-shell")
        editor_shell.set_vexpand(True)
        editor_shell.set_hexpand(True)
        self.root_box.append(editor_shell)

        self.editor_card = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.editor_card.add_css_class("editor-card")
        self.editor_card.set_vexpand(True)
        self.editor_card.set_hexpand(True)
        self.editor_card.set_overflow(Gtk.Overflow.HIDDEN)
        editor_shell.append(self.editor_card)

        # Overlay to host Popover accurately above TextView
        self.overlay = Gtk.Overlay()
        self.overlay.set_vexpand(True)
        self.overlay.set_hexpand(True)
        self.editor_card.append(self.overlay)

        # ScrolledWindow with TextView
        self.scrolled_window = Gtk.ScrolledWindow()
        self.scrolled_window.set_vexpand(True)
        self.scrolled_window.set_hexpand(True)
        self.scrolled_window.add_css_class("editor-scroller")

        self.text_view = Gtk.TextView()
        self.text_view.set_wrap_mode(Gtk.WrapMode.WORD_CHAR)
        self.text_view.add_css_class("editor-view")
        self.text_view.set_left_margin(22)
        self.text_view.set_right_margin(22)
        self.text_view.set_top_margin(18)
        self.text_view.set_bottom_margin(18)
        self.text_view.set_pixels_below_lines(4)
        self.text_view.set_pixels_inside_wrap(2)

        self.text_buffer = self.text_view.get_buffer()
        self.text_buffer.connect("changed", self._on_buffer_changed)

        self.scrolled_window.set_child(self.text_view)
        self.overlay.set_child(self.scrolled_window)

        # Suggestion Box (In-window overlay to ensure screen recording captures it on Wayland)
        self.popover = SuggestionBox(on_select_callback=self._on_candidate_chosen)
        self.overlay.add_overlay(self.popover)

    def _build_status_bar(self):
        """Bottom status bar with active language pill, compact keycap hints, and live counts."""
        self.status_bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=12)
        self.status_bar.add_css_class("status-bar")

        self.status_mode = Gtk.Label(label="● Active: Hindi")
        self.status_mode.add_css_class("status-pill")
        self.status_mode.add_css_class("badge-active")
        self.status_mode.set_valign(Gtk.Align.CENTER)

        self.status_hint = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        self.status_hint.add_css_class("status-hints")
        self.status_hint.set_hexpand(True)
        self.status_hint.set_halign(Gtk.Align.CENTER)
        self.status_hint.set_valign(Gtk.Align.CENTER)
        for key_txt, desc_txt in (
            ("Space", "Accept"),
            ("1–0", "Pick"),
            ("Esc", "Raw"),
            ("←/→", "Emoji"),
            ("Ctrl+G", "Toggle"),
        ):
            item = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=4)
            item.set_valign(Gtk.Align.CENTER)
            kcap = Gtk.Label(label=key_txt)
            kcap.add_css_class("kbd-chip")
            kdesc = Gtk.Label(label=desc_txt)
            kdesc.add_css_class("kbd-desc")
            item.append(kcap)
            item.append(kdesc)
            self.status_hint.append(item)

        self.status_stats = Gtk.Label(label="0 words · 0 chars · 0 emojis")
        self.status_stats.add_css_class("status-stats")
        self.status_stats.set_valign(Gtk.Align.CENTER)

        self.status_bar.append(self.status_mode)
        self.status_bar.append(self.status_hint)
        self.status_bar.append(self.status_stats)
        self.root_box.append(self.status_bar)

    def _setup_key_controller(self):
        """Setup keyboard and click event controllers on the TextView."""
        self.key_controller = Gtk.EventControllerKey.new()
        self.key_controller.connect("key-pressed", self._on_key_pressed)
        self.text_view.add_controller(self.key_controller)

        # Mouse click dismiss on text view
        self.click_gesture = Gtk.GestureClick.new()
        self.click_gesture.connect("pressed", lambda g, n, x, y: self._clear_active_word())
        self.text_view.add_controller(self.click_gesture)

    def _on_language_changed(self, dropdown, param):
        """Handle user changing active language from the filtered header dropdown."""
        if getattr(self, "_syncing_lang_dropdown", False):
            return
        idx = dropdown.get_selected()
        if 0 <= idx < len(self._dropdown_langs):
            chosen = self._dropdown_langs[idx]
            self.active_lang_code = chosen["code"]
            self.current_lang = chosen["id"]
            self._save_preferences()
            lang_name = chosen["name"].split(" ")[0]
            if self.is_active and hasattr(self, "status_mode"):
                status_info = lang_manager.get_pillar_status(chosen["code"], engine=self.engine)
                lang_google = self._get_gtk_pillar_prefs(chosen["code"])["enable_google_suggestions"]
                suffix = " (offline)" if (not lang_google and status_info["pillars"]["rules"]["raw_state"] == "basic") else ""
                self.status_mode.set_label(f"● Active: {lang_name}{suffix}")
            self._sync_active_lang_actions()
            self._clear_active_word()

    def _on_toggle_switched(self, switch, state):
        """Handle user toggling transliteration ON/OFF."""
        self.is_active = state
        active_meta = get_language_by_id(self.current_lang) or LANGUAGES[0]
        lang_name = active_meta["name"].split(" ")[0]

        if state:
            status_info = lang_manager.get_pillar_status(active_meta["code"], engine=self.engine)
            active_google = self._get_gtk_pillar_prefs(active_meta["code"])["enable_google_suggestions"]
            suffix = " (offline)" if (not active_google and status_info["pillars"]["rules"]["raw_state"] == "basic") else ""
            self.status_mode.set_label(f"● Active: {lang_name}{suffix}")
            self.status_mode.remove_css_class("badge-paused")
            self.status_mode.add_css_class("badge-active")
        else:
            self.status_mode.set_label("○ Translit Paused")
            self.status_mode.remove_css_class("badge-active")
            self.status_mode.add_css_class("badge-paused")
            self._clear_active_word()
        return False

    def toggle_transliteration(self):
        """Toggle active state via keyboard shortcut."""
        new_state = not self.is_active
        self.toggle_switch.set_active(new_state)

    def _on_copy_clicked(self, button):
        """Copy buffer text to system clipboard."""
        start_iter = self.text_buffer.get_start_iter()
        end_iter = self.text_buffer.get_end_iter()
        full_text = self.text_buffer.get_text(start_iter, end_iter, False)

        if not full_text:
            return

        disp = Gdk.Display.get_default()
        if disp:
            clipboard = disp.get_clipboard()
            clipboard.set(full_text)

            # Visual feedback on copy button
            if self._copy_reset_timer_id is not None:
                GLib.source_remove(self._copy_reset_timer_id)
                self._copy_reset_timer_id = None
            self.copy_btn.set_label("✓ Copied!")

            def _restore_copy_btn():
                self._copy_reset_timer_id = None
                self.copy_btn.set_label("📋 Copy All")
                return False

            self._copy_reset_timer_id = GLib.timeout_add(1400, _restore_copy_btn)

    def _on_clear_clicked(self, button):
        """Clear all content."""
        self.text_buffer.set_text("")
        self._clear_active_word()
        self.text_view.grab_focus()

    @staticmethod
    def _is_emoji_base(cp: int) -> bool:
        return (
            0x1F300 <= cp <= 0x1FAFF
            or cp in (
                0x1F004, 0x1F0CF, 0x231A, 0x231B, 0x23CF, 0x24C2,
                0x2B05, 0x2B06, 0x2B07, 0x2B1B, 0x2B1C, 0x2B50, 0x2B55,
                0x203C, 0x2049, 0x25B6, 0x25C0,
                0x2614, 0x2615, 0x2648, 0x2649, 0x264A, 0x264B, 0x264C, 0x264D,
                0x264E, 0x264F, 0x2650, 0x2651, 0x2652, 0x2653, 0x267F, 0x2693,
                0x26A1, 0x26AA, 0x26AB, 0x26BD, 0x26BE, 0x26C4, 0x26C5, 0x26CE,
                0x26D4, 0x26EA, 0x26F2, 0x26F3, 0x26F5, 0x26FA, 0x26FD,
                0x2705, 0x270A, 0x270B, 0x2728, 0x274C, 0x274E, 0x2753, 0x2754,
                0x2755, 0x2757, 0x2795, 0x2796, 0x2797, 0x27B0, 0x27BF,
            )
            or 0x1F170 <= cp <= 0x1F19A
            or 0x1F201 <= cp <= 0x1F251
            or 0x23E9 <= cp <= 0x23F3
            or 0x23F8 <= cp <= 0x23FA
        )

    @classmethod
    def _count_emojis(cls, text: str) -> int:
        """Count visible emoji graphemes (ZWJ sequences, flags, skin tones, keycaps, VS16; skips VS15)."""
        count = 0
        i = 0
        n = len(text)
        vs16_symbols = {
            0x00A9, 0x00AE, 0x2122, 0x2139, 0x2194, 0x2195, 0x2196, 0x2197,
            0x2198, 0x2199, 0x21A9, 0x21AA, 0x25AA, 0x25AB, 0x25FB, 0x25FC,
            0x25FD, 0x25FE, 0x2934, 0x2935, 0x3030, 0x303D, 0x3297, 0x3299,
        }
        while i < n:
            cp = ord(text[i])
            if cp in (0x23, 0x2A) or (0x30 <= cp <= 0x39):
                j = i + 1
                if j < n and ord(text[j]) == 0xFE0F:
                    j += 1
                if j < n and ord(text[j]) == 0x20E3:
                    count += 1
                    i = j + 1
                    continue
            if 0x1F1E6 <= cp <= 0x1F1FF:
                if i + 1 < n and 0x1F1E6 <= ord(text[i + 1]) <= 0x1F1FF:
                    count += 1
                    i += 2
                    continue
                i += 1
                continue
            has_vs15 = (i + 1 < n and ord(text[i + 1]) == 0xFE0E)
            has_vs16 = (i + 1 < n and ord(text[i + 1]) == 0xFE0F)
            if has_vs15:
                i += 2
                continue
            is_vs16_symbol = has_vs16 and (cp in vs16_symbols or 0x2600 <= cp <= 0x27BF)
            if cls._is_emoji_base(cp) or is_vs16_symbol:
                i += 1
                while i < n:
                    nxt = ord(text[i])
                    if nxt in (0xFE0E, 0xFE0F) or (0x1F3FB <= nxt <= 0x1F3FF) or (0xE0020 <= nxt <= 0xE007F):
                        i += 1
                        continue
                    if nxt == 0x200D and i + 1 < n:
                        nxt2 = ord(text[i + 1])
                        if cls._is_emoji_base(nxt2) or 0x2600 <= nxt2 <= 0x27BF:
                            i += 2
                            continue
                    break
                count += 1
                continue
            i += 1
        return count

    def _update_stats(self):
        """Update word, character, and emoji counts in status bar."""
        start_iter = self.text_buffer.get_start_iter()
        end_iter = self.text_buffer.get_end_iter()
        text = self.text_buffer.get_text(start_iter, end_iter, False)
        chars = len(text)
        words = len(text.split())
        emojis = self._count_emojis(text)
        word_lbl = "word" if words == 1 else "words"
        char_lbl = "char" if chars == 1 else "chars"
        emoji_lbl = "emoji" if emojis == 1 else "emojis"
        self.status_stats.set_label(f"{words} {word_lbl} · {chars} {char_lbl} · {emojis} {emoji_lbl}")

    def _on_buffer_changed(self, text_buffer):
        """Handle text modifications, update stats, and detect active phonetic word."""
        self._update_stats()

        if self.is_committing or not self.is_active:
            return

        # Find word immediately before text cursor
        insert_mark = text_buffer.get_insert()
        cursor_iter = text_buffer.get_iter_at_mark(insert_mark)

        word_start = cursor_iter.copy()
        while True:
            if not word_start.backward_char():
                break
            ch = word_start.get_char()
            if not (ch.isalnum() or ch in ("_", "'", "~", "\\")):
                word_start.forward_char()
                break

        word = text_buffer.get_text(word_start, cursor_iter, False)

        # Transliterate ASCII alphabetical words or pure numbers (respecting Indic numeral toggle)
        if word and word.isascii():
            has_alpha = any(c.isalpha() for c in word)
            if has_alpha or (word.isdigit() and self._get_gtk_pillar_prefs(self.active_lang_code)["enable_indic_numerals"]):
                self.current_word = word
                self.word_start_offset = word_start.get_offset()
                self.word_end_offset = cursor_iter.get_offset()
                self._refresh_candidates_for_word(word, google_debounce_ms=120)
                return

        self._clear_active_word()

    def _trigger_fetch(self, word: str, seq: int, num_candidates: int = 10, lang_id: Optional[str] = None) -> bool:
        """Trigger asynchronous Google API transliteration fetch."""
        self.debounce_timer_id = None
        target_lang = lang_id if lang_id else self.current_lang
        self.engine.fetch_google_suggestions_async(
            word,
            target_lang,
            seq,
            lambda w, c, s, l=target_lang: self._on_suggestions_ready(w, c, s, l),
            num_candidates=max(1, num_candidates),
        )
        return False

    def _on_suggestions_ready(self, word: str, candidates: list, seq: int, lang_id: Optional[str] = None):
        """Receive Google API suggestions from engine worker thread."""
        if self._destroyed:
            return
        GLib.idle_add(self._apply_suggestions_on_ui, word, candidates, seq, lang_id)

    def _apply_suggestions_on_ui(self, word: str, candidates: list, seq: int, lang_id: Optional[str] = None) -> bool:
        """Update Popover UI safely on the main thread with Google API candidates."""
        if self._destroyed or not self._get_gtk_pillar_prefs(self.active_lang_code)["enable_google_suggestions"]:
            return False

        if seq != self.request_seq or word != self.current_word or (lang_id is not None and lang_id != self.current_lang):
            return False

        if not candidates:
            return False

        lang_prefs = self._get_gtk_pillar_prefs(self.active_lang_code)
        fetch_count = max(1, self.max_suggestion_box_size)
        use_rules = lang_prefs["enable_rule_suggestions"] or (
            word.isdigit() and lang_prefs["enable_indic_numerals"]
        )
        was_visible = self.popover.get_visible()
        prev_selected_text = None
        locked_first = self.hidden_top_candidate
        if was_visible and self.popover.candidates:
            locked_first = self.popover.candidates[0]
            if 0 <= self.popover.selected_index < len(self.popover.candidates):
                prev_selected_text = self.popover.candidates[self.popover.selected_index]

        ranked = self.engine.rank_candidates_for_word(
            word,
            self.current_lang,
            use_cache=lang_prefs["enable_recent_suggestions"],
            use_dict=lang_prefs["enable_dict_suggestions"],
            use_rules=use_rules,
            google_candidates=candidates,
            locked_first=locked_first,
            max_candidates=fetch_count,
        )

        if self.max_suggestion_box_size <= 0:
            if not self.hidden_top_candidate:
                self.hidden_top_candidate = (
                    ranked[0]["text"] if ranked else self._first_valid_candidate(word, candidates)
                )
            self.popover.hide_suggestions()
            return False

        if ranked:
            self.popover.set_ranked_suggestions(
                ranked,
                max_candidates=self.max_suggestion_box_size,
                input_word=word,
                selected_text=prev_selected_text,
            )
            self._position_popover()
        return False

    def _position_popover(self):
        """Position overlay relative to cursor in TextView (emoji bar inline right of caret)."""
        overlay_w = self.overlay.get_width()
        overlay_h = self.overlay.get_height()
        try:
            insert_mark = self.text_buffer.get_insert()
            cursor_iter = self.text_buffer.get_iter_at_mark(insert_mark)
            pstrong, _ = self.text_view.get_cursor_locations(cursor_iter)
            wx, wy = self.text_view.buffer_to_window_coords(Gtk.TextWindowType.WIDGET, pstrong.x, pstrong.y)

            pt = Graphene.Point()
            pt.init(wx, wy)
            success, out_pt = self.text_view.compute_point(self.overlay, pt)
            if success:
                self.popover.show_at(
                    int(out_pt.x),
                    int(out_pt.y) + pstrong.height,
                    max_w=overlay_w,
                    max_h=overlay_h,
                    line_height=pstrong.height,
                    cursor_w=pstrong.width,
                )
            else:
                self.popover.show_at(20, 40, max_w=overlay_w, max_h=overlay_h, line_height=24)
        except Exception:
            # Fallback overlay position
            self.popover.show_at(20, 40, max_w=overlay_w, max_h=overlay_h, line_height=24)

    def _maybe_show_emoji_bar(self, primary_word: str, secondary_word: str = "") -> bool:
        """Show inline post-space emoji bar right beside the cursor if enabled & size > 0."""
        cap = self._clamp_box_size(self.max_emoji_suggestion_size, default=6)
        if (
            cap <= 0
            or not self._get_gtk_pillar_prefs(self.active_lang_code).get("enable_emoji_suggestions", True)
        ):
            return False
        emojis: List[str] = []
        seen_bases: Dict[str, int] = {}
        for q in (primary_word, secondary_word):
            if not q or len(emojis) >= cap:
                continue
            for e in self.engine.get_emoji_suggestions(q, self.active_lang_code, cap):
                if not e:
                    continue
                base = e.replace("\ufe0f", "").replace("\ufe0e", "")
                if base not in seen_bases:
                    seen_bases[base] = len(emojis)
                    emojis.append(e)
                elif "\ufe0f" in e and "\ufe0f" not in emojis[seen_bases[base]]:
                    emojis[seen_bases[base]] = e
                if len(emojis) >= cap:
                    break
        if not emojis:
            return False
        self.popover.set_emoji_suggestions(emojis, on_select=self._insert_emoji, max_emojis=cap)
        self._position_popover()

        def _realign_after_layout():
            if not self._destroyed and self.popover.is_emoji_mode():
                self._position_popover()
            return False

        GLib.idle_add(_realign_after_layout, priority=GLib.PRIORITY_LOW)
        return True

    def _clear_active_word(self):
        """Cancel pending fetches, hide suggestions, and clear tracked word state."""
        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None
        self.request_seq += 1
        self.popover.hide_suggestions()
        self.current_word = ""
        self.hidden_top_candidate = None
        self.word_start_offset = -1
        self.word_end_offset = -1

    def _dismiss_with_raw_english(self):
        """Dismiss suggestions, keep English word with trailing space, and do not store in recents."""
        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None
        self.request_seq += 1
        self.is_committing = True
        try:
            self.popover.hide_suggestions()
            insert_mark = self.text_buffer.get_insert()
            cursor_iter = self.text_buffer.get_iter_at_mark(insert_mark)
            self.text_buffer.insert(cursor_iter, " ")
        except Exception as e:
            logging.getLogger("akshar").error(f"Error dismissing raw English word: {e}")
        finally:
            self.is_committing = False
            self.current_word = ""
            self.hidden_top_candidate = None
            self.word_start_offset = -1
            self.word_end_offset = -1

    def _commit_candidate(self, chosen_text: str, trailing_char: str = " "):
        """Replace current word in buffer with chosen transliteration candidate."""
        if self.word_start_offset < 0 or self.word_end_offset < 0:
            return

        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None
        self.request_seq += 1

        prev_roman = self.current_word
        self.is_committing = True
        try:
            self.popover.hide_suggestions()
            self.text_buffer.begin_user_action()
            try:
                start_iter = self.text_buffer.get_iter_at_offset(self.word_start_offset)
                end_iter = self.text_buffer.get_iter_at_offset(self.word_end_offset)
                self.text_buffer.delete(start_iter, end_iter)

                insert_iter = self.text_buffer.get_iter_at_offset(self.word_start_offset)
                self.text_buffer.insert(insert_iter, chosen_text + trailing_char)
            finally:
                self.text_buffer.end_user_action()

            # Record selection to SQLite cache (allows numeric ASCII choices for numeric inputs)
            if (
                prev_roman
                and chosen_text
                and not is_disallowed_ascii_candidate(chosen_text, prev_roman)
                and (prev_roman.isdigit() or chosen_text != prev_roman)
            ):
                self.engine.record_selection(prev_roman, chosen_text, self.current_lang)

            # Option B: show horizontal post-space emoji bar inline right of cursor if enabled
            if trailing_char == " " and prev_roman and not prev_roman.isdigit():
                self._maybe_show_emoji_bar(chosen_text, prev_roman)
        except Exception as e:
            logging.getLogger("akshar").error(f"Error committing candidate: {e}")
        finally:
            self.is_committing = False
            self.current_word = ""
            self.hidden_top_candidate = None
            self.word_start_offset = -1
            self.word_end_offset = -1

    def _insert_emoji(self, emoji: str):
        """Insert selected emoji from the post-space horizontal emoji bar."""
        self.is_committing = True
        try:
            self.text_buffer.insert_at_cursor(emoji + " ")
        finally:
            self.is_committing = False
        self.text_view.grab_focus()

    def _on_candidate_chosen(self, chosen_candidate: str):
        """Callback when a suggestion is clicked or activated."""
        self._commit_candidate(chosen_candidate, trailing_char=" ")
        self.text_view.grab_focus()

    def _on_key_pressed(self, controller, keyval, keycode, state):
        """Intercept keyboard events for suggestion selection and navigation."""
        # 1. Shortcut: plain Ctrl+G or unmodified F12 toggles transliteration on/off
        is_ctrl = bool(state & Gdk.ModifierType.CONTROL_MASK)
        is_shift = bool(state & Gdk.ModifierType.SHIFT_MASK)
        is_alt = bool(state & Gdk.ModifierType.ALT_MASK)
        is_super = bool(state & Gdk.ModifierType.SUPER_MASK)

        plain_ctrl_g = is_ctrl and not is_shift and not is_alt and not is_super and keyval in (Gdk.KEY_g, Gdk.KEY_G)
        plain_f12 = not is_ctrl and not is_shift and not is_alt and not is_super and keyval == Gdk.KEY_F12
        if plain_ctrl_g or plain_f12:
            self.toggle_transliteration()
            return True

        # 2. Shortcut: Ctrl+Shift+C copies all text
        if is_ctrl and is_shift and not is_alt and not is_super and keyval in (Gdk.KEY_c, Gdk.KEY_C):
            self._on_copy_clicked(None)
            return True

        if not self.is_active:
            return False

        has_mod = is_ctrl or is_alt or is_super
        # Option B post-space horizontal emoji bar controls:
        # Left/Right move, Space/Enter/Tab insert (+1 space), Esc/letters/digits dismiss cleanly.
        if self.popover.is_emoji_mode():
            if not has_mod and not is_shift:
                if keyval == Gdk.KEY_Left:
                    self.popover.move_emoji_selection(-1)
                    return True
                if keyval == Gdk.KEY_Right:
                    self.popover.move_emoji_selection(1)
                    return True
                if keyval in (Gdk.KEY_space, Gdk.KEY_Return, Gdk.KEY_KP_Enter, Gdk.KEY_Tab):
                    chosen_em = self.popover.get_selected_emoji()
                    self.popover.hide_suggestions()
                    if chosen_em:
                        self._insert_emoji(chosen_em)
                        return True
            if not has_mod and keyval == Gdk.KEY_Escape:
                self.popover.hide_suggestions()
                return True
            self.popover.hide_suggestions()
            return False

        popover_open = self.popover.get_visible() and len(self.popover.candidates) > 0
        insert_mark = self.text_buffer.get_insert()
        cursor_offset = self.text_buffer.get_iter_at_mark(insert_mark).get_offset()
        has_active_word = bool(self.current_word) and cursor_offset == self.word_end_offset

        if has_mod:
            if popover_open or has_active_word:
                self._clear_active_word()
            return False

        # Escape: dismiss suggestion box, keep raw English word + space, without storing in recents
        if keyval == Gdk.KEY_Escape and (popover_open or has_active_word):
            self._dismiss_with_raw_english()
            return True

        # Cursor navigation keys dismiss active suggestion box while letting cursor move
        if (popover_open or has_active_word) and keyval in (
            Gdk.KEY_Left, Gdk.KEY_Right, Gdk.KEY_Home, Gdk.KEY_End,
            Gdk.KEY_Page_Up, Gdk.KEY_Page_Down, Gdk.KEY_Tab, Gdk.KEY_ISO_Left_Tab
        ):
            self._clear_active_word()
            return False

        # Option B when Maximum Suggestion Box Size == 0: silently commit ranked #1 on Space/Enter
        if not popover_open and has_active_word and self.max_suggestion_box_size <= 0 and self.hidden_top_candidate:
            if keyval == Gdk.KEY_space:
                self._commit_candidate(self.hidden_top_candidate, trailing_char=" ")
                return True
            if keyval in (Gdk.KEY_Return, Gdk.KEY_KP_Enter):
                self._commit_candidate(self.hidden_top_candidate, trailing_char=" ")
                return True

        # Pure English / zero-candidate word + Space -> still offer inline post-space emoji bar
        if (
            not popover_open
            and has_active_word
            and not is_ctrl
            and not is_alt
            and keyval == Gdk.KEY_space
            and not (self.max_suggestion_box_size <= 0 and self.hidden_top_candidate)
            and not self.current_word.isdigit()
            and self.max_emoji_suggestion_size > 0
            and self._get_gtk_pillar_prefs(self.active_lang_code).get("enable_emoji_suggestions", True)
        ):
            word_for_emoji = self.current_word
            cap = self._clamp_box_size(self.max_emoji_suggestion_size, default=6)
            emojis = self.engine.get_emoji_suggestions(word_for_emoji, self.active_lang_code, cap)
            if emojis:
                self.is_committing = True
                try:
                    if self.debounce_timer_id is not None:
                        GLib.source_remove(self.debounce_timer_id)
                        self.debounce_timer_id = None
                    self.request_seq += 1
                    self.popover.hide_suggestions()
                    self.text_buffer.insert_at_cursor(" ")
                    self.popover.set_emoji_suggestions(emojis, on_select=self._insert_emoji, max_emojis=cap)
                    self._position_popover()
                    def _realign():
                        if not self._destroyed and self.popover.is_emoji_mode():
                            self._position_popover()
                        return False
                    GLib.idle_add(_realign, priority=GLib.PRIORITY_LOW)
                finally:
                    self.is_committing = False
                    self.current_word = ""
                    self.hidden_top_candidate = None
                    self.word_start_offset = -1
                    self.word_end_offset = -1
                return True

        if popover_open:
            # If user is actively typing a numeric word, let number keys type additional digits
            is_numeric_word = bool(self.current_word and self.current_word.isdigit())
            if is_numeric_word and keyval in (
                Gdk.KEY_0, Gdk.KEY_1, Gdk.KEY_2, Gdk.KEY_3, Gdk.KEY_4,
                Gdk.KEY_5, Gdk.KEY_6, Gdk.KEY_7, Gdk.KEY_8, Gdk.KEY_9,
                Gdk.KEY_KP_0, Gdk.KEY_KP_1, Gdk.KEY_KP_2, Gdk.KEY_KP_3, Gdk.KEY_KP_4,
                Gdk.KEY_KP_5, Gdk.KEY_KP_6, Gdk.KEY_KP_7, Gdk.KEY_KP_8, Gdk.KEY_KP_9
            ):
                return False

            # Space: accepts currently highlighted candidate (Candidate 1 by default)
            if keyval == Gdk.KEY_space:
                selected = self.popover.get_selected()
                if selected:
                    self._commit_candidate(selected, trailing_char=" ")
                    return True

            # Enter: accepts currently highlighted candidate + space (no line break; triggers emoji bar)
            elif keyval in (Gdk.KEY_Return, Gdk.KEY_KP_Enter):
                selected = self.popover.get_selected()
                if selected:
                    self._commit_candidate(selected, trailing_char=" ")
                    return True

            # Number keys 1-9 and 0: select corresponding candidate directly
            if keyval in _NUMBER_KEYS:
                cand = self.popover.get_candidate_by_number(_NUMBER_KEYS[keyval])
                if cand:
                    self._commit_candidate(cand, trailing_char=" ")
                    return True

            # Arrow Down: navigate down list
            elif keyval == Gdk.KEY_Down:
                self.popover.select_next()
                return True

            # Arrow Up: navigate up list
            elif keyval == Gdk.KEY_Up:
                self.popover.select_prev()
                return True

        return False
