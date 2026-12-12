# Firmware

## ESP-IDF version

ESP-IDF **v5.5**, target `esp32`.

## Choosing a board's role

Each board is built as either the conductor or a wristband. The default is wristband.

1. Open the SDK Configuration Editor (gear icon in the ESP-IDF bar), or run `idf.py menuconfig`.
2. Go to **Wristband project → Board role** and pick **Conductor** or **Wristband**.
3. For a wristband, also set **LED type** to **Discrete RGB LEDs** (default) or **Addressable RGB module**.
4. Save, then build and flash.

Each wristband has a **Wristband section** setting (0–31, default 0) in the
same menu. A wristband only plays cues addressed to its section.

In the serial monitor, type `status` to see the current section, presence,
RSSI, clock offset and missed frames. Type `section 3` (using any number from 0 to 31) to
save a new section, then restart the wristband to apply it. A saved section
takes precedence over the SDK configuration setting.

## Wristband code map

- `radio_sync.c`: receives packets, updates the clock, and queues cues.
- `wristband.c`: starts the wristband and runs scheduled cues.
- `cue_schedule.c`: stores cues and checks when they are due.
- `presence.c`: uses a timer and task to read signal strength; `presence_logic.c`
  decides whether the wristband is in range.
- `status_config.c`: handles serial commands, saved sections and the test load.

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
gcc -std=c11 -Wall -Wextra -Werror -I components/wristband -I components/protocol/include tests/test_presence.c components/wristband/presence_logic.c -o "$env:TEMP\wristband-presence-tests.exe"
& "$env:TEMP\wristband-presence-tests.exe"
```
