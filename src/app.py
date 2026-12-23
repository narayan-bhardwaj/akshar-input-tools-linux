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
Akshar Input Tools Linux Application Entry Point (v1.0).
"""

import sys
from pathlib import Path
import gi

gi.require_version('Gtk', '4.0')
gi.require_version('Gdk', '4.0')
from gi.repository import Gtk, Gdk, Gio

try:
    gi.require_version('Adw', '1')
    from gi.repository import Adw
    Adw.init()
except Exception:
    pass

if __package__ is None or __package__ == "":
    REPO_ROOT = Path(__file__).resolve().parent.parent
    if str(REPO_ROOT) not in sys.path:
        sys.path.insert(0, str(REPO_ROOT))
    from src.window import MainWindow
else:
    from .window import MainWindow

PROJECT_ROOT = Path(__file__).resolve().parent.parent
STYLE_PATH = PROJECT_ROOT / "assets" / "style.css"

# Hardcoded concentric corner radii (outer 4px - 2px border = 2px inner selection).
# Loaded at PRIORITY_USER + 1 so system-level ~/.config/gtk-4.0/gtk.css (e.g. 14px row/button)
# cannot bloat the floating word suggestion box or emoji bar corners.
FALLBACK_ACCENT_CSS = b"""
@define-color accent_bg_color #3584e4;
@define-color accent_fg_color #ffffff;
"""

HARDCODED_SUGGESTION_RADIUS_CSS = b"""
.suggestion-box-overlay,
.suggestion-popover,
.suggestion-box-overlay.emoji-mode,
.suggestion-popover.emoji-mode {
    border-radius: 4px;
}

button.emoji-btn,
button.emoji-btn:hover,
button.emoji-btn:active,
button.emoji-btn:focus,
button.emoji-btn:focus-visible,
button.emoji-btn.emoji-selected,
button.emoji-btn.emoji-selected:hover,
button.emoji-btn.emoji-selected:active,
button.emoji-btn.emoji-selected:focus,
button.emoji-btn.emoji-selected:focus-visible,
list.suggestion-list > row.suggestion-row,
list.suggestion-list > row.suggestion-row:hover,
list.suggestion-list > row.suggestion-row:active,
list.suggestion-list > row.suggestion-row:focus,
list.suggestion-list > row.suggestion-row:focus-visible,
list.suggestion-list > row.suggestion-row.selected-row,
list.suggestion-list > row.suggestion-row:selected,
list.suggestion-list > row.suggestion-row:selected:hover,
.suggestion-row,
.suggestion-row.selected-row {
    border-radius: 2px;
}
"""


class AksharApplication(Gtk.Application):
    def __init__(self):
        app_flags = getattr(Gio.ApplicationFlags, "DEFAULT_FLAGS", Gio.ApplicationFlags.FLAGS_NONE)
        super().__init__(
            application_id="org.narayan.akshar_input_tools",
            flags=app_flags
        )
        self.window = None

    def do_startup(self):
        Gtk.Application.do_startup(self)
        Gtk.Window.set_default_icon_name("akshar-input-tools")
        self._load_styles()

    def _load_styles(self):
        """Load custom CSS styling for suggestion box and modern controls."""
        disp = Gdk.Display.get_default()
        if not disp:
            return
        try:
            fallback_provider = Gtk.CssProvider()
            fallback_provider.load_from_data(FALLBACK_ACCENT_CSS)
            Gtk.StyleContext.add_provider_for_display(
                disp,
                fallback_provider,
                Gtk.STYLE_PROVIDER_PRIORITY_FALLBACK
            )
        except Exception:
            pass
        if STYLE_PATH.exists():
            try:
                css_provider = Gtk.CssProvider()
                css_provider.load_from_path(str(STYLE_PATH))
                Gtk.StyleContext.add_provider_for_display(
                    disp,
                    css_provider,
                    Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
                )
            except Exception as e:
                print(f"Warning: Failed to load styles: {e}", file=sys.stderr)
        try:
            radius_provider = Gtk.CssProvider()
            radius_provider.load_from_data(HARDCODED_SUGGESTION_RADIUS_CSS)
            Gtk.StyleContext.add_provider_for_display(
                disp,
                radius_provider,
                Gtk.STYLE_PROVIDER_PRIORITY_USER + 1
            )
        except Exception as e:
            print(f"Warning: Failed to load suggestion radius override: {e}", file=sys.stderr)

    def do_activate(self):
        """Activate main application window."""
        Gtk.Application.do_activate(self)
        if not self.window:
            self.window = MainWindow(self)
        self.window.present()


def main():
    app = AksharApplication()
    return app.run(sys.argv)


if __name__ == "__main__":
    sys.exit(main())
