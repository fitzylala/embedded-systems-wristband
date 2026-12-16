# Synchronised concert wristbands (CS4447)

A laptop app controls a conductor ESP32 over USB. The conductor broadcasts timed light cues over ESP-NOW to wristband ESP32s.

| Folder | Contents |
| --- | --- |
| [`firmware/`](firmware/) | Embedded device code (ESP-IDF v5.5) for the conductor and wristbands. See its [README](firmware/README.md). |
| [`host/`](host/) | Laptop host app (Python). See its [README](host/README.md). |
| [`docs/`](docs/) | [Specification](docs/wristband-spec.md), project brief, presentation slides, images and logic analyser outputs. |
