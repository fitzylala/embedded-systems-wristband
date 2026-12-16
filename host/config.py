"""Settings for the host app: timings, input ranges."""

POLL_MS = 50
HEARTBEAT_MS = 1000
REFRESH_MS = 250
RECONNECT_MS = 2000
STATUS_TIMEOUT_S = 3.0         # no status this long: "conductor silent"
ACK_TIMEOUT_S = 2.0            # no ack this long: "no ack"
BAND_STALE_S = 10.0            # wristband row greyed after this long
LOG_MAX_LINES = 500

TX_POWER_RANGE = (2, 20)       # dBm
LEAD_RANGE = (200, 10000)      # ms
U16_RANGE = (0, 65535)         # ripple delay and duration are uint16 in the CUE packet
DURATION_RANGE = (100, 65535)  # per cue row; the minimum stops a loop flooding the link

_RED, _GREEN, _BLUE, _OFF = (255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 0, 0)
_RAINBOW = (_RED, (255, 127, 0), (255, 255, 0), _GREEN, _BLUE, (139, 0, 255))

# Demo presets: (button text, loop, cue rows). A row is (rgb, duration_ms, ripple_delay_ms).
PRESETS = [
    ("RGB flash loop", True,
     [row for colour in (_RED, _GREEN, _BLUE) for row in ((colour, 300, 0), (_OFF, 200, 0))]),
    ("RGB ripple loop", True, [(c, 1000, 1000) for c in (_RED, _GREEN, _BLUE)]),
    ("Rainbow ripple loop", True, [(c, 600, 1000) for c in _RAINBOW]),
    ("Blue ripple", False, [(_BLUE, 1000, 1000)]),
    ("White solid", False, [((255, 255, 255), 3000, 0)]),
]
