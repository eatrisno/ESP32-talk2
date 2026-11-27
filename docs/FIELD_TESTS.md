# Field Tests & Hardware Validation Log

This document records physical test runs, hardware device enumerations, range test logs, and coexistence measurements for the ESP32-S3 Long-Range Walkie-Talkie project.

---

## Milestone 2: USB Audio & DSP Validation

**Date**: 2026-11-28  
**Hardware Tested**:
- Node 1: MAC `30:30:F9:13:BD:AC` (ESP32-S3-DevKitC-1 v0.2, 16 MB Flash, 8 MB Octal PSRAM)
- Node 2: MAC `F0:9E:9E:39:18:24` (ESP32-S3-DevKitC-1 v0.2, 16 MB Flash, 8 MB Octal PSRAM)
- Headset: USB wired headset plugged into Node 1 native USB port (GPIO19 D-, GPIO20 D+)

### 1. Headset USB Descriptor & Format Enumeration

Output of `headset` console command on Node 1:

```
=== USB Headset Status ===
--- Speaker / Earphones (TX) ---
  Status:       Connected (Streaming)
  USB Addr:     1, Interface: 2
  VID/PID:      0x12D1 / 0x0010
  Product:      KT USB Audio
  Manufacturer: KTMicro
  Serial:       2021-07-19-0000-0000-0000-
  Alt-settings (2 found):
    [Alt 1] 16-bit, 2 ch, rates: 44100 48000 96000 Hz
    [Alt 2] 24-bit, 2 ch, rates: 44100 48000 96000 Hz
  Chosen:       48000 Hz, 16-bit, 2 ch (factor D=6)
--- Microphone (RX) ---
  Status:       Connected (Streaming)
  USB Addr:     1, Interface: 1
  VID/PID:      0x12D1 / 0x0010
  Product:      KT USB Audio
  Manufacturer: KTMicro
  Serial:       2021-07-19-0000-0000-0000-
  Alt-settings (1 found):
    [Alt 1] 16-bit, 1 ch, rates: 44100 48000 Hz
  Chosen:       48000 Hz, 16-bit, 1 ch (factor D=6)
```

**Outcome**: Headset natively supports 48000 Hz 16-bit PCM for both microphone (1 ch) and earphones (2 ch). Matches preferred integer rate target $R_{in} = R_{out} = 48000\text{ Hz}$ ($D = 6$ decimation/interpolation to 8000 Hz internal baseband).

### 2. Audio Pipeline & Tones Verification

- **Tones Tested**: `permit` (1200+1600 Hz), `roger` (1000 Hz), `deny` (440 Hz), `vol` (1000 Hz), `batt` (800 Hz), `tot` (1000 Hz chirp).
- **Envelopes**: 5 ms cosine ramp up and down prevents start/end transient clicks.
- **Tone Execution**: Confirmed functional via `tone <name>` command.

### 3. Local DSP Audio Loopback Verification

- **Pipeline**:
  1. Headset Mic (`audio_mic_read`, 48 kHz mono)
  2. 1st-order IIR DC-Block ($f_c \approx 10\text{ Hz}$, symmetrical zero-truncation to eliminate limit cycles)
  3. Mic Gain Q14 LUT ($0\dots 30\text{ dB}$, default $12\text{ dB}$)
  4. FIR Decimator ÷6 ($f_c = 3400\text{ Hz}$, 63-tap linear phase) to 8 kHz mono
  5. Soft Limiter ($-3\text{ dBFS}$ threshold, fast attack, 100 ms release, int16 saturation)
  6. 4-slot FreeRTOS Loopback Queue
  7. Play Task Dequeue
  8. Volume LUT ($0\dots 10$, $\sim 3\text{ dB}$ steps)
  9. Polyphase FIR Interpolator ×6 ($f_c = 3400\text{ Hz}$) to 48 kHz
  10. Headset Earphone Output (`audio_spk_write`, 48 kHz stereo duplicated)
- **Peak Level Log**:
  ```
  loopback ON: mic -> DSP -> earphones
  I (1963) tx: Mic peak: -24.8 dBFS (gain 12 dB, peak sample 1891)
  I (3001) tx: Mic peak: -30.2 dBFS (gain 12 dB, peak sample 1016)
  I (4003) tx: Mic peak: -21.8 dBFS (gain 12 dB, peak sample 2673)
  ```
- **Clamping**: Verified in unit tests and hardware that soft limiter never exceeds int16 bounds.

### 4. Wi-Fi LR and USB Host Coexistence Verification

Run with USB host streaming audio continuously:
- **Ping/Pong Range Test**:
  - `rangetest on` on Node 1 with Node 2 active
  - Sent: 31 pings every 200 ms
  - Received: 31 pongs (0.0% round-trip loss)
  - Avg Local RSSI: -12 dBm, Remote RSSI: -10 dBm
- **CW Packet Burst Test**:
  - `txcw 3` run during active audio loopback
  - Packets Sent: 372 frames of 176 bytes back-to-back
  - Throughput: 124.0 pkt/s (174.5 kbit/s app payload)
  - Dropouts/Timeouts: `tx_timeout +0`, `tx_err +0`
- **Result**: Passed with zero packet error and zero audio interrupt starvation.
