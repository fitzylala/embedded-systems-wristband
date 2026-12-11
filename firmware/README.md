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
RSSI and clock offset. Type `section 3` (using any number from 0 to 31) to
save a new section, then restart the wristband to apply it. A saved section
takes precedence over the SDK configuration setting.

## Timing pins

IO4 changes level every 20 ms for frame timing. IO13 changes level when an
accepted cue is applied. To compare cue timing, connect IO13 from two
wristbands and their grounds to a logic analyser, and compare the edges for
the same cue. IO13 marks cue processing, not the physical LED output.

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
