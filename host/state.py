"""
What the host app knows about the conductor and the wristbands. No UI code.

ConductorState takes in the conductor's messages and returns the lines to log.
It never reads the clock: every method that needs the time takes `now` (seconds,
from time.monotonic()), so tests can use any times they like.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import Any, NamedTuple

from config import ACK_TIMEOUT_S, BAND_STALE_S, STATUS_TIMEOUT_S

# Log colour for each presence state.
STATE_LOG_TAGS = {"IN": "ok", "LEAVING": "warn", "OUT": "err"}


class LogEntry(NamedTuple):
    """
    Something to log. `tag` is "ok", "warn", "err" or None. If `cmd_id` is set, the
    text goes on the end of that command's line instead of on a new line.
    """
    text: str
    tag: str | None
    cmd_id: int | None = None


@dataclass
class Band:
    """The latest report from one wristband."""
    state: str
    rssi: Any
    offset_us: Any
    missed: Any
    seen_at: float
    stale: bool = False  # no report for BAND_STALE_S, and that has been logged


class ConductorState:
    def __init__(self):
        self.is_connected = False
        self.connected_at = 0.0
        self.last_status_at: float | None = None  # since connecting
        self.silent = False                  # status stopped, and that has been logged
        self.status: dict = {}               # latest status message
        self.last_show: str | None = None
        self.host_seen: bool | None = None   # conductor's "host" field
        self.pending: dict[int, float] = {}  # command id -> time sent, until acked
        self.bands: dict[str, Band] = {}     # by device id

    # -- told by the app
    def connected(self, now: float) -> None:
        self.is_connected = True
        self.connected_at = now
        self.last_status_at = None
        self.silent = False

    def disconnected(self) -> list[LogEntry]:
        """
        Give up on commands still waiting for an ack. Ids restart at 1 on the next
        connection, so an old command must not be matched to a new one's ack.
        """
        self.is_connected = False
        self.host_seen = None
        log = [LogEntry("  no ack", "warn", cmd_id) for cmd_id in self.pending]
        self.pending.clear()
        return log

    def command_sent(self, cmd_id: int, now: float) -> None:
        self.pending[cmd_id] = now

    def handle(self, msg: dict, now: float) -> list[LogEntry]:
        """Take in one message that arrived at `now`."""
        kind = msg.get("type")
        if kind == "status":
            return self._handle_status(msg, now)
        if kind == "band":
            return self._handle_band(msg, now)
        if kind == "ack":
            return self._handle_ack(msg, now)
        return [LogEntry(f"← {msg}", "warn")]

    def tick(self, now: float) -> list[LogEntry]:
        """Notice what has not arrived in time. Call a few times a second."""
        log = []
        if self.is_connected and not self.silent and self.since_status(now) > STATUS_TIMEOUT_S:
            self.silent = True
            if self.last_status_at is None:
                log.append(_event(f"No status from the conductor {STATUS_TIMEOUT_S:.0f} s "
                                  f"after connecting", "warn"))
            else:
                log.append(_event(f"Conductor went silent: no status for "
                                  f"{STATUS_TIMEOUT_S:.0f} s", "warn"))

        for cmd_id, sent_at in list(self.pending.items()):
            if now - sent_at > ACK_TIMEOUT_S:
                del self.pending[cmd_id]
                log.append(LogEntry("  no ack", "warn", cmd_id))

        if self.is_connected:
            for dev, band in self.bands.items():
                # A blank id has no row in the table, so it cannot go stale.
                if dev and not band.stale and now - band.seen_at > BAND_STALE_S:
                    band.stale = True
                    log.append(_event(f"Wristband {dev} stopped reporting", "warn"))
        return log

    def since_status(self, now: float) -> float:
        """Seconds since the last status, or since connecting if there has been none."""
        return now - (self.connected_at if self.last_status_at is None else self.last_status_at)

    # -- one method per message type
    def _handle_status(self, msg, now):
        log = []
        self.last_status_at = now
        if self.silent:
            self.silent = False
            log.append(_event("Conductor status is back", "ok"))

        show = msg.get("show")
        if show is not None and show != self.last_show:
            if self.last_show is not None:
                log.append(_event(f"Show: {self.last_show} → {show}", None))
            self.last_show = show

        host = msg.get("host")
        if not (isinstance(host, (int, float)) and host in (True, False)):
            host = None  # missing or malformed: treat as unknown
        if host is False and self.host_seen is not False:
            log.append(_event("Conductor reports it cannot hear the host", "warn"))
        elif host is True and self.host_seen is False:
            log.append(_event("Conductor hears the host again", "ok"))
        self.host_seen = host
        self.status = {**msg, "host": host}
        return log

    def _handle_band(self, msg, now):
        log = []
        dev = device_id(msg)
        state = str(msg.get("state", "?"))
        rssi = msg.get("rssi", "–")
        old = self.bands.get(dev)
        if old is None:
            log.append(_event(f"Wristband {dev} reporting: {state}, {rssi} dBm",
                              STATE_LOG_TAGS.get(state)))
        elif state != old.state:
            log.append(_event(f"Wristband {dev}: {old.state} → {state} ({rssi} dBm)",
                              STATE_LOG_TAGS.get(state)))
        elif old.stale:
            log.append(_event(f"Wristband {dev} reporting again", "ok"))
        self.bands[dev] = Band(state, rssi, msg.get("offset_us"), msg.get("missed", "–"), now)
        return log

    def _handle_ack(self, msg, now):
        cmd_id = msg.get("id")
        # Only a real int can match: a list is unhashable, and True would match id 1.
        sent_at = self.pending.pop(cmd_id, None) if type(cmd_id) is int else None
        if sent_at is None:
            return [LogEntry(f"← ack for unknown command #{cmd_id}", "warn")]
        # Round trip: command written to the port -> ack line received.
        ms = f"({(now - sent_at) * 1000:.0f} ms)"
        if msg.get("ok"):
            return [LogEntry(f"  ✓ ok {ms}", "ok", cmd_id)]
        return [LogEntry(f"  ✗ {msg.get('error', 'failed')} {ms}", "err", cmd_id)]


def device_id(msg: dict) -> str:
    """The key in ConductorState.bands for a band message."""
    return str(msg.get("dev", "?"))


def _event(text, tag):
    return LogEntry(f"— {text}", tag)
