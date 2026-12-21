# Donut Labs

> **Designed. Tested. Glazed.** — a tactical surveillance-device detector for the
> ESP32‑2432S028R *"Cheap Yellow Display"* (CYD).

Donut Labs turns a $10 ESP32 touchscreen board into a standalone scanner that
sniffs Wi‑Fi and Bluetooth for the wireless signatures of surveillance and
tracking hardware — Flock Safety cameras, Axon body cameras, recording glasses,
AirTags and other proximity beacons, drones, card skimmers, and common pentest
gear. It runs on the bare board: no PC, no companion app, no account — just plug
it into USB.

<p align="center">
  <img src="installer/donutlabs-demo.gif" width="360"
       alt="Donut Labs power-on boot reel flowing into the live HUNT radar locking onto a tracked device">
</p>

<p align="center"><b>Flash it from your browser → <a href="#web-installer">Web installer</a></b></p>

---

## Built on SquachWatch‑CYD

Donut Labs stands on the shoulders of **[SquachWatch‑CYD](https://github.com/skizzophrenic/SquachWatch-CYD)**
by **skizzophrenic** — an excellent, deeply‑engineered detector for the CYD and a
growing family of ESP32 boards. The whole detection engine (the Wi‑Fi/BLE
sniffing, the device signatures, the multi‑board support, the PC‑compiled
emulator) is their work, and this project would not exist without it. Huge
thanks and full credit to the SquachWatch‑CYD authors and contributors.

Donut Labs is a **re‑skin and feature fork** focused on the 2.8" CYD with a
tactical, operator‑first aesthetic in place of the original vaporwave/mascot
theme. The original upstream README is preserved at
[`docs/README-upstream-SquachWatch.md`](docs/README-upstream-SquachWatch.md).

### What Donut Labs adds / changes

- **New identity & boot reel.** A procedural power‑on animation — the Donut Labs
  mark (a circuit‑board donut) wearing a tactical helmet and dual‑tube
  night‑vision goggles, HUD rings spinning up, and a *SYSTEM ONLINE* bar — over
  the **DONUT LABS // Designed. Tested. Glazed.** wordmark. Every frame is drawn
  by the same C++ that runs on the board.
- **Operator UI, no mascot.** The pet/mascot and the newsroom theme are removed
  in the Donut build; all SquachWatch wording is replaced with Donut Labs
  branding across every screen.
- **HUNT radar.** The old semicircle signal gauge is replaced with a true **PPI
  radar scope** — rotating sweep, range rings, NEAR/FAR gating, live RSSI,
  estimated proximity and a warmer/colder guide — for homing in on a chosen
  device.
- **Human sensing mode.** A presence/motion view that reacts to people and
  movement around the board.
- **Detections list.** The DETECTED card opens a dated detection list, and any
  entry can be sent straight to HUNT.
- **Appearance & Themes hub.** One unified menu for themes, backgrounds,
  brightness and accent — with added **Cyber Ops**, **Stealth** and **Arctic**
  themes plus a **Custom** theme with an 8‑colour accent picker. Restyle the
  whole UI live.
- **Manual date & time.** Set the clock by hand — no Wi‑Fi/NTP step required.
- **Offline by design.** Online update checks are removed; nothing phones home.
- **Browser web installer.** Flash the board straight from a web page (ESP Web
  Tools), with a panel picker for the two CYD display controllers.
- **ILI9341 build variant.** A second firmware build for the older CYD panel
  batch, so ILI9341 boards get correct colours.

---

## Hardware

- **Board:** ESP32‑2432S028R "Cheap Yellow Display" (CYD), 2.8" 320×240.
- **MCU:** ESP32‑D0WD‑V3, 4 MB flash.
- **Display:** ST7789 (most boards) or ILI9341 (older batch — use the ILI9341 build).
- **Touch:** resistive XPT2046 (calibrated on first boot).
- **USB‑serial:** CH340 (install the CH340 driver if no port appears).

> ⚠️ Donut Labs targets the 2.8" CYD. The upstream project supports many more
> boards; those paths are untouched here but are not the focus of this fork.

---

## <a id="web-installer"></a>Web installer (flash from your browser)

The easiest way to install. No toolchain required — just desktop **Chrome** or
**Edge** and a USB data cable.

The installer lives in [`installer/`](installer/) and is a self‑contained
static page (ESP Web Tools). Host it on any HTTPS site — including free **GitHub
Pages** — and visitors can flash their board in two clicks:

1. Open the page, **pick your panel** (ST7789 by default; ILI9341 if colours
   look wrong), and click **Flash my board**.
2. Choose the serial port, confirm the erase, and wait ~1–2 minutes.

> Browsers only allow USB flashing over **HTTPS** (or `localhost`), in desktop
> Chrome/Edge. Firefox, Safari and phones can't flash.

**Hosting it yourself:** copy the contents of `installer/` to your host (or
enable GitHub Pages on this repo). The page, manifests and firmware images use
relative paths, so the folder is drop‑in.

---

## Build from source

Donut Labs builds with [PlatformIO](https://platformio.org/).

```bash
# ST7789 CYD (the common board)
pio run -e donutlabs-cyd

# ILI9341 CYD (older panel batch, wrong colours on the ST7789 build)
pio run -e donutlabs-cyd-ili9341
```

The build flags are just the stock CYD environment plus `-DDONUT_LABS=1`; the
app code has no panel‑specific branches — only the TFT_eSPI user‑setup header
differs between ST7789 and ILI9341.

### Flashing a built image with esptool

```bash
# full, clean install (erases NVS / calibration — fine for a fresh board)
esptool --chip esp32 --port <PORT> --baud 921600 write-flash 0x0 donutlabs-<ver>-full.bin

# app-only (preserves touch calibration, clock and saved settings)
esptool --chip esp32 --port <PORT> --baud 921600 write-flash 0x10000 donutlabs-<ver>-app.bin
```

Replace `<PORT>` with e.g. `COM5` (Windows), `/dev/ttyUSB0` (Linux) or
`/dev/cu.usbserial-*` (macOS). On esptool v3 the subcommand is `write_flash`
(underscore).

---

## Emulator

Like upstream, the UI compiles for a PC so screens can be rendered and driven
without hardware — see [`sim/`](sim/). This is how the boot reel and the demo
clip above were captured.

---

## Credits & license

- **Upstream:** [SquachWatch‑CYD](https://github.com/skizzophrenic/SquachWatch-CYD)
  by skizzophrenic and contributors — the detection engine, board support and
  emulator. Thank you.
- **Donut Labs:** the tactical re‑skin, boot reel, HUNT radar, human‑sensing
  mode, Appearance & Themes hub, manual clock, web installer and ILI9341 build.

Licensed under the same terms as the upstream project — see [`LICENSE`](LICENSE).

> Donut Labs is a defensive, educational tool for spotting surveillance and
> tracking devices around you. Use it lawfully and responsibly.
