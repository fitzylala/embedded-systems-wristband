"""Settings for the host app: timings, input ranges and cue presets."""

POLL_MS = 50
HEARTBEAT_MS = 1000
REFRESH_MS = 250
RECONNECT_MS = 2000
STATUS_TIMEOUT_S = 3.0         # no status this long: "conductor silent"
ACK_TIMEOUT_S = 2.0            # no ack this long: "no ack"
BAND_STALE_S = 10.0            # wristband row greyed after this long
LOG_MAX_LINES = 500
LARGE_TEXT_FACTOR = 1.35       # "Larger text" button, e.g. for a projector

TX_POWER_RANGE = (2, 20)       # dBm
LEAD_RANGE = (200, 10000)      # ms
U16_RANGE = (0, 65535)         # ripple delay and duration are uint16 in the CUE packet

# One-click cues for the demo. Each is passed straight to ConductorLink.cue().
PRESETS = [
    ("Blue ripple", dict(rgb=(0, 0, 255), delay_ms=500, ripple_delay_ms=1000, duration_ms=1000)),
    ("White solid", dict(rgb=(255, 255, 255), delay_ms=500, duration_ms=3000)),
    ("All off", dict(rgb=(0, 0, 0), delay_ms=300, duration_ms=0)),
]
