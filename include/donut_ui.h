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
enum class Img : uint8_t { LOCKUP, DONUT_L, DONUT_S, WORDMARK };
int  width(Img img);
int  height(Img img);
// Draws the image with its top-left at (x, y). Index 0 (the artwork's black
// background) is not drawn, so the logo sits on whatever is beneath it.
void draw(TFT_eSPI& t, Img img, int x, int y);
}

namespace DonutTheme {
// Same order as Theme::kPalettes in the DONUT_LABS build.
enum Id : uint8_t { CYBERPUNK = 0, MATRIX = 1, MILOPS = 2, FUTURISTIC = 3, CLASSIC = 4, COUNT = 5 };
Id          current();               // the saved theme (Settings::paletteIndex())
const char* name(Id id);
// Whether the current theme animates at all. CLASSIC does not.
bool        animated();
}

namespace DonutHome {
enum class Tile : uint8_t { NONE = 0, SETTINGS, THEME, SYSTEM, ABOUT };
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

namespace DonutBoot {
// The boot splash: the official lockup and a progress line.
void tick(TFT_eSPI& t, uint32_t now, uint32_t elapsedMs);
}

#endif  // DONUT_LABS
