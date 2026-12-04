"""
Suggestion Box component for Akshar Input Tools Linux.
Renders an in-window overlay floating list with keyboard navigation.
Supports instant local Barahkhadi suggestions, local SQLite cached suggestions (with Cache icon),
and asynchronous Google API suggestions displayed under a distinct 'Google API' heading with Google icon.
"""

from pathlib import Path
from typing import List, Optional, Callable
import gi
gi.require_version('Gtk', '4.0')
from gi.repository import Gtk, Gdk, Pango

ASSETS_DIR = Path(__file__).resolve().parent.parent / "assets"
SOURCE_SVGS = {
    "recent": ASSETS_DIR / "recents.svg",
    "dict": ASSETS_DIR / "dictionary.svg",
    "rule": ASSETS_DIR / "rule.svg",
    "google": ASSETS_DIR / "api.svg",
}
SOURCE_LABELS = {
    "recent": "Recent",
    "dict": "Dict",
    "rule": "Rule",
    "google": "API",
}


class SuggestionBox(Gtk.Box):
    def __init__(self, on_select_callback: Callable[[str], None]):
        super().__init__(orientation=Gtk.Orientation.VERTICAL)
        self.on_select_callback = on_select_callback

        self.candidates: List[str] = []
        self.cache_candidates: List[str] = []
        self.dict_candidates: List[str] = []
        self.rule_candidates: List[str] = []
        self.google_candidates: List[str] = []
        self.selected_index: int = 0
        self.rows: List[Gtk.ListBoxRow] = []

        # Configure widget behavior
        self.set_can_focus(False)
        self.set_halign(Gtk.Align.START)
        self.set_valign(Gtk.Align.START)
        self.add_css_class("suggestion-popover")
        self.add_css_class("suggestion-box-overlay")
        self.set_visible(False)

        # Container list
        self.list_box = Gtk.ListBox()
        self.list_box.set_selection_mode(Gtk.SelectionMode.SINGLE)
        self.list_box.add_css_class("suggestion-list")
        self.list_box.connect("row-activated", self._on_row_activated)

        self.append(self.list_box)

    def set_suggestions(
        self,
        cache_candidates: Optional[List[str]] = None,
        dict_candidates: Optional[List[str]] = None,
        rule_candidates: Optional[List[str]] = None,
        google_candidates: Optional[List[str]] = None,
    ):
        """Rebuild suggestions list with SQLite Cache (Recents), Trie Dictionary, Rules, and Google API candidates."""
        self.cache_candidates = []
        self.dict_candidates = []
        self.rule_candidates = []
        self.google_candidates = []
        self.candidates = []
        self.rows = []
        self.selected_index = 0

        # Clear existing children in ListBox
        while True:
            row = self.list_box.get_first_child()
            if row is None:
                break
            self.list_box.remove(row)

        if not cache_candidates and not dict_candidates and not rule_candidates and not google_candidates:
            self.hide_suggestions()
            return

        current_idx = 1
        current_idx = self._append_source_candidates(cache_candidates, "recent", self.cache_candidates, current_idx)
        current_idx = self._append_source_candidates(dict_candidates, "dict", self.dict_candidates, current_idx)
        current_idx = self._append_source_candidates(rule_candidates, "rule", self.rule_candidates, current_idx)
        current_idx = self._append_source_candidates(google_candidates, "google", self.google_candidates, current_idx)

        if not self.candidates:
            self.hide_suggestions()
            return

        self._update_selection()

    def _append_source_candidates(
        self,
        items: Optional[List[str]],
        source: str,
        bucket: List[str],
        start_idx: int,
    ) -> int:
        """Append non-duplicate Indic candidates for a given source tier."""
        if not items:
            return start_idx

        current_idx = start_idx
        for text in items:
            if not text or (text.isascii() and not text.isdigit()):
                continue
            if text not in self.candidates:
                row = self._create_candidate_row(current_idx, text, source=source)
                self.list_box.append(row)
                self.rows.append(row)
                self.candidates.append(text)
                bucket.append(text)
                current_idx += 1
        return current_idx

    def update_google_suggestions(self, google_candidates: List[str]):
        """Dynamically add or update Google API suggestions when response arrives."""
        if not google_candidates:
            return

        prev_len = len(self.candidates)
        self._append_source_candidates(google_candidates, "google", self.google_candidates, prev_len + 1)
        if len(self.candidates) > prev_len:
            self._update_selection()

    def _create_candidate_row(self, idx: int, text: str, source: str = "rule") -> Gtk.ListBoxRow:
        row = Gtk.ListBoxRow()
        row.set_selectable(True)
        row.set_activatable(True)
        row.add_css_class("suggestion-row")

        box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=10)
        box.set_margin_start(10)
        box.set_margin_end(10)
        box.set_margin_top(4)
        box.set_margin_bottom(4)

        # Number badge (1., 2., ... 9., 0. matching Fcitx 5 format)
        badge_label = Gtk.Label(label=f"{idx}." if idx <= 9 else ("0." if idx == 10 else f"{idx}."))
        badge_label.add_css_class("suggestion-badge")
        badge_label.set_xalign(0.5)
        badge_label.set_width_chars(3)

        # Candidate text
        text_label = Gtk.Label(label=text)
        text_label.add_css_class("suggestion-text")
        text_label.set_xalign(0.0)
        text_label.set_hexpand(True)

        box.append(badge_label)
        box.append(text_label)

        # Right-aligned Source Indicator Badge with user's custom SVG glyphs
        badge_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=5)
        badge_box.set_halign(Gtk.Align.END)
        badge_box.set_valign(Gtk.Align.CENTER)
        badge_box.add_css_class("source-badge")
        badge_box.add_css_class(f"source-badge-{source}")

        svg_path = SOURCE_SVGS.get(source)
        if svg_path and svg_path.exists():
            icon_img = Gtk.Image.new_from_file(str(svg_path))
            icon_img.set_pixel_size(16)
            icon_img.set_valign(Gtk.Align.CENTER)
            badge_box.append(icon_img)

        source_text = SOURCE_LABELS.get(source, "Rule")
        source_label = Gtk.Label(label=source_text)
        source_label.add_css_class("source-label")
        source_label.set_valign(Gtk.Align.CENTER)
        badge_box.append(source_label)

        box.append(badge_box)

        row.set_child(box)
        return row

    def _update_selection(self):
        """Update row visual highlighting based on self.selected_index."""
        if not self.rows:
            return

        if self.selected_index >= len(self.rows):
            self.selected_index = max(0, len(self.rows) - 1)

        for idx, row in enumerate(self.rows):
            if idx == self.selected_index:
                row.add_css_class("selected-row")
                self.list_box.select_row(row)
            else:
                row.remove_css_class("selected-row")

    def select_next(self):
        """Move active selection to the next candidate (down)."""
        if not self.candidates:
            return
        self.selected_index = (self.selected_index + 1) % len(self.candidates)
        self._update_selection()

    def select_prev(self):
        """Move active selection to the previous candidate (up)."""
        if not self.candidates:
            return
        self.selected_index = (self.selected_index - 1 + len(self.candidates)) % len(self.candidates)
        self._update_selection()

    def get_selected(self) -> Optional[str]:
        """Return the text of the currently selected candidate."""
        if 0 <= self.selected_index < len(self.candidates):
            return self.candidates[self.selected_index]
        return None

    def get_candidate_by_number(self, num: int) -> Optional[str]:
        """Return candidate by 1-based index (e.g. key '1' -> index 0)."""
        idx = num - 1
        if 0 <= idx < len(self.candidates):
            return self.candidates[idx]
        return None

    def _on_row_activated(self, list_box, row):
        """Handler when a row is clicked with mouse or activated."""
        try:
            idx = self.rows.index(row)
            if 0 <= idx < len(self.candidates):
                self.selected_index = idx
                chosen = self.candidates[idx]
                self.hide_suggestions()
                self.on_select_callback(chosen)
        except ValueError:
            # Clicked a header row or non-candidate row
            pass

    def show_at(self, x: int, y: int, max_w: int = 0, max_h: int = 0):
        """Position and display overlay directly inside the window buffer."""
        pos_x = max(10, x)
        pos_y = max(10, y + 4)

        # Smart collision: if box would clip past bottom of window, flip above cursor
        total_items = len(self.candidates)
        estimated_h = min(total_items, 10) * 36 + 24
        if max_h > 0 and (pos_y + estimated_h) > max_h:
            pos_y = max(10, y - estimated_h - 10)

        # Smart collision: clamp right edge
        if max_w > 0 and (pos_x + 210) > max_w:
            pos_x = max(10, max_w - 220)

        self.set_margin_start(int(pos_x))
        self.set_margin_top(int(pos_y))
        self.set_visible(True)

    def hide_suggestions(self):
        """Close overlay and clear list."""
        self.set_visible(False)
        self.candidates.clear()
        self.cache_candidates.clear()
        self.dict_candidates.clear()
        self.rule_candidates.clear()
        self.google_candidates.clear()
        self.rows.clear()
        self.selected_index = 0
