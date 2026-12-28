// DONUT LABS — the interface layer over the SquachWatch-CYD firmware.
//
// Everything Donut Labs draws lives behind this header: the logo, the theme
// styles, the home dashboard, the ABOUT screen and the boot splash. It draws
// only through the TFT_eSPI interface it is handed (the frame sprite, as every
// other screen does) and owns no heap: the logo is RLE in flash, the layout
// is recomputed from the panel's size every frame, and the little state it
// keeps is a few static integers. Detection, radios, touch and the frame
// pipeline are not touched from here.
#pragma once
#if defined(DONUT_LABS)
#include <TFT_eSPI.h>
#include <stdint.h>
#include "detection.h"

// The upstream release this build is based on: a fixed string, so it reads
// the same whether the tree is built from git or from an unpacked zip.
#define DONUT_BASE_VERSION "v1.55.2"
#ifndef SQW_ENV
#define SQW_ENV "donutlabs-cyd"   // stamped by extra_script.py on device builds
#endif
#ifndef DONUT_FW_VERSION
#define DONUT_FW_VERSION "1.0.0"
#endif

namespace DonutLogo {
enum class Img : uint8_t { LOCKUP, DONUT_L, DONUT_S, WORDMARK, DONUT_M, DONUT_MS };
int  width(Img img);
int  height(Img img);
// Draws the image with its top-left at (x, y). Index 0 (the artwork's black
// background) is not drawn, so the logo sits on whatever is beneath it.
void draw(TFT_eSPI& t, Img img, int x, int y);
// The largest donut (L, M, MS, S) that fits availH, centred on cx in the
// band [top, top + availH). Draws nothing if not even the small one fits.
void drawFit(TFT_eSPI& t, int cx, int top, int availH, int pad = 6);
// Like draw(), but with the red and blue channels pulled `shift` px apart
// (chromatic aberration). shift <= 0 falls back to draw().
void drawAberration(TFT_eSPI& t, Img img, int x, int y, int shift);
// The channel shift for an animated glitch at time `now` (0 on CLASSIC).
int  glitchShift(uint32_t now);
// drawFit with the glitch animated from `now`.
void drawFitGlitch(TFT_eSPI& t, int cx, int top, int availH, uint32_t now, int pad = 6);
}

namespace DonutTheme {
// Same order as Theme::kPalettes in the DONUT_LABS build.
enum Id : uint8_t { CYBERPUNK = 0, MATRIX = 1, MILOPS = 2, FUTURISTIC = 3, CLASSIC = 4, COUNT = 5 };
// The panel style the saved theme draws in. The five Donut themes are their
// own style; the seven original palettes after them borrow the nearest one
// (CYBER GREEN gets the digital rain, GHOST the plain CLASSIC look...).
Id          current();
const char* name(Id id);
const char* currentName();           // the saved theme's own name, any of the twelve
// Whether the current theme animates at all. CLASSIC does not.
bool        animated();
}

namespace DonutHome {
// DETECTED is the first metric card: it opens the DETECTIONS list.
enum class Tile : uint8_t { NONE = 0, SETTINGS, THEME, SYSTEM, ABOUT, SENSING, DETECTED, TOOLKIT };
// The dashboard, drawn where the mascot scene used to be: everything above
// the button bar at barY. The title-bar icons and the button bar are drawn
// by the caller afterwards, exactly as on the stock screen, so their taps
// keep landing where main.cpp expects them.
void draw(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng, int barY,
          bool advance, uint8_t hitsThisBoot);
// Which dashboard tile (x, y) is on, for a panel w x h with the bar at barY.
Tile hit(int x, int y, int w, int h, int barY);
// Lights a tile for a moment after it is tapped.
void pressed(Tile tile, uint32_t now);
}

namespace DonutAbout {
void init(TFT_eSPI& t);
void tick(TFT_eSPI& t, uint32_t now, bool capTouch);
bool hitBack(int x, int y, int w, int h);
}

namespace DonutModePick {
// First-boot chooser: BASIC (the five essentials, nothing confusing) or
// ADVANCED (every setting). Shown once, before the home screen, to anyone who
// has not yet chosen (Settings::modeChosen()). The choice can be changed later
// from the MODE row at the top of Settings, so this is a soft default, not a
// lock-in. BASIC is the recommended, pre-highlighted option.
enum class Choice : uint8_t { NONE, BASIC, ADVANCED };
void   init(TFT_eSPI& t);
void   tick(TFT_eSPI& t, uint32_t now);
Choice hit(int x, int y, int w, int h);
}

namespace DonutSetTime {
// SET DATE & TIME: the board has no battery-backed clock chip, so time is
// lost whenever power is removed. The owner can set it here by hand -- from
// Settings > SYSTEM, from a tap on the DESK clock, and -- forced, with no
// CANCEL -- straight after every touch calibration -- or tap SYNC to fetch
// the time over WiFi (NTP) from a saved network, which the board also tries
// once on its own at boot when the clock is not trusted.
enum class Tap : uint8_t { NONE, SET, CANCEL, SYNC };
void init(TFT_eSPI& t, bool forced);
void tick(TFT_eSPI& t, uint32_t now);
// Every frame, with the touch as it is now: the -/+ buttons repeat while
// held. Returns SET once the clock took the time, CANCEL on CANCEL, SYNC
// when the WiFi-sync button is released (the caller does the sync).
Tap touch(bool down, int x, int y, uint32_t now, int w, int h);
// A one-line result/status shown on the preview row for a few seconds
// (e.g. "TIME SYNCED", "NO SAVED WIFI IN RANGE"). Pass millis() as now.
void setStatus(const char* msg, uint16_t color, uint32_t now);
bool forced();
}

namespace DonutDetections {
// DETECTIONS, from the home screen's DETECTED card: everything the board has
// logged, newest first (this boot's log, then the black box's older rows),
// each with the date and time it was first seen. A tap on a row opens it,
// with HUNT.
enum class Tap : uint8_t { NONE, BACK, HUNT };
void init(TFT_eSPI& t);
void tick(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng);
Tap  touch(int x, int y, int w, int h, const DetectionEngine& eng);
// The row HUNT was pressed on, copied out.
const Detection& picked();
}

namespace DonutThemes {
// THEMES: every theme in one list, a tile each with its colours. A tap puts
// it on at once; BACK leaves. From the home THEME tile and Settings > THEME.
void init(TFT_eSPI& t);
void tick(TFT_eSPI& t, uint32_t now);
// -1 BACK, 0..PALETTE_COUNT-1 a theme was picked, -2 nothing.
int  hit(int x, int y, int w, int h);
}

namespace DonutBoot {
// The boot splash: the power-on reel (lightning, HUD ring, donut, goggled
// head, SYSTEM ONLINE). tick() draws one frame at elapsedMs into it.
void tick(TFT_eSPI& t, uint32_t now, uint32_t elapsedMs);
// How long the reel runs (main.cpp holds the BOOT screen this long).
uint32_t durationMs();
}

#endif  // DONUT_LABS
