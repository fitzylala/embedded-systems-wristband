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

from config import (ACK_TIMEOUT_S, BAND_STALE_S, HEARTBEAT_MS, LARGE_TEXT_FACTOR, POLL_MS,
                    RECONNECT_MS, REFRESH_MS, STATUS_TIMEOUT_S)
from conductor_link import (PATTERNS, ConductorLink, SerialTransport, find_board_port,
                            list_ports)
from ui import theme
from ui.band_table import BandTable
from ui.connection_bar import ConnectionBar
from ui.cue_panel import CuePanel
from ui.log_table import LogTable
from ui.show_panel import ShowPanel
from ui.theme import BAD, BG, DIM, GOOD, STATE_LOG_TAGS, WARN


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

        # Last values seen, so the log can record changes rather than every message.
        self.conductor_silent = False
        self.last_show: str | None = None
        self.band_state: dict[str, str] = {}
        self.band_stale: set[str] = set()

        # Keep these references: Tk drops fonts and images that are garbage collected.
        self.fonts = theme.setup_fonts(self)
        self.base_font_sizes = {k: f.cget("size") for k, f in self.fonts.items()}
        self.large_text = False
        self.style, self.tick_imgs = theme.setup_style(self, self.fonts)
        self.conn_bar = ConnectionBar(
            self, port=find_board_port(), ports=list_ports(), dot_font=self.fonts["dot"],
            on_connect=self.toggle_connect, on_refresh=self.refresh_ports,
            on_toggle_text=self.toggle_large_text)
        self.conn_bar.pack(fill="x")
        middle = tk.Frame(self, bg=BG)
        middle.pack(fill="x", pady=(10, 0))
        self.show_panel = ShowPanel(middle, on_start=self.send_start, on_stop=self.send_stop)
        self.show_panel.pack(side="left", fill="y", padx=(0, 10))
        self.cue_panel = CuePanel(
            middle, patterns=PATTERNS, on_send_cue=self.send_cue,
            on_set_tx_power=self.send_tx_power,
            on_invalid=lambda text: self._log_event(text, "err"))
        self.cue_panel.pack(side="left", fill="both", expand=True)
        self.band_table = BandTable(self, empty_font=self.fonts["TkDefaultFont"])
        self.band_table.pack(fill="both", expand=True, pady=(10, 0))
        self.log_table = LogTable(self, font=self.fonts["log"])
        self.log_table.pack(fill="both", expand=True, pady=(10, 0))

        self._set_controls_enabled(False)
        self.protocol("WM_DELETE_WINDOW", self.quit_app)
        self.after(POLL_MS, self._poll)
        self.after(HEARTBEAT_MS, self._heartbeat)
        self.after(REFRESH_MS, self._refresh)
        if self.conn_bar.get_port():
            self.after(200, self.toggle_connect)  # connect straight away if a board is found

    # =============================================================== layout
    def toggle_large_text(self):
        self.large_text = not self.large_text
        factor = LARGE_TEXT_FACTOR if self.large_text else 1.0
        for key, f in self.fonts.items():
            f.configure(size=round(self.base_font_sizes[key] * factor))
        self.style.configure("Treeview", rowheight=theme.row_height(self.fonts))
        theme.draw_ticks(self.tick_imgs, self.fonts)
        self.conn_bar.set_large_text(self.large_text)

    # ========================================================== connection
    def refresh_ports(self):
        ports = list_ports()
        self.conn_bar.set_ports(ports)
        if not self.conn_bar.get_port() and ports:
            self.conn_bar.set_port(find_board_port() or ports[0])

    def toggle_connect(self):
        """Connect button: connect, or disconnect if already connected/retrying."""
        if self.want_connected:
            self.want_connected = False
            self._drop_link()
            self.conn_bar.set_connected(False)
            self._log_event("Disconnected by user", "warn")
            return
        port = self.conn_bar.get_port().strip()
        if not port:
            self._log_event("Pick a port first", "err")
            return
        try:
            self._open(port)
        except OSError as e:
            self._log_event(f"Couldn't open {port}: {e}", "err")
            return
        self.want_connected = True
        self.conn_bar.set_connected(True)
        self._log_event(f"Connected to {port}", "ok")

    def _open(self, port):
        self.link = ConductorLink(SerialTransport(port))
        self.connected_at = time.monotonic()
        self.last_msg_at = None
        self.last_status_at = None
        self.conductor_silent = False
        self._set_controls_enabled(True)

    def _drop_link(self):
        """Close the link (if any) and show everything as stale."""
        if self.link:
            self.link.close()
            self.link = None
        self.host_seen = None
        self._set_controls_enabled(False)
        self.show_panel.set_stale()
        self.band_table.set_all_stale()

    def _on_lost(self, reason):
        self._drop_link()
        self._log_event(f"Connection lost ({reason}); retrying every "
                        f"{RECONNECT_MS // 1000} s", "err")
        self.after(RECONNECT_MS, self._retry)

    def _retry(self):
        """Auto-reconnect: try the same port until it opens or the user gives up."""
        if not self.want_connected or self.link:
            return
        port = self.conn_bar.get_port().strip()
        try:
            self._open(port)
        except OSError:
            self.after(RECONNECT_MS, self._retry)
            return
        self._log_event(f"Reconnected to {port}", "ok")

    def _set_controls_enabled(self, enabled):
        self.show_panel.set_enabled(enabled)
        self.cue_panel.set_enabled(enabled)

    # ========================================================= timer loops
    def _poll(self):
        """Handle everything the reader thread has received since last time."""
        link = self.link
        if link:
            try:
                while True:
                    kind, data, received_at = link.events.get_nowait()
                    if kind == "lost":
                        self._on_lost(data)
                        break
                    self.last_msg_at = received_at
                    if kind == "msg":
                        self._handle_msg(data, received_at)
                    else:
                        self.log_table.add_line(data, "raw")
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
        self._update_status_hint(now)

        # Log when the conductor stops sending status (it comes back in _handle_msg).
        if self.link and not self.conductor_silent and self._since_status(now) > STATUS_TIMEOUT_S:
            self.conductor_silent = True
            if self.last_status_at is None:
                self._log_event(f"No status from the conductor {STATUS_TIMEOUT_S:.0f} s "
                                f"after connecting", "warn")
            else:
                self._log_event(f"Conductor went silent: no status for "
                                f"{STATUS_TIMEOUT_S:.0f} s", "warn")

        # Commands that never got an ack.
        for cmd_id, sent in list(self.pending.items()):
            if now - sent > ACK_TIMEOUT_S:
                del self.pending[cmd_id]
                self.log_table.mark_ack(cmd_id, "  no ack", "warn")

        # Wristband ages; grey out rows that stopped reporting.
        for dev in self.band_table.devices():
            age = now - self.band_seen.get(dev, now)
            self.band_table.set_age(dev, age)
            if age > BAND_STALE_S or not self.link:
                self.band_table.set_stale(dev)
            if age > BAND_STALE_S and self.link and dev not in self.band_stale:
                self.band_stale.add(dev)
                self._log_event(f"Wristband {dev} stopped reporting", "warn")

        self.after(REFRESH_MS, self._refresh)

    def _since_status(self, now):
        return now - (self.last_status_at or self.connected_at)

    def _update_status_hint(self, now):
        """Say why the Show values are blank or grey."""
        if not self.link:
            text = ("Last known values" if self.last_status_at else
                    "Not connected" if not self.want_connected else "Reconnecting…")
        elif self.last_status_at is None:
            text = "Waiting for the conductor's\nfirst status message"
        elif self._since_status(now) > STATUS_TIMEOUT_S:
            text = f"No status for {self._since_status(now):.0f} s:\nvalues may be out of date"
        else:
            text = ""
        self.show_panel.set_hint(text)

    def _update_conn_label(self, now):
        port = self.conn_bar.get_port()
        if not self.want_connected:
            text, colour = "Not connected", DIM
        elif not self.link:
            text, colour = f"Disconnected from {port}, retrying…", BAD
        else:
            since_status = self._since_status(now)
            last = ("no messages yet" if self.last_msg_at is None
                    else f"last msg {now - self.last_msg_at:.1f} s ago")
            if since_status > STATUS_TIMEOUT_S:
                text, colour = f"Connected to {port} · conductor silent · {last}", WARN
            else:
                sees = {True: "conductor sees host ✓", False: "conductor does NOT see host",
                        None: "host flag unknown"}[self.host_seen]
                text, colour = f"Connected to {port} · {sees} · {last}", GOOD
        self.conn_bar.set_status(text, colour)

    # ===================================================== incoming messages
    def _handle_msg(self, msg, received_at):
        kind = msg.get("type")
        if kind == "status":
            self.last_status_at = received_at
            if self.conductor_silent:
                self.conductor_silent = False
                self._log_event("Conductor status is back", "ok")
            self._log_status_changes(msg)
            self.host_seen = msg.get("host")
            self.show_panel.set_status(msg)
        elif kind == "band":
            self._update_band(msg)
        elif kind == "ack":
            cmd_id = msg.get("id")
            sent_at = self.pending.pop(cmd_id, None)
            if sent_at is None:
                self.log_table.add_line(f"← ack for unknown command #{cmd_id}", "warn")
                return
            # Round trip: command written to the port -> ack line received.
            ms = f"({(received_at - sent_at) * 1000:.0f} ms)"
            if msg.get("ok"):
                self.log_table.mark_ack(cmd_id, f"  ✓ ok {ms}", "ok")
            else:
                self.log_table.mark_ack(cmd_id, f"  ✗ {msg.get('error', 'failed')} {ms}", "err")
        else:
            self.log_table.add_line(f"← {msg}", "warn")

    def _log_status_changes(self, msg):
        """Log changes in the conductor's show state and whether it hears the host."""
        show = msg.get("show")
        if show is not None and show != self.last_show:
            if self.last_show is not None:
                self._log_event(f"Show: {self.last_show} → {show}", None)
            self.last_show = show
        host = msg.get("host")
        if host is False and self.host_seen is not False:
            self._log_event("Conductor reports it cannot hear the host", "warn")
        elif host is True and self.host_seen is False:
            self._log_event("Conductor hears the host again", "ok")

    def _update_band(self, msg):
        dev = str(msg.get("dev", "?"))
        state = str(msg.get("state", "?"))
        rssi = msg.get("rssi", "–")
        old = self.band_state.get(dev)
        if old is None:
            self._log_event(f"Wristband {dev} reporting: {state}, {rssi} dBm",
                            STATE_LOG_TAGS.get(state))
        elif state != old:
            self._log_event(f"Wristband {dev}: {old} → {state} ({rssi} dBm)",
                            STATE_LOG_TAGS.get(state))
        elif dev in self.band_stale:
            self._log_event(f"Wristband {dev} reporting again", "ok")
        self.band_state[dev] = state
        self.band_stale.discard(dev)
        self.band_table.show_report(dev, state, rssi, msg.get("offset_us"),
                                    msg.get("missed", "–"))
        self.band_seen[dev] = time.monotonic()

    # ============================================================ commands
    def _sent(self, cmd_id, summary):
        """Log a sent command and wait for its ack."""
        if cmd_id is None:
            self._log_event(f"Couldn't send {summary}: not connected", "err")
            return
        self.pending[cmd_id] = time.monotonic()
        self.log_table.add_line(f"→ #{cmd_id} {summary}", ack_mark=cmd_id)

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

    def send_tx_power(self, dbm):
        if self.link:
            self._sent(self.link.set_param("tx_power", dbm), f"set tx_power {dbm} dBm")

    # ================================================================= log
    def _log_event(self, text, tag):
        self.log_table.add_line(f"— {text}", tag)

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
