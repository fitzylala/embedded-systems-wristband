"""The dark panel with a heading that every section of the window uses."""
from tkinter import ttk


class Card(ttk.Frame):
    """A dark panel with a heading. Put contents in `body`."""

    def __init__(self, parent, title):
        super().__init__(parent, style="Card.TFrame", padding=(12, 8))
        ttk.Label(self, text=title, style="Title.TLabel").pack(anchor="w", pady=(0, 6))
        self.body = ttk.Frame(self, style="Card.TFrame")
        self.body.pack(fill="both", expand=True)
