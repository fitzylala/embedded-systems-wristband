"""The Show panel: Start, Stop and the conductor's latest status."""
import tkinter as tk
from tkinter import ttk

from ui.card import Card


class ShowPanel(Card):
    """
    Shows the conductor's status and reports button clicks. It knows nothing
    about the serial link: the owner passes in callbacks and calls the methods.

    on_start  called when Start is clicked
    on_stop   called when Stop is clicked
    """

    def __init__(self, parent, *, on_start, on_stop):
        super().__init__(parent, "Show")
        buttons = ttk.Frame(self.body, style="Card.TFrame")
        buttons.pack(anchor="w", pady=(0, 8))
        self._buttons = []
        for text, cmd in (("Start", on_start), ("Stop", on_stop)):
            b = ttk.Button(buttons, text=text, command=cmd, width=8)
            b.pack(side="left", padx=(0, 6))
            self._buttons.append(b)

        # Values from the conductor's {"type":"status"} lines.
        self._values = {k: tk.StringVar(master=self, value="–") for k in
                        ("show", "host", "beacons_sent", "cues_sent")}
        self._value_labels = []
        grid = ttk.Frame(self.body, style="Card.TFrame")
        grid.pack(anchor="w")
        names = (("show", "Show"), ("host", "Sees host"), ("beacons_sent", "Beacons sent"),
                 ("cues_sent", "Cues sent"))
        for row, (key, name) in enumerate(names):
            ttk.Label(grid, text=name, style="Dim.TLabel").grid(row=row, column=0, sticky="w")
            v = ttk.Label(grid, textvariable=self._values[key], style="Card.TLabel")
            v.grid(row=row, column=1, sticky="w", padx=(12, 0))
            self._value_labels.append(v)
        # Explains the "–" values: waiting, silent, or last known.
        self._hint = ttk.Label(self.body, style="Dim.TLabel", justify="left")
        self._hint.pack(anchor="w", pady=(8, 0))

    def set_enabled(self, enabled):
        """Enable or disable Start and Stop."""
        for b in self._buttons:
            b.state(["!disabled" if enabled else "disabled"])

    def set_status(self, status):
        """Show a status message (a dict) from the conductor; missing fields show "–"."""
        for key, var in self._values.items():
            value = status.get(key, "–")
            if key == "host":
                value = {True: "yes", False: "no"}.get(value, "–")
            var.set(str(value))
        for lbl in self._value_labels:
            lbl.configure(style="Card.TLabel")

    def set_stale(self):
        """Grey out the values until the next set_status()."""
        for lbl in self._value_labels:
            lbl.configure(style="Stale.TLabel")

    def set_hint(self, text):
        """Set the note under the values; "" for none."""
        if self._hint.cget("text") != text:
            self._hint.config(text=text)
