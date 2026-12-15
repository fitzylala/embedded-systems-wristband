"""
Keeps the app connected to the conductor. No UI code.

ConnectionManager opens and closes the link, notices when it drops, retries, and
sends heartbeats. It tells its owner what happens through callbacks. It has no
timers of its own: the owner calls poll() often and heartbeat() every second.
"""
from __future__ import annotations

import queue
import time

from conductor_link import ConductorLink, SerialTransport
from config import RECONNECT_MS


def open_serial_link(port: str) -> ConductorLink:
    return ConductorLink(SerialTransport(port))


class ConnectionManager:
    """
    on_opened   called with no arguments when the link opens, including after a retry
    on_closed   called with no arguments when the link closes, for any reason
    on_message  called with (msg, received_at) for each JSON message
    on_raw      called with (line) for any other line
    on_log      called with (text, tag) for something worth logging; tag is "ok",
                "warn" or "err"
    open_link   opens a port and returns a link; raises OSError if it can't
    clock       returns the time in seconds; tests pass a fake one
    """

    def __init__(self, *, on_opened, on_closed, on_message, on_raw, on_log,
                 open_link=open_serial_link, clock=time.monotonic):
        self._on_opened = on_opened
        self._on_closed = on_closed
        self._on_message = on_message
        self._on_raw = on_raw
        self._on_log = on_log
        self._open_link = open_link
        self._clock = clock

        self.link: ConductorLink | None = None  # None while disconnected; use it to send
        self.want_connected = False             # True from connect() until disconnect()
        self.last_msg_at: float | None = None   # any line counts; reset on connecting
        self._port = ""
        self._retry_at = 0.0                    # used while wanted but not connected

    def toggle(self, port: str) -> None:
        """Connect, or disconnect if already connected or retrying."""
        if self.want_connected:
            self.disconnect()
        else:
            self.connect(port)

    def connect(self, port: str) -> None:
        """Open the port. If this first try fails, it is logged and not retried."""
        port = port.strip()
        if not port:
            self._on_log("Pick a port first", "err")
            return
        self._port = port
        try:
            self._open()
        except OSError as e:
            self._on_log(f"Couldn't open {port}: {e}", "err")
            return
        self.want_connected = True
        self._on_log(f"Connected to {port}", "ok")

    def disconnect(self) -> None:
        """Close the link on purpose, or stop retrying."""
        self.want_connected = False
        self._drop()
        self._on_log("Disconnected by user", "warn")

    def poll(self) -> None:
        """Pass on everything received since last time; retry if one is due."""
        if self.link:
            self._read_events()
        elif self.want_connected and self._clock() >= self._retry_at:
            self._retry()

    def heartbeat(self) -> None:
        """Tell the conductor we are still here. Call every second."""
        if self.link:
            self.link.heartbeat()

    def shut_down(self) -> None:
        """Close the link without any callbacks, for when the app is closing."""
        self.want_connected = False
        if self.link:
            self.link.close()
            self.link = None

    def _read_events(self):
        while self.link:
            try:
                kind, data, received_at = self.link.events.get_nowait()
            except queue.Empty:
                return
            if kind == "lost":
                self._drop()
                self._on_log(f"Connection lost ({data}); retrying every "
                             f"{RECONNECT_MS // 1000} s", "err")
                self._schedule_retry()
                return
            self.last_msg_at = received_at
            if kind == "msg":
                self._on_message(data, received_at)
            else:
                self._on_raw(data)

    def _retry(self):
        try:
            self._open()
        except OSError:
            self._schedule_retry()
            return
        self._on_log(f"Reconnected to {self._port}", "ok")

    def _schedule_retry(self):
        self._retry_at = self._clock() + RECONNECT_MS / 1000

    def _open(self):
        self.link = self._open_link(self._port)
        self.last_msg_at = None
        self._on_opened()

    def _drop(self):
        if self.link:
            self.link.close()
            self.link = None
        self._on_closed()
