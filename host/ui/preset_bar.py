"""The sidebar of one-click demo presets."""
from tkinter import ttk

from config import PRESETS
from ui.card import Card


class PresetBar(Card):
    """
    One button per preset in config.py.

    on_preset  called with (rows, loop) from the preset that was clicked
    """

    def __init__(self, parent, *, on_preset):
        super().__init__(parent, "DEMO PRESETS")
        self._buttons = []
        for name, loop, rows in PRESETS:
            b = ttk.Button(self.body, text=name,
                           command=lambda r=rows, l=loop: on_preset(r, l))
            b.pack(fill="x", pady=2)
            self._buttons.append(b)

    def set_enabled(self, enabled):
        for b in self._buttons:
            b.state(["!disabled" if enabled else "disabled"])
