"""The Cue panel: a list of cue rows, Send / Stop / Loop, and transmit power."""
import tkinter as tk
from tkinter import colorchooser, ttk

from config import DURATION_RANGE, LEAD_RANGE, TX_POWER_RANGE, U16_RANGE
from ui.card import Card


class CuePanel(Card):
    """
    Collects cue rows and plays them in order, one cue at a time: the next is
    reported when the current one's duration is over. It knows nothing about the
    serial link: the owner passes in callbacks.

    on_send_cue      called with (name, cue) when a cue is due; cue is a dict of
                     the arguments for ConductorLink.cue()
    on_set_tx_power  called with the power in dBm when Set is clicked
    on_invalid       called with a message when an input is wrong and nothing is sent
    """

    def __init__(self, parent, *, on_send_cue, on_set_tx_power, on_invalid):
        super().__init__(parent, "Cues")
        self._on_send_cue = on_send_cue
        self._on_set_tx_power = on_set_tx_power
        self._on_invalid = on_invalid
        self._digits = (self.register(lambda s: s == "" or s.isdigit()), "%P")
        self._rows = []
        self._timer = None   # the pending `after` for the next cue, while playing
        self._cues = []      # what Send read from the rows
        self._enabled = True

        self._row_box = ttk.Frame(self.body, style="Card.TFrame")
        self._row_box.pack(fill="x")

        # Add, lead, loop, stop, send
        bar = ttk.Frame(self.body, style="Card.TFrame")
        bar.pack(fill="x", pady=(6, 0))
        add = ttk.Button(bar, text="+ Add cue", command=self._add_row)
        add.pack(side="left", padx=(0, 14))
        self._lead_var, lead = self._number(bar, "Lead", "500", "ms")
        send = ttk.Button(bar, text="Send", command=self._play)
        send.pack(side="right")
        stop = ttk.Button(bar, text="Stop", command=self._stop)
        stop.pack(side="right", padx=6)
        self._loop_var = tk.BooleanVar(master=self, value=False)
        loop = ttk.Checkbutton(bar, text="Loop", variable=self._loop_var,
                               style="Card.TCheckbutton")
        loop.pack(side="right")

        # Transmit power
        power = ttk.Frame(self.body, style="Card.TFrame")
        power.pack(fill="x", pady=(8, 0))
        self._tx_var, tx = self._number(
            power, "TX power", "8", f"dBm ({TX_POWER_RANGE[0]}-{TX_POWER_RANGE[1]})")
        tx_set = ttk.Button(power, text="Set", command=self._set_tx_power)
        tx_set.pack(side="left")

        self._controls = [add, lead, send, stop, loop, tx, tx_set]
        self._add_row()

    def set_enabled(self, enabled):
        """Enable or disable every input and button. Disabling also ends playing."""
        self._enabled = enabled
        if not enabled:
            self._cancel()
        for w in self._controls + [w for row in self._rows for w in row.controls]:
            _enable(w, enabled)

    def load(self, rows, loop):
        """Replace the rows with a preset's (rgb, duration, ripple) rows and send it."""
        for row in self._rows:
            row.frame.destroy()
        self._rows = []
        for values in rows:
            self._add_row(*values)
        self._loop_var.set(loop)
        self._play()

    def _number(self, parent, label, value, unit):
        """A labelled entry that only takes digits. Returns (variable, entry)."""
        ttk.Label(parent, text=label, style="Card.TLabel").pack(side="left")
        var = tk.StringVar(master=self, value=value)
        entry = ttk.Entry(parent, textvariable=var, width=6, validate="key",
                          validatecommand=self._digits)
        entry.pack(side="left", padx=4)
        ttk.Label(parent, text=unit, style="Dim.TLabel").pack(side="left", padx=(0, 10))
        return var, entry

    # -- rows
    def _add_row(self, rgb=(0, 0, 255), duration_ms=1000, ripple_ms=0):
        row = _Row()
        row.rgb = rgb
        row.frame = ttk.Frame(self._row_box, style="Card.TFrame")
        row.frame.pack(fill="x", pady=2)
        swatch = tk.Button(row.frame, width=3, bg=_hex(row.rgb), activebackground=_hex(row.rgb),
                           relief="flat", command=lambda: self._pick_colour(row, swatch))
        swatch.pack(side="left", padx=(0, 10))
        row.duration, duration = self._number(row.frame, "Duration", str(duration_ms), "ms")
        row.ripple, ripple = self._number(row.frame, "Ripple", str(ripple_ms), "ms")
        remove = ttk.Button(row.frame, text="✕", width=3, command=lambda: self._remove_row(row))
        remove.pack(side="left")
        row.controls = [swatch, duration, ripple, remove]
        for w in row.controls:
            _enable(w, self._enabled)
        self._rows.append(row)

    def _remove_row(self, row):
        if len(self._rows) > 1:   # always keep one
            self._rows.remove(row)
            row.frame.destroy()

    def _pick_colour(self, row, swatch):
        rgb, _ = colorchooser.askcolor(color=_hex(row.rgb), title="Cue colour",
                                       parent=self.winfo_toplevel())
        if rgb:
            row.rgb = tuple(int(c) for c in rgb)
            swatch.config(bg=_hex(row.rgb), activebackground=_hex(row.rgb))

    # -- playing
    def _play(self):
        """Send button: check every row, then start from the first."""
        try:
            lead = _read_int(self._lead_var, "lead", LEAD_RANGE)
            cues = [dict(rgb=row.rgb, delay_ms=lead,
                         duration_ms=_read_int(row.duration, f"cue {n} duration", DURATION_RANGE),
                         ripple_delay_ms=_read_int(row.ripple, f"cue {n} ripple", U16_RANGE))
                    for n, row in enumerate(self._rows, 1)]
        except ValueError as e:
            self._on_invalid(f"Cue not sent: {e}")
            return
        self._cancel()
        self._cues = cues
        self._send_next(0)

    def _send_next(self, i):
        self._timer = None
        self._on_send_cue(str(i + 1), self._cues[i])
        wait = self._cues[i]["duration_ms"]
        i += 1
        if i == len(self._cues):
            if not self._loop_var.get():
                return
            i = 0
        self._timer = self.after(wait, self._send_next, i)

    def _cancel(self):
        if self._timer is not None:
            self.after_cancel(self._timer)
            self._timer = None

    def _stop(self):
        """Stop button: end the sequence and turn the lights off."""
        self._cancel()
        if not self._cues:
            self._cues = [dict(delay_ms=LEAD_RANGE[0], ripple_delay_ms=0)]
        # Same lead and the longest ripple as the cues already sent, so that none
        # of them can start on a wristband after this off cue.
        self._on_send_cue("off", dict(
            rgb=(0, 0, 0), duration_ms=0, delay_ms=self._cues[0]["delay_ms"],
            ripple_delay_ms=max(c["ripple_delay_ms"] for c in self._cues)))

    def _set_tx_power(self):
        try:
            dbm = _read_int(self._tx_var, "TX power", TX_POWER_RANGE)
        except ValueError as e:
            self._on_invalid(f"Not sent: {e}")
            return
        self._on_set_tx_power(dbm)


class _Row:
    """One cue row: its colour, widgets and variables."""


def _enable(widget, enabled):
    # "state" works on both ttk widgets and the plain tk colour button.
    widget.configure(state="normal" if enabled else "disabled")


def _read_int(var, name, bounds):
    """Read a whole number from an entry."""
    text = var.get().strip()
    if not text:
        raise ValueError(f"{name} is empty")
    value = int(text)
    lo, hi = bounds
    if not lo <= value <= hi:
        raise ValueError(f"{name} must be {lo}-{hi}")
    return value


def _hex(rgb):
    return "#%02x%02x%02x" % tuple(rgb)
