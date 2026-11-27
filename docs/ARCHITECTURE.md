# ESP32-S3 Long-Range Walkie-Talkie — Architecture

Status: **Design frozen for v1**. Changes must go through the Decision Log (§13).
Target: 2+ identical handheld units, half-duplex push-to-talk (PTT), group broadcast,
maximum range using **Espressif Wi-Fi Long Range (LR) PHY + ESP-NOW**.

Related docs:
- [HARDWARE.md](HARDWARE.md) — BOM, pinout, wiring, power, antenna
- [PROTOCOL.md](PROTOCOL.md) — over-the-air packet format (byte-exact)
- [IMPLEMENTATION_PLAN.md](IMPLEMENTATION_PLAN.md) — milestones, acceptance tests, field-test procedure

---

## 1. Goals and non-goals

### Goals (v1)
| # | Goal | Measurable target |
|---|------|-------------------|
| G1 | Maximum range without extra radio chips | LR PHY @ 250 kbps, 20 dBm, external antenna supported |
| G2 | Intelligible voice | 8 kHz narrow-band (telephone quality), 300–3400 Hz |
| G3 | Low mouth-to-ear latency | ≤ 250 ms |
| G4 | Robust to packet loss | Intelligible at 10 % random loss |
| G5 | Simple to use | Wired USB headset (mic + earphones), 1 PTT button + 2 buttons, RGB LED, beeps; no screen required |
| G6 | Many units per group | Broadcast; unlimited listeners, 1 talker at a time |
| G7 | Battery powered | ≥ 12 h standby on one 18650 (≈3000 mAh) |
| G8 | Field-tunable | USB serial console for all settings + range-test mode |

### Non-goals (v1)
- Full-duplex / phone-call style conversation.
- Internet, Wi-Fi AP, Bluetooth, app pairing.
- Strong cryptographic security (optional light encryption is in M7 only).
- Interop with commercial PMR/FRS radios.
- Mesh/repeater (protocol reserves a hop field so it can be added later without a format change).

---

## 2. Key decisions summary

| Topic | Decision | Why (short) |
|-------|----------|-------------|
| Framework | **ESP-IDF v5.4.x** (pinned: v5.4.2), C11 | Direct access to `esp_now_set_peer_rate_config`, USB host stack, FreeRTOS pinning. Arduino hides too much. |
| Radio | **ESP-NOW, broadcast, Wi-Fi LR PHY, 250 kbps** (500 kbps selectable) | LR gives several dB more sensitivity than 802.11b 1 Mbps; ESP-NOW needs no AP/association. |
| Wi-Fi protocol bitmap | `WIFI_PROTOCOL_LR` **only** | Ensures every frame we send/receive is LR. |
| TX power | Max (20 dBm, `esp_wifi_set_max_tx_power(80)`), configurable | Range. Must be reduced to stay legal with high-gain antennas (see HARDWARE §6). |
| Audio in/out | **Wired USB headset (USB Audio Class 1.0)** on the S3 native USB port in **host mode** (`espressif/usb_host_uac`); mic + earphones, resampled to/from 8 kHz | One part instead of mic + amp + speaker; private listening; good mics. See D14. |
| Codec | **IMA-ADPCM 4-bit @ 8 kHz = 32 kbps**, stateless per packet | Zero dependencies, trivial CPU, each packet decodable alone (loss-robust). Opus reserved via `codec_id`. |
| Duplex | **Half-duplex PTT** (one talker at a time) | Full duplex doubles airtime and collisions → shorter range. See D15. |
| Frame | **40 ms** (320 samples → 160 B payload) | LR preamble overhead is large; fewer, fuller packets = less airtime. 25 packets/s. |
| Redundancy | Optional `tx_repeat = 2` (every packet sent twice) | Cheap fix for random loss at the range edge; receiver de-duplicates. |
| Jitter buffer | 16 slots, playout start at 2 frames / 80 ms | Absorbs Wi-Fi retry/jitter; bounded latency. |
| Timing master | **Headset's USB isochronous clock** paces both capture (mic ring buffer fills) and playback (speaker ring buffer drains); blocking read/write with timeouts | No software timers in the audio path → no drift bugs. |
| Addressing | Broadcast MAC + 16-bit `group_id` in header | One-to-many without peer management. |
| UI | PTT + UP + DOWN buttons, onboard WS2812 RGB LED, tones | Simple, no display dependency. |
| Config | Versioned settings blob in NVS + USB console (`esp_console`) | Field-tunable without reflashing. |

---

## 3. System overview

```
           UNIT A (talking)                                   UNIT B (listening)
 ┌───────────────────────────────────┐              ┌───────────────────────────────────┐
 │ USB headset mic ─UAC─► tx_task     │              │ rx cb ─► rx_queue ─► rx_task        │
 │   DC-block → gain → LPF/decim ↓D   │   ESP-NOW    │   validate → group filter → dedup   │
 │   → limiter → ADPCM encode         │   broadcast  │   → app events → jitter buffer      │
 │   → proto_pack → radio_send ───────┼──── LR ─────►│                                     │
 │                                    │  250 kbps    │ play_task (paced by headset USB):   │
 │ PTT/UP/DN ─► ui_task ─► app_task   │  ch 1/6/11   │   jb_get → ADPCM decode / PLC       │
 │ WS2812 LED, battery ADC            │              │   → vol → tones → interp ↑D → UAC   │
 └───────────────────────────────────┘              └───────────────────────────────────┘
```

Every unit runs the identical firmware and both paths; the app state machine decides which is active.
`D` = headset sample rate / 8000 (1, 2, 4 or 6; see §5.1).

---

## 4. Radio subsystem (the "long range" part)

### 4.1 Why Wi-Fi LR + ESP-NOW
- ESP32-family chips implement a proprietary **Long Range (LR)** PHY with 1/2 Mbps (500 kbps) and 1/4 Mbps (250 kbps) rates. Lower rate ⇒ better receiver sensitivity ⇒ more link budget. Espressif quotes up to ~1 km line-of-sight under good conditions; we treat this as an upper bound to be validated, not a promise.
- ESP-NOW sends vendor-specific action frames without association, so there is no AP, no DHCP, no reconnection logic.
- LR frames are not decodable by normal Wi-Fi devices, which also reduces interference from/to them.

### 4.2 Link budget (sanity check)
| Item | Value |
|------|-------|
| TX power | +20 dBm |
| TX antenna | +2 dBi (PCB) / +5 dBi (external dipole) |
| RX antenna | +2 dBi / +5 dBi |
| RX sensitivity LR 250 k | ≈ −100 dBm (estimate; measure in M6) |
| **Budget** | ≈ 124 dB (PCB) / ≈ 130 dB (dipoles) |
| Free-space loss 2.44 GHz @ 500 m / 1 km / 2 km | 94 / 100 / 106 dB |

Free-space margin looks huge, but real range is dominated by:
1. **Fresnel-zone obstruction by the ground.** First Fresnel radius at mid-path: 500 m → 3.9 m, 1 km → 5.5 m. Units held at chest height (1.3 m) lose 10–20 dB. **Height is the #1 range factor.**
2. **Body loss** (2.4 GHz is absorbed by water): 5–15 dB when the body is between the units.
3. **Antenna**: PCB antenna on a devkit is detuned by hands/enclosure; external dipole, vertical, clear of metal.
4. **Interference** on the chosen channel.

Expected real-world range (to be validated in M6):
| Setup | Expected |
|-------|----------|
| Indoors, through walls | 30–100 m |
| Handheld, PCB antenna, open field | 150–400 m |
| External 5 dBi dipoles, ≥2 m height, LOS | 500 m – 1 km+ |

### 4.3 Radio configuration (exact init sequence)
Performed once in `radio_init()`; every call is checked with `ESP_ERROR_CHECK` except where noted.
1. `nvs_flash_init()` (done in `app_main` before anything else; Wi-Fi needs NVS).
2. `esp_netif_init()`, `esp_event_loop_create_default()`.
3. `esp_wifi_init(&WIFI_INIT_CONFIG_DEFAULT())` with `cfg.ampdu_tx_enable = 0` (not used).
4. `esp_wifi_set_storage(WIFI_STORAGE_RAM)`.
5. `esp_wifi_set_mode(WIFI_MODE_STA)`.
6. `esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR)`.
7. `esp_wifi_start()`.
8. `esp_wifi_set_ps(WIFI_PS_NONE)` — must stay awake to hear calls.
9. `esp_wifi_set_channel(wifi_channel, WIFI_SECOND_CHAN_NONE)`.
10. `esp_wifi_set_max_tx_power(settings.tx_power_qdbm)` (units of 0.25 dBm; 80 = 20 dBm). Read back with `esp_wifi_get_max_tx_power()` and log.
11. `esp_now_init()`, `esp_now_register_recv_cb()`, `esp_now_register_send_cb()`.
12. Add broadcast peer `FF:FF:FF:FF:FF:FF`, `ifidx = WIFI_IF_STA`, `channel = 0` (current), `encrypt = false`.
13. `esp_now_set_peer_rate_config(bcast, &{ .phymode = WIFI_PHY_MODE_LR, .rate = WIFI_PHY_RATE_LORA_250K (or _500K) })`.
    - **Fallback** if that API is missing/returns error on the pinned IDF: `esp_wifi_config_espnow_rate(WIFI_IF_STA, WIFI_PHY_RATE_LORA_250K)` (deprecated API). Decide in M1 and record in §13.

Channel change at runtime: `esp_wifi_set_channel()` only (no re-init).

### 4.4 Send path
- `radio_send(buf, len, timeout_ms)` calls `esp_now_send(bcast, buf, len)` then waits on a binary semaphore given by the send callback (timeout 15 ms). ESP-NOW requires not overrunning its internal queue; waiting for the callback guarantees that.
- Broadcast has **no ACK and no MAC retries** — robustness comes from `tx_repeat`, the stateless codec, and PLC.
- With `tx_repeat = 2` the second copy is sent immediately after the first callback; it has `FLAG_REPEAT` set (informational only; receiver de-dups by seq).

### 4.5 Receive path
- The ESP-NOW receive callback runs in the **Wi-Fi task** (core 0, high priority). It must only: check `len ≤ 250`, copy `src_addr`, `rx_ctrl->rssi`, `esp_timer_get_time()`, and data into a `radio_rx_t`, then `xQueueSend(rx_queue, …, 0)`. On full queue: increment `stats.rx_queue_drop`. No logging, no parsing, no allocation.
- `rx_queue`: depth 16 × `sizeof(radio_rx_t)` (~264 B) ≈ 4.2 KB.

### 4.6 Radio statistics (exposed via console `stats`)
`tx_ok, tx_fail, tx_timeout, rx_total, rx_queue_drop, rx_bad_magic, rx_bad_version, rx_other_group, rx_dup, rx_own, last_rssi, rssi_avg (EWMA α=1/8), rssi_min`.

---

## 5. Audio subsystem

### 5.1 Headset and formats
Audio I/O is a **wired USB headset** (USB Audio Class 1.0) on the ESP32-S3 **native USB port running as USB host**, using Espressif's `espressif/usb_host_uac` component (on top of the IDF USB host library). The mic and the earphones show up as two separate UAC streams (RX and TX).

| Point | Rate | Format |
|-------|------|--------|
| Headset mic (UAC RX) | `R_in` ∈ {8, 16, 32, 48} kHz, preference 16 → 48 → 32 → 8 | 16-bit PCM, mono preferred; stereo → take left |
| Internal TX DSP | `R_in` → 8 000 Hz (decimate by `D_in = R_in/8000`) | int32 Q-format internally, int16 out |
| Codec | 8 000 Hz | int16 mono ↔ IMA-ADPCM 4-bit |
| Internal RX DSP | 8 000 Hz → `R_out` (interpolate by `D_out = R_out/8000`) | int16 |
| Headset earphones (UAC TX) | `R_out` ∈ {8, 16, 32, 48} kHz, same preference | 16-bit PCM, stereo or mono (same sample on both channels) |

Format selection at connect time: walk the device's alt-settings (`uac_host_get_device_info` / alt-setting list), pick the first preferred rate it supports with 16-bit samples, log the choice. 44.1 kHz-only or 24-bit-only headsets are **not supported in v1** (logged as "unsupported headset", LED error pattern). Most cheap USB headsets offer 48 kHz/16-bit; many also offer 16 kHz.

Rules:
- **Wired only.** 2.4 GHz wireless USB dongles share our band and would destroy range.
- Headset hardware volume is set to a fixed 80 % at connect (`uac_host_device_set_volume`), mute off; user volume is the digital volume in §5.3.
- **Hot-plug**: mic and earphones can connect/disconnect at any time (UAC driver events). Without a mic, PTT is denied (deny is shown on the LED since there are no earphones either); without earphones, received audio is still decoded and counted but discarded.
- The native USB port is now a host port ⇒ the USB-Serial-JTAG console/log on that port goes away (they share the S3's single USB PHY). Console + flashing stay on the UART port (D13), so nothing is lost.

### 5.2 Capture chain (tx_task, every 40 ms = 320 × D_in input samples)
1. `uac_host_device_read()` from the mic ring buffer until one frame (`320·D_in` samples, e.g. 1920 @ 48 kHz) is collected, timeout 100 ms (timeout ⇒ headset gone → event).
2. Stereo → take left channel; int16 → int32.
3. **DC-blocking high-pass** (1st-order IIR, fc ≈ 100 Hz, coefficient computed for `R_in`).
4. **Mic gain** `settings.mic_gain_db` (0…30 dB, default 6 — headset mics are hotter than bare MEMS; tune in M2), applied as Q12 multiplier.
5. **Anti-alias low-pass + decimate ÷D_in**: linear-phase FIR, fc = 3.4 kHz, one table per supported `D` (2, 4, 6; `D = 1` bypasses), Q15 coefficients generated by `tools/gen_fir.py` (scipy `firwin`) into `fir_coeffs.h`. Only every D-th output is computed (48 kHz: 63 taps × 8000 /s ≈ 0.5 M MAC/s — negligible).
6. **Soft limiter**: peak > −3 dBFS → fast-attack (1 ms) / slow-release (100 ms) gain reduction; then saturate to int16.
7. Output: 320 × int16 @ 8 kHz → codec.

The mic stream is kept running continuously (avoids start-up clicks and USB re-negotiation on every PTT); samples are discarded when not transmitting. DSP state (DC filter, FIR history, limiter) is reset at the start of each transmission.

### 5.3 Playback chain (play_task, every 40 ms = 320 samples @ 8 kHz)
1. `jb_get()` → one of `FRAME`, `MISSING`, `NOT_READY`, `ENDED` (see §7).
2. `FRAME` → `adpcm_decode()` → 320 int16. `MISSING` → PLC (§5.5). Otherwise → silence.
3. **Volume**: 11 steps (0…10), ~3 dB apart, lookup table Q14 multiplier, step 0 = mute.
4. **Tone mixer**: if a tone is queued (beep/roger/deny), it is generated by a phase accumulator sine and mixed (or replaces audio).
5. **Interpolate ×D_out** (zero-stuff + the same FIR family as §5.2, gain ×D) → `320·D_out` samples; duplicate to both channels if the earphones are stereo.
6. `uac_host_device_write()` into the earphone ring buffer — **blocking write (timeout 100 ms) is the playback clock**, paced by the headset's isochronous consumption.

play_task always runs and always writes (silence when idle) so the USB stream and timing never stop. No amp enable/anti-pop logic is needed (the headset handles it).

### 5.4 Codec — IMA-ADPCM
- Standard IMA step table (89 entries) + index table; 4 bits/sample; 320 samples → 160 bytes.
- **Stateless per packet**: encoder writes its `predictor` (int16) and `step_index` (uint8) **at the start of the frame** into the packet's codec header; decoder initialises from that. A lost packet therefore never corrupts later packets.
- Nibble order: low nibble = earlier sample (same as WAV IMA).
- Pure C, no IDF headers ⇒ host-unit-testable.
- Codec interface (`codec.h`) is a vtable so **Opus (codec_id 1/2) can be added later without touching protocol, radio, or jitter buffer**. Opus is *not* in v1.

### 5.5 Packet-loss concealment (PLC)
- 1st consecutive missing frame: replay last decoded frame × 0.5 with a 5 ms linear fade-in/out at boundaries.
- 2nd: replay × 0.25.
- ≥3rd: silence.
- Whenever real audio resumes after a gap, apply a 5 ms fade-in to avoid clicks.

### 5.6 Tones (all generated, no sound files)
| Tone | Pattern | When |
|------|---------|------|
| Talk-permit | 1000 Hz, 60 ms | PTT accepted, before audio is sent (local only) |
| Roger beep | 1500 Hz 60 ms + 1000 Hz 60 ms | Receiver, end of incoming transmission (setting `roger_beep`) |
| Deny | 400 Hz 100 ms ×2 | PTT pressed while channel busy and `busy_lockout = 1` |
| Channel N | N × 800 Hz 80 ms, 120 ms gap | After channel change |
| Volume | 1 short 1200 Hz click, pitch rises with level | Volume change |
| Low battery | 600 Hz 200 ms ×3 | Every 60 s when < 3.45 V |
| TOT warning | 2000 Hz 50 ms | 5 s before time-out-timer |
| Range test | 1 click per PONG, pitch mapped to RSSI (−100 dBm → 400 Hz … −40 dBm → 2000 Hz) | Range test mode |

Tones on the transmitting unit are played locally only (never transmitted).

### 5.7 Latency budget
| Stage | ms |
|-------|----|
| Capture frame accumulation | 40 |
| DSP + encode | < 1 |
| esp_now_send + air (≈ 7–10 ms at 250 k) | ~10 |
| Jitter buffer pre-roll (2 frames) | 80 |
| USB ring buffers (mic + earphones, ~20 ms each) | ~40 |
| **Total** | **≈ 170–200 ms** |

---

## 6. Firmware architecture

### 6.1 Repository layout
```
esp32-walkie-talkie/
├── README.md
├── CLAUDE.md                       # rules for AI-assisted sessions
├── docs/                           # this design
├── firmware/                       # ESP-IDF project root (idf.py runs here)
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   ├── partitions.csv
│   ├── main/
│   │   ├── CMakeLists.txt
│   │   ├── idf_component.yml       # espressif/led_strip
│   │   └── app_main.c              # init order + task creation only
│   └── components/
│       ├── board/      board.h pins.h board.c          # GPIO, buttons, LED, battery ADC
│       ├── audio_io/   audio_io.h usb_audio.c          # USB host + UAC headset (mic RX, earphones TX), format pick, hot-plug
│       ├── dsp/        dsp.h dcblock.c decim.c limiter.c tones.c fir_coeffs.h   (pure C)
│       ├── codec/      codec.h adpcm.c                   (pure C)
│       ├── proto/      proto.h proto.c                   (pure C)
│       ├── jitter/     jitter.h jitter.c                 (pure C)
│       ├── radio/      radio.h radio.c                   # ONLY file using esp_wifi/esp_now
│       ├── settings/   settings.h settings.c             # NVS blob
│       ├── app/        app.h app.c tx.c rx.c play.c ui.c rangetest.c
│       └── wt_console/ wt_console.h wt_console.c         # esp_console commands (not `console`: D12)
├── test_host/                      # host unit tests (CMake + Unity or plain asserts)
│   ├── CMakeLists.txt
│   ├── test_adpcm.c test_proto.c test_jitter.c test_dsp.c
└── tools/
    ├── gen_fir.py                  # generates fir_coeffs.h
    └── rangelog.py                 # parses range-test CSV from serial
```
Rule: components marked *pure C* must not include any ESP-IDF header (only `<stdint.h>`, `<stddef.h>`, `<stdbool.h>`, `<string.h>`). This is what makes them host-testable.

### 6.2 Tasks
| Task | Core | Prio | Stack | Period / trigger | Responsibility |
|------|------|------|-------|------------------|----------------|
| Wi-Fi (IDF) | 0 | 23 | — | — | Radio, runs ESP-NOW callbacks |
| `usb_host` (lib) | 0 | 15 | 4 KB | USB host lib events | `usb_host_lib_handle_events()` loop |
| `uac` (class driver) | 0 | 14 | 4 KB | UAC driver events | Connect/disconnect, format selection, start/stop streams |
| `play_task` | 1 | 20 | 4 KB | UAC write blocking, 40 ms | Jitter get, decode/PLC, volume, tones, interpolate, write |
| `tx_task` | 1 | 19 | 8 KB | UAC read blocking, 40 ms | Capture DSP; when TX active: encode, pack, send ×repeat |
| `rx_task` | 0 | 18 | 4 KB | `rx_queue` | Parse, filter, dedup, post events, `jb_put` |
| `app_task` | 0 | 10 | 4 KB | `app_evt_queue` + 50 ms tick | State machine (§6.3), TOT, busy logic, tone requests |
| `ui_task` | 0 | 5 | 3 KB | 10 ms | Debounce buttons → events; LED patterns; battery every 5 s |
| console (IDF REPL) | 0 | 2 | 6 KB | USB-Serial-JTAG | Settings, stats, test commands |

Shared data:
- Jitter buffer: protected by a mutex (`rx_task` writes, `play_task` reads; critical section < 50 µs).
- App state: `atomic` enum read by tx/play/ui; written only by `app_task`.
- Settings: copy-on-write — `settings_get()` returns pointer to immutable current struct; `settings_set()` builds new struct, swaps pointer, saves NVS from console task.

### 6.3 Application state machine (`app_task`)
```
                PTT_DOWN & !busy                       PTT_UP | TOT expired
   ┌────────┐ ─────────────────────► ┌──────────┐ ──────────────────────► ┌─────────┐
   │  IDLE  │                        │ TX_START │ (talk-permit tone 60ms) │ TX_END  │
   └────────┘ ◄──── after END ×3 ─── │  → TX    │                         │ send    │
     ▲   │                           └──────────┘                         │ END ×3  │
     │   │ VOICE pkt (group ok)                                           └─────────┘
     │   ▼                                                                      │
   ┌────────┐  END pkt / 400 ms no pkt  ┌──────────┐  tone done                  │
   │   RX   │ ────────────────────────► │ RX_TAIL  │ ─────────► IDLE ◄───────────┘
   └────────┘                           └──────────┘ (roger beep, 300 ms hang)
     │ PTT_DOWN: busy_lockout=1 → deny tone, stay RX
     │           busy_lockout=0 → drop RX, go TX_START
```
Events: `EV_PTT_DOWN, EV_PTT_UP, EV_BTN_UP_SHORT, EV_BTN_UP_LONG, EV_BTN_DN_SHORT, EV_BTN_DN_LONG, EV_BTN_BOTH_LONG, EV_RX_VOICE(src, session), EV_RX_END(src, session), EV_TICK, EV_TONE_DONE, EV_BATT(mv)`.

Rules:
- **Talker lock**: in RX the unit locks to `(src_mac, session)` of the first voice packet; other talkers are counted (`stats.rx_collision`) and ignored until RX ends.
- **Busy**: channel is busy if state is RX/RX_TAIL or any voice packet for our group was seen in the last 300 ms.
- **TX_START**: increments `session_id` (random at boot, then +1 per press), resets DSP + seq = 0, plays talk-permit tone; audio starts being sent after the tone (≈ 60 ms) so the first syllable isn't lost to the tone.
- **TOT** (time-out timer): `settings.tot_s` (default 60 s); warning tone at −5 s, then forced TX_END. PTT must be released and pressed again.
- **TX_END**: send `VOICE_END` 3× spaced 20 ms (tx_task does it), then IDLE.
- **Own packets**: ignored by comparing src MAC with own MAC.
- In TX, play_task outputs only local tones; received audio is muted (half-duplex).
- No mic connected ⇒ PTT_DOWN gives deny (LED + tone if earphones present).

### 6.4 Buttons
| Input | Short press (< 600 ms) | Long press (≥ 600 ms) |
|-------|------------------------|-----------------------|
| PTT | Hold = talk | — |
| UP | Volume + | Channel + (wraps 8 → 1) |
| DOWN | Volume − | Channel − |
| UP + DOWN together ≥ 2 s | Toggle range-test mode | |
| UP held at boot | Factory reset settings (LED flashes white 3×) | |

Debounce: 3 consecutive identical 10 ms samples. Active-low with internal pull-ups.

### 6.5 LED (onboard WS2812 via `led_strip` RMT driver, brightness 10 %)
| State | Pattern |
|-------|---------|
| Boot | White 300 ms |
| IDLE | Green 50 ms blink every 3 s |
| TX | Solid red |
| RX | Solid blue (brightness ∝ RSSI) |
| Busy deny | Red/blue fast flash 500 ms |
| Low battery | Yellow blink every 2 s (overrides idle) |
| Range test | Color from RSSI: green > −70, yellow −70…−85, red < −85, off = no pong |
| Error (init failure) | Magenta blinking, code via blink count |

### 6.6 Initialisation order (`app_main`)
1. NVS init (erase & retry on `ESP_ERR_NVS_NO_FREE_PAGES` / `NEW_VERSION_FOUND`).
2. `settings_load()` (defaults if missing / version mismatch / CRC fail).
3. `board_init()` (GPIO, LED, ADC). Check UP-at-boot → factory reset.
4. `audio_io_init()` (install USB host lib + UAC driver, start their tasks; headset may connect later — not an init failure).
5. `radio_init(&settings)`.
6. Create queues, mutex, then tasks in order: play, tx, rx, app, ui.
7. `console_start()`.
8. Log a boot banner: firmware version, IDF version, MAC, PSRAM size, flash size, channel, group, rate, TX power read-back.

Any init failure → LED error code + log + reboot after 10 s (no silent half-working state).

### 6.7 Memory
Total static + heap use is < 180 KB of internal RAM; PSRAM (8 MB octal) is enabled but **not required** in v1 (reserved for future Opus/recording). All audio buffers are statically allocated in internal RAM (DMA-capable). No `malloc` in steady state.

| Buffer | Size |
|--------|------|
| UAC mic ring buffer (~80 ms @ 48 kHz/16-bit/stereo) | 15 KB |
| UAC earphone ring buffer (~80 ms @ 48 kHz/16-bit/stereo) | 15 KB |
| Frame buffers at R (1920 samples × 2 ch × 2 B, ×2) | 15 KB |
| tx work buffers | 4 KB |
| rx_queue | 4.2 KB |
| Jitter buffer 16 × 176 B | 2.8 KB |

---

## 7. Jitter buffer (pure C, `jitter.c`)

- 16 slots indexed by `seq & 15`, each `{valid, seq, len, payload[≤ 200]}`.
- `jb_reset(session)` on new talker/session.
- `jb_put(seq, data, len, now_ms)`:
  - If not yet started: first packet sets `next_seq = seq`.
  - Duplicate (same seq, slot valid) → `JB_DUP`.
  - Late (`(int16_t)(seq − next_seq) < 0`) → `JB_LATE`, drop.
  - Too far ahead (`seq − next_seq ≥ 16`) → resync: clear all slots, `next_seq = seq`, store it, restart pre-roll (`stats.jb_resync`).
- `jb_get(now_ms)` (called once per 40 ms by play_task):
  - Pre-roll: return `NOT_READY` until ≥ 2 frames buffered or 80 ms since first put.
  - Slot for `next_seq` valid → `FRAME`, `next_seq++`.
  - Else if end-marker received and nothing ahead → `ENDED`.
  - Else → `MISSING`, `next_seq++` (PLC plays).
  - If buffered depth > 6 frames (burst/clock drift) → drop oldest to depth 3 (`stats.jb_trim`).
  - 10 consecutive MISSING (400 ms) → `ENDED` (talker vanished).
- Clock drift: two crystals at ±20 ppm → 1.6 ms per minute; trimming rule handles it; TOT bounds it.

Host tests must cover: in-order, reorder by 1–2, 10 % random loss, duplicates (tx_repeat=2), seq wrap 65535 → 0, burst of 8, talker vanish, new session mid-stream.

---

## 8. Settings (NVS namespace `wt`, key `cfg`, blob)

```c
typedef struct {
    uint16_t version;        // = SETTINGS_VERSION (1); mismatch → defaults
    uint8_t  channel;        // 1..8                       default 1
    uint16_t group_base;     // group = group_base + channel   default 0x5700
    uint8_t  volume;         // 0..10                      default 6
    uint8_t  tx_power_qdbm;  // 8..84 (0.25 dBm)            default 80 (20 dBm)
    uint8_t  phy_rate;       // 0 = LR 250k, 1 = LR 500k    default 0
    uint8_t  tx_repeat;      // 1..2                       default 1
    uint8_t  mic_gain_db;    // 0..30                      default 12
    uint8_t  roger_beep;     // 0/1                        default 1
    uint8_t  busy_lockout;   // 0/1                        default 1
    uint8_t  tot_s;          // 10..180                    default 60
    uint8_t  led_brightness; // 0..100 %                   default 10
    uint8_t  crypto_enabled; // 0/1 (M7)                   default 0
    uint8_t  psk[16];        // (M7)
    uint32_t crc32;          // over all preceding bytes
} settings_t;
```

Channel map (identical on all units, compile-time table):
| User CH | Wi-Fi channel | group_id |
|---------|---------------|----------|
| 1 | 1 | base+1 |
| 2 | 6 | base+2 |
| 3 | 11 | base+3 |
| 4 | 1 | base+4 |
| 5 | 6 | base+5 |
| 6 | 11 | base+6 |
| 7 | 1 | base+7 |
| 8 | 6 | base+8 |

CH 1–3 are on different RF channels (best isolation); 4–8 share RF with 1–3 but are logically separate. Changing `group_base` creates a "private" set of channels for your team.

---

## 9. Console (UART0 = devkit "UART" USB port, 115200, `esp_console_new_repl_uart()`, prompt `wt>`; see D13)

Host helper: `tools/wt_serial.py -p PORT -c "cmd" -t secs ...` (waits for the prompt first, because opening the UART port auto-resets the board).

| Command | Effect |
|---------|--------|
| `info` | Version, MAC, settings, battery |
| `stats [reset]` | Radio + audio + jitter stats |
| `set <key> <value>` | Any settings field (validated), applies live, saves NVS |
| `get <key>` | Read one setting |
| `defaults` | Restore defaults |
| `tone <name>` | Play a tone locally |
| `loopback on/off` | Headset mic → DSP → codec → decoder → earphones locally (M2/M3 test) |
| `headset` | Show connected headset, its alt-settings and the chosen rates (M2) |
| `droprate <0..50>` | Drop N % of received packets (PLC/jitter test) |
| `rangetest on/off` | Range test mode (also via UP+DOWN) |
| `txcw <s>` | Send PING burst at max rate for s seconds (throughput test) |
| `reboot` | Restart |

Range-test output is CSV: `t_ms,seq,rssi_local,rssi_remote,rx_count,lost,batt_mv` — parsed by `tools/rangelog.py`.

---

## 10. Range-test mode
Purpose: measure range **without a laptop in the field**.
- Unit in range-test mode sends `PING` every 200 ms; any unit (normal or range-test) answers `PONG` containing the RSSI it measured.
- Initiator: click tone per PONG with pitch by RSSI (min of both directions), LED color by RSSI, and logs CSV over USB.
- Per-second PER = 1 − pongs/pings.
- Walk away until clicks become irregular → that is the usable voice edge (voice needs PER < ~10 %).

---

## 11. Power
- Wi-Fi RX permanently on (no power save): ≈ 90–110 mA at 3.3 V.
- TX bursts at 20 dBm: ≈ 300–380 mA peak; average during talk ≈ 150 mA (≈ 25 % airtime).
- USB headset on the 5 V VBUS rail: typically 20–100 mA (measure yours in M5; the 5 V boost must supply ≥ 500 mA per USB spec).
- 18650 3000 mAh ⇒ ~20–25 h standby, ~8–12 h mixed use (estimate; measure in M5).
- Battery voltage via divider on ADC1 (ADC2 unusable with Wi-Fi): warn < 3.45 V, auto-power-off (deep sleep, wake on PTT) < 3.25 V.

---

## 12. Error handling & robustness
- All pure-C modules return status codes; no asserts in firmware paths after init.
- Task watchdog subscribed for `tx_task`, `play_task`, `rx_task`.
- Malformed packets: counted and dropped, never crash (proto parser bounds-checks `len` against type).
- Stuck PTT: TOT.
- Radio send errors: counted; 50 consecutive failures → radio re-init.
- Brown-out detector enabled at **level 7 (≈ 2.44 V)**, the S3 default – resets cleanly during deep battery sag. (On ESP32-S3 *lower* level numbers mean *higher* voltages: level 2 ≈ 3.19 V causes boot-loops on a 3.3 V rail — see D11.) Low-battery shutdown at 3.25 V VBAT (§11) happens in firmware well before this.

---

## 13. Decision log (ADR-lite)

| # | Decision | Alternatives rejected | Reason |
|---|----------|-----------------------|--------|
| D1 | ESP-NOW over LR PHY | LoRa SX1262 + Codec2; 802.11b 1 Mbps; BLE Coded PHY | LoRa needs extra hardware and ~2 kbps codec (robot-voice, complex). BLE Coded PHY (S3 supports 125 kbps) has similar budget but much harder to stream audio broadcast (periodic advertising) and less TX power. 802.11b has less sensitivity. **If > 1–2 km is required later, replace only `radio/` (interface stays) and the codec.** |
| D2 | Broadcast, no ACK | Unicast to each peer with ACK+retries | Group calls; retries would multiply airtime per listener. `tx_repeat` covers loss. |
| D3 | IMA-ADPCM 32 kbps | Opus 12–16 kbps, Codec2, raw PCM, G.711 | ADPCM: no deps, stateless frames, good quality. Opus better per bit but adds a component + CPU + complexity; reserved as codec_id 1/2. PCM/G.711 = 64–128 kbps, too much airtime. |
| D4 | 40 ms frames | 20 ms | Halves packet count/preamble overhead; one lost frame still concealable. |
| D5 | ~~Capture 16 kHz, decimate~~ superseded by D14 (decimate from headset rate) | Capture at 8 kHz | Proper anti-alias filter. |
| D6 | ~~Speaker at 8 kHz~~ superseded by D14 (interpolate to headset rate) | — | — |
| D7 | Audio paced by the audio device clock (now: headset USB isochronous stream, D14) | esp_timer at 40 ms | Removes clock-domain drift between timer and audio device. |
| D8 | ESP-IDF | Arduino-ESP32, PlatformIO | Full API access, deterministic tasks; PlatformIO may be used as a wrapper but idf.py is the reference. |
| D9 | No display in v1 | SSD1306 OLED | Simplicity; I2C pins reserved (HARDWARE §3) for later. |
| D10 | LR rate set with `esp_now_set_peer_rate_config(bcast, {WIFI_PHY_MODE_LR, WIFI_PHY_RATE_LORA_250K})` | `esp_wifi_config_espnow_rate()` (deprecated) | M1: works on IDF v5.4.2 for the broadcast peer; fallback kept in `radio.c` but unused. |
| D11 | Brown-out level 7 (≈ 2.44 V) | Level 2 (originally planned as "2.7 V") | M0: on ESP32-S3 level 2 ≈ 3.19 V → `BROWNOUT_RST` boot-loop on USB power. |
| D13 | Console = IDF default (UART0 primary, USB-Serial-JTAG secondary); REPL = `esp_console_new_repl_uart()` on UART0 | USB-Serial-JTAG as primary console / USB-JTAG REPL | M0/M1: our devkits are connected through the **UART port (WCH CH343 bridge, VID 0x1A86 PID 0x55D3)**, not the native USB port. With USB-JTAG primary, all output went to the unplugged native port, which looked like a boot hang (it wasn't). UART0 works on the port people actually plug in; native USB still gets logs. The USB-JTAG REPL API only exists when USB-JTAG is primary. |
| D14 | **Wired USB headset (UAC 1.0) via S3 USB host** replaces INMP441 + MAX98357A + speaker (2026-11-28, user decision) | I2S MEMS mic + class-D amp + speaker | One off-the-shelf part, private listening, better mic. Costs: 5 V VBUS boost, headset compatibility risk (some only do 44.1 kHz / 24-bit), resampling (cheap), loses USB-JTAG on the native port (console stays on UART). Radio, codec, protocol, jitter buffer unchanged. |
| D15 | **Keep half-duplex PTT** with the headset (2026-11-28, user decision) | Full duplex | Full duplex ≈ doubles airtime (two 32 kbps streams) → more collisions, no room for `tx_repeat=2` → shorter range. Max range is the priority. |
| D12 | Console component named `wt_console` | `console` | M0: a project component named `console` shadows ESP-IDF's `console` (esp_console.h) and breaks the build. Rule: never name a component after an IDF component. |

---

## 14. Extension points (designed in, not built in v1)
- **Opus**: implement `codec_opus.c` with `espressif/esp_audio_codec`, set codec_id 1 (8 kHz) or 2 (16 kHz, 20 kbps wide-band). Receivers that don't know a codec_id ignore the packet.
- **Encryption** (M7): AES-128-CCM (mbedtls), header as AAD, 4-byte tag, nonce = src MAC ‖ session ‖ seq ‖ group. Flag bit 0. Protects against casual listening only (nonce may repeat across reboots if session collides).
- **Repeater**: `hops` field in header; a unit in repeater mode re-broadcasts voice frames with hops+1 on the same channel after a 5 ms delay (dedup prevents loops).
- **Call tone / text pager**: new packet types 0x20/0x21.
- **OLED**: I2C on reserved pins, shows CH/vol/RSSI/battery.
- **Headset buttons as PTT/volume** via USB HID (many headsets expose a HID interface for vol±/mute); needs a HID host driver alongside UAC.
- **44.1 kHz headsets**: add a fractional (polyphase) resampler.
- **External LoRa radio**: swap `radio/` implementation.
