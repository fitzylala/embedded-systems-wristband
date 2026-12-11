"""
Host app for the concert wristband system: control and monitor the conductor.

Run:   python host_app.py        (needs:  python -m pip install -r requirements.txt)

The laptop is plugged into the conductor ESP32 over USB. From here you can
start and stop the show, send light cues, change the conductor's transmit power,
and watch the conductor's status and every wristband's reports.

The show does not depend on this app. If the app is closed or the cable is
pulled, the conductor notices the missing heartbeat and runs its default show.
This app keeps its window open, retries the connection every 2 s, and carries
on when the conductor is back.

Threading: the serial port is read by a background thread in conductor_link.py.
Everything in this file runs on the Tk thread, driven by three `after` timers:
  _poll       every 50 ms   handle messages the reader thread has queued
  _heartbeat  every 1 s     send {"cmd":"heartbeat"} while connected
  _refresh    every 250 ms  update ages, ack timeouts and the status line
"""
from __future__ import annotations

import queue
import time
import tkinter as tk
from tkinter import colorchooser, ttk

from conductor_link import (PATTERNS, ConductorLink, SerialTransport, find_board_port,
                            list_ports)

# ------------------------------------------------------------------ settings
NUM_SECTIONS = 4               # section checkboxes shown, numbered from 0
ALL_SECTIONS = list(range(NUM_SECTIONS))

POLL_MS = 50
HEARTBEAT_MS = 1000
REFRESH_MS = 250
RECONNECT_MS = 2000
STATUS_TIMEOUT_S = 3.0         # no status this long: "conductor silent"
ACK_TIMEOUT_S = 2.0            # no ack this long: "no ack"
BAND_STALE_S = 10.0            # wristband row greyed after this long
LOG_MAX_LINES = 500

TX_POWER_RANGE = (2, 20)       # dBm
LEAD_RANGE = (0, 10000)        # ms
U16_RANGE = (0, 65535)         # ripple step and duration are uint16 in the CUE packet

# One-click cues for the demo. Each is passed straight to ConductorLink.cue().
PRESETS = [
    ("Blue ripple", dict(pattern="ripple", rgb=(0, 0, 255), sections=ALL_SECTIONS,
                         delay_ms=500, ripple_step_ms=150, duration_ms=1000)),
    ("Red flash", dict(pattern="flash", rgb=(255, 0, 0), sections=ALL_SECTIONS,
                       delay_ms=500, duration_ms=2000)),
    ("White solid", dict(pattern="solid", rgb=(255, 255, 255), sections=ALL_SECTIONS,
                         delay_ms=500, duration_ms=3000)),
    ("All off", dict(pattern="off", rgb=(0, 0, 0), sections=ALL_SECTIONS, delay_ms=300)),
]

# Colours
BG, CARD, TEXT, DIM, STALE = "#16161d", "#23232d", "#eeeeee", "#8a8a99", "#55555f"
BUTTON, BUTTON_HOVER, BORDER = "#34344a", "#44445e", "#4a4a5e"
GOOD, WARN, BAD = "#6fdc8c", "#ffc861", "#ff7a7a"
STATE_COLOURS = {"IN": GOOD, "LEAVING": WARN, "OUT": BAD}


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Conductor control")
        self.configure(bg=BG, padx=16, pady=12)
        self.minsize(820, 600)

        self.link: ConductorLink | None = None
        self.want_connected = False         # True from Connect until Disconnect
        self.connected_at = 0.0
        self.last_msg_at: float | None = None
        self.last_status_at: float | None = None
        self.host_seen: bool | None = None  # conductor's "host" field
        self.pending: dict[int, float] = {}  # command id -> time sent, until acked
        self.band_seen: dict[str, float] = {}  # wristband dev -> last report time
        self.cue_rgb = (0, 0, 255)
        self.command_widgets: list[ttk.Widget] = []  # disabled while disconnected

        self._setup_style()
        self._build_connection_bar()
        middle = tk.Frame(self, bg=BG)
        middle.pack(fill="x", pady=(10, 0))
        self._build_show_panel(middle)
        self._build_cue_panel(middle)
        self._build_band_table()
        self._build_log()

        self._set_controls_enabled(False)
        self.protocol("WM_DELETE_WINDOW", self.quit_app)
        self.after(POLL_MS, self._poll)
        self.after(HEARTBEAT_MS, self._heartbeat)
        self.after(REFRESH_MS, self._refresh)
        if self.port_var.get():
            self.after(200, self.toggle_connect)  # connect straight away if a board is found

    # =============================================================== layout
    def _setup_style(self):
        style = ttk.Style(self)
        style.theme_use("clam")
        style.configure(".", background=BG, foreground=TEXT, fieldbackground=CARD)
        style.configure("TLabel", background=BG, foreground=TEXT)
        style.configure("Card.TFrame", background=CARD)
        style.configure("Card.TLabel", background=CARD, foreground=TEXT)
        style.configure("Dim.TLabel", background=CARD, foreground=DIM)
        style.configure("Stale.TLabel", background=CARD, foreground=STALE)
        style.configure("TButton", background=BUTTON, foreground=TEXT, bordercolor=BORDER,
                        lightcolor=BUTTON, darkcolor=BUTTON, focuscolor=BUTTON)
        style.map("TButton",
                  background=[("disabled", CARD), ("active", BUTTON_HOVER)],
                  foreground=[("disabled", STALE)],
                  lightcolor=[("disabled", CARD)], darkcolor=[("disabled", CARD)],
                  bordercolor=[("disabled", "#30303c")])
        style.configure("Title.TLabel", background=CARD, foreground=TEXT,
                        font=("Segoe UI", 11, "bold"))
        style.configure("Card.TCheckbutton", background=CARD, foreground=TEXT)
        style.map("Card.TCheckbutton", background=[("active", CARD)])
        style.configure("TCheckbutton", background=BG, foreground=TEXT)
        style.map("TCheckbutton", background=[("active", BG)])
        style.configure("TCombobox", fieldbackground=CARD, foreground=TEXT, background=BUTTON,
                        arrowcolor=TEXT, selectbackground=CARD, selectforeground=TEXT)
        # A read-only combobox gets the theme's light grey unless overridden.
        style.map("TCombobox",
                  fieldbackground=[("readonly", CARD), ("disabled", CARD)],
                  foreground=[("disabled", STALE), ("readonly", TEXT)],
                  selectbackground=[("readonly", CARD)], selectforeground=[("readonly", TEXT)],
                  arrowcolor=[("disabled", STALE)])
        self.option_add("*TCombobox*Listbox.background", CARD)
        self.option_add("*TCombobox*Listbox.foreground", TEXT)
        style.map("TEntry", foreground=[("disabled", STALE)])
        style.map("Card.TCheckbutton", foreground=[("disabled", STALE)])
        style.configure("TEntry", fieldbackground=CARD, foreground=TEXT, insertcolor=TEXT)
        style.configure("Treeview", background=CARD, fieldbackground=CARD, foreground=TEXT,
                        rowheight=22)
        style.configure("Treeview.Heading", background="#2e2e3a", foreground=TEXT)
        style.configure("Vertical.TScrollbar", background=BUTTON, troughcolor=CARD,
                        bordercolor=CARD, arrowcolor=TEXT, lightcolor=BUTTON, darkcolor=BUTTON)

    def _card(self, parent, title):
        """A dark panel with a heading; returns the frame to put contents in."""
        frame = ttk.Frame(parent, style="Card.TFrame", padding=(12, 8))
        ttk.Label(frame, text=title, style="Title.TLabel").pack(anchor="w", pady=(0, 6))
        body = ttk.Frame(frame, style="Card.TFrame")
        body.pack(fill="both", expand=True)
        return frame, body

    def _build_connection_bar(self):
        bar = tk.Frame(self, bg=BG)
        bar.pack(fill="x")
        ttk.Label(bar, text="Port").pack(side="left")
        self.port_var = tk.StringVar(value=find_board_port())
        self.port_box = ttk.Combobox(bar, textvariable=self.port_var, width=10,
                                     values=list_ports())
        self.port_box.pack(side="left", padx=(6, 2))
        ttk.Button(bar, text="↻", width=3, command=self.refresh_ports).pack(side="left")
        self.connect_btn = ttk.Button(bar, text="Connect", command=self.toggle_connect)
        self.connect_btn.pack(side="left", padx=(6, 12))
        self.dot = tk.Label(bar, text="●", bg=BG, fg=DIM, font=("Segoe UI", 13))
        self.dot.pack(side="left")
        self.conn_label = ttk.Label(bar, text="Not connected", foreground=DIM)
        self.conn_label.pack(side="left", padx=6)

    def _build_show_panel(self, parent):
        frame, body = self._card(parent, "Show")
        frame.pack(side="left", fill="y", padx=(0, 10))
        buttons = ttk.Frame(body, style="Card.TFrame")
        buttons.pack(anchor="w", pady=(0, 8))
        for text, cmd in (("Start", self.send_start), ("Stop", self.send_stop)):
            b = ttk.Button(buttons, text=text, command=cmd, width=8)
            b.pack(side="left", padx=(0, 6))
            self.command_widgets.append(b)

        # Values from the conductor's {"type":"status"} lines.
        self.status_vars = {k: tk.StringVar(value="–") for k in
                            ("show", "host", "beacons_sent", "cues_sent")}
        self.status_value_labels = []
        grid = ttk.Frame(body, style="Card.TFrame")
        grid.pack(anchor="w")
        names = (("show", "Show"), ("host", "Sees host"), ("beacons_sent", "Beacons sent"),
                 ("cues_sent", "Cues sent"))
        for row, (key, name) in enumerate(names):
            ttk.Label(grid, text=name, style="Dim.TLabel").grid(row=row, column=0, sticky="w")
            v = ttk.Label(grid, textvariable=self.status_vars[key], style="Card.TLabel")
            v.grid(row=row, column=1, sticky="w", padx=(12, 0))
            self.status_value_labels.append(v)

    def _build_cue_panel(self, parent):
        frame, body = self._card(parent, "Cue")
        frame.pack(side="left", fill="both", expand=True)
        digits = (self.register(lambda s: s == "" or s.isdigit()), "%P")

        # Row 0: pattern, colour, lead time
        r0 = ttk.Frame(body, style="Card.TFrame")
        r0.pack(fill="x", pady=2)
        ttk.Label(r0, text="Pattern", style="Card.TLabel").pack(side="left")
        self.pattern_var = tk.StringVar(value="ripple")
        pattern = ttk.Combobox(r0, textvariable=self.pattern_var, values=PATTERNS,
                               state="readonly", width=8)
        pattern.pack(side="left", padx=(6, 14))
        ttk.Label(r0, text="Colour", style="Card.TLabel").pack(side="left")
        self.swatch = tk.Label(r0, width=3, bg=self._hex(self.cue_rgb), relief="flat")
        self.swatch.pack(side="left", padx=6)
        pick = ttk.Button(r0, text="Pick…", command=self.pick_colour)
        pick.pack(side="left", padx=(0, 14))
        ttk.Label(r0, text="Lead", style="Card.TLabel").pack(side="left")
        self.lead_var = tk.StringVar(value="500")
        lead = ttk.Entry(r0, textvariable=self.lead_var, width=6, validate="key",
                         validatecommand=digits)
        lead.pack(side="left", padx=4)
        ttk.Label(r0, text="ms", style="Dim.TLabel").pack(side="left")

        # Row 1: sections, ripple step, duration
        r1 = ttk.Frame(body, style="Card.TFrame")
        r1.pack(fill="x", pady=2)
        ttk.Label(r1, text="Sections", style="Card.TLabel").pack(side="left")
        self.section_vars = []
        checks = []
        for n in ALL_SECTIONS:
            v = tk.IntVar(value=1)
            c = ttk.Checkbutton(r1, text=str(n), variable=v, style="Card.TCheckbutton")
            c.pack(side="left", padx=(6, 0))
            self.section_vars.append(v)
            checks.append(c)
        ttk.Label(r1, text="Step", style="Card.TLabel").pack(side="left", padx=(16, 0))
        self.step_var = tk.StringVar(value="150")
        step = ttk.Entry(r1, textvariable=self.step_var, width=6, validate="key",
                         validatecommand=digits)
        step.pack(side="left", padx=4)
        ttk.Label(r1, text="ms   Duration", style="Card.TLabel").pack(side="left")
        self.duration_var = tk.StringVar(value="1000")
        duration = ttk.Entry(r1, textvariable=self.duration_var, width=6, validate="key",
                             validatecommand=digits)
        duration.pack(side="left", padx=4)
        ttk.Label(r1, text="ms", style="Dim.TLabel").pack(side="left")

        # Row 2: send, hint
        r2 = ttk.Frame(body, style="Card.TFrame")
        r2.pack(fill="x", pady=(4, 2))
        send = ttk.Button(r2, text="Send cue", command=self.send_cue_from_form)
        send.pack(side="right")
        ttk.Label(r2, text="Step and duration are optional: leave blank for the conductor's "
                  "defaults.", style="Dim.TLabel").pack(side="left")

        # Row 3: presets
        r3 = ttk.Frame(body, style="Card.TFrame")
        r3.pack(fill="x", pady=(8, 2))
        ttk.Label(r3, text="Presets", style="Card.TLabel").pack(side="left", padx=(0, 6))
        presets = []
        for name, cue in PRESETS:
            b = ttk.Button(r3, text=name, command=lambda n=name, c=cue: self.send_cue(n, c))
            b.pack(side="left", padx=(0, 4))
            presets.append(b)

        # Row 4: transmit power
        r4 = ttk.Frame(body, style="Card.TFrame")
        r4.pack(fill="x", pady=(8, 0))
        ttk.Label(r4, text="TX power", style="Card.TLabel").pack(side="left")
        self.tx_var = tk.StringVar(value="8")
        tx = ttk.Entry(r4, textvariable=self.tx_var, width=4, validate="key",
                       validatecommand=digits)
        tx.pack(side="left", padx=4)
        ttk.Label(r4, text=f"dBm ({TX_POWER_RANGE[0]}-{TX_POWER_RANGE[1]})",
                  style="Dim.TLabel").pack(side="left")
        tx_set = ttk.Button(r4, text="Set", command=self.send_tx_power)
        tx_set.pack(side="left", padx=6)

        self.command_widgets += [pattern, pick, lead, *checks, step, duration, send,
                                 *presets, tx, tx_set]

    def _build_band_table(self):
        frame, body = self._card(self, "Wristbands")
        frame.pack(fill="both", expand=True, pady=(10, 0))
        cols = (("dev", "Device", 80), ("rssi", "RSSI (dBm)", 90), ("state", "State", 90),
                ("offset", "Clock offset", 110), ("missed", "Missed frames", 110),
                ("seen", "Last report", 100))
        self.bands = ttk.Treeview(body, columns=[c[0] for c in cols], show="headings",
                                  height=5, selectmode="none")
        for key, title, width in cols:
            self.bands.heading(key, text=title)
            self.bands.column(key, width=width, anchor="center")
        for state, colour in STATE_COLOURS.items():
            self.bands.tag_configure(state, foreground=colour)
        self.bands.tag_configure("stale", foreground=STALE)
        self.bands.pack(fill="both", expand=True)

    def _build_log(self):
        frame, body = self._card(self, "Log")
        frame.pack(fill="both", expand=True, pady=(10, 0))
        self.show_raw = tk.IntVar(value=0)
        ttk.Checkbutton(frame, text="show raw lines", variable=self.show_raw,
                        style="Card.TCheckbutton", command=self._apply_raw_filter
                        ).place(relx=1.0, y=0, anchor="ne")
        self.log = tk.Text(body, height=9, bg=CARD, fg=TEXT, insertbackground=TEXT,
                           relief="flat", font=("Consolas", 9), wrap="none", state="disabled")
        scroll = ttk.Scrollbar(body, command=self.log.yview)
        self.log.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.log.pack(fill="both", expand=True)
        self.log.tag_configure("time", foreground=DIM)
        self.log.tag_configure("raw", foreground=DIM)
        self.log.tag_configure("ok", foreground=GOOD)
        self.log.tag_configure("warn", foreground=WARN)
        self.log.tag_configure("err", foreground=BAD)
        self._apply_raw_filter()

    # ========================================================== connection
    def refresh_ports(self):
        ports = list_ports()
        self.port_box["values"] = ports
        if not self.port_var.get() and ports:
            self.port_var.set(find_board_port() or ports[0])

    def toggle_connect(self):
        """Connect button: connect, or disconnect if already connected/retrying."""
        if self.want_connected:
            self.want_connected = False
            self._drop_link()
            self.connect_btn.config(text="Connect")
            self.port_box.state(["!disabled"])
            self._log_event("Disconnected by user", "warn")
            return
        port = self.port_var.get().strip()
        if not port:
            self._log_event("Pick a port first", "err")
            return
        try:
            self._open(port)
        except OSError as e:
            self._log_event(f"Couldn't open {port}: {e}", "err")
            return
        self.want_connected = True
        self.connect_btn.config(text="Disconnect")
        self.port_box.state(["disabled"])
        self._log_event(f"Connected to {port}", "ok")

    def _open(self, port):
        self.link = ConductorLink(SerialTransport(port))
        self.connected_at = time.monotonic()
        self.last_msg_at = None
        self.last_status_at = None
        self._set_controls_enabled(True)

    def _drop_link(self):
        """Close the link (if any) and show everything as stale."""
        if self.link:
            self.link.close()
            self.link = None
        self.host_seen = None
        self._set_controls_enabled(False)
        for lbl in self.status_value_labels:
            lbl.configure(style="Stale.TLabel")
        for dev in self.bands.get_children():
            self.bands.item(dev, tags=("stale",))

    def _on_lost(self, reason):
        self._drop_link()
        self._log_event(f"Connection lost ({reason}); retrying every "
                        f"{RECONNECT_MS // 1000} s", "err")
        self.after(RECONNECT_MS, self._retry)

    def _retry(self):
        """Auto-reconnect: try the same port until it opens or the user gives up."""
        if not self.want_connected or self.link:
            return
        port = self.port_var.get().strip()
        try:
            self._open(port)
        except OSError:
            self.after(RECONNECT_MS, self._retry)
            return
        self._log_event(f"Reconnected to {port}", "ok")

    def _set_controls_enabled(self, enabled):
        flag = "!disabled" if enabled else "disabled"
        for w in self.command_widgets:
            w.state([flag])

    # ========================================================= timer loops
    def _poll(self):
        """Handle everything the reader thread has received since last time."""
        link = self.link
        if link:
            try:
                while True:
                    kind, data = link.events.get_nowait()
                    if kind == "lost":
                        self._on_lost(data)
                        break
                    self.last_msg_at = time.monotonic()
                    if kind == "msg":
                        self._handle_msg(data)
                    else:
                        self._log_line(data, "raw")
            except queue.Empty:
                pass
        self.after(POLL_MS, self._poll)

    def _heartbeat(self):
        if self.link:
            self.link.heartbeat()
        self.after(HEARTBEAT_MS, self._heartbeat)

    def _refresh(self):
        now = time.monotonic()
        self._update_conn_label(now)

        # Commands that never got an ack.
        for cmd_id, sent in list(self.pending.items()):
            if now - sent > ACK_TIMEOUT_S:
                del self.pending[cmd_id]
                self._mark_ack(cmd_id, "  no ack", "warn")

        # Wristband ages; grey out rows that stopped reporting.
        for dev in self.bands.get_children():
            age = now - self.band_seen.get(dev, now)
            self.bands.set(dev, "seen", f"{age:.1f} s")
            if age > BAND_STALE_S or not self.link:
                self.bands.item(dev, tags=("stale",))

        self.after(REFRESH_MS, self._refresh)

    def _update_conn_label(self, now):
        port = self.port_var.get()
        if not self.want_connected:
            text, colour = "Not connected", DIM
        elif not self.link:
            text, colour = f"Disconnected from {port}, retrying…", BAD
        else:
            since_status = now - (self.last_status_at or self.connected_at)
            last = ("no messages yet" if self.last_msg_at is None
                    else f"last msg {now - self.last_msg_at:.1f} s ago")
            if since_status > STATUS_TIMEOUT_S:
                text, colour = f"Connected to {port} · conductor silent · {last}", WARN
            else:
                sees = {True: "conductor sees host ✓", False: "conductor does NOT see host",
                        None: "host flag unknown"}[self.host_seen]
                text, colour = f"Connected to {port} · {sees} · {last}", GOOD
        self.conn_label.config(text=text, foreground=colour)
        self.dot.config(fg=colour)

    # ===================================================== incoming messages
    def _handle_msg(self, msg):
        kind = msg.get("type")
        if kind == "status":
            self.last_status_at = time.monotonic()
            self.host_seen = msg.get("host")
            for key, var in self.status_vars.items():
                value = msg.get(key, "–")
                if key == "host":
                    value = {True: "yes", False: "no"}.get(value, "–")
                var.set(str(value))
            for lbl in self.status_value_labels:
                lbl.configure(style="Card.TLabel")
        elif kind == "band":
            self._update_band(msg)
        elif kind == "ack":
            cmd_id = msg.get("id")
            if self.pending.pop(cmd_id, None) is None:
                self._log_line(f"← ack for unknown command #{cmd_id}", "warn")
            elif msg.get("ok"):
                self._mark_ack(cmd_id, "  ✓ ok", "ok")
            else:
                self._mark_ack(cmd_id, f"  ✗ {msg.get('error', 'failed')}", "err")
        else:
            self._log_line(f"← {msg}", "warn")

    def _update_band(self, msg):
        dev = str(msg.get("dev", "?"))
        state = str(msg.get("state", "?"))
        offset = msg.get("offset_us")
        values = (dev, msg.get("rssi", "–"), state,
                  "–" if offset is None else f"{offset} µs", msg.get("missed", "–"), "0.0 s")
        if self.bands.exists(dev):
            self.bands.item(dev, values=values, tags=(state,))
        else:
            self.bands.insert("", "end", iid=dev, values=values, tags=(state,))
        self.band_seen[dev] = time.monotonic()

    # ============================================================ commands
    def _sent(self, cmd_id, summary):
        """Log a sent command and wait for its ack."""
        if cmd_id is None:
            self._log_event(f"Couldn't send {summary}: not connected", "err")
            return
        self.pending[cmd_id] = time.monotonic()
        self._log_line(f"→ #{cmd_id} {summary}", ack_mark=cmd_id)

    def send_start(self):
        if self.link:
            self._sent(self.link.start(), "start")

    def send_stop(self):
        if self.link:
            self._sent(self.link.stop(), "stop")

    def send_cue(self, name, cue):
        if not self.link:
            return
        cmd_id = self.link.cue(**cue)
        self._sent(cmd_id, f"cue {name}: {cue['pattern']} rgb{list(cue['rgb'])} "
                           f"sections {cue['sections']}")

    def send_cue_from_form(self):
        try:
            sections = [n for n, v in zip(ALL_SECTIONS, self.section_vars) if v.get()]
            if not sections:
                raise ValueError("pick at least one section")
            cue = dict(pattern=self.pattern_var.get(), rgb=self.cue_rgb, sections=sections,
                       delay_ms=self._read_int(self.lead_var, "lead", LEAD_RANGE),
                       ripple_step_ms=self._read_int(self.step_var, "step", U16_RANGE, True),
                       duration_ms=self._read_int(self.duration_var, "duration", U16_RANGE,
                                                  True))
        except ValueError as e:
            self._log_event(f"Cue not sent: {e}", "err")
            return
        self.send_cue("custom", cue)

    def send_tx_power(self):
        if not self.link:
            return
        try:
            dbm = self._read_int(self.tx_var, "TX power", TX_POWER_RANGE)
        except ValueError as e:
            self._log_event(f"Not sent: {e}", "err")
            return
        self._sent(self.link.set_param("tx_power", dbm), f"set tx_power {dbm} dBm")

    def pick_colour(self):
        rgb, _ = colorchooser.askcolor(color=self._hex(self.cue_rgb), title="Cue colour",
                                       parent=self)
        if rgb:
            self.cue_rgb = tuple(int(c) for c in rgb)
            self.swatch.config(bg=self._hex(self.cue_rgb))

    @staticmethod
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

    @staticmethod
    def _hex(rgb):
        return "#%02x%02x%02x" % tuple(rgb)

    # ================================================================= log
    def _log_line(self, text, tag=None, ack_mark=None):
        """Append one line. `ack_mark` leaves a place at the end for the ack result."""
        at_bottom = self.log.yview()[1] >= 0.999
        self.log.configure(state="normal")
        tags = (tag,) if tag else ()
        self.log.insert("end", time.strftime("%H:%M:%S "), ("time",) + tags)
        self.log.insert("end", text, tags)
        if ack_mark is not None:
            self.log.mark_set(f"ack{ack_mark}", "end-1c")
            self.log.mark_gravity(f"ack{ack_mark}", "left")
        self.log.insert("end", "\n", tags)
        lines = int(self.log.index("end-1c").split(".")[0])
        if lines > LOG_MAX_LINES:
            self.log.delete("1.0", f"{lines - LOG_MAX_LINES + 1}.0")
        self.log.configure(state="disabled")
        if at_bottom:
            self.log.see("end")

    def _log_event(self, text, tag):
        self._log_line(f"— {text}", tag)

    def _mark_ack(self, cmd_id, text, tag):
        """Write the ack result at the end of the command's log line."""
        mark = f"ack{cmd_id}"
        if mark not in self.log.mark_names():
            return
        self.log.configure(state="normal")
        self.log.insert(mark, text, (tag,))
        self.log.mark_unset(mark)
        self.log.configure(state="disabled")

    def _apply_raw_filter(self):
        self.log.tag_configure("raw", elide=not self.show_raw.get())
        self.log.see("end")

    def quit_app(self):
        self.want_connected = False
        if self.link:
            self.link.close()
        self.destroy()


def _sharp_on_windows():
    """Stop Windows display scaling from stretching (and blurring) the window."""
    try:
        import ctypes
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except (AttributeError, OSError):
        pass  # not Windows, or an old version


if __name__ == "__main__":
    _sharp_on_windows()
    App().mainloop()
