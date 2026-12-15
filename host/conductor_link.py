"""
Connection to the conductor ESP32 and the host protocol it speaks.

The laptop talks only to the conductor, over USB serial at 115200 baud, one JSON
object per line (see README.md and docs/wristband-spec.md, "Protocols").

This module has no UI code. It is split in two layers:

  SerialTransport  moves raw bytes over the USB serial port. A different
                   transport (e.g. TCP over Wi-Fi) only needs the same
                   read / write / close methods.
  ConductorLink    the protocol: turns bytes into lines, lines into messages,
                   and builds the JSON commands.

Threading: ConductorLink runs one background thread that reads the port and
puts every received line on `events`, a thread-safe queue. The UI thread takes
items off that queue, so it never blocks waiting for the board.
"""
from __future__ import annotations

import json
import queue
import re
import threading
import time

import serial
import serial.tools.list_ports

BAUD = 115200

# Light patterns and presence states, matching proto_pattern_t and
# proto_presence_t in firmware/components/protocol/include/protocol.h.
PATTERNS = ("off", "solid", "ripple")
STATES = ("IN", "LEAVING", "OUT")

# ESP_LOG colours its output with ANSI escape codes such as "\x1b[0;32m".
_ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")

# A line longer than this without a newline is not protocol traffic.
_MAX_LINE = 4096


# ------------------------------------------------------------------ ports
def list_ports() -> list[str]:
    """Names of all serial ports on this computer, e.g. ["COM3", "COM5"]."""
    return sorted(p.device for p in serial.tools.list_ports.comports())


def find_board_port() -> str:
    """The first port that looks like a Firebeetle (CH340 USB-serial chip), or ""."""
    for p in serial.tools.list_ports.comports():
        if "CH340" in (p.description or "") or p.vid == 0x1A86:
            return p.device
    return ""


# -------------------------------------------------------------- transport
class SerialTransport:
    """Raw bytes over a USB serial port. Errors are raised as OSError."""

    def __init__(self, port: str, baud: int = BAUD):
        s = serial.Serial()
        s.port, s.baudrate = port, baud
        s.timeout = 0.2        # read() returns b"" after this, so the thread can stop
        s.write_timeout = 1.0  # a stuck write fails instead of freezing the UI
        # Opening a port normally pulses DTR/RTS, which resets the ESP32.
        # Holding them low means connecting never restarts the conductor's show.
        s.dtr = s.rts = False
        s.open()
        self._s = s
        self.name = port

    def read(self) -> bytes:
        """Whatever bytes have arrived, or b"" after the timeout."""
        return self._s.read(self._s.in_waiting or 1)

    def write(self, data: bytes) -> None:
        self._s.write(data)

    def close(self) -> None:
        self._s.close()


# --------------------------------------------------------------- protocol
class ConductorLink:
    """
    The host protocol over one transport.

    Items put on `events` are (kind, data, t), where t is time.monotonic() when
    the line arrived (so reply times are not skewed by how often the UI checks):
      ("msg", dict, t)   a JSON message from the conductor (has a "type" field)
      ("raw", str, t)    any other line, e.g. ESP_LOG output
      ("lost", str, t)   the connection failed; the link is finished, make a new one

    Command methods return the command's id (used to match its ack), or None
    if the connection has already failed.
    """

    def __init__(self, transport):
        self.transport = transport
        self.events: queue.Queue = queue.Queue()
        self._lock = threading.Lock()  # one writer at a time; ids stay in send order
        self._next_id = 1
        self._closing = threading.Event()
        self._lost = False
        self._reader = threading.Thread(target=self._read_loop, name="conductor-reader",
                                        daemon=True)
        self._reader.start()

    # -- receiving (background thread)
    def _read_loop(self):
        buf = b""
        while not self._closing.is_set():
            try:
                chunk = self.transport.read()
            except OSError as e:
                self._report_lost(e)
                return
            if not chunk:
                continue
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                self._handle_line(line)
            if len(buf) > _MAX_LINE:
                self._handle_line(buf)
                buf = b""

    def _handle_line(self, raw: bytes):
        t = time.monotonic()
        text = _ANSI.sub("", raw.decode("utf-8", errors="replace")).strip()
        if not text:
            return
        if text.startswith("{"):
            try:
                msg = json.loads(text)
            except ValueError:
                msg = None
            if isinstance(msg, dict) and "type" in msg:
                self.events.put(("msg", msg, t))
                return
        self.events.put(("raw", text, t))

    def _report_lost(self, err):
        """Post one "lost" event, unless we are closing on purpose."""
        if self._closing.is_set():
            return
        with self._lock:
            if self._lost:
                return
            self._lost = True
        self.events.put(("lost", str(err) or type(err).__name__, time.monotonic()))

    # -- sending (called from the UI thread)
    def _send(self, obj: dict) -> bool:
        line = json.dumps(obj, separators=(",", ":")) + "\n"
        try:
            self.transport.write(line.encode())
            return True
        except OSError as e:
            self._report_lost(e)
            return False

    def _command(self, cmd: str, **fields) -> int | None:
        """Send {"id":N,"cmd":cmd,...} and return N."""
        with self._lock:
            if self._lost:
                return None
            cmd_id = self._next_id
            self._next_id += 1
        return cmd_id if self._send({"id": cmd_id, "cmd": cmd, **fields}) else None

    def start(self) -> int | None:
        return self._command("start")

    def stop(self) -> int | None:
        return self._command("stop")

    def cue(self, pattern: str, rgb, sections, delay_ms: int,
            ripple_step_ms: int | None = None, duration_ms: int | None = None) -> int | None:
        """
        Ask the conductor to broadcast a light cue.

        pattern   one of PATTERNS
        rgb       (r, g, b), each 0-255
        sections  section numbers that play it, counted from 0 (bit n of section_mask)
        delay_ms  lead time: the cue plays this long after the conductor receives it
        ripple_step_ms, duration_ms  optional; the conductor uses its defaults if omitted
        """
        if pattern not in PATTERNS:
            raise ValueError(f"unknown pattern {pattern!r}")
        if len(rgb) != 3 or any(not isinstance(c, int) or not 0 <= c <= 255 for c in rgb):
            raise ValueError("rgb must have three values from 0 to 255")
        if not sections or any(not isinstance(s, int) or not 0 <= s <= 31 for s in sections):
            raise ValueError("sections must contain values from 0 to 31")
        if not isinstance(delay_ms, int) or not 200 <= delay_ms <= 10000:
            raise ValueError("delay_ms must be 200 to 10000")
        for value in (ripple_step_ms, duration_ms):
            if value is not None and (not isinstance(value, int) or not 0 <= value <= 65535):
                raise ValueError("step and duration must be 0 to 65535")
        fields = {
            "pattern": pattern,
            "rgb": [int(c) for c in rgb],
            "sections": sorted(set(int(s) for s in sections)),
            "delay_ms": int(delay_ms),
        }
        if ripple_step_ms is not None:
            fields["ripple_step_ms"] = int(ripple_step_ms)
        if duration_ms is not None:
            fields["duration_ms"] = int(duration_ms)
        return self._command("cue", **fields)

    def set_param(self, param: str, value) -> int | None:
        """Change a conductor setting, e.g. set_param("tx_power", 8) for 8 dBm."""
        return self._command("set", param=param, value=value)

    def heartbeat(self) -> bool:
        """Tell the conductor the host is still here. Sent every second; no reply."""
        return self._send({"cmd": "heartbeat"})

    def close(self):
        self._closing.set()
        try:
            self.transport.close()
        except OSError:
            pass
        self._reader.join(timeout=1.0)
