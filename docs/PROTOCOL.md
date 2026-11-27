# Over-the-Air Protocol v1

All multi-byte fields **little-endian**. All structs `__attribute__((packed))`.
Transport: ESP-NOW broadcast (`FF:FF:FF:FF:FF:FF`), LR PHY, max payload 250 bytes.
Sender address is taken from the ESP-NOW receive info (`src_addr`), not from the payload.

## 1. Common header (12 bytes)

| Off | Size | Field | Value / meaning |
|-----|------|-------|-----------------|
| 0 | 1 | `magic` | `0x57` ('W') |
| 1 | 1 | `version` | `1` — receivers drop other versions |
| 2 | 1 | `type` | see §2 |
| 3 | 1 | `flags` | bit0 ENCRYPTED, bit1 REPEAT (duplicate copy), bit2 SENDER_LOW_BATT, bits3-7 reserved = 0 |
| 4 | 2 | `group_id` | receivers drop if ≠ own group |
| 6 | 1 | `session` | per-PTT-press id (random at boot, +1 per press) |
| 7 | 1 | `hops` | 0 = original (reserved for repeater) |
| 8 | 2 | `seq` | frame sequence within session, starts at 0, wraps |
| 10 | 1 | `codec_id` | 0 = IMA-ADPCM 8 kHz/40 ms; 1 = Opus 8 kHz (reserved); 2 = Opus 16 kHz (reserved); 0xFF = n/a |
| 11 | 1 | `payload_len` | bytes following the header; must equal `len − 12` |

Validation order (each failure increments a stat and drops): `len ≥ 12` → magic → version → `payload_len == len−12` → type known → group match → src ≠ own MAC → type-specific length check.

## 2. Packet types

### 0x01 VOICE
Payload for `codec_id = 0` (164 bytes):
| Off | Size | Field |
|-----|------|-------|
| 0 | 2 | `predictor` int16 — ADPCM state at frame start |
| 2 | 1 | `step_index` uint8 (0..88) |
| 3 | 1 | `reserved` = 0 |
| 4 | 160 | ADPCM nibbles, 320 samples, low nibble first |

Total frame = 12 + 164 = **176 bytes**. Receivers drop VOICE with unknown `codec_id` (forward compatibility).

### 0x02 VOICE_END
Payload (2 bytes): `frames_sent` uint16. Sent 3× at 20 ms spacing; `seq` = last voice seq + 1 (same for all 3 copies).

### 0x10 PING (range test)
Payload (6 bytes): `t_ms` uint32 (sender uptime), `tx_power_qdbm` uint8, `rate` uint8.
`seq` increments per ping; `session` = range-test session.

### 0x11 PONG
Payload (8 bytes): `ping_seq` uint16, `rssi_at_responder` int8, `responder_batt_dv` uint8 (decivolts), `responder_rx_count` uint32 (pings received this session).
Sent once, 2–10 ms random delay after PING (avoids collisions when several responders).

### 0x12 TEST_BURST (throughput test, console `txcw`)
Payload: any bytes (txcw sends 164 random bytes → 176-byte frame, same size as VOICE). `session` random per run, `seq` increments; receiver counts packets/s and seq gaps.

### 0x20–0x2F reserved (call tone, text). 0x30–0x3F reserved (repeater control).

## 3. Airtime (LR 250 kbps, estimates)
| Packet | App bytes | + MAC/ESP-NOW overhead (~43 B) | Air time (excl. preamble) |
|--------|-----------|-------------------------------|---------------------------|
| VOICE | 176 | ~219 B | ~7 ms |
| PING/PONG | 18–20 | ~63 B | ~2 ms |

VOICE at 25 pkt/s ≈ 18–25 % channel occupancy (×2 with `tx_repeat = 2`).

## 4. Receiver de-duplication
Key = `(src_mac, session, seq)`; handled by the jitter buffer (same seq ⇒ `JB_DUP`). The REPEAT flag is informational only.

## 5. Compatibility rules
- Any change to header layout ⇒ bump `version`.
- New packet types / codec_ids may be added without bumping version (unknown ones are ignored).
- Reserved bits must be sent as 0 and ignored on receive.
