# Hardware

Per unit (build 2 or more identical units).

## 1. Bill of materials (per unit)
| # | Part | Qty | Notes |
|---|------|-----|-------|
| 1 | ESP32-S3-DevKitC-1 **N16R8** (16 MB QIO flash, 8 MB octal PSRAM) | 1 | Best: module variant with U.FL connector (**ESP32-S3-WROOM-1U-N16R8**) for an external antenna. PCB-antenna boards work but range is lower. |
| 2 | **Wired USB headset** (USB Audio Class, mic + earphones), USB-A or USB-C | 1 | Must offer 16-bit at 8/16/32/48 kHz (most do 48 kHz). **No 2.4 GHz wireless dongles** (they jam our band). Check it in M2 with the `headset` command. See D14. |
| 3 | USB female breakout matching the headset plug (USB-A female, or USB-C female receptacle board) | 1 | Wired to GPIO19/20 + 5 V (see §4). An OTG adapter on the devkit's native port also works **only if 5 V is fed to that port's VBUS** — the devkit doesn't do that by default. |
| 4 | 5 V boost converter ≥ 1 A from 1-cell Li-ion (e.g., TPS61023/MT3608 module) | 1 | Feeds headset VBUS (USB requires ≥ 500 mA capability). Add 100 µF + 100 nF at the USB connector. |
| 5 | Tactile switch, large (PTT) | 1 | Side-mounted on enclosure |
| 6 | Tactile switch 6×6 mm (UP, DOWN) | 2 | |
| 7 | 18650 Li-ion cell (≥ 2500 mAh, protected) + holder | 1 | |
| 8 | TP4056 USB-C charger module **with protection** (DW01 + FS8205) | 1 | |
| 9 | 3.3 V buck-boost regulator ≥ 1 A (e.g., TPS63020/TPS63802-based module, Pololu S7V8F3) | 1 | Keeps 3.3 V from 4.2 V down to 2.8 V. Alternative: LDO AP2112K-3.3/ME6211 (≥ 500 mA, dropout ~250 mV) — loses the last ~15 % of battery. **Do not use the devkit's AMS1117 from battery** (1.1 V dropout). |
| 10 | Slide power switch | 1 | Between charger OUT+ and the 3.3 V / 5 V regulators |
| 11 | Electrolytic/polymer cap 470–1000 µF low-ESR + 100 nF ceramic | 1+1 | On 3V3 near the module (TX current peaks) |
| 12 | Electrolytic cap 100 µF + 100 nF | 1+1 | On headset VBUS at the USB connector |
| 13 | Resistors 100 kΩ ×2 + 100 nF cap | 1 set | Battery divider to ADC |
| 14 | (1U only) U.FL → RP-SMA pigtail + 2.4 GHz 3–5 dBi dipole | 1 | Must be 2.4 GHz rated |
| 15 | Enclosure (3D-printed / ABS box), **no metal near antenna** | 1 | USB socket for the headset on the side; keep the headset cable away from the antenna |

## 2. GPIO constraints on ESP32-S3 N16R8
Avoid:
- **GPIO 26–32**: SPI flash.
- **GPIO 33–37**: octal PSRAM (R8) — never use.
- **GPIO 0, 3, 45, 46**: strapping pins.
- **GPIO 19, 20**: native USB D−/D+ → **used for the USB headset (host mode)**.
- **GPIO 43, 44**: UART0 TX/RX = devkit "UART" USB port (console + flashing).
- **ADC2 pins (GPIO 11–20)** cannot be read while Wi-Fi runs → battery ADC must be on ADC1 (GPIO 1–10).

## 3. Pin assignment (defined in `board/pins.h`)
| Function | GPIO | Peripheral | Notes |
|----------|------|------------|-------|
| USB_DM (headset D−) | 19 | USB OTG (host) | Fixed by silicon |
| USB_DP (headset D+) | 20 | USB OTG (host) | Fixed by silicon |
| BTN_PTT (Talk) | 4 | GPIO in, pull-up | Active low external talk button (onboard BOOT GPIO 0 also supported) |
| BTN_UP (Vol+) | 1 | GPIO in, pull-up | Active low; held at boot = factory reset |
| BTN_DOWN (Vol−) | 2 | GPIO in, pull-up | Active low |
| VBAT_SENSE | 5 | ADC1_CH4 | 100k/100k divider, 100 nF to GND, 11 dB atten |
| RGB LED (onboard WS2812) | 48 | RMT | Devkit v1.0 = GPIO48, **v1.1 = GPIO38** → `CONFIG_WT_LED_GPIO` in Kconfig |
| Headset PTT Button | USB | USB HID INT IN | Inline headset talk / call button over USB HID |
| Reserved I2C SDA (OLED later) | 10 | — | |
| Reserved I2C SCL (OLED later) | 11 | — | |
| Reserved spare | 6, 7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 21 | — | |

## 4. Wiring
```
USB headset socket (USB-A female or USB-C receptacle breakout)
  VBUS ── +5 V (bench: devkit 5V pin | battery build: 5 V boost OUT)  (+100 µF +100 nF here)
  D−   ── GPIO19
  D+   ── GPIO20
  GND  ── GND
  USB-C receptacle only: 56 kΩ from CC1 → 5 V and 56 kΩ from CC2 → 5 V (host "default power" Rp),
  otherwise some USB-C headsets won't enable. (USB-A sockets need nothing extra.)

Power (battery build):
USB-C ─► TP4056 (protected) ─► BAT+ ── 18650
               OUT+ ─► SWITCH ─► VBAT_SW ─┬─► buck-boost 3.3 V ─► ESP32 3V3 pin  (+470–1000 µF +100 nF)
                                          ├─► 5 V boost ─► headset VBUS
                                          └─► 100k ─┬─ GPIO1 ─ 100 nF ─ GND
                                                    100k
                                                    GND
Buttons: GPIO7/8/9 ── switch ── GND
```
Notes:
- **Bench setup (M2)**: power the devkit from its UART port as now; take 5 V for the headset from the devkit's **5V header pin** (≈ 4.7 V after the board's diode — fine for headsets). Leave the devkit's native USB-C port unplugged (it is the same D−/D+ pair).
- Keep D−/D+ wires short (< 10 cm) and twisted together; full-speed USB (12 Mbit/s) tolerates breadboard wiring at that length.
- **USB + battery at the same time**: the devkit's USB 5 V → AMS1117 also drives 3V3. Back-feeding two regulators is usually tolerated but not guaranteed. Rule: **switch the battery OFF while USB is connected for flashing**, or add a Schottky diode on the buck-boost output (costs ~0.3 V — then use a 3.6 V setting if available). Decide per build; document on the unit.
- Ground: star from battery − to regulators, USB socket, ESP32.

### USB port to use
The ESP32-S3-DevKitC-1 has two USB-C ports. Plug into the one labelled **UART** (WCH CH343 bridge; shows up on macOS as `/dev/cu.usbmodem<serial>`, VID 0x1A86). Console input only works there (D13). Opening that port auto-resets the board (DTR/RTS circuit) — `tools/wt_serial.py` handles this. The native **USB** port is used by the headset (host mode, D14), so it no longer carries logs.

## 5. Antenna & RF — the range checklist
1. Prefer **WROOM-1U + external 2.4 GHz dipole**, mounted **vertical**, on top of the enclosure. Both units same polarisation.
2. PCB antenna boards: keep the antenna end of the board **outside/at the top** of the enclosure, nothing metal (battery, USB socket, headset cable, wires) within 15 mm of it, hands away from it.
3. Use a short, good-quality pigtail (< 15 cm).
4. **Height beats everything**: holding units above head/on a pole adds more range than any setting.
5. Don't put the body between the two units.
6. Pick the quietest channel (1/6/11) with a phone Wi-Fi analyzer; LR frames still collide with normal Wi-Fi energy.

## 6. Regulatory (TX power vs antenna gain)
2.4 GHz ISM EIRP limits vary by country (e.g., EU: 20 dBm EIRP; US FCC: 30 dBm conducted with ≤ 6 dBi; other countries — check your national regulator, e.g. SDPPI/Komdigi in Indonesia). EIRP = TX power + antenna gain − cable loss.
| Antenna | Max `tx_power_qdbm` for 20 dBm EIRP |
|---------|-------------------------------------|
| PCB ~2 dBi | 72 (18 dBm) |
| 3 dBi dipole | 68 (17 dBm) |
| 5 dBi dipole | 60 (15 dBm) |
Firmware default is 80 (20 dBm conducted). **Set it for your jurisdiction** via console `set tx_power_qdbm N`.

## 7. Power budget (estimates, verify in M5)
| State | 3V3 rail | 5 V headset VBUS |
|-------|----------|------------------|
| Idle listen | ~100 mA | 20–50 mA (headset idle) |
| RX audio, mid volume | ~100 mA | 30–100 mA |
| TX (20 dBm, 20 % duty) | ~150 mA avg, 380 mA peak | 20–50 mA |
Regulator must handle ≥ 500 mA peaks with < 100 mV droop → bulk capacitor mandatory. 5 V boost efficiency ~85 % ⇒ the headset costs roughly 40–150 mA from the cell; expect ~15–20 h standby on 3000 mAh (measure in M5).
