# Firmware

## ESP-IDF version

ESP-IDF **v5.5**, target `esp32`.

## Choosing a board's role

Each board is built as either the conductor or a wristband. The default is wristband.

1. Open the SDK Configuration Editor (gear icon in the ESP-IDF bar), or run `idf.py menuconfig`.
2. Go to **Wristband project → Board role** and pick **Conductor** or **Wristband**.
3. For a wristband, also set **LED type** to **Discrete RGB LEDs** (default) or **Addressable RGB module**.
4. Save, then build and flash.
