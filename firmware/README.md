# Firmware

## ESP-IDF version

ESP-IDF **v5.5**, target `esp32`.

## Choosing a board's role

Each board is built as either the conductor or a wristband. The default is wristband.

1. Open the SDK Configuration Editor (gear icon in the ESP-IDF bar), or run `idf.py menuconfig`.
2. Go to **Wristband project → Board role** and pick **Conductor** or **Wristband**.
3. For a wristband, also set **LED type** to **Discrete RGB LEDs** (default) or **Addressable RGB module**.
4. Save, then build and flash.

For one **DFRobot Gravity WS2812 digital RGB module (DFR0605)**, choose
**Addressable RGB module** for the wristband. With power disconnected, wire:

| Module pin | FireBeetle ESP32 pin |
| --- | --- |
| `-` | GND |
| `+` | 3V3 |
| `DI` | IO25 / D2 |

Use the module's **DI** (data input), not DO. This connection needs no
external LED resistors. The code controls one module and limits its maximum
brightness to 25%; actual colours and brightness need checking on the board.
Confirm the module model before wiring a different type.

In the serial monitor, type `status` to see presence, RSSI, clock offset and
missed frames.

## Conductor and laptop

Build and flash the conductor role and connect it to the laptop by USB. Run
the app in `../host` as described in its README. The conductor sends beacons
every 100 ms and asks for wristband status once a second. Cue broadcasts use
the existing protocol and are repeated three times; wristbands reply after a
short random delay. These are wireless messages and can be lost.

The demo show cycles through red, green and blue every second at startup and when
the host heartbeat has been absent for three seconds. The first heartbeat
stops issuing fallback cues; Start and Stop control the built-in loop. Stop
also sends an off cue, but cannot cancel cues already scheduled on a band.
The sequence is a placeholder for the lead to confirm.

See the host README for the JSON interface, cue lead times, acknowledgement
meaning, status field limits and transmit-power units.

The conductor code has two parts: `conductor.c` handles the timer, radio and
serial tasks; `conductor_logic.c` handles command validation, cue preparation,
status formatting, show state and the LCD text. The latter is also tested on the
computer.

## Conductor LCD

The conductor can show its state on a 16x2 character LCD (HD44780 type). It is
optional: the conductor works the same without one. The code is in
`components/lcd/`, and the pins are set at the top of `lcd.c`.

| LCD pin | Connects to |
| --- | --- |
| 4 (RS) | IO13 |
| 5 (RW) | GND. Otherwise a 5 V LCD can damage the ESP32 |
| 6 (E) | IO18 |
| 11 (D4) | IO19 |
| 12 (D5) | IO23 |
| 13 (D6) | IO21 |
| 14 (D7) | IO22 |

The LCD and the ESP32 must share GND.

- **Top line:** for example `RUN Host:OK B:2`. `RUN` or `OFF` is the built-in show,
  `Host` is the laptop (`--` if not connected), and `B` is how many wristbands have
  reported in the last 10 seconds.
- **Bottom line:** the newest event, such as `Cue #5` (numbered as in the host
  app's log), `Host lost` or `Band A3F2 IN` (the last two bytes of the wristband's MAC address). Warnings start with `!` and stay for
  at least 3 seconds unless a newer warning replaces them. The built-in show's
  own cues are not listed.

The full log still goes over USB.

## Wristband code map

- `radio_sync.c`: receives packets, updates the clock, delays ripple cues by signal strength, and queues cues.
- `wristband.c`: starts the wristband and runs scheduled cues.
- `cue_schedule.c`: stores cues and checks when they are due.
- `presence.c`: uses a timer and task to read signal strength; `presence_logic.c`
  decides whether the wristband is in range.
- `status_config.c`: handles serial commands and the test load.

## Timing pins

IO4 changes level every 20 ms for frame timing. IO13 changes level when an
accepted cue is applied. To compare cue timing, connect IO13 from two
wristbands and their grounds to a logic analyser, and compare the edges for
the same cue. IO13 marks cue processing, not the physical LED output.

For the overload test, type `load on` to run a low-priority CPU load on the
same core as the cue task; type `load off` to stop it. `status` reports how
many 20 ms frame intervals were skipped since startup. A late frame counts
as skipped only once it is at least one full frame interval late.

## Host-side unit tests

The cue scheduler can be tested on a computer without an ESP32. With GCC
available in a PowerShell terminal, run from the `firmware` directory:

```powershell
gcc -std=c11 -Wall -Wextra -Werror -I components/wristband -I components/protocol/include tests/test_cue_schedule.c components/wristband/cue_schedule.c -o "$env:TEMP\wristband-cue-tests.exe"
& "$env:TEMP\wristband-cue-tests.exe"
```

The expected output is `cue schedule tests passed`. These tests check the
timing logic; they do not replace an ESP-IDF build or a hardware test.

To check the presence state transitions, run:

```powershell
gcc -std=c11 -Wall -Wextra -Werror -I components/wristband -I components/protocol/include -I components/config/include tests/test_presence.c components/wristband/presence_logic.c -o "$env:TEMP\wristband-presence-tests.exe"
& "$env:TEMP\wristband-presence-tests.exe"
```

The conductor tests use ESP-IDF's bundled cJSON. With `IDF_PATH` set to the
ESP-IDF installation, run:

```powershell
gcc -std=c11 -Wall -Wextra -Werror -I components/conductor -I components/protocol/include -I "$env:IDF_PATH/components/json/cJSON" tests/test_conductor.c components/conductor/conductor_logic.c components/protocol/protocol.c "$env:IDF_PATH/components/json/cJSON/cJSON.c" -o "$env:TEMP/wristband-conductor-tests.exe"
& "$env:TEMP/wristband-conductor-tests.exe"
```

## Hardware check

1. Flash one conductor and at least two wristbands and allow them to enter the
   IN state near the conductor.
2. Connect the host app. Check status and distinct band rows, then send off,
   solid and ripple cues. In a ripple, check that the wristband nearer the
   conductor lights first, and that each repeated cue is applied once.
3. Use IO13 and a logic analyser to measure application skew. Test both LED
   types if available; IO13 does not measure the physical LED output.
4. Test Start, Stop, malformed commands, busy cue queues and TX power changes.
   Close the app to check the three-second fallback and reconnect. If removing
   the cable, power the conductor independently.
5. Walk a band away and back to check presence and calibrate RSSI thresholds;
   test while sending serial traffic and monitor beacon timing and lost status.
   Type `status` at known distances to read the RSSI, then set
   `RIPPLE_NO_DELAY_DBM` and `RIPPLE_FULL_DELAY_DBM` in `components/config/include/wb_config.h` so the ripple
   spans the real range of your venue.

Builds and computer tests cannot establish radio delivery, timing accuracy,
RSSI thresholds, power calibration or actual LED behaviour.
