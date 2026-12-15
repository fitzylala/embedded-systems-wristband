"""
The main window. Creates the panels and passes clicks, messages and log lines
between them, ConnectionManager and ConductorState.

Threading: the serial port is read by a background thread in conductor_link.py.
Everything in this file runs on the Tk thread, driven by three `after` timers:
  _poll       every 50 ms   handle messages the reader thread has queued; retry if due
  _heartbeat  every 1 s     send {"cmd":"heartbeat"} while connected
  _refresh    every 250 ms  update ages, ack timeouts and the status line
"""
import time
import tkinter as tk

from config import (BAND_STALE_S, HEARTBEAT_MS, LARGE_TEXT_FACTOR, POLL_MS, REFRESH_MS,
                    STATUS_TIMEOUT_S)
from conductor_link import list_ports
from connection import ConnectionManager, find_board_ports
from state import ConductorState, device_id
from ui import theme
from ui.band_table import BandTable
from ui.connection_bar import ConnectionBar
from ui.cue_panel import CuePanel
from ui.log_table import LogTable
from ui.show_panel import ShowPanel
from ui.theme import BAD, BG, DIM, GOOD, WARN


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Conductor control")
        self.configure(bg=BG, padx=16, pady=12)
        self.minsize(820, 600)

        self.connection = ConnectionManager(
            on_opened=self._on_opened, on_closed=self._on_closed, on_message=self._handle_msg,
            on_raw=lambda line: self.log_table.add_line(line, "raw"), on_log=self._log_event)
        self.conductor = ConductorState()   # what the conductor has told us

        # Keep these references: Tk drops fonts and images that are garbage collected.
        self.fonts = theme.setup_fonts(self)
        self.base_font_sizes = {k: f.cget("size") for k, f in self.fonts.items()}
        self.large_text = False
        self.style, self.tick_imgs = theme.setup_style(self, self.fonts)
        boards = find_board_ports()
        self.conn_bar = ConnectionBar(
            self, port=boards[0] if boards else "", ports=list_ports(), dot_font=self.fonts["dot"],
            on_connect=self.toggle_connect, on_refresh=self.refresh_ports,
            on_toggle_text=self.toggle_large_text)
        self.conn_bar.pack(fill="x")
        middle = tk.Frame(self, bg=BG)
        middle.pack(fill="x", pady=(10, 0))
        self.show_panel = ShowPanel(middle, on_start=self.send_start, on_stop=self.send_stop)
        self.show_panel.pack(side="left", fill="y", padx=(0, 10))
        self.cue_panel = CuePanel(
            middle, on_send_cue=self.send_cue,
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
        if boards:
            self.after(200, self._auto_connect, boards)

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
            self.conn_bar.set_port((find_board_ports() or ports)[0])

    def toggle_connect(self):
        """Connect button: connect, or disconnect if already connected/retrying."""
        self.connection.toggle(self.conn_bar.get_port())
        self.conn_bar.set_connected(self.connection.want_connected)

    def _auto_connect(self, boards):
        """At startup: connect to whichever board is the conductor."""
        if self.connection.want_connected:
            return  # Connect was clicked first
        self.connection.find_conductor(boards)
        self.conn_bar.set_connected(self.connection.want_connected)

    def _on_opened(self):
        self.conn_bar.set_port(self.connection.port)
        self.conductor.connected(time.monotonic())
        self._set_controls_enabled(True)

    def _on_closed(self):
        """Show everything as stale."""
        self._show_log(self.conductor.disconnected())
        self._set_controls_enabled(False)
        self.show_panel.set_stale()
        self.band_table.set_all_stale()

    def _set_controls_enabled(self, enabled):
        self.show_panel.set_enabled(enabled)
        self.cue_panel.set_enabled(enabled)

    # ========================================================= timer loops
    def _poll(self):
        self.connection.poll()
        self.after(POLL_MS, self._poll)

    def _heartbeat(self):
        self.connection.heartbeat()
        self.after(HEARTBEAT_MS, self._heartbeat)

    def _refresh(self):
        now = time.monotonic()
        self._show_log(self.conductor.tick(now))
        self._draw_times(now)
        self.after(REFRESH_MS, self._refresh)

    # ================================================== status line and ages
    def _draw_times(self, now):
        """Redraw everything that changes with time, not just when a message arrives."""
        self._update_conn_label(now)
        self._update_status_hint(now)
        for dev in self.band_table.devices():
            age = now - self.conductor.bands[dev].seen_at
            self.band_table.set_age(dev, age)
            if age > BAND_STALE_S or not self.connection.link:
                self.band_table.set_stale(dev)

    def _update_status_hint(self, now):
        """Say why the Show values are blank or grey."""
        if not self.connection.link:
            text = ("Last known values" if self.conductor.last_status_at is not None else
                    "Not connected" if not self.connection.want_connected else "Reconnecting…")
        elif self.conductor.last_status_at is None:
            text = "Waiting for the conductor's\nfirst status message"
        elif self.conductor.since_status(now) > STATUS_TIMEOUT_S:
            text = (f"No status for {self.conductor.since_status(now):.0f} s:\n"
                    f"values may be out of date")
        else:
            text = ""
        self.show_panel.set_hint(text)

    def _update_conn_label(self, now):
        # The connection can stop by itself (e.g. the board is a wristband): unlock the port box.
        self.conn_bar.set_connected(self.connection.want_connected)
        port = self.conn_bar.get_port()
        if not self.connection.want_connected:
            text, colour = "Not connected", DIM
        elif not self.connection.link:
            text, colour = f"Disconnected from {port}, retrying…", BAD
        else:
            since_status = self.conductor.since_status(now)
            last = ("no messages yet" if self.connection.last_msg_at is None
                    else f"last msg {now - self.connection.last_msg_at:.1f} s ago")
            if since_status > STATUS_TIMEOUT_S:
                text, colour = f"Connected to {port} · conductor silent · {last}", WARN
            else:
                sees = {True: "conductor sees host ✓", False: "conductor does NOT see host",
                        None: "host flag unknown"}[self.conductor.host_seen]
                text, colour = f"Connected to {port} · {sees} · {last}", GOOD
        self.conn_bar.set_status(text, colour)

    # ===================================================== incoming messages
    def _handle_msg(self, msg, received_at):
        """Pass a message to the state, then draw what changed."""
        self._show_log(self.conductor.handle(msg, received_at))
        kind = msg.get("type")
        if kind == "status":
            self.show_panel.set_status(self.conductor.status)
        elif kind == "band":
            dev = device_id(msg)
            band = self.conductor.bands[dev]
            self.band_table.show_report(dev, band.state, band.rssi, band.offset_us, band.missed)

    # ============================================================ commands
    def _sent(self, cmd_id, summary):
        """Log a sent command and wait for its ack."""
        if cmd_id is None:
            self._log_event(f"Couldn't send {summary}: not connected", "err")
            return
        self.conductor.command_sent(cmd_id, time.monotonic())
        self.log_table.add_line(f"→ #{cmd_id} {summary}", ack_mark=cmd_id)

    def send_start(self):
        if self.connection.link:
            self._sent(self.connection.link.start(), "start")

    def send_stop(self):
        if self.connection.link:
            self._sent(self.connection.link.stop(), "stop")

    def send_cue(self, name, cue):
        if not self.connection.link:
            return
        cmd_id = self.connection.link.cue(**cue)
        ripple = cue.get("ripple_delay_ms") or 0
        self._sent(cmd_id, f"cue {name}: rgb{list(cue['rgb'])} ripple {ripple} ms")

    def send_tx_power(self, dbm):
        if self.connection.link:
            self._sent(self.connection.link.set_param("tx_power", dbm), f"set tx_power {dbm} dBm")

    # ================================================================= log
    def _show_log(self, entries):
        """Draw the log entries returned by ConductorState."""
        for entry in entries:
            if entry.cmd_id is None:
                self.log_table.add_line(entry.text, entry.tag)
            else:
                self.log_table.mark_ack(entry.cmd_id, entry.text, entry.tag)

    def _log_event(self, text, tag):
        self.log_table.add_line(f"— {text}", tag)

    def quit_app(self):
        self.connection.shut_down()
        self.destroy()
