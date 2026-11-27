# CLAUDE.md

ESP32-S3 (N16R8) long-range walkie-talkie, ESP-IDF, C11. Design lives in `docs/` — read `docs/ARCHITECTURE.md` before changing code.

Rules
- The design is frozen. Any deviation (pins, packet format, codec, frame size, task layout) → add a row to the Decision Log (ARCHITECTURE §13) in the same change.
- Pins only in `firmware/components/board/pins.h`. Never hard-code GPIO numbers elsewhere.
- Only `components/radio/` may include `esp_wifi.h` / `esp_now.h`.
- `dsp/`, `codec/`, `proto/`, `jitter/` are pure C (no ESP-IDF headers) and must have host tests in `test_host/`. Run them before committing.
- No logging, parsing or allocation inside the ESP-NOW receive callback.
- No `malloc` in steady-state audio/radio paths.
- Packet layout changes must update `docs/PROTOCOL.md` and bump `version` if the header changes.
- Work milestone by milestone (`docs/IMPLEMENTATION_PLAN.md`); tick acceptance boxes only after actually testing on hardware.
- Boards are on the devkit UART port (CH343). Talk to them with `tools/wt_serial.py` (opening the port resets the board; the tool waits for `wt>`). `idf.py monitor` needs a TTY.
- Never name a project component after an ESP-IDF component (D12).
