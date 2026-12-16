# Host app

A laptop app that controls and monitors the **conductor** ESP32 over USB serial. It never talks to the wristbands directly: it sees them through the reports the conductor forwards.

![The host app connected to the conductor, with one wristband reporting](../docs/host-app.png)

## Running it

You need Python 3.9 or newer with Tkinter, which the standard Windows and macOS installers include. From the repository root:

```
cd host
python -m pip install -r requirements.txt
python host_app.py
```

Close any serial monitor first, because only one program can use the port at a time.

The app finds and connects to the conductor by itself. If several boards are plugged in, it tries each one until it finds the conductor. If you pick a port yourself and it is a wristband, the app says so in the log and disconnects.

## Using it

| Panel | What it does |
| --- | --- |
| **Connection bar** | Choose a port, connect or disconnect, and see whether the conductor is responding. |
| **Demo presets** | One click loads a ready-made set of cues and plays it. Presets are defined in `config.py`. |
| **Cues** | Build and play your own sequence of cues, and set the conductor's transmit power. |
| **Wristbands** | Each wristband's signal strength (RSSI), presence state, clock offset, missed frames and time since its last report. Rows go grey after 10 s without a report. |
| **Log** | Commands sent and their results, plus connection, show and wristband changes. |

### Playing cues

Each row is one cue, with a colour, a duration and a ripple delay.

- **Send** plays the rows in order. Each cue is sent when the previous one's duration is over.
- **Loop** repeats the sequence until you press **Stop**.
- **Stop** ends the sequence and turns the lights off.
- **Lead** is how far ahead each cue is scheduled, so that it reaches every wristband before its start time.
- **Ripple** spreads out the start times: wristbands nearest the conductor light first. 0 means they all start together.

Changes to the rows take effect the next time you press Send.

**TX power** sets how strongly the conductor transmits. Lower power makes the "venue" smaller, so wristbands go out of range sooner.

### Wristband states

| State | Meaning |
| --- | --- |
| `IN` (green) | In range and playing cues. |
| `LEAVING` (amber) | The signal is weak or lost. The wristband still plays cues for now. |
| `OUT` (red) | Out of range. The lights stay off until the wristband returns. |

### Reading the log

| Mark | Meaning |
| --- | --- |
| `✓ ok (12 ms)` | The conductor accepted the command. The time is the round trip. |
| `✗` and a reason | The conductor refused the command. |
| `no ack` | No reply within 2 s, or the connection dropped first. |

Tick **show raw lines** to see the conductor's own log output as well.

## If the laptop disconnects

The show does not depend on the laptop. If the app is closed or the cable is pulled:

1. After 3 s without a heartbeat, the conductor starts its built-in show: red, green and blue, one second each.
2. If the app is still open, it stops the current sequence, greys out the last known data and retries the same port every 2 s.
3. When the app reconnects, the built-in show stops and you can send cues again.

Connecting does not reset the conductor, because the app holds DTR and RTS low.

The USB cable also powers the conductor. To demonstrate a disconnect, either close the app or power the conductor from a power bank before pulling the cable.

## Protocol

USB serial at 115200 baud, 8N1, with one JSON object per line. Lines that are not JSON objects with a `"type"` field are treated as log output.

### Laptop to conductor

| Command | Example |
| --- | --- |
| Play a cue | `{"id":1,"cmd":"cue","rgb":[0,0,255],"delay_ms":500,"ripple_delay_ms":1000,"duration_ms":1000}` |
| Set transmit power | `{"id":2,"cmd":"set","param":"tx_power","value":8}` |
| Start the built-in show | `{"id":3,"cmd":"start"}` |
| Stop the built-in show | `{"id":4,"cmd":"stop"}` |
| Heartbeat, every 1 s | `{"cmd":"heartbeat"}` |

Every command except `heartbeat` has an `id`, and the conductor replies with an `ack` carrying the same `id`. IDs restart at 1 each time the app connects. The window has no controls for `start` and `stop`: its Stop button sends an off cue instead.

| Field | Range | Meaning |
| --- | --- | --- |
| `rgb` | 0-255 each | Red, green and blue. |
| `delay_ms` | 200-10000 | Lead time: the cue plays this long after the conductor receives it. |
| `ripple_delay_ms` | 0-65535, optional | Extra delay for the farthest wristband, judged by signal strength. Nearer wristbands wait less. Default 0. |
| `duration_ms` | 0-65535, optional | How long the colour shows. 0 turns the lights off. Default 1000. |
| `value` for `tx_power` | 2-20 | Transmit power in whole dBm. The radio may use the nearest level it supports. |

### Conductor to laptop

| Message | Sent | Example |
| --- | --- | --- |
| `ack` | After each command with an `id` | `{"type":"ack","id":1,"ok":true}` |
| `ack` (refused) | After an invalid command, or when the cue queue is busy | `{"type":"ack","id":1,"ok":false,"error":"invalid rgb"}` |
| `status` | Every 1 s, and when the laptop reconnects | `{"type":"status","show":"running","host":true,"beacons_sent":1520,"cues_sent":42}` |
| `band` | When a wristband reports, about once a second | `{"type":"band","dev":"A4CF1200A3F2","rssi":-58,"state":"IN","offset_us":140,"missed":0}` |

- `host` is `false` after 3 s without a heartbeat.
- `dev` is the wristband's MAC address.
- `state` is `IN`, `LEAVING` or `OUT`.
- `offset_us` and `missed` are the low 32 and 16 bits of the wristband's full values.

### Limits

- **An `ack` does not mean the lights came on.** It means the conductor accepted the command. Cues are broadcast, so wristbands do not confirm them.
- **A cue cannot be cancelled once it is sent.** The Stop button's off cue is timed to play after any cues already sent.
- **Some wristband reports may be lost.** Wristbands reply at a random time within 80 ms to make collisions less likely.

## Code

| File | Contents |
| --- | --- |
| `host_app.py` | Starts the app. |
| `config.py` | Timings, input ranges and demo presets. |
| `conductor_link.py` | The serial port and the JSON protocol. |
| `connection.py` | Finding the conductor, reconnecting and heartbeats. |
| `state.py` | What the app knows about the conductor and wristbands, and what to log when it changes. |
| `ui/app.py` | The main window, which connects the panels to the rest of the app. |
| `ui/` (other files) | One file per panel, plus `card.py` (the panel box) and `theme.py` (colours and fonts). |
| `tests/` | Unit tests for `connection.py` and `state.py`. |

The UI is separate from the serial code. Panels report clicks through callbacks, and only `ui/app.py` passes them on. Inside `conductor_link.py`, `SerialTransport` moves the bytes and `ConductorLink` handles the protocol, so another transport such as Wi-Fi could be added without changing the UI.

## Tests

The tests need no board and open no window. From the `host` folder:

```
python -m unittest discover tests -v
```
