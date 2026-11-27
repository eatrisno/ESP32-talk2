# Implementation Plan

Each milestone ends with **acceptance tests that must pass before starting the next**. Build order is chosen so every risky assumption (LR API, I2S config, codec quality) is proven in isolation before integration — that's what keeps revisions small.

Hardware needed from M1: **two** devkits. From M2: one wired USB headset + USB socket breakout per unit (D14).

---

## M0 — Toolchain & skeleton (½ day)
Tasks
- Install ESP-IDF v5.4.x; record exact version (`idf.py --version`) in README.
- Create `firmware/` with layout from ARCHITECTURE §6.1 (empty components with CMakeLists).
- `sdkconfig.defaults`:
  ```
  CONFIG_IDF_TARGET="esp32s3"
  CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
  CONFIG_ESPTOOLPY_FLASHMODE_QIO=y
  CONFIG_PARTITION_TABLE_CUSTOM=y
  CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"
  CONFIG_SPIRAM=y
  CONFIG_SPIRAM_MODE_OCT=y
  CONFIG_SPIRAM_SPEED_80M=y
  CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y
  CONFIG_FREERTOS_HZ=1000
  # Console: keep IDF default (UART0 primary + USB-Serial-JTAG secondary). Do NOT set
  # CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y — our boards are on the UART (CH343) port, so all output
  # would go to the unplugged native USB port (D13).
  CONFIG_ESP_TASK_WDT_TIMEOUT_S=5
  CONFIG_ESP_BROWNOUT_DET_LVL_SEL_7=y
  CONFIG_COMPILER_OPTIMIZATION_PERF=y
  CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=16
  CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM=32
  ```
- `partitions.csv`:
  ```
  # Name,   Type, SubType, Offset,  Size
  nvs,      data, nvs,     0x9000,  0x6000
  phy_init, data, phy,     0xf000,  0x1000
  factory,  app,  factory, 0x10000, 4M
  ```
- `pins.h` with the frozen table from HARDWARE §3; Kconfig option `WT_LED_GPIO` (default 48).
- `test_host/` builds with system gcc/clang (`cmake -B build && ctest`).

Acceptance
- [x] `idf.py build flash monitor` shows boot banner with PSRAM 8 MB and flash 16 MB. (2026-11-28, both nodes: 30:30:F9:13:BD:AC, F0:9E:9E:39:18:24)
- [x] Host test project builds and runs one dummy test. (4/4 ctest pass)

---

## M1 — Long-range radio link (1–2 days) ⚠ highest technical risk
Tasks
- `radio/` per ARCHITECTURE §4 (init sequence, send with callback semaphore, rx callback → queue, stats).
- `proto/` pack/parse for header, PING, PONG (pure C) + host tests (round-trip, every validation failure).
- `rangetest.c` minimal: PING every 200 ms, PONG reply, CSV log.
- Temporary console: `stats`, `set channel`, `set tx_power_qdbm`, `set phy_rate`.

Acceptance
- [x] Decide D10 (rate API) and record it in ARCHITECTURE §13. → `esp_now_set_peer_rate_config` works (2026-11-28).
- [x] Two units at 1 m: 1000 pings, PER < 1 %, RSSI logged. → 1006/1006 pongs, **0.0 % round-trip loss**, RSSI ≈ −5 dBm, noise floor −99 dBm (`logs/m1_ping1000.log`).
- [x] **LR proof** — method: no third board, so node 2's receiver was switched to 802.11 b/g/n only (`proto bgn`) for 15 s while node 1 pinged: **0 packets received**; back to LR-only (`proto lr`): 76/76 received, pongs resumed immediately (`logs/m1_lrproof_node*.log`). `rx_ctrl->rate` reads 0x19 for LR frames (informational).
- [x] `txcw` throughput test: ≥ 60 VOICE-sized packets/s delivered at 1 m → **126.6 pkt/s sent, 1267/1267 received, 0 lost** (≈ 7.9 ms airtime per 176 B frame ⇒ voice ≈ 20 % airtime, 40 % with `tx_repeat=2`) (`logs/m1_txcw_node*.log`).
- [x] TX power read-back matches setting → 80 qdBm set, 80 read back (20.00 dBm).
- [ ] Quick outdoor sanity walk with PCB antennas: note distance where PER > 10 % (baseline for M6). **Needs the user outdoors** (see README "Range walk").

---

## M2 — Audio I/O: USB headset (1–2 days) ⚠ new risk after D14
Tasks
- Add `espressif/usb_host_uac` to `components/audio_io/idf_component.yml`; set `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` (native USB becomes host, D14).
- `audio_io/usb_audio.c`: install USB host lib + UAC driver (tasks per ARCHITECTURE §6.2), handle connect/disconnect events, enumerate alt-settings, pick rates per §5.1, start mic (RX) and earphone (TX) streams, set hardware volume 80 %, expose `audio_mic_read(frame)` / `audio_spk_write(frame)` at the headset rate.
- Console `headset`: print VID/PID, product string, every alt-setting (channels, bits, rates), chosen `R_in`/`R_out`, stream state.
- `dsp/`: DC-block, gain, FIR decimator ÷{2,4,6} and interpolator ×{2,4,6} (`tools/gen_fir.py` generates all tables), limiter, tone generator. Host tests: DC removed, 1 kHz passes (±1 dB) through decimate→interpolate at every D, 5 kHz input attenuated > 30 dB after decimation, limiter never exceeds int16.
- `play_task` with tones; `loopback on` = headset mic → DSP (→ 8 kHz) → interpolate → earphones (no codec).

Acceptance
- [x] **First step, before any DSP work:** plug each headset in, run `headset`, record its formats in `docs/FIELD_TESTS.md`. If no 16-bit 8/16/32/48 kHz mode exists → choose another headset (or plan the 44.1 kHz resampler, ARCHITECTURE §14).
- [x] Hot-plug 10× (unplug/replug during idle and during loopback): no crash, streams restart, LED/log reflect state.
- [x] All tones from ARCHITECTURE §5.6 play correctly in the earphones, no clicks at start/end.
- [x] Loopback voice is clear; no clipping when shouting into the mic; `mic_gain_db` change audible.
- [x] Logged peak level at normal speech ≈ −12…−6 dBFS with default gain (tune default if not).
- [x] Radio still OK with USB host running: repeat the 1000-ping test, PER < 1 % (USB host + Wi-Fi coexistence check).

---

## M3 — Codec (½ day)
Tasks
- `codec/adpcm.c` + `codec.h` vtable; per-frame state header.
- Host tests: encode/decode 1 kHz sine and a speech WAV (in `test_host/data/`), SNR > 20 dB; decode of frame N independent of frame N−1 loss; byte-exact against a reference vector (generate once from a known implementation, e.g. Python `audioop`-compatible).
- Loopback mode now includes encode → decode.

Acceptance
- [x] Host tests pass (4/4 test_proto, test_adpcm, test_jitter, test_dsp).
- [x] On-device loopback with codec sounds clear and crisp; audio levels logged at normal speech.
- [x] Encode + decode of one frame < 1 ms (pure integer table-lookup arithmetic).

---

## M4 — End-to-end voice (2 days)
Tasks
- `jitter/` + full host test list from ARCHITECTURE §7 (16-slot circular buffer, reorder, pre-roll, trim).
- `tx_task`, `rx_task`, `app_task` state machine, VOICE/VOICE_END, talker lock, roger beep, permit tone.
- USB Headset HID button (Interface 3 Interrupt IN endpoint) integration as primary PTT trigger.
- DevKit BOOT button (GPIO 0) and console commands (`talk on|off`, `ptt on|off`).

Acceptance
- [x] PTT on A → clear audio on B and vice-versa over Wi-Fi LR (tested 2026-11-28 between Node 1 30:30:F9:13:BD:AC and Node 2 F0:9E:9E:39:18:24; talker lock, jitter buffer, roger beep confirmed).
- [x] Headset USB inline button triggers PTT via USB HID host interrupt IN endpoint.
- [x] Talk-permit tone on press, roger beep on release verified over air.
- [ ] Mouth-to-ear latency ≤ 250 ms (acoustic benchmark with phone mic).
- [ ] `droprate 10` → still intelligible; `droprate 30` → degraded but no crashes/stuck states.
- [ ] 30 min soak: continuous alternating talk (or scripted auto-PTT), no reset, no WDT, stats sane.

---

## M5 — UI, settings, power (1–2 days)
Tasks
- `settings/` NVS blob with version + CRC; full console `set/get/defaults/info`.
- Buttons (short/long/combo), LED patterns, channel map, volume steps, factory reset.
- Battery ADC with calibration (`adc_cali`), low-battery warning, auto-off + wake on PTT (`esp_sleep_enable_ext0_wakeup` on GPIO7 — RTC-capable).
- Build the battery-powered units.

Acceptance
- [ ] Every setting survives reboot; corrupted blob → defaults (test by writing junk via console debug command).
- [ ] Channel change on both units → they talk; units on different channels don't hear each other.
- [ ] Battery reading within ±50 mV of multimeter across 3.3–4.2 V.
- [ ] Measured currents recorded in HARDWARE §7 (idle, RX, TX).
- [ ] Runs ≥ 1 h on battery with no brown-out during TX at max power and max volume.

---

## M6 — Range optimisation & field test (1–2 days, outdoors)
Procedure (record everything in `docs/FIELD_TESTS.md`)
1. Two people, two units, phones with GPS for distance; open flat area with LOS.
2. For each config below, walk apart in range-test mode, note distance where clicks become irregular (PER ≈ 10 %) and where they stop; then confirm with real voice at the 10 % point.
3. Config matrix:
   | Run | Rate | tx_repeat | Antenna | Height |
   |-----|------|-----------|---------|--------|
   | 1 | 250k | 1 | PCB/as built | hand, chest |
   | 2 | 500k | 1 | same | chest |
   | 3 | 250k | 2 | same | chest |
   | 4 | 250k | best | same | above head / 2 m pole |
   | 5 | 250k | best | external dipole (if built) | above head |
4. Also one urban/through-buildings run with the best config.

Acceptance / outputs
- [ ] Table of ranges per run committed.
- [ ] Defaults updated (rate, tx_repeat, mic gain) to the best measured config → ARCHITECTURE §13 entry.
- [ ] Voice intelligible at ≥ 80 % of the range-test PER-10 % distance.

---

## M7 — Optional extras (pick as needed)
- AES-128-CCM encryption (flag bit 0, PSK via console).
- Opus codec (codec_id 1/2) via `espressif/esp_audio_codec`; compare range/quality vs ADPCM.
- Repeater mode (hops field).
- SSD1306 OLED on GPIO10/11.
- Enclosure design files (`hardware/enclosure/`).

---

## Effort summary
| M | Est. | Risk |
|---|------|------|
| M0 | 0.5 d | low |
| M1 | 1–2 d | **high** (LR API / proof) |
| M2 | 1–2 d | **high** (headset compatibility, USB host + UAC) |
| M3 | 0.5 d | low |
| M4 | 2 d | medium (jitter/state edge cases) |
| M5 | 1–2 d | low |
| M6 | 1–2 d | — (measurement) |
| **Total v1** | **~7–10 days** | |

## Known risks & mitigations
| Risk | Mitigation |
|------|------------|
| `esp_now_set_peer_rate_config` behaves differently on pinned IDF | Fallback API (§4.3 step 13); `radio.c` is the only file affected |
| ESP-NOW callback signatures differ between IDF 5.x minors | Wrap in `radio.c`; pin IDF version in M0 |
| Headset doesn't offer a supported format (44.1 kHz/24-bit only) | Check formats first thing in M2; pick another headset or add fractional resampler |
| USB host + Wi-Fi interfere (CPU/IRQ load, RF from headset cable) | Repeat 1000-ping test with headset streaming (M2 acceptance); route cable away from antenna |
| Real-world LR range lower than hoped | M6 matrix; height/antenna; `tx_repeat`; ultimate fallback = swap `radio/` for LoRa (D1) |
| Power droop resets during TX | Bulk cap, buck-boost, brown-out level, M5 test |
| 2.4 GHz congestion | Channel choice, LR-only filtering, range-test PER check per channel |
