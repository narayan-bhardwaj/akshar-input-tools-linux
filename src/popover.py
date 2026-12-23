"""
Floating GTK 4 overlay widget rendering either:
  1. The vertical word suggestion box (with source badges, optional '+N' consensus
     count, and hidden numeric ranking scores), or
  2. The compact horizontal post-space emoji bar positioned strictly right of the
     cursor line (dropping below, or flipping above if the viewport bottom clips).
"""

from pathlib import Path
from typing import Callable, Dict, List, Optional
import gi
gi.require_version('Gtk', '4.0')
gi.require_version('Gdk', '4.0')
from gi.repository import Gtk, Gdk

from .engine import is_disallowed_ascii_candidate

ASSETS_DIR = Path(__file__).resolve().parent.parent / "assets"
SOURCE_SVGS = {
    "recent": ASSETS_DIR / "recents.svg",
    "dict": ASSETS_DIR / "dictionary.svg",
    "rule": ASSETS_DIR / "rule.svg",
    "google": ASSETS_DIR / "api.svg",
    "ai": ASSETS_DIR / "ai.svg",
}
SOURCE_LABELS = {
    "recent": "Recent",
    "dict": "Dict",
    "rule": "Rule",
    "google": "API",
    "ai": "AI",
}


class SuggestionBox(Gtk.Box):
    def __init__(self, on_select_callback: Callable[[str], None]):
        super().__init__(orientation=Gtk.Orientation.VERTICAL)
        self.on_select_callback = on_select_callback

        self.current_word: str = ""
        self.candidates: List[str] = []
        self.selected_index: int = 0
        self.max_candidates: int = 10
        self.rows: List[Gtk.ListBoxRow] = []
        self._source_textures: Dict[str, Optional[Gdk.Texture]] = {}

        # Configure widget behavior
        self.set_can_focus(False)
        self.set_halign(Gtk.Align.START)
        self.set_valign(Gtk.Align.START)
        self.add_css_class("suggestion-popover")
        self.add_css_class("suggestion-box-overlay")
        self.set_visible(False)

        # Container list inside bounded ScrolledWindow so up to 10 candidates scroll cleanly
        self.list_box = Gtk.ListBox()
        self.list_box.set_selection_mode(Gtk.SelectionMode.SINGLE)
        self.list_box.add_css_class("suggestion-list")
        self.list_box.connect("row-activated", self._on_row_activated)

        self.scrolled_window = Gtk.ScrolledWindow()
        self.scrolled_window.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.scrolled_window.set_propagate_natural_height(True)
        self.scrolled_window.set_max_content_height(360)
        self.scrolled_window.set_can_focus(False)
        self.scrolled_window.set_child(self.list_box)

        # Compact horizontal emoji bar (Option B: post-space, no digit labels)
        self.emoji_mode: bool = False
        self.emoji_candidates: List[str] = []
        self.emoji_buttons: List[Gtk.Button] = []
        self.emoji_selected_index: int = 0
        self.on_emoji_select_callback: Optional[Callable[[str], None]] = None
        self.emoji_bar = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=3)
        self.emoji_bar.add_css_class("emoji-bar")
        self.emoji_bar.set_margin_start(0)
        self.emoji_bar.set_margin_end(0)
        self.emoji_bar.set_margin_top(0)
        self.emoji_bar.set_margin_bottom(0)
        self.emoji_bar.set_valign(Gtk.Align.CENTER)
        self.emoji_bar.set_visible(False)

        self.append(self.scrolled_window)
        self.append(self.emoji_bar)

    def _get_source_texture(self, source: str) -> Optional[Gdk.Texture]:
        if source not in self._source_textures:
            svg_path = SOURCE_SVGS.get(source)
            texture = None
            if svg_path and svg_path.exists():
                try:
                    texture = Gdk.Texture.new_from_filename(str(svg_path))
                except Exception:
                    texture = None
            self._source_textures[source] = texture
        return self._source_textures[source]

    def _clear_list_rows(self):
        while True:
            row = self.list_box.get_first_child()
            if row is None:
                break
            self.list_box.remove(row)

    def set_ranked_suggestions(
        self,
        ranked_items: List[dict],
        max_candidates: int = 10,
        input_word: str = "",
        selected_text: Optional[str] = None,
    ):
        """Render pre-ranked weighted multi-pillar items (score kept internal; shows e.g. 'Dict +2')."""
        self.current_word = input_word
        self.candidates = []
        self.rows = []
        self.selected_index = 0
        self.max_candidates = max(0, min(10, int(max_candidates)))

        self._clear_list_rows()
        self._clear_emoji_bar()
        self.emoji_mode = False
        self.remove_css_class("emoji-mode")
        self.emoji_bar.set_visible(False)
        self.scrolled_window.set_visible(True)

        if self.max_candidates <= 0 or not ranked_items:
            self.hide_suggestions()
            return

        current_idx = 1
        for item in ranked_items:
            if len(self.candidates) >= self.max_candidates:
                break
            text = str(item.get("text", ""))
            if not text or is_disallowed_ascii_candidate(text, self.current_word) or text in self.candidates:
                continue
            source = str(item.get("source", "rule"))
            agree_count = max(1, int(item.get("agree_count", 1)))
            row = self._create_candidate_row(current_idx, text, source=source, agree_count=agree_count)
            self.list_box.append(row)
            self.rows.append(row)
            self.candidates.append(text)
            current_idx += 1

        if not self.candidates:
            self.hide_suggestions()
            return

        if selected_text and selected_text in self.candidates:
            self.selected_index = self.candidates.index(selected_text)
        self._update_selection()

    def _create_candidate_row(self, idx: int, text: str, source: str = "rule", agree_count: int = 1) -> Gtk.ListBoxRow:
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
        badge_label = Gtk.Label(label="0." if idx == 10 else f"{idx}.")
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

        # Right-aligned Source Indicator Badge with cached SVG texture
        badge_box = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=5)
        badge_box.set_halign(Gtk.Align.END)
        badge_box.set_valign(Gtk.Align.CENTER)
        badge_box.add_css_class("source-badge")
        badge_box.add_css_class(f"source-badge-{source}")

        texture = self._get_source_texture(source)
        if texture is not None:
            icon_img = Gtk.Image.new_from_paintable(texture)
            icon_img.set_pixel_size(16)
            icon_img.set_valign(Gtk.Align.CENTER)
            badge_box.append(icon_img)

        source_text = SOURCE_LABELS.get(source, "Rule")
        if agree_count > 1:
            source_text = f"{source_text} +{agree_count - 1}"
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
                try:
                    vadj = self.scrolled_window.get_vadjustment()
                    ok, bounds = row.compute_bounds(self.list_box)
                    if vadj and ok and bounds.get_height() > 0:
                        row_y = bounds.get_y()
                        row_h = bounds.get_height()
                        top = vadj.get_value()
                        page = vadj.get_page_size()
                        if row_y < top:
                            vadj.set_value(row_y)
                        elif row_y + row_h > top + page:
                            vadj.set_value(row_y + row_h - page)
                except Exception:
                    pass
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
            pass

    def show_at(self, x: int, y: int, max_w: int = 0, max_h: int = 0, line_height: int = 0, cursor_w: int = 0):
        """Position overlay: below cursor for word lists, or inline right of cursor for emoji bar."""
        cap_h = max(140, min(360, max_h - 48)) if max_h > 0 else 360
        self.scrolled_window.set_max_content_height(cap_h)

        if self.emoji_mode:
            lh = line_height if line_height > 0 else 24
            cursor_top = y - lh
            self.set_visible(True)
            measured_w = 0
            measured_h = 0
            try:
                _min_w, nat_w, _mb, _nb = self.measure(Gtk.Orientation.HORIZONTAL, -1)
                _min_h, nat_h, _mb2, _nb2 = self.measure(Gtk.Orientation.VERTICAL, -1)
                measured_w = nat_w
                measured_h = nat_h
            except Exception:
                pass
            estimated_w = measured_w if measured_w > 0 else max(48, len(self.emoji_candidates) * 44 + 14)
            estimated_h = measured_h if measured_h > 0 else max(38, lh)

            pos_x = max(8, x + max(0, cursor_w) + 6)
            pos_y = max(4, round(cursor_top + (lh - estimated_h) / 2))

            # Strictly right of cursor; if no horizontal space remains, drop below (or flip above if bottom clips).
            if max_w > 0 and (pos_x + estimated_w) > (max_w - 8):
                pos_y = y + 4
                pos_x = max(8, min(x, max_w - estimated_w - 8))
            if max_h > 0 and (pos_y + estimated_h) > (max_h - 4):
                above_y = cursor_top - estimated_h - 4
                if above_y >= 4:
                    pos_y = above_y
                else:
                    pos_y = max(4, max_h - estimated_h - 4)
        else:
            pos_x = max(10, x)
            pos_y = max(10, y + 4)
            self.set_visible(True)
            total_items = len(self.candidates)
            measured_w = 0
            try:
                _min_w, nat_w, _mb, _nb = self.measure(Gtk.Orientation.HORIZONTAL, -1)
                measured_w = nat_w
            except Exception:
                pass
            estimated_h = min(total_items * 36 + 24, cap_h + 24)
            estimated_w = measured_w if measured_w > 0 else 230
            if max_h > 0 and (pos_y + estimated_h) > max_h:
                pos_y = max(10, y - estimated_h - 10)
            if max_w > 0 and (pos_x + estimated_w) > max_w:
                pos_x = max(10, max_w - estimated_w - 10)

        self.set_margin_start(int(pos_x))
        self.set_margin_top(int(pos_y))
        self.set_visible(True)

    def _clear_emoji_bar(self):
        while True:
            child = self.emoji_bar.get_first_child()
            if child is None:
                break
            self.emoji_bar.remove(child)
        self.emoji_buttons.clear()

    def is_emoji_mode(self) -> bool:
        return self.emoji_mode and self.get_visible() and bool(self.emoji_candidates)

    def set_emoji_suggestions(
        self,
        emojis: List[str],
        on_select: Optional[Callable[[str], None]] = None,
        max_emojis: int = 6,
    ):
        """Show compact horizontal post-space emoji bar aligned inline right of the cursor."""
        self.hide_suggestions()
        cap = max(0, min(10, int(max_emojis)))
        if cap <= 0 or not emojis:
            return
        dedup_emojis: List[str] = []
        seen_bases: Dict[str, int] = {}
        for em in emojis:
            if not em:
                continue
            base = em.replace("\ufe0f", "").replace("\ufe0e", "")
            if base not in seen_bases:
                seen_bases[base] = len(dedup_emojis)
                dedup_emojis.append(em)
            elif "\ufe0f" in em and "\ufe0f" not in dedup_emojis[seen_bases[base]]:
                dedup_emojis[seen_bases[base]] = em
            if len(dedup_emojis) >= cap:
                break
        self.emoji_candidates = dedup_emojis
        if not self.emoji_candidates:
            return
        self.emoji_mode = True
        self.emoji_selected_index = 0
        self.on_emoji_select_callback = on_select
        self.add_css_class("emoji-mode")
        self.scrolled_window.set_visible(False)
        self.emoji_bar.set_visible(True)
        for em in self.emoji_candidates:
            btn = Gtk.Button(label=em)
            btn.add_css_class("emoji-btn")
            btn.set_valign(Gtk.Align.CENTER)
            btn.set_can_focus(False)
            btn.connect("clicked", lambda _b, val=em: self._activate_emoji(val))
            self.emoji_bar.append(btn)
            self.emoji_buttons.append(btn)
        self._update_emoji_selection()

    def _update_emoji_selection(self):
        for idx, btn in enumerate(self.emoji_buttons):
            if idx == self.emoji_selected_index:
                btn.add_css_class("emoji-selected")
            else:
                btn.remove_css_class("emoji-selected")

    def move_emoji_selection(self, delta: int):
        if not self.emoji_candidates:
            return
        self.emoji_selected_index = (self.emoji_selected_index + delta) % len(self.emoji_candidates)
        self._update_emoji_selection()

    def get_selected_emoji(self) -> Optional[str]:
        if 0 <= self.emoji_selected_index < len(self.emoji_candidates):
            return self.emoji_candidates[self.emoji_selected_index]
        return None

    def _activate_emoji(self, emoji: str):
        cb = self.on_emoji_select_callback
        self.hide_suggestions()
        if cb:
            cb(emoji)

    def hide_suggestions(self):
        """Close overlay and clear list."""
        self.set_visible(False)
        self._clear_list_rows()
        self._clear_emoji_bar()
        self.emoji_mode = False
        self.remove_css_class("emoji-mode")
        self.emoji_candidates.clear()
        self.emoji_selected_index = 0
        self.emoji_bar.set_visible(False)
        self.scrolled_window.set_visible(True)
        self.current_word = ""
        self.candidates.clear()
        self.rows.clear()
        self.selected_index = 0
