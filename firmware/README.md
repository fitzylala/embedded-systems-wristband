# Wireless wristband system

This project controls the colours of wireless wristbands from a central **conductor**. A laptop app sends commands to the conductor, which broadcasts them to the wristbands. Each wristband receives the commands and controls its light.

## System architecture

**Laptop app -> USB -> conductor -> ESP-NOW wireless messages -> wristbands**

- The **laptop app** sends cues and displays wristband status. See the [host README](../host/README.md).
- The **conductor** sends regular timing beacons and colour cues. If the laptop disconnects, it starts a built-in colour sequence.
- Each **wristband** uses the beacons to estimate the conductor's time, schedules incoming cues and updates its light. It also checks signal strength to estimate whether it is in range.

Cues can be repeated to improve the chance of reception. The wristband detects repeated cues so it does not apply the same cue twice. Wireless delivery and timing accuracy still need to be measured on the hardware.

## System functionality

- **Colour cues:** The laptop app sends a colour command to the wristbands through the conductor.
- **Ripple:** Wristbands delay a cue according to signal strength, creating a staggered effect. The effect depends on the environment and signal calibration.
- **Presence:** Wristbands use signal strength and received beacons to report whether they are in range.
- **Fallback:** If the laptop disconnects, the conductor starts a built-in colour sequence. It stops sending new fallback cues when the host heartbeat returns.

## Real-time scheduling and synchronisation

The conductor sends regular timing beacons. Wristbands use them to estimate the conductor's time, then schedule cues for the target time in each message. This is intended to coordinate the lights; it does not guarantee simultaneous output.

Wristband application tasks have different priorities. Applying a cue has the highest application priority because its timing matters most. Radio processing and presence checks have lower priorities, while serial commands and the optional test load are less urgent. Higher-priority work can interrupt lower-priority work when they run on the same core.

## Wristband task structure

The ESP32 runs FreeRTOS tasks for different jobs:

| Task | Job |
| --- | --- |
| Cue | Applies scheduled light cues. |
| Radio | Processes wireless messages and updates the clock. |
| Presence | Checks signal strength and whether the wristband is in range. |
| Band status | Sends wristband status to the conductor. |
| Serial status | Handles diagnostic commands over USB. |

## Wristband code organisation

The firmware is in `components/wristband`:

| File or folder | Responsibility |
| --- | --- |
| `wristband.c` | Starts the wristband and applies cues. |
| `radio/` | Receives messages, tracks the clock, handles cues and sends status replies. |
| `cues/` | Stores scheduled cues and checks when they are due. |
| `presence/` | Tracks signal strength and whether the wristband is in range. |
| `diagnostics/` | Handles serial commands, CPU statistics and the test load. |

## CPU utilisation assessment

CPU use was measured on the wristband using `vTaskGetRunTimeStats()`, while it received beacons and cues. A second test used an artificial low-priority task to keep one core busy.

| Wristband task | Normal | With artificial load |
| --- | ---: | ---: |
| Cue, radio, presence, band status, serial status | <1% each | <1% each |
| Artificial load task | Off | 83% |
| Core 0 idle time | 98% | 98% |
| Core 1 idle time | 99% | 15% |

The normal reading was taken about 26 seconds after startup. The loaded reading was taken about 33 seconds after startup, with the load enabled after about 3 seconds. Percentages are averages since startup and rounded down; `<1%` does not mean zero. These are single readings, not worst-case results. CPU usage alone does not establish whether cues met their deadlines.

The diagnostic is in `components/wristband/diagnostics/status_config.c`. The artificial load is off at startup and can be turned on or off for testing.

## Timing and reliability considerations

The firmware provides timing markers for measuring frame timing and comparing when two wristbands apply a cue. These measurements require hardware testing; the markers do not measure the light itself. Signal range and radio delivery also depend on the environment.
