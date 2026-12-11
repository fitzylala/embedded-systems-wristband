# Firmware

## ESP-IDF version

ESP-IDF **v5.5**, target `esp32`.

## Choosing a board's role

Each board is built as either the conductor or a wristband. The default is wristband.

1. Open the SDK Configuration Editor (gear icon in the ESP-IDF bar), or run `idf.py menuconfig`.
2. Go to **Wristband project → Board role** and pick **Conductor** or **Wristband**.
3. For a wristband, also set **LED type** to **Discrete RGB LEDs** (default) or **Addressable RGB module**.
4. Save, then build and flash.

Each wristband also has a **Wristband section** setting (0–31, default 0) in
the same menu. A wristband only plays cues addressed to its section. This is
currently set at build time; changing it requires rebuilding and flashing.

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
