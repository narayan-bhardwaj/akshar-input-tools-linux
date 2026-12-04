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
Main Window for Akshar Input Tools Linux (v1.0) with real-time transliteration suggestion box.
"""

import json
from pathlib import Path
import gi
gi.require_version('Gtk', '4.0')
from gi.repository import Gtk, Gdk, GLib, Gio, Graphene, Pango

from .engine import TransliterationEngine
from .popover import SuggestionBox
from .languages import LANGUAGES, DEFAULT_LANGUAGE_ID

CONFIG_DIR = Path.home() / ".config" / "akshar-input-tools"
CONFIG_FILE = CONFIG_DIR / "config.json"


class MainWindow(Gtk.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="Akshar Input Tools")
        self.set_default_size(720, 520)
        self.add_css_class("main-window")

        # Load Preferences
        self._load_preferences()

        # Engine & State
        self.engine = TransliterationEngine()
        self.current_lang = DEFAULT_LANGUAGE_ID
        self.is_active = True
        self.request_seq = 0
        self.debounce_timer_id = None
        self.is_committing = False
        self.current_word = ""
        self.word_start_offset = -1
        self.word_end_offset = -1

        # Setup Gio Actions & UI
        self._setup_actions()
        self._build_header_bar()
        self._sync_language_dropdown_state()
        self._build_main_view()
        self._build_status_bar()
        self._setup_key_controller()

        # System theme sync (Light/Dark mode)
        try:
            gi.require_version('Adw', '1')
            from gi.repository import Adw
            self.style_manager = Adw.StyleManager.get_default()
            self.style_manager.connect("notify::dark", self._on_dark_changed)
            self._apply_dark_mode(self.style_manager.get_dark())
        except Exception:
            self.style_manager = None

        # System accent color sync
        self._init_accent_sync()

    def _init_accent_sync(self):
        """Monitor GNOME system accent color and sync Fcitx 5 themes dynamically."""
        try:
            self._gnome_settings = Gio.Settings.new("org.gnome.desktop.interface")
            self._gnome_settings.connect("changed::accent-color", self._on_gnome_accent_changed)
            self._sync_fcitx5_accent(self._gnome_settings.get_string("accent-color"))
        except Exception:
            self._gnome_settings = None

    def _on_gnome_accent_changed(self, settings, key):
        try:
            accent = settings.get_string("accent-color")
            self._sync_fcitx5_accent(accent)
        except Exception:
            pass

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
        theme_dir = Path.home() / ".local" / "share" / "fcitx5" / "themes"
        import re
        for theme_name, c_hex in [("akshar-light", accent_hex), ("akshar-dark", comment_hex)]:
            conf = theme_dir / theme_name / "theme.conf"
            if conf.exists():
                try:
                    text = conf.read_text(encoding="utf-8")
                    text = re.sub(r"^HighlightBackgroundColor=.*", f"HighlightBackgroundColor={accent_hex}", text, flags=re.MULTILINE)
                    text = re.sub(r"^CandidateCommentColor=.*", f"CandidateCommentColor={c_hex}", text, flags=re.MULTILINE)
                    conf.write_text(text, encoding="utf-8")
                except Exception:
                    pass

    def _on_dark_changed(self, style_manager, pspec):
        self._apply_dark_mode(style_manager.get_dark())

    def _apply_dark_mode(self, is_dark: bool):
        if is_dark:
            self.add_css_class("dark-theme")
            self.remove_css_class("light-theme")
            if hasattr(self, 'popover'):
                self.popover.add_css_class("dark-theme")
                self.popover.remove_css_class("light-theme")
        else:
            self.add_css_class("light-theme")
            self.remove_css_class("dark-theme")
            if hasattr(self, 'popover'):
                self.popover.add_css_class("light-theme")
                self.popover.remove_css_class("dark-theme")

    def _setup_actions(self):
        """Setup Gio actions for application menu and preferences."""
        # 1. Toggle Recent Suggestions action (stateful boolean)
        self.act_recent = Gio.SimpleAction.new_stateful(
            "toggle_recent", None, GLib.Variant.new_boolean(self.enable_recent_suggestions)
        )
        self.act_recent.connect("change-state", self._on_action_toggle_recent)
        self.add_action(self.act_recent)

        # Legacy alias for toggle_cache
        self.act_cache = Gio.SimpleAction.new_stateful(
            "toggle_cache", None, GLib.Variant.new_boolean(self.enable_recent_suggestions)
        )
        self.act_cache.connect("change-state", self._on_action_toggle_recent)
        self.add_action(self.act_cache)

        # 2. Toggle Dictionary Suggestions action (stateful boolean)
        self.act_dict = Gio.SimpleAction.new_stateful(
            "toggle_dict", None, GLib.Variant.new_boolean(self.enable_dict_suggestions)
        )
        self.act_dict.connect("change-state", self._on_action_toggle_dict)
        self.add_action(self.act_dict)

        # 3. Toggle Rule-Based Suggestions action (stateful boolean)
        self.act_rule = Gio.SimpleAction.new_stateful(
            "toggle_rule", None, GLib.Variant.new_boolean(self.enable_rule_suggestions)
        )
        self.act_rule.connect("change-state", self._on_action_toggle_rule)
        self.add_action(self.act_rule)

        # 4. Toggle Google API action (stateful boolean)
        self.act_google = Gio.SimpleAction.new_stateful(
            "toggle_google", None, GLib.Variant.new_boolean(self.enable_google_suggestions)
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

    def _load_preferences(self):
        """Load user preferences from ~/.config/akshar-input-tools/config.json."""
        self.enable_recent_suggestions = True
        self.enable_dict_suggestions = True
        self.enable_rule_suggestions = True
        self.enable_google_suggestions = True
        self.enable_indic_numerals = True

        self.pref_row_recent = None
        self.pref_row_dict = None
        self.pref_row_rule = None
        self.pref_row_google = None
        self.pref_row_numerals = None

        try:
            if CONFIG_FILE.exists():
                with open(CONFIG_FILE, "r", encoding="utf-8") as f:
                    data = json.load(f)
                    self.enable_recent_suggestions = bool(
                        data.get("enable_recent_suggestions", data.get("enable_cache_suggestions", True))
                    )
                    self.enable_dict_suggestions = bool(data.get("enable_dict_suggestions", True))
                    self.enable_rule_suggestions = bool(data.get("enable_rule_suggestions", True))
                    self.enable_google_suggestions = bool(data.get("enable_google_suggestions", True))
                    self.enable_indic_numerals = bool(data.get("enable_indic_numerals", True))
        except Exception as e:
            print(f"Warning: Failed to load preferences: {e}")

    def _save_preferences(self):
        """Save current preferences to ~/.config/akshar-input-tools/config.json."""
        try:
            CONFIG_DIR.mkdir(parents=True, exist_ok=True)
            data = {
                "enable_recent_suggestions": self.enable_recent_suggestions,
                "enable_dict_suggestions": self.enable_dict_suggestions,
                "enable_rule_suggestions": self.enable_rule_suggestions,
                "enable_google_suggestions": self.enable_google_suggestions,
                "enable_indic_numerals": self.enable_indic_numerals,
            }
            with open(CONFIG_FILE, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=2)
        except Exception as e:
            print(f"Warning: Failed to save preferences: {e}")

    def _sync_language_dropdown_state(self):
        """Lock language dropdown to Hindi when Google API is disabled, since Dict/Rules are Hindi-only."""
        if not hasattr(self, "lang_dropdown"):
            return

        if not self.enable_google_suggestions:
            # Force selection to Hindi (index 0)
            self.lang_dropdown.set_selected(0)
            self.current_lang = LANGUAGES[0]["id"]
            self.lang_dropdown.set_sensitive(False)
            self.lang_dropdown.set_tooltip_text(
                "Multilingual transliteration requires Google API (Enable in Preferences)"
            )
            if self.is_active and hasattr(self, "status_mode"):
                self.status_mode.set_label("● Active: Hindi")
        else:
            self.lang_dropdown.set_sensitive(True)
            self.lang_dropdown.set_tooltip_text("Select Transliteration Language")

    def _on_pref_numerals_toggled(self, row, param):
        val = row.get_active()
        if self.enable_indic_numerals != val:
            self.enable_indic_numerals = val
            self._save_preferences()
            self._retrigger_active_word()

    def _on_action_toggle_recent(self, action, value):
        val = value.get_boolean()
        action.set_state(value)
        self.enable_recent_suggestions = val
        self._save_preferences()
        if self.pref_row_recent and self.pref_row_recent.get_active() != val:
            self.pref_row_recent.set_active(val)
        self._retrigger_active_word()

    def _on_action_toggle_dict(self, action, value):
        val = value.get_boolean()
        action.set_state(value)
        self.enable_dict_suggestions = val
        self._save_preferences()
        if self.pref_row_dict and self.pref_row_dict.get_active() != val:
            self.pref_row_dict.set_active(val)
        self._retrigger_active_word()

    def _on_action_toggle_rule(self, action, value):
        val = value.get_boolean()
        action.set_state(value)
        self.enable_rule_suggestions = val
        self._save_preferences()
        if self.pref_row_rule and self.pref_row_rule.get_active() != val:
            self.pref_row_rule.set_active(val)
        self._retrigger_active_word()

    def _on_action_toggle_google(self, action, value):
        val = value.get_boolean()
        action.set_state(value)
        self.enable_google_suggestions = val
        self._save_preferences()
        self._sync_language_dropdown_state()
        if self.pref_row_google and self.pref_row_google.get_active() != val:
            self.pref_row_google.set_active(val)
        self._retrigger_active_word()

    def _on_pref_recent_toggled(self, row, pspec):
        val = row.get_active()
        if val != self.enable_recent_suggestions:
            self.act_recent.change_state(GLib.Variant.new_boolean(val))

    def _on_pref_dict_toggled(self, row, pspec):
        val = row.get_active()
        if val != self.enable_dict_suggestions:
            self.act_dict.change_state(GLib.Variant.new_boolean(val))

    def _on_pref_rule_toggled(self, row, pspec):
        val = row.get_active()
        if val != self.enable_rule_suggestions:
            self.act_rule.change_state(GLib.Variant.new_boolean(val))

    def _on_pref_google_toggled(self, row, pspec):
        val = row.get_active()
        if val != self.enable_google_suggestions:
            self.act_google.change_state(GLib.Variant.new_boolean(val))

    def _retrigger_active_word(self):
        """Refresh suggestions for currently typed word after preference changes."""
        if not self.current_word or not self.is_active:
            return

        cache_candidates = (
            self.engine.get_cached_suggestions(self.current_word, self.current_lang, num_candidates=4)
            if self.enable_recent_suggestions
            else []
        )
        dict_candidates = (
            self.engine.get_dictionary_suggestions(self.current_word, self.current_lang, num_candidates=10)
            if self.enable_dict_suggestions
            else []
        )
        rule_candidates = (
            self.engine.get_pure_rules_suggestions(self.current_word, self.current_lang, num_candidates=10)
            if self.enable_rule_suggestions
            else []
        )

        if cache_candidates or dict_candidates or rule_candidates:
            self.popover.set_suggestions(
                cache_candidates=cache_candidates,
                dict_candidates=dict_candidates,
                rule_candidates=rule_candidates,
                google_candidates=None,
            )
            self._position_popover()
        elif not self.enable_google_suggestions:
            self.popover.hide_suggestions()

        if self.enable_google_suggestions:
            if self.debounce_timer_id is not None:
                GLib.source_remove(self.debounce_timer_id)
            self.request_seq += 1
            seq = self.request_seq
            self.debounce_timer_id = GLib.timeout_add(10, self._trigger_fetch, self.current_word, seq)

    def show_preferences_dialog(self):
        """Display modern Preferences Dialog with suggestion toggles and cache controls."""
        try:
            from gi.repository import Adw
            dialog = Adw.PreferencesDialog(title="Preferences")
            page = Adw.PreferencesPage()

            # Section: Suggestion Providers
            group_sugg = Adw.PreferencesGroup(
                title="Suggestion Providers & Engines",
                description="Enable or disable transliteration candidate sources and offline/online engines"
            )

            # 1. Recents Toggle (Formerly Cache)
            self.pref_row_recent = Adw.SwitchRow(
                title="Recent Suggestions (Recents)",
                subtitle="Instant suggestions from previously typed and selected words (offline history cache)"
            )
            self.pref_row_recent.set_active(self.enable_recent_suggestions)
            self.pref_row_recent.connect("notify::active", self._on_pref_recent_toggled)
            group_sugg.add(self.pref_row_recent)

            # 2. Dictionary Toggle
            self.pref_row_dict = Adw.SwitchRow(
                title="Dictionary Suggestions (Hindi)",
                subtitle="2.4 Lakh word offline MARISA Trie dictionary with ultra-fast ~3µs lookup (Hindi only)"
            )
            self.pref_row_dict.set_active(self.enable_dict_suggestions)
            self.pref_row_dict.connect("notify::active", self._on_pref_dict_toggled)
            group_sugg.add(self.pref_row_dict)

            # 3. Rule-Based Toggle
            self.pref_row_rule = Adw.SwitchRow(
                title="Rule-Based Transliteration (Hindi)",
                subtitle="Deterministic Barahkhadi phonetic mapping rules (Hindi only - offline)"
            )
            self.pref_row_rule.set_active(self.enable_rule_suggestions)
            self.pref_row_rule.connect("notify::active", self._on_pref_rule_toggled)
            group_sugg.add(self.pref_row_rule)

            # 4. Google API Toggle
            self.pref_row_google = Adw.SwitchRow(
                title="Google API Transliteration",
                subtitle="Online transliteration API. Required for multilingual support (Marathi, Gujarati, Bengali, Tamil, etc.). Disable to lock to Hindi offline."
            )
            self.pref_row_google.set_active(self.enable_google_suggestions)
            self.pref_row_google.connect("notify::active", self._on_pref_google_toggled)
            group_sugg.add(self.pref_row_google)

            # Section: Script & Numerals
            group_script = Adw.PreferencesGroup(
                title="Numerals & Formatting",
                description="Options for digits and numerical formatting"
            )
            self.pref_row_numerals = Adw.SwitchRow(
                title="Hindi / Indic Numerals",
                subtitle="Convert numbers (0-9) to native script numerals (०-९)"
            )
            self.pref_row_numerals.set_active(self.enable_indic_numerals)
            self.pref_row_numerals.connect("notify::active", self._on_pref_numerals_toggled)
            group_script.add(self.pref_row_numerals)

            page.add(group_sugg)
            page.add(group_script)

            # Section: Cache Management
            group_cache = Adw.PreferencesGroup(
                title="Cache Storage",
                description="Database stored at ~/.cache/akshar-input-tools"
            )
            row_clear = Adw.ActionRow(
                title="Clear Recent History & Cache",
                subtitle="Delete stored words, learned rankings, and temporary caches"
            )
            btn_clear = Gtk.Button(label="Clear Cache")
            btn_clear.add_css_class("destructive-action")
            btn_clear.set_valign(Gtk.Align.CENTER)
            btn_clear.connect("clicked", lambda b: self._clear_cache_from_ui(btn_clear))
            row_clear.add_suffix(btn_clear)
            group_cache.add(row_clear)

            page.add(group_cache)
            dialog.add(page)
            dialog.present(self)
        except Exception as e:
            print(f"Warning: Failed to show PreferencesDialog: {e}")

    def _clear_cache_from_ui(self, btn):
        """Clear local transliteration cache from UI."""
        cache_dir = Path.home() / ".cache" / "akshar-input-tools"
        try:
            import shutil
            if cache_dir.exists():
                shutil.rmtree(cache_dir)
            temp_cache = Path("/tmp/akshar_cache.sqlite3")
            if temp_cache.exists():
                temp_cache.unlink()
            btn.set_label("✓ Cleared!")
            btn.set_sensitive(False)
            GLib.timeout_add(1500, lambda: (btn.set_label("Clear Cache"), btn.set_sensitive(True))[0] or False)
        except Exception as e:
            print(f"Error clearing cache: {e}")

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
                developer_name="Narayan Bhardwaj",
                version="1.0",
                comments=dedication_text,
                developers=["Narayan Bhardwaj"],
                artists=["Narayan Bhardwaj"],
                copyright="© 2026 Narayan Bhardwaj",
                license_type=Gtk.License.MIT_X11
            )
            about.add_link("GitHub: narayan-bhardwaj", "https://github.com/narayan-bhardwaj")
            about.add_link("LinkedIn: narayan-bhardwaj", "https://www.linkedin.com/in/narayan-bhardwaj")
            about.present(self)
        except Exception:
            about = Gtk.AboutDialog()
            about.set_transient_for(self)
            about.set_modal(True)
            about.set_program_name("Akshar Input Tools")
            about.set_version("1.0")
            about.set_comments(dedication_text)
            about.set_authors(["Narayan Bhardwaj"])
            about.set_copyright("© 2026 Narayan Bhardwaj")
            about.present()

    def _build_header_bar(self):
        """Construct the top header bar with language selector and action controls."""
        header = Gtk.HeaderBar()
        self.set_titlebar(header)

        # 1. Language Dropdown
        self.lang_dropdown = Gtk.DropDown()
        lang_names = [lang["name"] for lang in LANGUAGES]
        string_list = Gtk.StringList.new(lang_names)
        self.lang_dropdown.set_model(string_list)
        self.lang_dropdown.set_selected(0)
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
        """Construct the central editor and overlay for the floating suggestion box."""
        # Root box
        self.root_box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.set_child(self.root_box)

        # Overlay to host Popover accurately above TextView
        self.overlay = Gtk.Overlay()
        self.overlay.set_vexpand(True)
        self.overlay.set_hexpand(True)
        self.root_box.append(self.overlay)

        # ScrolledWindow with TextView
        self.scrolled_window = Gtk.ScrolledWindow()
        self.scrolled_window.set_vexpand(True)
        self.scrolled_window.set_hexpand(True)

        self.text_view = Gtk.TextView()
        self.text_view.set_wrap_mode(Gtk.WrapMode.WORD_CHAR)
        self.text_view.add_css_class("editor-view")
        self.text_view.set_left_margin(18)
        self.text_view.set_right_margin(18)
        self.text_view.set_top_margin(16)
        self.text_view.set_bottom_margin(16)

        self.text_buffer = self.text_view.get_buffer()
        self.text_buffer.connect("changed", self._on_buffer_changed)

        self.scrolled_window.set_child(self.text_view)
        self.overlay.set_child(self.scrolled_window)

        # Suggestion Box (In-window overlay to ensure screen recording captures it on Wayland)
        self.popover = SuggestionBox(on_select_callback=self._on_candidate_chosen)
        self.overlay.add_overlay(self.popover)

    def _build_status_bar(self):
        """Bottom status bar with statistics and shortcut hints."""
        self.status_bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=16)
        self.status_bar.add_css_class("status-bar")

        self.status_mode = Gtk.Label(label="● Active: Hindi")
        self.status_mode.add_css_class("badge-active")

        self.status_hint = Gtk.Label(label="Keys: [Space] / [1-5]: Select  |  [Esc]: Dismiss  |  [Ctrl+G]: Toggle")
        self.status_hint.set_hexpand(True)
        self.status_hint.set_xalign(0.0)

        self.status_stats = Gtk.Label(label="Words: 0  |  Chars: 0")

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
        """Handle user changing language from dropdown."""
        if not self.enable_google_suggestions:
            if dropdown.get_selected() != 0:
                dropdown.set_selected(0)
            self.current_lang = LANGUAGES[0]["id"]
            if self.is_active:
                self.status_mode.set_label("● Active: Hindi")
            self._clear_active_word()
            return

        idx = dropdown.get_selected()
        if 0 <= idx < len(LANGUAGES):
            self.current_lang = LANGUAGES[idx]["id"]
            lang_name = LANGUAGES[idx]["name"].split(" ")[0]
            if self.is_active:
                self.status_mode.set_label(f"● Active: {lang_name}")
            self._clear_active_word()

    def _on_toggle_switched(self, switch, state):
        """Handle user toggling transliteration ON/OFF."""
        self.is_active = state
        idx = self.lang_dropdown.get_selected()
        lang_name = LANGUAGES[idx]["name"].split(" ")[0] if 0 <= idx < len(LANGUAGES) else "Indic"

        if state:
            self.status_mode.set_label(f"● Active: {lang_name}")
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
            self.copy_btn.set_label("✓ Copied!")
            GLib.timeout_add(1400, lambda: self.copy_btn.set_label("📋 Copy All") or False)

    def _on_clear_clicked(self, button):
        """Clear all content."""
        self.text_buffer.set_text("")
        self._clear_active_word()
        self.text_view.grab_focus()

    def _update_stats(self):
        """Update word and character counts in status bar."""
        start_iter = self.text_buffer.get_start_iter()
        end_iter = self.text_buffer.get_end_iter()
        text = self.text_buffer.get_text(start_iter, end_iter, False)
        chars = len(text)
        words = len(text.split())
        self.status_stats.set_label(f"Words: {words}  |  Chars: {chars}")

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
            if not (ch.isalnum() or ch == '_'):
                word_start.forward_char()
                break

        word = text_buffer.get_text(word_start, cursor_iter, False)

        # Transliterate ASCII alphabetical words or numbers
        if word and word.isascii():
            has_alpha = any(c.isalpha() for c in word)
            has_digit = any(c.isdigit() for c in word)
            if has_alpha or (has_digit and self.enable_indic_numerals):
                self.current_word = word
                self.word_start_offset = word_start.get_offset()
                self.word_end_offset = cursor_iter.get_offset()

            # 1. Immediate suggestions: Recents (Cache), Trie Dictionary, and Pure Rules
            cache_candidates = []
            if self.enable_recent_suggestions:
                cache_candidates = self.engine.get_cached_suggestions(word, self.current_lang, num_candidates=4)

            dict_candidates = []
            if self.enable_dict_suggestions:
                dict_candidates = self.engine.get_dictionary_suggestions(word, self.current_lang, num_candidates=10)

            rule_candidates = []
            if self.enable_rule_suggestions:
                rule_candidates = self.engine.get_pure_rules_suggestions(word, self.current_lang, num_candidates=10)

            if cache_candidates or dict_candidates or rule_candidates:
                self.popover.set_suggestions(
                    cache_candidates=cache_candidates,
                    dict_candidates=dict_candidates,
                    rule_candidates=rule_candidates,
                    google_candidates=None,
                )
                self._position_popover()
            elif not self.enable_google_suggestions:
                self.popover.hide_suggestions()

            # 2. Async Google API fetch with debounce (if enabled)
            if self.debounce_timer_id is not None:
                GLib.source_remove(self.debounce_timer_id)
                self.debounce_timer_id = None

            if self.enable_google_suggestions:
                self.request_seq += 1
                seq = self.request_seq
                self.debounce_timer_id = GLib.timeout_add(
                    120, self._trigger_fetch, word, seq
                )
        else:
            self.current_word = ""
            self.word_start_offset = -1
            self.word_end_offset = -1
            if self.popover.get_visible():
                self.popover.hide_suggestions()

    def _trigger_fetch(self, word: str, seq: int) -> bool:
        """Trigger asynchronous Google API transliteration fetch."""
        self.debounce_timer_id = None
        self.engine.fetch_google_suggestions_async(
            word, self.current_lang, seq, self._on_suggestions_ready, num_candidates=10
        )
        return False

    def _on_suggestions_ready(self, word: str, candidates: list, seq: int):
        """Receive Google API suggestions from engine worker thread."""
        GLib.idle_add(self._apply_suggestions_on_ui, word, candidates, seq)

    def _apply_suggestions_on_ui(self, word: str, candidates: list, seq: int):
        """Update Popover UI safely on the main thread with Google API candidates."""
        if not self.enable_google_suggestions:
            return

        if seq != self.request_seq or word != self.current_word:
            return

        if not candidates:
            return

        if not self.popover.get_visible():
            self.popover.set_suggestions(google_candidates=candidates)
            self._position_popover()
        else:
            self.popover.update_google_suggestions(candidates)
            self._position_popover()

    def _position_popover(self):
        """Calculate coordinates directly under cursor in TextView."""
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
                    max_h=overlay_h
                )
            else:
                self.popover.show_at(20, 40, max_w=overlay_w, max_h=overlay_h)
        except Exception:
            # Fallback overlay position
            self.popover.show_at(20, 40, max_w=overlay_w, max_h=overlay_h)

    def _clear_active_word(self):
        """Cancel pending fetches, hide suggestions, and clear tracked word state."""
        if self.debounce_timer_id is not None:
            GLib.source_remove(self.debounce_timer_id)
            self.debounce_timer_id = None
        self.request_seq += 1
        self.popover.hide_suggestions()
        self.current_word = ""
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
            import logging
            logging.getLogger("akshar").error(f"Error dismissing raw English word: {e}")
        finally:
            self.is_committing = False
            self.current_word = ""
            self.word_start_offset = -1
            self.word_end_offset = -1

    def _commit_candidate(self, chosen_text: str, trailing_char: str = " "):
        """Replace current word in buffer with chosen transliteration candidate."""
        if self.word_start_offset < 0 or self.word_end_offset < 0:
            return

        self.is_committing = True
        try:
            self.popover.hide_suggestions()
            start_iter = self.text_buffer.get_iter_at_offset(self.word_start_offset)
            end_iter = self.text_buffer.get_iter_at_offset(self.word_end_offset)
            self.text_buffer.delete(start_iter, end_iter)

            insert_iter = self.text_buffer.get_iter_at_offset(self.word_start_offset)
            self.text_buffer.insert(insert_iter, chosen_text + trailing_char)

            # Record selection to SQLite cache only for real non-English transliterations
            if (
                self.current_word
                and chosen_text
                and not chosen_text.isascii()
                and chosen_text != self.current_word
            ):
                self.engine.record_selection(self.current_word, chosen_text, self.current_lang)
        except Exception as e:
            import logging
            logging.getLogger("akshar").error(f"Error committing candidate: {e}")
        finally:
            self.is_committing = False
            self.current_word = ""
            self.word_start_offset = -1
            self.word_end_offset = -1

    def _on_candidate_chosen(self, chosen_candidate: str):
        """Callback when a suggestion is clicked or activated."""
        self._commit_candidate(chosen_candidate, trailing_char=" ")
        self.text_view.grab_focus()

    def _on_key_pressed(self, controller, keyval, keycode, state):
        """Intercept keyboard events for suggestion selection and navigation."""
        # 1. Shortcut: Ctrl+G or F12 toggles transliteration on/off
        is_ctrl = bool(state & Gdk.ModifierType.CONTROL_MASK)
        is_shift = bool(state & Gdk.ModifierType.SHIFT_MASK)

        if (is_ctrl and keyval in (Gdk.KEY_g, Gdk.KEY_G)) or keyval == Gdk.KEY_F12:
            self.toggle_transliteration()
            return True

        # 2. Shortcut: Ctrl+Shift+C copies all text
        if is_ctrl and is_shift and keyval in (Gdk.KEY_c, Gdk.KEY_C):
            self._on_copy_clicked(None)
            return True

        if not self.is_active:
            return False

        popover_open = self.popover.get_visible() and len(self.popover.candidates) > 0
        insert_mark = self.text_buffer.get_insert()
        cursor_offset = self.text_buffer.get_iter_at_mark(insert_mark).get_offset()
        has_active_word = bool(self.current_word) and cursor_offset == self.word_end_offset

        # Escape: dismiss suggestion box, keep raw English word + space, without storing in recents
        if keyval == Gdk.KEY_Escape and (popover_open or has_active_word):
            self._dismiss_with_raw_english()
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

            # Enter: accepts currently highlighted candidate + newline
            elif keyval in (Gdk.KEY_Return, Gdk.KEY_KP_Enter):
                selected = self.popover.get_selected()
                if selected:
                    self._commit_candidate(selected, trailing_char="\n")
                    return True

            # Number keys 1-9 and 0: select corresponding candidate directly
            NUMBER_KEYS = {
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
            if keyval in NUMBER_KEYS:
                cand = self.popover.get_candidate_by_number(NUMBER_KEYS[keyval])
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
