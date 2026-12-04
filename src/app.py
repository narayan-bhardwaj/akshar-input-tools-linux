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
ICON_PATH = PROJECT_ROOT / "assets" / "icon.svg"


class AksharApplication(Gtk.Application):
    def __init__(self):
        super().__init__(
            application_id="org.narayan.akshar_input_tools",
            flags=Gio.ApplicationFlags.FLAGS_NONE
        )
        self.window = None

    def do_startup(self):
        Gtk.Application.do_startup(self)
        self._load_styles()

    def _load_styles(self):
        """Load custom CSS styling for suggestion box and modern controls."""
        if STYLE_PATH.exists():
            try:
                css_provider = Gtk.CssProvider()
                css_provider.load_from_path(str(STYLE_PATH))
                disp = Gdk.Display.get_default()
                if disp:
                    Gtk.StyleContext.add_provider_for_display(
                        disp,
                        css_provider,
                        Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
                    )
            except Exception as e:
                print(f"Warning: Failed to load styles: {e}", file=sys.stderr)

    def do_activate(self):
        """Activate main application window."""
        Gtk.Application.do_activate(self)
        if not self.window:
            self.window = MainWindow(self)
        self.window.present()


# Alias for backwards compatibility
GoogleInputToolsApp = AksharApplication


def main():
    app = AksharApplication()
    return app.run(sys.argv)


if __name__ == "__main__":
    sys.exit(main())
