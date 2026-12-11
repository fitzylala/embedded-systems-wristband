# Concert Wristband System: Project Spec

Dec 10, 2026 · @Skye Fitzpatrick

## Overview

We are building a scaled-down version of synchronised concert wristbands. A conductor ESP32 broadcasts timed light cues, and every wristband in range lights up in sync, including section-by-section ripples, so the crowd acts as one screen.

The project is for CS4447 Embedded Real-Time Systems (40% of the embedded systems subject, 16% of the module). It runs FreeRTOS on ESP-IDF on the Firebeetle-ESP32, written in C. The interview and demo are on Thursday 17 December 2026.

**What each wristband does**

- Receives beacons and light cues from the conductor over ESP-NOW broadcast.
- Keeps its clock synchronised to the conductor and plays each cue at its scheduled time.
- Senses whether it is inside the venue from the signal strength (RSSI) of the conductor's beacons, and switches its LEDs off when it leaves.

**What we will show in the demo**

1. A laptop host app sends a cue; the conductor broadcasts it and 2-3 wristbands light up together.
2. A ripple runs across the wristbands by section.
3. A wristband on battery power is walked out of the room and goes dark, then lights again on return.
4. Logic analyser traces show the sync skew between two wristbands and that render deadlines hold while a low-priority task is overloaded.
5. The laptop is unplugged and the show keeps running; on reconnect, status resumes.

## System architecture

The laptop gives orders over USB serial, the conductor ESP32 turns them into timed broadcasts, and the wristbands only listen, apart from short status replies when asked.

&#91;embedded content: system architecture · host, conductor, wristbands\]

Solid arrows carry every show; dashed ones are optional (status replies and cloud telemetry), so nothing real-time depends on them.

**Why ESP-NOW broadcast**

- Built into the ESP32: no extra hardware, no access point, no pairing.
- True broadcast: the conductor never needs to know how many wristbands exist, which is what lets the design scale from 3 to 50,000.
- About 1 ms latency and up to about 250 bytes per packet, enough for any cue.
- Every received packet reports its RSSI, which gives presence sensing for free.

Alternatives considered: infrared from a stage transmitter (closest to some commercial wristbands, but needs IR hardware and line of sight), BLE advertising (tens of ms of jitter), Wi-Fi UDP (every device must join an access point) and the MQTT cloud broker (hundreds of ms of variable delay).

**Why a conductor board instead of the laptop**

- A laptop cannot send ESP-NOW packets.
- A desktop OS can pause a program for 10-50 ms; the beacons are the shared clock and must be steady.
- The show keeps running if the laptop crashes or is unplugged, which meets the spec's disconnect requirement.
- It mirrors real productions, where the operator console is separate from the transmitters.

**One firmware, two roles.** Conductor and wristband share one codebase; the role is set at build time by a Kconfig option.

## Hardware and wiring

Each wristband has one of two LED types: three PWM-driven LEDs (red, green, blue) acting as one RGB LED, or a DFRobot Gravity Digital RGB LED module (addressable, WS2812-type). A team can mix both types. Every board also has a debug pin for the logic analyser. The conductor needs no extra wiring beyond USB.

| Item | Qty | Purpose |
| --- | --- | --- |
| Firebeetle ESP32 (V4.0) | 4 (minimum 3) | 1 conductor + 2-3 wristbands |
| 5 mm LEDs: red, green, blue | 3 per discrete-LED wristband | Actuator; mixed into any colour with PWM |
| Resistors, 220 Ω | 3+ per discrete-LED wristband | Current limiting; 2-3 in parallel for green and blue |
| DFRobot Gravity Digital RGB LED module (V1.0) | 1 per module wristband | Actuator, alternative to the discrete LEDs; one data pin, colour sent as 24-bit values |
| Breadboard, F-to-M and M-to-M jumpers | 1 set per board | From the Arduino kit |
| Micro-USB cable | 1 per board | Flash, power, serial to laptop |
| LiPo battery or USB power bank | 1-2 | Untethered wristband for the walk-out demo |
| Logic analyser (8-ch USB) or oscilloscope | 1, borrowed | Timing evidence |
| WS2812 LED strip (optional) | \~8 pixels per wristband | Stretch: each pixel is a "seat" for a visible ripple |

**Pin map (all boards)**

| Firebeetle pin | Wire colour | Connects to |
| --- | --- | --- |
| IO25 / D2 | Orange | Discrete: 220 Ω → red LED → GND. Module: module data (signal) pin |
| IO26 / D3 | Green | Discrete only: \~110 Ω (2 × 220 Ω in parallel) → green LED → GND |
| IO27 / D4 | Blue | Discrete only: \~73-110 Ω (2-3 × 220 Ω in parallel) → blue LED → GND |
| 3V3 | Red | Module only: module VCC |
| DO / IO4 | Yellow or white | Debug/timing pin → logic analyser |
| GND | Black | Breadboard − rail, analyser ground |

**Wiring rules**

- LED long leg (anode) towards the resistor, short leg (flat edge) to the − rail.
- Every ground jumper goes into the same column of the same rail.
- Never use IO1/TXD or IO3/RXD (USB serial), strapping pins IO0, IO2, IO5, IO12, IO15, flash pins IO6-IO11, or input-only IO34-IO39.
- Blue and green LEDs need about 3 V, so they run dim at 220 Ω from a 3.3 V pin; parallel resistors fix this. Colour balance is finished in software with per-channel gain.
- The module's data line reuses IO25, so both board types use the same pin map and no extra GPIO is needed. Confirm on the DFRobot wiki that the module runs from 3.3 V supply and logic before wiring.

**LED backends**

The `leds` component has one interface (`leds_init()`, `leds_set_rgb(r, g, b)`, `leds_off()`) with two backends behind it. The rest of the firmware never knows which LED type a board has.

| Backend | Driver | Pins | Colour correction |
| --- | --- | --- | --- |
| Discrete (default) | LEDC PWM, 3 channels | IO25, IO26, IO27 | Per-channel gain for dim green and blue |
| Addressable module | RMT via Espressif's `led_strip` component | IO25 | Own gain and brightness limit (the module is much brighter) |

- Each board's LED type is chosen at build time by a Kconfig option (**Wristband project → LED type**, default discrete). Only the selected backend is used, and the choice guarantees exactly one, since both types use IO25.
- The option only appears when the role is wristband; the conductor has no LEDs.
- Cues carry logical colours; each backend applies its own correction so a ripple looks the same across mixed boards. Tune both against each other side by side.
- Only the render task updates the LEDs. An update to the module is a timed transfer, not a duty-cycle write, so it must not be called from an ISR.
- Test cues on at least one board of each type before the demo.

## Wristband firmware

The wristband runs four application tasks plus an optional load generator, one hardware-timer ISR, and five queues. Render has the highest priority because a late frame is the only failure the audience can see.

**Tasks**

| Task | Priority | Trigger | Core | Stack (start, tune from high-water mark) | Responsibility |
| --- | --- | --- | --- | --- | --- |
| Render | 10 | Periodic, 20 ms (`vTaskDelayUntil`) | 1 | 3072 B | Draws each LED frame; starts cues when the synced clock reaches their time; obeys presence state; toggles debug pin IO4 |
| Radio / sync | 8 | Event: `rx_queue` | 1 | 4096 B | Decodes packets; beacons update the clock offset and RSSI mailbox; cues are de-duplicated and queued for render |
| Presence | 6 | Event: task notification from timer ISR, every 100 ms | 1 | 2048 B | Smooths RSSI, counts missed beacons, runs the IN / LEAVING / OUT state machine |
| Status / config | 2 | Periodic, 1 s, plus serial commands | 0 or 1 | 4096 B | Commands in (set section/seat in NVS, query status, toggle load); status out (RSSI, offset, missed frames, state) |
| Load generator (test only) | 1 | Toggled by serial command | 1 | 2048 B | Burns CPU to prove render deadlines still hold under overload |

ESP-IDF's own Wi-Fi task runs at priority 23 on core 0. Pinning our real-time tasks to core 1 leaves the radio stack on core 0 (the spec's stretch goal).

**ISR**

- A `gptimer` alarm fires every 100 ms.
- The ISR only calls `vTaskNotifyGiveFromISR()` to wake the presence task, then returns. It is placed in IRAM.
- The ESP-NOW receive callback is not an ISR: it runs in the Wi-Fi task. It only copies the packet, RSSI and receive timestamp (`esp_timer_get_time()`) into `rx_queue`.

**Queues**

| Queue | From → to | Contents | Length |
| --- | --- | --- | --- |
| `rx_queue` | ESP-NOW callback → radio/sync | Raw packet, RSSI, receive time | 8 |
| `cue_queue` | Radio/sync → render | Decoded cue with target time | 8 |
| `rssi_mailbox` | Radio/sync → presence | Latest beacon RSSI and time (`xQueueOverwrite`) | 1 |
| `presence_queue` | Presence → render | PRESENCE\_IN / PRESENCE\_OUT | 4 |
| `status_queue` | All tasks → status/config | Counters and state for reporting | 16 |

The bi-directional exchange required by the spec is the status/config task: commands arrive from serial and change configuration, and status flows back out.

## Conductor firmware

The conductor is the real-time master clock: it sends a beacon every 100 ms and turns host commands into scheduled, repeated cues. It keeps running a stored default show when no laptop is connected.

| Task | Priority | Trigger | Core | Responsibility |
| --- | --- | --- | --- | --- |
| Broadcaster | 10 | Event: task notification from beacon timer ISR, every 100 ms | 1 | Sends the beacon with the conductor's clock; sends each pending cue 3-5 times |
| Show sequencer | 8 | Periodic, 20 ms, plus `cmd_queue` | 1 | Steps the show timeline (stored default or host-driven) and turns each step into a cue with a target time |
| Telemetry collector | 4 | Event: back-channel replies from wristbands | 1 | Gathers wristband status replies and forwards them to the host link |
| Host link | 2 | USB serial input, plus 1 s status | 0 | Parses JSON commands into `cmd_queue`; sends acks, status and wristband data out; tracks host heartbeat |
| MQTT reporter (stretch, not in v1) | 1 | Periodic, 5 s | 0 | Publishes crowd telemetry to the course broker; buffers while offline |

**MQTT is a stretch goal, not part of version 1.** Version 1 keeps the conductor off Wi-Fi networks entirely, so ESP-NOW runs on our own fixed channel. If the MQTT reporter is added later, the conductor must join the access point, and the radio then follows the AP's channel: every wristband must use that same channel, a router that changes channel silences the beacons, and Wi-Fi traffic shares radio time with them. Re-run the frame-timing and sync-skew measurements after adding it.

**ISR**

A second `gptimer` alarm fires every 100 ms and notifies the broadcaster. Beacons therefore go out at a steady hardware-timed rate, independent of host or serial activity.

**Role selection**

Conductor and wristband are one firmware. The role is chosen at build time by a Kconfig option (**Wristband project → Board role**, default wristband), so any board can be rebuilt as the conductor. The LED type is a second Kconfig option (see LED backends), so a wristband is built for the LED hardware it has.

## Synchronisation and presence sensing

Cues say "do X at time T", not "do X now", so radio delay and lost packets do not break sync. The same beacons that carry the clock also act as the presence sensor.

**Clock synchronisation**

1. Each beacon carries the conductor's `esp_timer` time in microseconds.
2. The wristband stamps the receive time in the ESP-NOW callback and computes `offset = conductor_time - local_rx_time`.
3. The radio/sync task smooths the offset over the last few beacons and rejects outliers.
4. Each cue carries a target time in conductor time, set 200-500 ms in the future. The wristband converts it with `local_time = target - offset`.
5. For a ripple, each wristband adds its own delay: `delay = section × ripple_step_ms`. The section is stored in NVS and set over serial.

Target: skew between two wristbands under 1 ms, measured on the logic analyser. That is far below what the eye can see (around 10-20 ms).

**Packet loss**

- Broadcasts have no acknowledgement, so each cue is sent 3-5 times.
- A sequence number lets wristbands ignore repeats.
- Only packets with our conductor's ID are accepted, so other teams' ESP-NOW traffic is ignored.

**Presence sensing (real-time acquisition)**

Every 100 ms, woken by the timer ISR, the presence task:

1. Reads the latest beacon RSSI from `rssi_mailbox`. If no new beacon arrived, it uses -100 dBm.
2. Updates an exponential moving average: `rssi_f += (sample - rssi_f) / 4` (integer maths).
3. Runs the state machine below and sends a message to render only when the state changes.

| From | Condition | To | LEDs |
| --- | --- | --- | --- |
| OUT | `rssi_f` > -60 dBm for 1 s | IN | Play cues |
| IN | `rssi_f` < -75 dBm for 1 s, or no beacon for 2 s | LEAVING | Still on |
| LEAVING | Strong signal returns | IN | Play cues |
| LEAVING | 3 s grace period expires | OUT | Off |

The two thresholds (hysteresis) stop a wristband at the edge from flickering. The grace period stops a brief conductor glitch from blacking out the crowd. All thresholds are placeholders until calibration.

**Calibration**

1. Lower the conductor's transmit power with `esp_wifi_set_max_tx_power` so the "venue" is a few metres across.
2. Log RSSI over serial while walking a wristband from 0 to 10 m in an interview-sized room.
3. Plot the readings and choose thresholds from them. The plot goes in the slides as design evidence.

**Stretch: zone location.** A second beacon board lets each wristband compare the two signals and assign its own section automatically.

## Protocols

The system uses two formats, each chosen for its link: compact binary over the radio, where packets are small and parsing must be fast, and line-delimited JSON over USB serial, which is easy to debug and parse in Python.

**Radio protocol (ESP-NOW, binary, packed little-endian structs)**

Every packet starts with a 6-byte header: `magic` (1 B), `type` (1 B), `conductor_id` (2 B), `seq` (2 B).

| Type | Direction | Fields after header | Size | Sent |
| --- | --- | --- | --- | --- |
| BEACON | Conductor → all | `conductor_time_us` (8 B), `flags` (1 B: bit 0 = status reply requested) | 15 B | Every 100 ms |
| CUE | Conductor → all | `cue_id` (2 B), `target_time_us` (8 B), `pattern` (1 B), `r g b` (3 B), `section_mask` (4 B), `ripple_step_ms` (2 B), `duration_ms` (2 B) | 28 B | 3-5 repeats per cue |
| STATUS | Wristband → conductor (unicast) | `device_id` (2 B), `rssi_f` (1 B, signed dBm), `state` (1 B), `offset_us` (4 B), `missed_frames` (2 B) | 16 B | Only when a beacon requests it |

At stadium scale, a beacon would request replies from a random \~1% of wristbands, so the conductor gets a sample of crowd health without thousands of replies at once.

**Host protocol (USB serial, 115200 baud, one JSON object per line)**

Laptop to conductor:

```json
{"id":12,"cmd":"start"}
{"id":13,"cmd":"cue","pattern":"ripple","rgb":[0,0,255],"sections":[1,4],"delay_ms":500}
{"id":14,"cmd":"set","param":"tx_power","value":8}
{"id":15,"cmd":"stop"}
{"cmd":"heartbeat"}
```

Conductor to laptop:

```json
{"type":"ack","id":13,"ok":true}
{"type":"status","show":"running","host":true,"beacons_sent":1520,"cues_sent":42}
{"type":"band","dev":"A3F2","rssi":-58,"state":"IN","offset_us":140,"missed":0}
```

**Disconnect handling**

- The host link is the lowest-priority real task, so serial traffic or its absence never delays beacons or cues.
- The laptop sends a heartbeat every second; after 3 s without one, the conductor reports `"host":false` and runs the stored default show.
- On reconnect the host receives status immediately and can take over control again.
- Wristbands keep playing already-scheduled cues if the conductor drops, until their presence grace period runs out.

## Timing evidence and requirements check

The design meets all seven mandatory requirements, and the sync skew measurement is the centrepiece of the timing evidence.

**Timing evidence to capture**

1. **Frame regularity:** IO4 toggles every render frame; the analyser should show an edge every 20 ms with low jitter.
2. **Sync skew:** IO4 on two wristbands on two analyser channels while a cue plays; measure the gap between their edges.
3. **Overload test:** turn on the load generator over serial and show frame timing on IO4 is unchanged.
4. **Network stress:** unplug the host, power-cycle the conductor, and (if the MQTT stretch goal is built) drop Wi-Fi; render frames stay on time throughout.
5. **Run-time stats:** `vTaskGetRunTimeStats()` output for CPU load per task, and `uxTaskGetStackHighWaterMark()` to justify stack sizes.
6. **Resource summary:** flash and RAM from `idf.py size` for the one-slide summary.

**Mandatory requirements**

| # | Requirement | How we meet it |
| --- | --- | --- |
| 1 | 3+ prioritised tasks | Wristband: render 10, radio/sync 8, presence 6, status 2, load 1. Conductor: broadcaster 10, sequencer 8, telemetry 4, host link 2 |
| 2 | ISR deferring to a task | `gptimer` ISRs on both boards wake tasks with `vTaskNotifyGiveFromISR()` |
| 3 | Queues, one bi-directional | Five wristband queues; status/config takes commands in and sends status out; host link and sequencer exchange via `cmd_queue` and status |
| 4 | Real-time acquisition and control | RSSI sampled every 100 ms, filtered, drives LED on/off; render plays cues at scheduled times |
| 5 | Sensor or actuator | RGB LEDs on LEDC PWM or an addressable RGB module on RMT; RSSI as the sensed quantity |
| 6 | External host, tolerates disconnects | Laptop app over USB serial, JSON protocol, heartbeat; default show keeps running without host |
| 7 | Evidence of timing | Logic analyser traces, overload test, run-time stats (above) |
| Stretch | Core split | Real-time tasks on core 1; Wi-Fi stack and host link on core 0 |

**Marking rubric**

| Category | Weight | Where we score |
| --- | --- | --- |
| Innovation and creativity | 25% | Original concept, crowd-as-screen ripple, RSSI presence, sampled back-channel, comparison with IR |
| Real-time implementation | 20% | Scheduled cues, sync skew traces, overload test, core pinning |
| Inter-task comms, host protocol, cloud | 15% | Two purpose-chosen protocols, back-channel, MQTT telemetry from the conductor as a stretch goal |
| Project demonstration | 15% | Visual sync and ripple, walk-out demo, host unplug test |
| Code structure and quality | 15% | One firmware with role switch, modules per concern, comments |
| Planning and design | 10% | This spec, calibration data, justified priorities |

## Team, milestones and deliverables

Seven days remain before the interview on Thursday 17 December, so each milestone ends with something running on real boards.

**Team split** (everyone must be able to explain all of the code)

| Member | Owns |
| --- | --- |
| A | Conductor firmware: broadcaster, sequencer, beacon timer ISR, radio packet format |
| B | Wristband firmware: render, radio/sync, presence task and timer ISR, clock sync |
| C | Host app (Python), JSON protocol, calibration walk, timing evidence capture, slides |

**Milestones**

- [ ] Thu 10 Dec: all boards wired and passing the blink/PWM test; shared GitHub repo with the role switch
- [ ] Fri 11 Dec: conductor broadcasts beacons; wristbands print beacon count and RSSI; host app sends and receives JSON lines
- [ ] Sat 12 - Sun 13 Dec: clock sync and scheduled cues working; presence task with timer ISR; host can trigger a cue
- [ ] Mon 14 Dec: ripple by section; status back-channel; calibration walk and final thresholds; disconnect handling
- [ ] Tue 15 Dec: timing traces captured; run-time stats and `idf.py size` recorded; overload test
- [ ] Wed 16 Dec: code clean-up and comments; slides finished; full demo rehearsal; submission
- [ ] Thu 17 Dec: interview (15 minutes: demo, code walk-through, questions)

**Repository layout**

```
firmware/
  main/            app_main, role selection
  components/
    protocol/      packet structs shared by both roles
    leds/          LED interface; LEDC and led_strip backends; colour helpers
    wristband/     render, radio_sync, presence, status tasks
    conductor/     broadcaster, sequencer, telemetry, host_link tasks
host/              Python app: serial link, command line or simple GUI
docs/              timing traces, calibration plot, slides
```

**Deliverables checklist**

- [ ] Zipped embedded source code
- [ ] Zipped host-side code
- [ ] Slides: task and priority design, ISR design, protocol definition, timing evidence
- [ ] One-slide resource summary: each task's priority, period or trigger and stack size; flash and RAM from `idf.py size`; CPU load per task from `vTaskGetRunTimeStats()`
- [ ] GitHub repository link, accessible to the lecturer

The spec is still a draft and the submission deadline is TBD; check for updates.

**Risks and fallbacks**

| Risk | Fallback |
| --- | --- |
| Not enough Firebeetles | Ask the lecturer now; minimum demo is 1 conductor + 2 wristbands |
| RSSI too noisy in the interview room | Lower transmit power further; widen hysteresis; demo the timeout path by switching the conductor off |
| 2.4 GHz congestion on demo day | Repeated cues and grace period; fixed channel; rehearse in a busy room |
| Blue/green LEDs too dim | Parallel resistors and software gain; swap that board to the addressable module (change its LED type in menuconfig and reflash) |
| Mixed LED types look different | Per-backend colour correction; tune side by side; use matching boards for the sync-skew measurement if needed |
| No logic analyser available | Log timestamps per frame over serial and plot jitter; oscilloscope from the lab |
| Clock sync harder than expected | Ship with cue-on-receive plus fixed delay first, then add offset correction |
