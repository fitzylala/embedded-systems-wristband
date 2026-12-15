"""The Cue panel: the cue form, the preset buttons and transmit power."""
import tkinter as tk
from tkinter import colorchooser, ttk

from config import ALL_SECTIONS, LEAD_RANGE, PRESETS, TX_POWER_RANGE, U16_RANGE
from ui.card import Card


class CuePanel(Card):
    """
    Collects and checks what the user enters, and reports button clicks. It
    knows nothing about the serial link: the owner passes in callbacks.

    patterns         pattern names to list
    on_send_cue      called with (name, cue) for a preset or a valid form; cue is
                     a dict of the arguments for ConductorLink.cue()
    on_set_tx_power  called with the power in dBm when Set is clicked
    on_invalid       called with a message when an input is wrong and nothing is sent
    """

    def __init__(self, parent, *, patterns, on_send_cue, on_set_tx_power, on_invalid):
        super().__init__(parent, "Cue")
        self._on_send_cue = on_send_cue
        self._on_set_tx_power = on_set_tx_power
        self._on_invalid = on_invalid
        self._rgb = (0, 0, 255)
        digits = (self.register(lambda s: s == "" or s.isdigit()), "%P")

        # Row 0: pattern, colour, lead time
        r0 = ttk.Frame(self.body, style="Card.TFrame")
        r0.pack(fill="x", pady=2)
        ttk.Label(r0, text="Pattern", style="Card.TLabel").pack(side="left")
        self._pattern_var = tk.StringVar(master=self, value="ripple")
        pattern = ttk.Combobox(r0, textvariable=self._pattern_var, values=patterns,
                               state="readonly", width=8)
        pattern.pack(side="left", padx=(6, 14))
        ttk.Label(r0, text="Colour", style="Card.TLabel").pack(side="left")
        self._swatch = tk.Label(r0, width=3, bg=_hex(self._rgb), relief="flat")
        self._swatch.pack(side="left", padx=6)
        pick = ttk.Button(r0, text="Pick…", command=self._pick_colour)
        pick.pack(side="left", padx=(0, 14))
        ttk.Label(r0, text="Lead", style="Card.TLabel").pack(side="left")
        self._lead_var = tk.StringVar(master=self, value="500")
        lead = ttk.Entry(r0, textvariable=self._lead_var, width=6, validate="key",
                         validatecommand=digits)
        lead.pack(side="left", padx=4)
        ttk.Label(r0, text="ms", style="Dim.TLabel").pack(side="left")

        # Row 1: sections, ripple step, duration
        r1 = ttk.Frame(self.body, style="Card.TFrame")
        r1.pack(fill="x", pady=2)
        ttk.Label(r1, text="Sections", style="Card.TLabel").pack(side="left")
        self._section_vars = []
        checks = []
        for n in ALL_SECTIONS:
            v = tk.IntVar(master=self, value=1)
            c = ttk.Checkbutton(r1, text=str(n), variable=v, style="Card.TCheckbutton")
            c.pack(side="left", padx=(6, 0))
            self._section_vars.append(v)
            checks.append(c)
        ttk.Label(r1, text="Step", style="Card.TLabel").pack(side="left", padx=(16, 0))
        self._step_var = tk.StringVar(master=self, value="150")
        step = ttk.Entry(r1, textvariable=self._step_var, width=6, validate="key",
                         validatecommand=digits)
        step.pack(side="left", padx=4)
        ttk.Label(r1, text="ms   Duration", style="Card.TLabel").pack(side="left")
        self._duration_var = tk.StringVar(master=self, value="1000")
        duration = ttk.Entry(r1, textvariable=self._duration_var, width=6, validate="key",
                             validatecommand=digits)
        duration.pack(side="left", padx=4)
        ttk.Label(r1, text="ms", style="Dim.TLabel").pack(side="left")

        # Row 2: send, hint
        r2 = ttk.Frame(self.body, style="Card.TFrame")
        r2.pack(fill="x", pady=(4, 2))
        send = ttk.Button(r2, text="Send cue", command=self._send_form)
        send.pack(side="right")
        ttk.Label(r2, text="Step and duration are optional: leave blank for the conductor's "
                  "defaults.", style="Dim.TLabel").pack(side="left")

        # Row 3: presets
        r3 = ttk.Frame(self.body, style="Card.TFrame")
        r3.pack(fill="x", pady=(8, 2))
        ttk.Label(r3, text="Presets", style="Card.TLabel").pack(side="left", padx=(0, 6))
        presets = []
        for name, cue in PRESETS:
            b = ttk.Button(r3, text=name, command=lambda n=name, c=cue: on_send_cue(n, c))
            b.pack(side="left", padx=(0, 4))
            presets.append(b)

        # Row 4: transmit power
        r4 = ttk.Frame(self.body, style="Card.TFrame")
        r4.pack(fill="x", pady=(8, 0))
        ttk.Label(r4, text="TX power", style="Card.TLabel").pack(side="left")
        self._tx_var = tk.StringVar(master=self, value="8")
        tx = ttk.Entry(r4, textvariable=self._tx_var, width=4, validate="key",
                       validatecommand=digits)
        tx.pack(side="left", padx=4)
        ttk.Label(r4, text=f"dBm ({TX_POWER_RANGE[0]}-{TX_POWER_RANGE[1]})",
                  style="Dim.TLabel").pack(side="left")
        tx_set = ttk.Button(r4, text="Set", command=self._set_tx_power)
        tx_set.pack(side="left", padx=6)

        self._controls = [pattern, pick, lead, *checks, step, duration, send, *presets,
                          tx, tx_set]

    def set_enabled(self, enabled):
        """Enable or disable every input and button."""
        for w in self._controls:
            w.state(["!disabled" if enabled else "disabled"])

    def _send_form(self):
        """Send cue button: check the form, then report the cue or what is wrong."""
        try:
            sections = [n for n, v in zip(ALL_SECTIONS, self._section_vars) if v.get()]
            if not sections:
                raise ValueError("pick at least one section")
            cue = dict(pattern=self._pattern_var.get(), rgb=self._rgb, sections=sections,
                       delay_ms=_read_int(self._lead_var, "lead", LEAD_RANGE),
                       ripple_step_ms=_read_int(self._step_var, "step", U16_RANGE, True),
                       duration_ms=_read_int(self._duration_var, "duration", U16_RANGE, True))
        except ValueError as e:
            self._on_invalid(f"Cue not sent: {e}")
            return
        self._on_send_cue("custom", cue)

    def _set_tx_power(self):
        try:
            dbm = _read_int(self._tx_var, "TX power", TX_POWER_RANGE)
        except ValueError as e:
            self._on_invalid(f"Not sent: {e}")
            return
        self._on_set_tx_power(dbm)

    def _pick_colour(self):
        rgb, _ = colorchooser.askcolor(color=_hex(self._rgb), title="Cue colour",
                                       parent=self.winfo_toplevel())
        if rgb:
            self._rgb = tuple(int(c) for c in rgb)
            self._swatch.config(bg=_hex(self._rgb))


def _read_int(var, name, bounds, optional=False):
    """Read a whole number from an entry; None if blank and optional."""
    text = var.get().strip()
    if not text:
        if optional:
            return None
        raise ValueError(f"{name} is empty")
    value = int(text)
    lo, hi = bounds
    if not lo <= value <= hi:
        raise ValueError(f"{name} must be {lo}-{hi}")
    return value


def _hex(rgb):
    return "#%02x%02x%02x" % tuple(rgb)
