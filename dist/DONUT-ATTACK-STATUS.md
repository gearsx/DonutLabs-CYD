# Donut Attack — NM-RF-HAT toolkit status

Firmware build **v0.2** (`donutlabs-cyd-rf`). Flash ~90.6% of the 1.92 MB app slot.

- `DonutAttack-v0.2-app.bin`  → flash at **0x10000** (keeps touch calibration / NVS)
- `DonutAttack-v0.2-full.bin` → flash at **0x0** (bootloader + partitions + app)

All hat radios share the SPI bus (SCK18 / MISO19 / MOSI23) and the 22/27 control
pins; the hat's **DIP switch + mux** route the bus to one radio at a time, so
**set the DIP to the radio you're using**. Pin map confirmed against Bruce's
CYD-2432S028 definitions.

Driver note: every radio is **bit-banged** (software SPI/GPIO) with the shared
bus released to high-Z when idle — because this CYD's two hardware SPI hosts are
already taken by the display (VSPI) and touch (HSPI). This is why the stock
SmartRC / Adafruit / RF24 libraries can't be used here (they'd steal a bus and
kill the screen or touch, which we saw happen during nRF24 bring-up).

## Tool-by-tool status

| Radio | Tool | DIP | Status |
|---|---|---|---|
| nRF24 2.4GHz | Spectrum scanner | nRF24 | **HARDWARE-VERIFIED** (CE22/CSN27 auto-detect, touch survives) |
| nRF24 2.4GHz | Sniffer (promiscuous) | nRF24 | Flashed; **needs a traffic check** |
| nRF24 2.4GHz | MouseJack scan | nRF24 | **Needs board check** — logic from Bastille/Bruce, radio proven |
| nRF24 2.4GHz | MouseJack inject (auth-gated) | nRF24 | **Needs board check** — Logitech/MS frames; arm-gate + CAPSLOCK proof |
| CC1101 Sub-GHz | Detect + RSSI band scan | CC1101 | **Needs board check** — standard OOK register set |
| CC1101 Sub-GHz | OOK capture / replay | CC1101 | **Experimental** — async GDO0; may need timing tuning |
| PN532 NFC | Detect + read tag UID | PN532 | **Needs board check** — SPI (LSB-first), ISO14443A |
| IR | Capture / replay (raw) | IR | **Needs board check** — 38 kHz bit-bang |
| IR | TV-B-Gone (NEC power sweep) | IR | **Partial** — NEC-family brands only |

"Needs board check" = compiles clean, built from the Bruce reference + datasheets,
but not yet confirmed against the physical chip. Nothing is reported as working
until you see it work.

## Not included (by policy)
- Jammers / continuous-carrier flood (denial-of-service) — deliberately omitted.
- MouseJack inject is gated behind an on-screen "I OWN THIS — ARM" confirm and
  defaults to a benign CAPSLOCK-blink proof; for authorized testing only.

## How to reach it
Advanced → Settings → **RF HAT (nRF24)** → top-level radio picker (nRF24 /
CC1101 / NFC / IR).
