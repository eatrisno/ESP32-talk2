# ESP32-S3 Long-Range Walkie-Talkie

Half-duplex push-to-talk walkie-talkie on **ESP32-S3 N16R8**, using **ESP-NOW over Espressif's Wi-Fi Long-Range (LR) PHY at 250 kbps** for maximum range without extra radio hardware.

- Audio: wired **USB headset** (USB Audio Class) on the S3's native USB port in host mode · Power: 18650
- Codec: IMA-ADPCM 8 kHz (32 kbps), 40 ms frames, loss-tolerant
- Group broadcast on 8 channels, PTT + UP/DOWN buttons, RGB LED, tones
- USB console for settings and a laptop-free range-test mode

## Docs
| Doc | Contents |
|-----|----------|
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Full system design, decisions, tasks, state machine |
| [docs/HARDWARE.md](docs/HARDWARE.md) | BOM, pinout, wiring, antenna, power, regulatory |
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | Byte-exact packet format |
| [docs/IMPLEMENTATION_PLAN.md](docs/IMPLEMENTATION_PLAN.md) | Milestones M0–M7 with acceptance tests |

## Status
- M0 done (2026-11-28): skeleton builds, boots on both nodes.
- M1 done on the bench (2026-11-28): LR 250k link proven, 0 % loss over 1000 pings, 126 pkt/s throughput. Outdoor walk still to do (below).
- Design change D14/D15: USB headset instead of I2S mic/amp, still half-duplex PTT.
- Next: **M2 — USB headset audio I/O**.

### Range walk (M1 last item, needs two people or one long USB cable + laptop)
1. Node 2: power it from any USB charger/power bank (it answers pings automatically).
2. Node 1: on a laptop, `python tools/wt_serial.py -p <node1 port> -q -c "rangetest on" -t 600 | tee logs/walk1.log`
3. Walk apart with node 2, line of sight, boards held at chest height; note GPS distance where the CSV `lost` column starts climbing quickly.
4. `python tools/rangelog.py < logs/walk1.log` for a summary.

ESP-IDF version: **v5.4.2** (`~/esp/esp-idf`)

## Build (after M0)
```sh
cd firmware
idf.py set-target esp32s3
idf.py build flash monitor
```
Host unit tests:
```sh
cmake -S test_host -B test_host/build && cmake --build test_host/build && ctest --test-dir test_host/build
```
# ESP32-talk2
