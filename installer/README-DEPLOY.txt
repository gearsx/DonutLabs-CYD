DONUT LABS — WEB INSTALLER (deploy guide)
=========================================

WHAT THIS IS
  A browser-based flasher (ESP Web Tools). A visitor plugs their ESP32 CYD
  board into their computer by USB, picks their display panel, clicks
  "Flash my board", and the firmware is written straight from the page —
  no software to install.

FILES (upload ALL of them, together, in the same folder)
  index.html                        the installer page
  manifest-st7789.json              flash map for ST7789 boards (default)
  manifest-ili9341.json             flash map for ILI9341 boards
  manifest.json                     legacy single-panel map (ST7789) — harmless
  donutlabs-v1.7-st7789-full.bin    ST7789 full 4 MB image (flashed at 0x0)
  donutlabs-v1.7-ili9341-full.bin   ILI9341 full 4 MB image (flashed at 0x0)
  donutlabs-demo.gif                the boot + HUNT radar demo clip
  donutlabs-logo.png                the logo shown on the page
  donut-mark.png                    the browser-tab icon (favicon)

HOW TO PUT IT ONLINE
  1. Upload ALL the files above into one folder on your web host
     (e.g. yoursite.com/donut/  ->  yoursite.com/donut/index.html).
  2. That's it — open the page and the installer works.

THE PANEL PICKER (ST7789 vs ILI9341)
  CYD boards ship with one of two display controllers. Nearly all are ST7789
  (the default button). A minority are ILI9341 — on those, the ST7789 image
  shows wrong/inverted colors. The page lets the visitor pick; each choice
  loads its own manifest and its own firmware image. Tell people: try ST7789
  first, and only re-flash with ILI9341 if the colors look wrong.

TWO REQUIREMENTS (both are about the browser, not your host software)
  * HTTPS. The page MUST be served over https:// (or http://localhost while
    testing). Browsers block USB flashing on plain http. Most hosts give you
    https automatically; if yours doesn't, enable it before sharing the link.
  * The visitor must use desktop Google Chrome or Microsoft Edge. Firefox,
    Safari and phones cannot flash over USB — the page detects this and shows
    a message instead of the button.

NOTES
  * Nothing is sent to any server during flashing — the browser talks to the
    board directly over USB. The only external thing the page loads is the
    ESP Web Tools script from unpkg.com (a public CDN).
  * The falling-matrix background and the demo clip are self-contained
    (a canvas animation + a local GIF); no extra assets or network needed.
  * To update the firmware later, replace the .bin(s) with the new image(s)
    and update the version/filename/SHA in the manifest(s) and index.html.

Firmware: Donut Labs v1.7  ·  ESP32-2432S028 (CYD)
Full image · 4 MB · flash offset 0x0

  ST7789   SHA-256  2225f4df44585fe0aa63e5ef05755b18da9b1b0c610574ff3140ef7e57393b68
  ILI9341  SHA-256  e686c8b520b88e047bdd86ea344451cc52302d8b864497191df1d8e4a4d4a8f4
