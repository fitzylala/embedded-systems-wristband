# Host app

A laptop app that controls and monitors the **conductor** ESP32 over USB serial. The laptop never talks to the wristbands directly. It sees them through the reports the conductor forwards.

## Running it

Needs Python 3.9 or newer. Tkinter is included with the standard Windows and macOS installers. From the repository root:

```
cd host
python -m pip install -r requirements.txt
python host_app.py
```

Close any serial monitor (`idf.py monitor`, or the ESP-IDF extension's monitor) first: only one program can use the port at a time.

On startup the app connects to the conductor by itself. If several boards are plugged in, it tries each one until it finds the board that sends conductor status. If you pick a port yourself and it turns out to be a wristband, the log says so.

## Files

| File | Contents |
| --- | --- |
| `host_app.py` | Run this. It only starts the app. |
| `config.py` | Settings: timings, input ranges, number of sections and the cue presets. |
| `conductor_link.py` | The serial connection and the JSON protocol. No UI code. |
| `connection.py` | Connecting, disconnecting, noticing a dropped connection, retrying and heartbeats. No UI code. |
| `state.py` | What the app knows about the conductor and wristbands, and what to log when it changes. No UI code. |
| `ui/app.py` | The window. Passes clicks and messages between the panels, `connection.py` and `state.py`, and runs the timers. |
| `ui/` (other files) | One file per panel (`connection_bar.py`, `show_panel.py`, `cue_panel.py`, `band_table.py`, `log_table.py`), plus `card.py` (the box most panels are drawn in) and `theme.py` (colours, fonts and styles). |
| `tests/` | Unit tests for `connection.py` and `state.py`. |

`conductor_link.py` has two layers. `SerialTransport` only moves bytes over the USB port. `ConductorLink` handles the protocol and works with any transport that has `read`, `write` and `close`, so a Wi-Fi (TCP) transport could be added later without changing the UI.

The panels in `ui/` know nothing about the serial link. They report clicks through callbacks, and `ui/app.py` calls their methods to update what they show.

## Tests

The tests use a fake connection, fake messages and made-up times, so they need no board and open no window. Run them from the `host` folder:

```
python -m unittest discover tests -v
```

## The window

- **Connection bar:** port, Connect/Disconnect, and a status line: whether the conductor sees the laptop, and how long since the last message. If no `status` message arrives for 3 s it shows "conductor silent". **Larger text** (top right) makes everything bigger, e.g. for a projector.
- **Show:** Start and Stop, plus the conductor's latest status (show state, whether it sees the host, beacons and cues sent). A note underneath explains blank or grey values (not connected, waiting for the first status, or out of date).
- **Cue:** pattern, colour, lead time, sections, ripple step and duration, then Send cue. The preset buttons send ready-made cues in one click. TX power sets the conductor's transmit power, which sets how big the "venue" is for presence sensing.
- **Wristbands:** one row per wristband report: RSSI, presence state (IN green, LEAVING amber, OUT red), clock offset, missed frames and time since its last report. Rows go grey after 10 s without a report.
- **Log:** commands sent, each marked ✓ when acked, ✗ with the reason if it failed, or "no ack" after 2 s or if the connection drops first. Acks show the round-trip time, from writing the command to receiving the ack, e.g. `✓ ok (12 ms)`. Changes are logged with a time as they happen: connection lost and back, conductor silent and back, show state, the conductor losing or regaining the host, and each wristband appearing, changing state (IN, LEAVING, OUT) or going quiet. Lines that are not protocol messages (`ESP_LOG` output) are hidden unless "show raw lines" is ticked.

## Disconnects

The show does not depend on the laptop. If the app is closed or the cable is pulled:

- The conductor reports `"host": false` after 3 s and starts the built-in default show.
- The app stays open, greys out the last known data, disables the command buttons, and retries the same port every 2 s.
- When the port is back, the app reconnects by itself. On the first heartbeat the conductor stops issuing fallback cues and immediately sends status; cues already scheduled on wristbands can still play.

The app opens the port with DTR and RTS held low, so connecting or reconnecting does not reset the conductor.

Note: the conductor is powered by the same USB cable. To show the show carrying on without the laptop, power the conductor from a power bank, or simply close the app.

## Protocol

USB serial, 115200 baud, 8N1. One JSON object per line, ending in `\n`. Any line that is not a JSON object with a `"type"` field is treated as log output and ignored by the protocol.

### Laptop → conductor

Every command except `heartbeat` has an `id`, which counts up from 1 and restarts at 1 each time the app connects. The conductor answers each one with an `ack` carrying the same `id`.

| Command | Example |
| --- | --- |
| Start the show | `{"id":1,"cmd":"start"}` |
| Stop the show | `{"id":2,"cmd":"stop"}` |
| Light cue | `{"id":3,"cmd":"cue","pattern":"ripple","rgb":[0,0,255],"sections":[0,1,2,3],"delay_ms":500,"ripple_step_ms":150,"duration_ms":1000}` |
| Change a setting | `{"id":4,"cmd":"set","param":"tx_power","value":8}` |
| Heartbeat (every 1 s, no ack) | `{"cmd":"heartbeat"}` |

Cue fields:

| Field | Meaning |
| --- | --- |
| `pattern` | `off`, `solid` or `ripple`. Flash is not implemented and is rejected |
| `rgb` | Logical colour, each 0-255, before each LED backend's own correction |
| `sections` | Section numbers that play the cue, counted from 0. Section n is bit n of the CUE packet's `section_mask`. In a ripple, section n starts `n × ripple_step_ms` later |
| `delay_ms` | Lead time in milliseconds (200-10,000): the target is this far after the conductor receives the command |
| `ripple_step_ms` | Optional. Delay per section for `ripple`; defaults to 150 ms |
| `duration_ms` | Optional. How long the cue lasts; defaults to 1,000 ms |

Settings:

| `param` | `value` |
| --- | --- |
| `tx_power` | Whole dBm, 2-20. The conductor multiplies by 4 for `esp_wifi_set_max_tx_power`, which takes quarter-dBm units |

### Conductor → laptop

| Message | When | Example |
| --- | --- | --- |
| `ack` | After each command with an `id` | `{"type":"ack","id":3,"ok":true}` |
| `ack` (failed) | | `{"type":"ack","id":3,"ok":false,"error":"unknown pattern"}` |
| `status` | Every 1 s, and straight away when the host reconnects | `{"type":"status","show":"running","host":true,"beacons_sent":1520,"cues_sent":42}` |
| `band` | For each wristband STATUS reply received | `{"type":"band","dev":"A3F2","rssi":-58,"state":"IN","offset_us":140,"missed":0}` |

- `host` is `false` when no heartbeat has arrived for 3 s.
- `dev` is the wristband's 2-byte `device_id` as 4 hex digits.
- `state` is `IN`, `LEAVING` or `OUT` (`proto_presence_t`).

### Implementation notes

The default show cycles through red, green and blue solid cues across all sections, changing colour every second. Start runs this loop; Stop stops issuing it and sends an off cue. A previously scheduled cue cannot be cancelled by the current radio protocol and may still run later. Confirm the demonstration sequence with the lead.

An `ack` confirms that the command was accepted for broadcast, not that any wristband received or displayed it. A cue may be rejected when the broadcaster is busy. `beacons_sent` counts beacons accepted by ESP-NOW, and `cues_sent` counts cues whose first transmission was accepted. ESP-NOW broadcast provides no delivery confirmation. Requested TX power is in whole dBm; the radio may use a supported hardware power level near the request.

A beacon requests status once per second. Replies are randomly delayed by up to 80 ms, so some may collide or be lost. Device IDs use the last two MAC bytes and can collide; they are suitable only for the small demo. Offset and missed-frame reports contain the low 32 and 16 bits respectively. The interface accepts sections 0-31, while the current window offers checkboxes for sections 0-3.
