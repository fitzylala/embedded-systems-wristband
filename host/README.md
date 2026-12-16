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
| `config.py` | Settings: timings, input ranges and demo presets. |
| `conductor_link.py` | The serial connection and the JSON protocol. No UI code. |
| `connection.py` | Connecting, disconnecting, noticing a dropped connection, retrying and heartbeats. No UI code. |
| `state.py` | What the app knows about the conductor and wristbands, and what to log when it changes. No UI code. |
| `ui/app.py` | The window. Passes clicks and messages between the panels, `connection.py` and `state.py`, and runs the timers. |
| `ui/` (other files) | One file per panel (`connection_bar.py`, `cue_panel.py`, `preset_bar.py`, `band_table.py`, `log_table.py`), plus `card.py` (the box most panels are drawn in) and `theme.py` (colours, fonts and styles). |
| `tests/` | Unit tests for `connection.py` and `state.py`. |

`conductor_link.py` has two layers. `SerialTransport` only moves bytes over the USB port. `ConductorLink` handles the protocol and works with any transport that has `read`, `write` and `close`, so a Wi-Fi (TCP) transport could be added later without changing the UI.

The panels in `ui/` know nothing about the serial link. They report clicks through callbacks, and `ui/app.py` calls their methods to update what they show.

## Tests

The tests use a fake connection, fake messages and made-up times, so they need no board and open no window. Run them from the `host` folder:

```
python -m unittest discover tests -v
```

## The window

- **Connection bar:** port, Connect/Disconnect, and a status line: whether the conductor sees the laptop, and how long since the last message. If no `status` message arrives for 3 s it shows "conductor silent".
- **Demo presets:** the sidebar. A click replaces the cue rows with the preset's, sets Loop and sends it. The presets are listed in `config.py`.
- **Cues:** one row per cue: colour, duration and ripple delay. **+ Add cue** adds a row and ✕ removes one. **Send** plays the rows in order, sending each when the one before has had its duration; the lead time applies to all of them. With **Loop** ticked it starts again after the last row until **Stop**, which also turns the lights off. Edits to the rows take effect at the next Send. TX power sets the conductor's transmit power, which sets how big the "venue" is for presence sensing.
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
| Light cue | `{"id":3,"cmd":"cue","rgb":[0,0,255],"delay_ms":500,"ripple_delay_ms":1000,"duration_ms":1000}` |
| Change a setting | `{"id":4,"cmd":"set","param":"tx_power","value":8}` |
| Heartbeat (every 1 s, no ack) | `{"cmd":"heartbeat"}` |

Cue fields:

| Field | Meaning |
| --- | --- |
| `rgb` | Logical colour, each 0-255, before each LED backend's own correction |
| `delay_ms` | Lead time in milliseconds (200-10,000): the target is this far after the conductor receives the command |
| `ripple_delay_ms` | Optional. Spread of start times, in ms, from the wristband nearest the conductor to the farthest, judged by signal strength. Defaults to 0: everyone starts together |
| `duration_ms` | Optional. How long the colour shows; defaults to 1,000 ms. 0 turns the lights off |

Settings:

| `param` | `value` |
| --- | --- |
| `tx_power` | Whole dBm, 2-20. The conductor multiplies by 4 for `esp_wifi_set_max_tx_power`, which takes quarter-dBm units |

### Conductor → laptop

| Message | When | Example |
| --- | --- | --- |
| `ack` | After each command with an `id` | `{"type":"ack","id":3,"ok":true}` |
| `ack` (failed) | | `{"type":"ack","id":3,"ok":false,"error":"invalid rgb"}` |
| `status` | Every 1 s, and straight away when the host reconnects | `{"type":"status","show":"running","host":true,"beacons_sent":1520,"cues_sent":42}` |
| `band` | For each wristband STATUS reply received | `{"type":"band","dev":"A4CF1200A3F2","rssi":-58,"state":"IN","offset_us":140,"missed":0}` |

- `host` is `false` when no heartbeat has arrived for 3 s.
- `dev` is the wristband's MAC address as 12 hex digits: the sender address of its STATUS packet, which carries no ID of its own.
- `state` is `IN`, `LEAVING` or `OUT` (`proto_presence_t`).

### Implementation notes

The default show cycles through red, green and blue solid cues for every wristband, changing colour every second. Start runs this loop; Stop stops issuing it and sends an off cue (a cue with a duration of 0). A previously scheduled cue cannot be cancelled by the current radio protocol and may still run later. Confirm the demonstration sequence with the lead.

An `ack` confirms that the command was accepted for broadcast, not that any wristband received or displayed it. A cue may be rejected when the broadcaster is busy. `beacons_sent` counts beacons accepted by ESP-NOW, and `cues_sent` counts cues whose first transmission was accepted. ESP-NOW broadcast provides no delivery confirmation. Requested TX power is in whole dBm; the radio may use a supported hardware power level near the request.

A beacon requests status once per second. Replies are randomly delayed by up to 80 ms, so some may collide or be lost. Offset and missed-frame reports contain the low 32 and 16 bits respectively.
