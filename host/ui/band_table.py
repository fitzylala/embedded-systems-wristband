"""The Wristbands panel: one table row per wristband that has reported."""
import tkinter as tk
from tkinter import ttk

from ui.card import Card
from ui.theme import CARD, DIM, STALE, STATE_COLOURS


class BandTable(Card):
    """
    Shows the latest report from each wristband. Display only: there is nothing
    to click, and the owner decides when a row counts as stale.

    empty_font  font for the message shown until the first report
    """

    def __init__(self, parent, *, empty_font):
        super().__init__(parent, "Wristbands")
        cols = (("dev", "Device", 130), ("rssi", "RSSI (dBm)", 90), ("state", "State", 90),
                ("offset", "Clock offset", 110), ("missed", "Missed frames", 110),
                ("seen", "Last report", 100))
        self._table = ttk.Treeview(self.body, columns=[c[0] for c in cols], show="headings",
                                   height=5, selectmode="none")
        for key, title, width in cols:
            self._table.heading(key, text=title)
            self._table.column(key, width=width, anchor="center")
        for state, colour in STATE_COLOURS.items():
            self._table.tag_configure(state, foreground=colour)
        self._table.tag_configure("stale", foreground=STALE)
        self._table.pack(fill="both", expand=True)
        # Shown over the empty table until the first wristband report arrives.
        self._empty = tk.Label(self.body, bg=CARD, fg=DIM, justify="center", font=empty_font,
                               text="No wristband reports yet\nThey appear when the "
                                    "conductor forwards wristband status replies")
        self._empty.place(in_=self._table, relx=0.5, rely=0.6, anchor="center")

    def devices(self):
        """The device IDs in the table, in row order."""
        return self._table.get_children()

    def show_report(self, dev, state, rssi, offset_us, missed):
        """Add or update a wristband's row, coloured by state, with its age back at 0."""
        self._empty.place_forget()
        values = (dev, rssi, state, "–" if offset_us is None else f"{offset_us} µs", missed,
                  "0.0 s")
        if self._table.exists(dev):
            self._table.item(dev, values=values, tags=(state,))
        else:
            self._table.insert("", "end", iid=dev, values=values, tags=(state,))

    def set_age(self, dev, seconds):
        """Set how long ago a wristband last reported."""
        self._table.set(dev, "seen", f"{seconds:.1f} s")

    def set_stale(self, dev):
        """Grey out a row until its next show_report()."""
        self._table.item(dev, tags=("stale",))

    def set_all_stale(self):
        """Grey out every row."""
        for dev in self.devices():
            self.set_stale(dev)
