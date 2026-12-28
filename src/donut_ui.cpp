// DONUT LABS — logo, theme styles, home dashboard, ABOUT and boot splash.
// See include/donut_ui.h for what this owns and, more to the point, what it
// does not.
#if defined(DONUT_LABS)
#include "donut_ui.h"
#include "donut_logo_data.h"
#include "theme.h"
#include "settings.h"
#include "dex.h"
#include "ui_clear.h"
#include "clock.h"
#include "ui_log.h"
#include "privacy.h"
#include <time.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <Arduino.h>
#include <math.h>

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "unknown"
#endif

// ============================================================================
// Logo
// ============================================================================
namespace DonutLogo {
namespace {
struct Desc { uint16_t w, h; const uint16_t* pal; const uint8_t* rle; uint32_t len; };
Desc desc(Img img) {
    using namespace DonutLogoData;
    switch (img) {
        case Img::LOCKUP:   return { LOCKUP_W,   LOCKUP_H,   LOCKUP_PAL,   LOCKUP_RLE,   LOCKUP_LEN };
        case Img::DONUT_L:  return { DONUT_L_W,  DONUT_L_H,  DONUT_L_PAL,  DONUT_L_RLE,  DONUT_L_LEN };
        case Img::DONUT_S:  return { DONUT_S_W,  DONUT_S_H,  DONUT_S_PAL,  DONUT_S_RLE,  DONUT_S_LEN };
        case Img::DONUT_M:  return { DONUT_M_W,  DONUT_M_H,  DONUT_M_PAL,  DONUT_M_RLE,  DONUT_M_LEN };
        case Img::DONUT_MS: return { DONUT_MS_W, DONUT_MS_H, DONUT_MS_PAL, DONUT_MS_RLE, DONUT_MS_LEN };
        case Img::WORDMARK: default:
                            return { WORDMARK_W, WORDMARK_H, WORDMARK_PAL, WORDMARK_RLE, WORDMARK_LEN };
    }
}
}  // namespace

void drawFit(TFT_eSPI& t, int cx, int top, int availH, int pad) {
    static const Img order[] = { Img::DONUT_L, Img::DONUT_M, Img::DONUT_MS, Img::DONUT_S };
    for (Img img : order) {
        const int h = desc(img).h;
        if (h + pad <= availH) {
            draw(t, img, cx - desc(img).w / 2, top + (availH - h) / 2);
            return;
        }
    }
}
int width(Img img)  { return desc(img).w; }
int height(Img img) { return desc(img).h; }

void draw(TFT_eSPI& t, Img img, int x0, int y0) {
    const Desc d = desc(img);
    int x = 0, y = 0;
    for (uint32_t i = 0; i < d.len && y < d.h; i++) {
        const uint8_t b = d.rle[i];
        int n = (b >> 4) + 1;
        const uint8_t v = b & 15;
        // A run may carry on past the end of a row; split it at each edge.
        while (n > 0 && y < d.h) {
            const int seg = (d.w - x) < n ? (d.w - x) : n;
            if (v) t.drawFastHLine(x0 + x, y0 + y, seg, d.pal[v]);
            x += seg; n -= seg;
            if (x >= d.w) { x = 0; y++; }
        }
    }
}

// ---- RGB channel-shift (chromatic aberration) ----------------------------
// The logo drawn as three colour channels pulled apart horizontally: the red
// channel sampled `shift` px to one side, the blue channel `shift` px to the
// other, green down the middle. Where the three line up (the solid body) the
// true colour is rebuilt; at the edges they miss, leaving red and cyan
// fringes -- the retro "misregistered print / glitched signal" look. A pixel
// is drawn only where at least one channel's source is opaque, so the logo
// still floats on whatever is beneath it, same as draw().
//
// One row of palette indices is decoded at a time (all three samples share
// the row y), so this holds no heap and costs one LOGO_ROW_MAX byte buffer on
// the stack. Equal-colour spans are coalesced into drawFastHLine, which the
// flat donut body makes cheap.
static const int LOGO_ROW_MAX = 210;   // LOCKUP_W, the widest logo

void drawAberration(TFT_eSPI& t, Img img, int x0, int y0, int shift) {
    const Desc d = desc(img);
    if (shift <= 0 || (int)d.w > LOGO_ROW_MAX) { draw(t, img, x0, y0); return; }

    uint8_t row[LOGO_ROW_MAX];
    uint32_t i = 0;         // RLE decoder cursor, carried across rows
    int run = 0;
    uint8_t val = 0;
    auto nextIdx = [&]() -> uint8_t {
        if (run == 0) {
            if (i >= d.len) return 0;
            const uint8_t b = d.rle[i++];
            run = (b >> 4) + 1;
            val = b & 15;
        }
        run--;
        return val;
    };
    auto colAt = [&](int x) -> uint32_t {
        // 0xFFFFFFFF means "transparent here"; otherwise the packed 565 colour.
        const int xr = x - shift, xb = x + shift;
        const uint8_t ri = (xr >= 0 && xr < (int)d.w) ? row[xr] : 0;
        const uint8_t gi = row[x];
        const uint8_t bi = (xb >= 0 && xb < (int)d.w) ? row[xb] : 0;
        if (!ri && !gi && !bi) return 0xFFFFFFFFu;
        uint16_t c = 0;
        if (ri) c |= d.pal[ri] & 0xF800;
        if (gi) c |= d.pal[gi] & 0x07E0;
        if (bi) c |= d.pal[bi] & 0x001F;
        return c;
    };
    for (int y = 0; y < (int)d.h; y++) {
        for (int x = 0; x < (int)d.w; x++) row[x] = nextIdx();
        int x = 0;
        while (x < (int)d.w) {
            const uint32_t c = colAt(x);
            if (c == 0xFFFFFFFFu) { x++; continue; }
            int xe = x + 1;
            while (xe < (int)d.w && colAt(xe) == c) xe++;
            t.drawFastHLine(x0 + x, y0 + y, xe - x, (uint16_t)c);
            x = xe;
        }
    }
}

// How far to pull the channels apart at time `now`. The mark is CRISP almost
// all the time (shift 0 -> plain draw, pixel for pixel); every ~3.2 s a brief
// channel-split pulse swells in and out over a quarter second. So it reads as
// a sharp logo that occasionally glitches, not a permanently soft one -- the
// steady drift before this made the big desk mark look low-quality. 0 when the
// theme does not animate (CLASSIC).
int glitchShift(uint32_t now) {
    if (!DonutTheme::animated()) return 0;
    const uint32_t PERIOD = 3200, PULSE = 240;
    const uint32_t ph = now % PERIOD;
    if (ph >= PULSE) return 0;
    const float env = sinf((float)ph / PULSE * 3.14159265f);  // 0 -> 1 -> 0
    int v = (int)(env * 3.0f + 0.5f);                          // peak 3 px
    return v < 0 ? 0 : (v > 3 ? 3 : v);
}

// drawFit, with the channel-shift glitch animated from `now`, plus -- when the
// theme animates -- a slow idle float and a sonar ping that rises from behind
// the mark and swells past its edge. Subtle motion so the big desk donut reads
// as live, not a static sticker; on-theme for a detector, and tinted to the
// theme's accent so it follows whatever palette is set.
void drawFitGlitch(TFT_eSPI& t, int cx, int top, int availH, uint32_t now, int pad) {
    static const Img order[] = { Img::DONUT_L, Img::DONUT_M, Img::DONUT_MS, Img::DONUT_S };
    for (Img img : order) {
        const int h = height(img);
        if (h + pad > availH) continue;
        const int w = width(img);
        int dy = 0;
        if (DonutTheme::animated()) {
            // A gentle float: a couple of pixels, about a 1.8 s cycle.
            dy = (int)lroundf(2.2f * sinf((float)now * 0.0035f));
            // The ping: a ring that grows from just outside the mark and fades
            // as it goes. Drawn BEFORE the mark, so the mark sits on top and
            // only the part past its edge shows -- an outward pulse. Two rings,
            // half a period apart, so the pulse never fully empties.
            const int ccx = cx;
            const int ccy = top + (availH - h) / 2 + dy + h / 2;
            const int rMin = (w < h ? w : h) / 2;
            const uint32_t PING = 2600;
            for (int k = 0; k < 2; k++) {
                float pp = (float)((now + k * (PING / 2)) % PING) / (float)PING;  // 0..1
                int amt = (int)(140.0f * (1.0f - pp));            // bright near the mark
                if (amt <= 0) continue;
                if (amt > 256) amt = 256;
                const int R = rMin + 2 + (int)(26.0f * pp);
                const uint16_t c = Theme::blend(Theme::BG, Theme::CYAN, (uint16_t)amt);
                t.drawCircle(ccx, ccy, R, c);
                if (pp < 0.4f) t.drawCircle(ccx, ccy, R + 1, c);  // a touch thicker as it leaves
            }
        }
        drawAberration(t, img, cx - w / 2, top + (availH - h) / 2 + dy, glitchShift(now));
        return;
    }
}
}  // namespace DonutLogo

// ============================================================================
// Theme styles
// ============================================================================
namespace DonutTheme {
Id current() {
    const uint8_t i = Settings::paletteIndex();
    if (i < COUNT) return (Id)i;
    // The original palettes, in table order: VAPORWAVE, CYBER GREEN,
    // AMBER TERM, BUBBLEGUM, GHOST, BLOOD, DUSK.
    static const Id STYLE[] = { CYBERPUNK, MATRIX, MILOPS, CYBERPUNK, CLASSIC, MILOPS, FUTURISTIC };
    const uint8_t k = (uint8_t)(i - COUNT);
    return k < sizeof(STYLE) / sizeof(STYLE[0]) ? STYLE[k] : CYBERPUNK;
}
const char* currentName() {
    const uint8_t i = Settings::paletteIndex();
    return i < Theme::PALETTE_COUNT ? Theme::kPalettes[i].name : "?";
}
const char* name(Id id) {
    switch (id) {
        case CYBERPUNK:  return "CYBERPUNK";
        case MATRIX:     return "MATRIX";
        case MILOPS:     return "MILITARY CYBER OPS";
        case FUTURISTIC: return "FUTURISTIC";
        case CLASSIC:    return "CLASSIC";
        default:         return "?";
    }
}
bool animated() { return current() != CLASSIC; }
}  // namespace DonutTheme

namespace {

using DonutTheme::Id;

// Small helpers shared by the dashboard and ABOUT. Text is placed with
// setCursor/print/textWidth only: that is the part of TFT_eSPI the firmware's
// PC emulator implements, so what is checked there is what the board draws.
void textAt(TFT_eSPI& t, int x, int y, const char* s, uint16_t fg, uint8_t font = 1, uint8_t size = 1) {
    t.setTextFont(font);
    t.setTextSize(size);
    t.setTextColor(fg);
    t.setCursor(x, y);
    t.print(s);
}
int textW(TFT_eSPI& t, const char* s, uint8_t font = 1, uint8_t size = 1) {
    t.setTextFont(font);
    t.setTextSize(size);
    return t.textWidth(s);
}
void textCentered(TFT_eSPI& t, int cx, int y, const char* s, uint16_t fg, uint8_t font = 1, uint8_t size = 1) {
    textAt(t, cx - textW(t, s, font, size) / 2, y, s, fg, font, size);
}

// A panel in the current theme's style. Every theme gets the same box --
// TASKBAR fill, a border -- and its own way of finishing it.
void panel(TFT_eSPI& t, int x, int y, int w, int h, const char* title, uint32_t now) {
    const Id th = DonutTheme::current();
    switch (th) {
        case DonutTheme::FUTURISTIC:
            t.fillRoundRect(x, y, w, h, 5, Theme::TASKBAR);
            t.drawRoundRect(x, y, w, h, 5, Theme::PURPLE);
            // A short bright segment along the top edge, like an instrument bezel.
            t.drawFastHLine(x + 8, y, w / 3, Theme::CYAN);
            break;
        case DonutTheme::CYBERPUNK: {
            t.fillRect(x, y, w, h, Theme::TASKBAR);
            // The "glow": a dim outer ring, the neon line, a dim inner ring.
            const uint16_t halo = Theme::blend(Theme::PURPLE, Theme::BG, 150);
            t.drawRect(x - 1, y - 1, w + 2, h + 2, halo);
            t.drawRect(x, y, w, h, Theme::PURPLE);
            t.drawRect(x + 1, y + 1, w - 2, h - 2, Theme::blend(Theme::PURPLE, Theme::TASKBAR, 170));
            // Cyan cut corners, top-left and bottom-right.
            t.drawFastHLine(x, y, 10, Theme::CYAN);
            t.drawFastVLine(x, y, 10, Theme::CYAN);
            t.drawFastHLine(x + w - 10, y + h - 1, 10, Theme::CYAN);
            t.drawFastVLine(x + w - 1, y + h - 10, 10, Theme::CYAN);
            break;
        }
        case DonutTheme::MILOPS: {
            t.fillRect(x, y, w, h, Theme::TASKBAR);
            t.drawRect(x, y, w, h, Theme::VAPOR_PURPLE);
            // Targeting brackets on every corner.
            const int b = 7;
            const uint16_t c = Theme::PURPLE;
            t.drawFastHLine(x, y, b, c);             t.drawFastVLine(x, y, b, c);
            t.drawFastHLine(x + w - b, y, b, c);     t.drawFastVLine(x + w - 1, y, b, c);
            t.drawFastHLine(x, y + h - 1, b, c);     t.drawFastVLine(x, y + h - b, b, c);
            t.drawFastHLine(x + w - b, y + h - 1, b, c); t.drawFastVLine(x + w - 1, y + h - b, b, c);
            break;
        }
        case DonutTheme::MATRIX:
            t.fillRect(x, y, w, h, Theme::BG);
            t.drawRect(x, y, w, h, Theme::PURPLE);
            break;
        case DonutTheme::CLASSIC:
        default:
            t.fillRect(x, y, w, h, Theme::TASKBAR);
            t.drawRect(x, y, w, h, Theme::PURPLE);
            break;
    }
    (void)now;
    if (title && title[0]) {
        char buf[28];
        snprintf(buf, sizeof buf, th == DonutTheme::MATRIX ? "> %s" : "%s", title);
        textAt(t, x + 5, y + 4, buf, Theme::CYAN);
    }
}

// ---- digital rain (MATRIX) -----------------------------------------------
// Columns of 0/1 behind the panels. A handful of shorts per column, nothing
// allocated; stepped only on `advance` so the 3.5"'s two-band draw (not this
// board, but the same code) does not run it at double speed.
const int RAIN_COLS = 40;
int16_t s_rainY[RAIN_COLS];
uint8_t s_rainSpd[RAIN_COLS];
bool    s_rainInit = false;
uint32_t s_rainLast = 0;

void drawRain(TFT_eSPI& t, int top, int bottom, int w, uint32_t now, bool advance) {
    const int cell = 8, cols = w / cell < RAIN_COLS ? w / cell : RAIN_COLS;
    if (!s_rainInit) {
        for (int i = 0; i < RAIN_COLS; i++) {
            s_rainY[i] = (int16_t)random(top - 120, bottom);
            s_rainSpd[i] = (uint8_t)random(1, 4);
        }
        s_rainInit = true;
        s_rainLast = now;
    }
    if (advance && now - s_rainLast >= 60) {
        s_rainLast = now;
        for (int i = 0; i < cols; i++) {
            s_rainY[i] += s_rainSpd[i] * 4;
            if (s_rainY[i] - 8 * cell > bottom) { s_rainY[i] = (int16_t)(top - random(0, 80)); s_rainSpd[i] = (uint8_t)random(1, 4); }
        }
    }
    t.setTextFont(1);
    t.setTextSize(1);
    for (int i = 0; i < cols; i++) {
        const int x = i * cell + 1;
        for (int k = 0; k < 7; k++) {
            const int y = s_rainY[i] - k * cell;
            if (y < top || y + cell > bottom) continue;
            const uint16_t c = k == 0 ? Theme::VAPOR_PINK : Theme::blend(Theme::GREEN, Theme::BG, (uint16_t)(60 + k * 26));
            t.setTextColor(c);
            t.setCursor(x, y);
            t.print(((i * 7 + y / cell + k) & 3) ? "1" : "0");
        }
    }
}

// ---- tile icons, from primitives (no bitmaps) ----------------------------
void iconGear(TFT_eSPI& t, int cx, int cy, int r, uint16_t c) {
    for (int k = 0; k < 8; k++) {
        const float a = k * 0.785398f;
        const int x = cx + (int)lroundf(cosf(a) * (r + 1)), y = cy + (int)lroundf(sinf(a) * (r + 1));
        t.fillRect(x - 2, y - 2, 4, 4, c);
    }
    t.fillCircle(cx, cy, r - 1, c);
    t.fillCircle(cx, cy, r / 2 - 1, Theme::TASKBAR);
}
void iconPalette(TFT_eSPI& t, int cx, int cy, int r) {
    t.fillCircle(cx - r / 2, cy - r / 3, r / 2, Theme::CYAN);
    t.fillCircle(cx + r / 2, cy - r / 3, r / 2, Theme::PINK);
    t.fillCircle(cx, cy + r / 2, r / 2, Theme::GREEN);
    t.drawCircle(cx, cy, r + 2, Theme::PURPLE);
}
void iconChip(TFT_eSPI& t, int cx, int cy, int r, uint16_t c) {
    t.drawRect(cx - r, cy - r, 2 * r, 2 * r, c);
    for (int k = -r + 3; k < r - 1; k += 4) {
        t.drawFastHLine(cx - r - 3, cy + k, 3, c);
        t.drawFastHLine(cx + r, cy + k, 3, c);
        t.drawFastVLine(cx + k, cy - r - 3, 3, c);
        t.drawFastVLine(cx + k, cy + r, 3, c);
    }
    // A pulse trace across the die.
    t.drawLine(cx - r + 2, cy, cx - 3, cy, Theme::GREEN);
    t.drawLine(cx - 3, cy, cx - 1, cy - r + 3, Theme::GREEN);
    t.drawLine(cx - 1, cy - r + 3, cx + 2, cy + r - 3, Theme::GREEN);
    t.drawLine(cx + 2, cy + r - 3, cx + 4, cy, Theme::GREEN);
    t.drawLine(cx + 4, cy, cx + r - 2, cy, Theme::GREEN);
}
void iconInfo(TFT_eSPI& t, int cx, int cy, int r, uint16_t c) {
    t.drawCircle(cx, cy, r, c);
    t.drawCircle(cx, cy, r - 1, c);
    t.fillRect(cx - 1, cy - 1, 3, r - 2, c);
    t.fillRect(cx - 1, cy - r + 3, 3, 3, c);
}

// A person with the radio waves either side: HUMAN SENSING.
void iconPerson(TFT_eSPI& t, int cx, int cy, int r, uint16_t c) {
    t.fillCircle(cx, cy - r + 3, 3, c);
    t.fillRoundRect(cx - 3, cy - r + 7, 7, r + 2, 2, c);
    for (int k = 0; k < 2; k++) {
        const int rr = r - 2 + k * 3;
        const uint16_t wc = k ? Theme::blend(Theme::GREEN, Theme::BG, 110) : Theme::GREEN;
        for (int a = -40; a <= 40; a += 8) {
            const float ra = a * 0.0174533f;
            t.drawPixel(cx - (int)(cosf(ra) * rr) - 1, cy + (int)(sinf(ra) * rr), wc);
            t.drawPixel(cx + (int)(cosf(ra) * rr) + 1, cy + (int)(sinf(ra) * rr), wc);
        }
    }
}

// ---- radar sweep (the "scanning" indicator) ------------------------------
void radar(TFT_eSPI& t, int cx, int cy, int r, uint32_t now, bool active) {
    t.fillCircle(cx, cy, r, Theme::BG);
    t.drawCircle(cx, cy, r, Theme::PURPLE);
    t.drawCircle(cx, cy, r * 2 / 3, Theme::blend(Theme::PURPLE, Theme::BG, 140));
    t.drawCircle(cx, cy, r / 3, Theme::blend(Theme::PURPLE, Theme::BG, 140));
    t.drawFastHLine(cx - r, cy, 2 * r, Theme::blend(Theme::PURPLE, Theme::BG, 170));
    t.drawFastVLine(cx, cy - r, 2 * r, Theme::blend(Theme::PURPLE, Theme::BG, 170));
    if (!active) return;
    if (!DonutTheme::animated()) {
        t.fillCircle(cx, cy, 3, Theme::GREEN);
        return;
    }
    const float a = (now % 2400) / 2400.0f * 6.283185f;
    for (int k = 0; k < 4; k++) {
        const float b = a - k * 0.12f;
        const uint16_t c = Theme::blend(Theme::GREEN, Theme::BG, (uint16_t)(k * 55));
        t.drawLine(cx, cy, cx + (int)(cosf(b) * (r - 1)), cy + (int)(sinf(b) * (r - 1)), c);
    }
}

// ---- layout ----------------------------------------------------------------
struct Rect { int16_t x, y, w, h; };
bool inRect(const Rect& r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

struct Layout {
    bool  wide;
    int   headH;
    int   nTiles;   // 3 in BASIC (the main tools), 5 in ADVANCED
    Rect  status;
    Rect  metric[3];
    Rect  tile[5];
#if defined(DONUT_ATTACK)
    Rect  toolkit;  // full-width NM-RF-HAT launcher, between metrics and tiles
#endif
};

Layout layout(int w, int h, int barY) {
    Layout L;
    L.wide = w > h;
    L.headH = 28;
    const int m = 4, gap = 4;
    int y = L.headH + 2;
    const int statusH = L.wide ? 60 : 74;
    L.status = { (int16_t)m, (int16_t)y, (int16_t)(w - 2 * m), (int16_t)statusH };
    y += statusH + gap;
    const int metricH = 34;
    const int mw = (w - 2 * m - 2 * gap) / 3;
    for (int i = 0; i < 3; i++)
        L.metric[i] = { (int16_t)(m + i * (mw + gap)), (int16_t)y, (int16_t)mw, (int16_t)metricH };
    y += metricH + gap;
#if defined(DONUT_ATTACK)
    // A full-width Tool Kit launcher bar, right under the metric row.
    const int tkH = 26;
    L.toolkit = { (int16_t)m, (int16_t)y, (int16_t)(w - 2 * m), (int16_t)tkH };
    y += tkH + gap;
#endif
    const int bottom = barY - gap;
    // BASIC consolidates the hub to the three main tools (SETTINGS, THEMES,
    // SENSING); ADVANCED keeps all five. The technical tiles (SYSTEM, ABOUT)
    // are a mode switch away, never lost.
    const int nT = Settings::basicMode() ? 3 : 5;
    L.nTiles = nT;
    if (L.wide) {
        const int tw = (w - 2 * m - (nT - 1) * gap) / nT;
        for (int i = 0; i < nT; i++)
            L.tile[i] = { (int16_t)(m + i * (tw + gap)), (int16_t)y, (int16_t)tw, (int16_t)(bottom - y) };
    } else if (nT <= 3) {
        // Basic portrait: one clean row of three, full height.
        const int tw = (w - 2 * m - (nT - 1) * gap) / nT;
        for (int i = 0; i < nT; i++)
            L.tile[i] = { (int16_t)(m + i * (tw + gap)), (int16_t)y, (int16_t)tw, (int16_t)(bottom - y) };
    } else {
        // Advanced portrait: three across, then two wider ones under them.
        const int th = (bottom - y - gap) / 2;
        const int t3 = (w - 2 * m - 2 * gap) / 3, t2 = (w - 2 * m - gap) / 2;
        for (int i = 0; i < 3; i++)
            L.tile[i] = { (int16_t)(m + i * (t3 + gap)), (int16_t)y, (int16_t)t3, (int16_t)th };
        for (int i = 0; i < 2; i++)
            L.tile[3 + i] = { (int16_t)(m + i * (t2 + gap)), (int16_t)(y + th + gap), (int16_t)t2, (int16_t)th };
    }
    return L;
}

DonutHome::Tile s_pressTile = DonutHome::Tile::NONE;
uint32_t        s_pressAt   = 0;
bool pressLive0(uint32_t now) { return s_pressTile == DonutHome::Tile::DETECTED && now - s_pressAt < 180; }

// WiFi frames a second, from the sniffer's running total.
uint32_t s_wfLastTotal = 0, s_wfLastAt = 0, s_wfRate = 0;

void fmtAgo(char* out, size_t n, uint32_t ms) {
    const uint32_t s = ms / 1000;
    if (s < 60)        snprintf(out, n, "%lus ago", (unsigned long)s);
    else if (s < 3600) snprintf(out, n, "%lum ago", (unsigned long)(s / 60));
    else               snprintf(out, n, "%luh ago", (unsigned long)(s / 3600));
}

void chip(TFT_eSPI& t, int x, int y, const char* label, bool on, uint32_t now) {
    const int w = textW(t, label) + 14;
    t.fillRoundRect(x, y, w, 12, 3, Theme::TASKBAR);
    t.drawRoundRect(x, y, w, 12, 3, on ? Theme::GREEN : Theme::blend(Theme::RED, Theme::BG, 90));
    const bool lit = on && (!DonutTheme::animated() || (now / 600) % 4 != 0);
    t.fillCircle(x + 5, y + 6, 2, lit ? Theme::GREEN : (on ? Theme::blend(Theme::GREEN, Theme::BG, 140) : Theme::RED));
    textAt(t, x + 10, y + 3, label, on ? Theme::CYAN : Theme::RED);
}
int chipW(TFT_eSPI& t, const char* label) { return textW(t, label) + 14; }

}  // namespace

// ============================================================================
// Home dashboard
// ============================================================================
namespace DonutHome {

void pressed(Tile tile, uint32_t now) { s_pressTile = tile; s_pressAt = now ? now : 1; }

Tile hit(int x, int y, int w, int h, int barY) {
    const Layout L = layout(w, h, barY);
    static const Tile orderAdv[5]   = { Tile::SETTINGS, Tile::THEME, Tile::SENSING, Tile::SYSTEM, Tile::ABOUT };
    static const Tile orderBasic[3] = { Tile::SETTINGS, Tile::THEME, Tile::SENSING };
    const Tile* order = L.nTiles <= 3 ? orderBasic : orderAdv;
    for (int i = 0; i < L.nTiles; i++)
        if (inRect(L.tile[i], x, y)) return order[i];
    if (inRect(L.metric[0], x, y)) return Tile::DETECTED;
#if defined(DONUT_ATTACK)
    if (inRect(L.toolkit, x, y)) return Tile::TOOLKIT;
#endif
    return Tile::NONE;
}

void draw(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng, int barY, bool advance, uint8_t hits) {
    const int w = t.width(), h = t.height();
    const Layout L = layout(w, h, barY);
    const Id th = DonutTheme::current();

    // Backdrop: the whole screen, so nothing from another screen survives.
    t.fillRect(0, 0, w, h, Theme::BG);
    if (th == DonutTheme::MATRIX) drawRain(t, L.headH, h, w, now, advance);
    else if (th == DonutTheme::MILOPS || th == DonutTheme::FUTURISTIC) {
        // A faint grid: a plotting table / an instrument face.
        const uint16_t g = Theme::blend(Theme::PURPLE, Theme::BG, 215);
        for (int x = 0; x < w; x += 16) t.drawFastVLine(x, L.headH, h - L.headH, g);
        for (int y = L.headH; y < h; y += 16) t.drawFastHLine(0, y, w, g);
    }

    // ---- header: the corner icons stay where main.cpp hit-tests them ------
    // (Theme::TITLE_ICON_W at each end; the caller draws them afterwards).
    const int lx = Theme::TITLE_ICON_W + 2;
    {
        // The header mark glitches too, but gently: it is only 25 px wide, so
        // the channel split is capped where a big kick would tear it apart.
        int hs = DonutLogo::glitchShift(now);
        if (hs > 2) hs = 2;
        DonutLogo::drawAberration(t, DonutLogo::Img::DONUT_S, lx, 1, hs);
    }
    DonutLogo::draw(t, DonutLogo::Img::WORDMARK, lx + DonutLogo::width(DonutLogo::Img::DONUT_S) + 4, 7);
    {
        // Under the header: a line in the theme's own manner.
        const int y = L.headH - 1;
        if (th == DonutTheme::CYBERPUNK)
            for (int x = 0; x < w; x++) t.drawPixel(x, y, Theme::titlebarColor(x, w));
        else
            t.drawFastHLine(0, y, w, Theme::PURPLE);
    }
    const bool resting = const_cast<DetectionEngine&>(eng).radiosResting();
    const bool radiosOn = !resting;
    // Wi-Fi and Bluetooth: the header has room for them in landscape; in
    // portrait they move into the status panel.
    if (L.wide) {
        int x = w - Theme::TITLE_ICON_W - 4 - chipW(t, "BLE") - 4 - chipW(t, "WIFI");
        chip(t, x, 8, "WIFI", radiosOn, now);
        chip(t, x + chipW(t, "WIFI") + 4, 8, "BLE", radiosOn, now);
    }

    // ---- status panel -----------------------------------------------------
    const Rect& S = L.status;
    panel(t, S.x, S.y, S.w, S.h, nullptr, now);
    const int rr = (S.h - 14) / 2 > 22 ? 22 : (S.h - 14) / 2;
    const int rcx = S.x + 8 + rr, rcy = S.y + S.h / 2;
    radar(t, rcx, rcy, rr, now, radiosOn);
    const int tx = rcx + rr + 10;

    const Detection* last = eng.latest();
    const bool recent = last && eng.logCount() > 0 && !last->restored && (now - last->lastSeen) < 60000u;
    const char* headline;
    uint16_t hc;
    if (resting)     { headline = "RADIOS RESTING"; hc = Theme::AMBER; }
    else if (recent) { headline = "CONTACT";        hc = Theme::RED; }
    else             { headline = th == DonutTheme::MILOPS ? "OPS NOMINAL" : "SCANNING"; hc = Theme::GREEN; }
    textAt(t, tx, S.y + 7, headline, hc, 1, 2);
    if (recent && DonutTheme::animated() && (now / 400) % 2) t.fillCircle(tx + textW(t, headline, 1, 2) + 8, S.y + 14, 3, Theme::RED);

    char line[48];
    snprintf(line, sizeof line, "WIFI SNIFF + BLE %s", scanPassiveNow() ? "PASSIVE" : "ACTIVE");
    textAt(t, tx, S.y + 27, resting ? "SCANS PAUSED - TAP TO WAKE" : line, Theme::VAPOR_BLUE);
    if (last && eng.logCount() > 0) {
        char ago[16];
        // A row the black box brought back from before this boot has no
        // millis() stamp (lastSeen is 0), so it cannot say how long ago.
        if (last->restored) snprintf(ago, sizeof ago, "(prev boot)");
        else fmtAgo(ago, sizeof ago, now - last->lastSeen);
        snprintf(line, sizeof line, "LAST: %s %s", Dex::kind(last->type), ago);
    } else {
        snprintf(line, sizeof line, "LAST: nothing logged yet");
    }
    textAt(t, tx, S.y + 39, line, Theme::blend(Theme::CYAN, Theme::BG, 60));
    if (!L.wide) {
        chip(t, tx, S.y + 53, "WIFI", radiosOn, now);
        chip(t, tx + chipW(t, "WIFI") + 4, S.y + 53, "BLE", radiosOn, now);
    } else {
        // Uptime, heap and battery (when this board can tell), right-aligned.
        const uint32_t up = now / 1000;
        char u[24];
        snprintf(u, sizeof u, "UP %02lu:%02lu:%02lu", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
        const int rx = S.x + S.w - 6;
        textAt(t, rx - textW(t, u), S.y + 51, u, Theme::blend(Theme::CYAN, Theme::BG, 90));
        uint8_t pct; bool chg;
        if (uiClearBatteryNow(pct, chg)) {
            snprintf(u, sizeof u, "BAT %u%%%s", (unsigned)pct, chg ? "+" : "");
            textAt(t, tx, S.y + 51, u, pct < 20 ? Theme::RED : Theme::GREEN);
        } else {
            snprintf(u, sizeof u, "HEAP %luK", (unsigned long)(ESP.getFreeHeap() / 1024));
            textAt(t, tx, S.y + 51, u, Theme::blend(Theme::CYAN, Theme::BG, 90));
        }
    }

    // ---- metrics ----------------------------------------------------------
    if (now - s_wfLastAt >= 1000) {
        const uint32_t tot = wifiFramesSeen();
        if (s_wfLastAt) s_wfRate = (tot - s_wfLastTotal) * 1000u / (now - s_wfLastAt);
        s_wfLastTotal = tot;
        s_wfLastAt = now;
    }
    struct M { const char* label; uint32_t v; uint16_t c; };
    const M ms[3] = {
        { "DETECTED",   hits,           hits ? Theme::PINK : Theme::GREEN },
        { "BLE ADV/S",  advertRate(),   Theme::CYAN },
        { "WIFI FRM/S", s_wfRate,       Theme::CYAN },
    };
    for (int i = 0; i < 3; i++) {
        const Rect& r = L.metric[i];
        panel(t, r.x, r.y, r.w, r.h, nullptr, now);
        textAt(t, r.x + 5, r.y + 4, ms[i].label, Theme::blend(Theme::CYAN, Theme::BG, 80));
        char v[12];
        snprintf(v, sizeof v, "%lu", (unsigned long)ms[i].v);
        textAt(t, r.x + r.w - 6 - textW(t, v, 1, 2), r.y + 15, v, ms[i].c, 1, 2);
        // DETECTED opens the list: it says so.
        if (i == 0) {
            const bool hot = pressLive0(now);
            if (hot) t.drawRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, Theme::WHITE);
            textAt(t, r.x + 5, r.y + 19, "LIST >", Theme::VAPOR_YELLOW);
        }
    }

#if defined(DONUT_ATTACK)
    // ---- Tool Kit launcher bar --------------------------------------------
    {
        const Rect& r = L.toolkit;
        const bool hot = s_pressTile == Tile::TOOLKIT && now - s_pressAt < 180;
        panel(t, r.x, r.y, r.w, r.h, nullptr, now);
        if (hot) t.fillRect(r.x + 2, r.y + 2, r.w - 4, r.h - 4, Theme::blend(Theme::PURPLE, Theme::TASKBAR, 120));
        t.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 4, Theme::CYAN);
        textAt(t, r.x + 8, r.y + (r.h - 8) / 2, "TOOL KIT", Theme::CYAN, 1, 1);
        const char* sub = "RF / NFC / IR  >";
        textAt(t, r.x + r.w - 8 - textW(t, sub), r.y + (r.h - 8) / 2, sub, Theme::VAPOR_YELLOW);
    }
#endif

    // ---- navigation tiles --------------------------------------------------
    static const char* const labelsAdv[5]   = { "SETTINGS", "THEMES", "SENSING", "SYSTEM", "ABOUT" };
    static const Tile        orderAdv[5]     = { Tile::SETTINGS, Tile::THEME, Tile::SENSING, Tile::SYSTEM, Tile::ABOUT };
    static const char* const labelsBasic[3] = { "SETTINGS", "THEMES", "SENSING" };
    static const Tile        orderBasic[3]   = { Tile::SETTINGS, Tile::THEME, Tile::SENSING };
    const char* const* labels = L.nTiles <= 3 ? labelsBasic : labelsAdv;
    const Tile*        order  = L.nTiles <= 3 ? orderBasic  : orderAdv;
    const bool pressLive = s_pressTile != Tile::NONE && now - s_pressAt < 180;
    for (int i = 0; i < L.nTiles; i++) {
        const Rect& r = L.tile[i];
        const bool hot = pressLive && s_pressTile == order[i];
        panel(t, r.x, r.y, r.w, r.h, nullptr, now);
        if (hot) t.fillRect(r.x + 2, r.y + 2, r.w - 4, r.h - 4, Theme::blend(Theme::PURPLE, Theme::TASKBAR, 120));
        const int cx = r.x + r.w / 2;
        const int ir = r.h >= 50 ? 9 : 7;
        const int cy = r.y + 6 + ir + 2;
        switch (order[i]) {
            case Tile::SETTINGS: iconGear(t, cx, cy, ir, Theme::CYAN); break;
            case Tile::THEME:    iconPalette(t, cx, cy, ir); break;
            case Tile::SYSTEM:   iconChip(t, cx, cy, ir, Theme::CYAN); break;
            case Tile::ABOUT:    iconInfo(t, cx, cy, ir, Theme::CYAN); break;
            case Tile::SENSING:  iconPerson(t, cx, cy, ir, Theme::CYAN); break;
            default: break;
        }
        const int ly = r.y + r.h - 13;
        textCentered(t, cx, ly, labels[i], hot ? Theme::WHITE : Theme::VAPOR_YELLOW);
    }
    t.setTextFont(1);
    t.setTextSize(1);
}

}  // namespace DonutHome

// ============================================================================
// ABOUT
// ============================================================================
namespace DonutAbout {

// fillRect, not fillScreen: on a sprite, fillScreen() uses TFT_eSPI's
// base-class size, which createSprite() never updates (see ui_boot.cpp), and
// would clear only a portrait-sized corner of the landscape frame.
void init(TFT_eSPI& t) { t.fillRect(0, 0, t.width(), t.height(), Theme::BG); }

void tick(TFT_eSPI& t, uint32_t now, bool capTouch) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, Theme::BG);
    const bool wide = w > h;
    const int backH = Theme::pinnedBackH(w);
    const int bottom = h - backH - 4;

    int textX, y;
    if (wide) {
        const int lw = DonutLogo::width(DonutLogo::Img::DONUT_L);
        const int lh = DonutLogo::height(DonutLogo::Img::DONUT_L);
        DonutLogo::draw(t, DonutLogo::Img::DONUT_L, 8, 4 + (bottom - 4 - lh) / 2);
        textX = 8 + lw + 10;
        y = 6;
    } else {
        const int lw = DonutLogo::width(DonutLogo::Img::DONUT_L);
        DonutLogo::draw(t, DonutLogo::Img::DONUT_L, (w - lw) / 2, 4);
        textX = 8;
        y = 4 + DonutLogo::height(DonutLogo::Img::DONUT_L) + 4;
    }
    DonutLogo::draw(t, DonutLogo::Img::WORDMARK, textX, y);
    y += DonutLogo::height(DonutLogo::Img::WORDMARK) + 3;
    textAt(t, textX, y, "Designed. Tested. Glazed.", Theme::blend(Theme::CYAN, Theme::BG, 60));
    y += 12;
    t.drawFastHLine(textX, y, w - textX - 8, Theme::PURPLE);
    y += 4;

    struct Row { const char* k; const char* v; };
    const Row rows[] = {
        { "FIRMWARE", "Donut Labs " DONUT_FW_VERSION },
        { "BOARD",    "ESP32-2432S028 CYD" },
        { "DISPLAY",  "2.8in ST7789 320x240" },
        { "TOUCH",    capTouch ? "capacitive CST816" : "XPT2046 resistive" },
        { "BUILD",    SQW_ENV },
        { "THEME",    DonutTheme::currentName() },
    };
    for (const Row& r : rows) {
        if (y + 9 > bottom - 30) break;
        textAt(t, textX, y, r.k, Theme::PURPLE);
        textAt(t, textX + 58, y, r.v, Theme::WHITE);
        y += 10;
    }
    // The legal notice GPL-3.0 section 5(d) asks an interactive program to
    // show: copyright, licence, no warranty. It names the author whose code
    // this contains; it carries no other product's name.
    y += 2;
    const char* credits[] = {
        "GPL-3.0 licence. NO WARRANTY.",
        "Contains code (c) skizzophrenic.",
        "Libs: TFT_eSPI, NimBLE, XPT2046.",
    };
    for (const char* c : credits) {
        if (y + 9 > bottom) break;
        textAt(t, textX, y, c, Theme::blend(Theme::CYAN, Theme::BG, 70));
        y += 10;
    }
    (void)now;
    Theme::drawPinnedBack(t, "BACK");
}

bool hitBack(int x, int y, int w, int h) { return Theme::pinnedBackHit(x, y, w, h); }

}  // namespace DonutAbout

// ============================================================================
// MODE PICK: the first-boot BASIC / ADVANCED chooser
// ============================================================================
namespace DonutModePick {

struct Card { int x, y, w, h; };

// Shared by draw and hit so a tap always lands on what's on screen.
static void layout(int w, int h, int& wmX, int& wmY, int& titleY,
                   Card& basic, Card& adv, int& footY) {
    const int wmW = DonutLogo::width(DonutLogo::Img::WORDMARK);
    const int wmH = DonutLogo::height(DonutLogo::Img::WORDMARK);
    wmX = (w - wmW) / 2;
    wmY = 6;
    titleY = wmY + wmH + 5;
    const int m = 10;
    const int top = titleY + 13;
    footY = h - 11;
    const int gap = 8;
    const int availH = (footY - 3) - top;
    const int ch = (availH - gap) / 2;
    basic = { m, top, w - 2 * m, ch };
    adv   = { m, top + ch + gap, w - 2 * m, ch };
}

void init(TFT_eSPI& t) { t.fillRect(0, 0, t.width(), t.height(), Theme::BG); }

static void drawCard(TFT_eSPI& t, const Card& c, const char* title,
                     const char* sub, uint16_t accent, const char* tag,
                     uint32_t now) {
    const bool recommended = tag != nullptr;
    t.fillRoundRect(c.x, c.y, c.w, c.h, 7, Theme::blend(Theme::BG, accent, 22));
    uint16_t border = accent;
    if (recommended && DonutTheme::animated()) {
        int amt = 155 + (int)(70.0f * sinf((float)now * 0.006f));
        if (amt < 0) amt = 0; if (amt > 256) amt = 256;
        border = Theme::blend(Theme::BG, accent, (uint16_t)amt);
    }
    t.drawRoundRect(c.x, c.y, c.w, c.h, 7, border);
    t.drawRoundRect(c.x + 1, c.y + 1, c.w - 2, c.h - 2, 6,
                    Theme::blend(border, Theme::BG, 60));
    const int cx = c.x + c.w / 2;
    textCentered(t, cx, c.y + c.h / 2 - 14, title, Theme::WHITE, 1, 2);
    textCentered(t, cx, c.y + c.h / 2 + 8, sub,
                 Theme::blend(accent, Theme::BG, 70), 1, 1);
    if (recommended) {
        const int tw = textW(t, tag) + 8;
        t.fillRoundRect(c.x + c.w - tw - 6, c.y + 5, tw, 11, 3, accent);
        textAt(t, c.x + c.w - tw - 2, c.y + 7, tag, Theme::BG);
    }
}

void tick(TFT_eSPI& t, uint32_t now) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, Theme::BG);
    int wmX, wmY, titleY, footY; Card basic, adv;
    layout(w, h, wmX, wmY, titleY, basic, adv, footY);
    DonutLogo::draw(t, DonutLogo::Img::WORDMARK, wmX, wmY);
    textCentered(t, w / 2, titleY, "HOW DO YOU WANT TO START?", Theme::CYAN, 1, 1);
    // The mode is chosen here at every boot, so the highlight follows the last
    // choice once one has been made; a brand-new board recommends BASIC.
    const bool chosen = Settings::modeChosen();
    const bool lastBasic = Settings::basicMode();
    const char* basicTag = !chosen ? "RECOMMENDED" : (lastBasic ? "LAST USED" : nullptr);
    const char* advTag   = (chosen && !lastBasic) ? "LAST USED" : nullptr;
    drawCard(t, basic, "BASIC", "Simple - just the essentials",
             Theme::CYAN, basicTag, now);
    drawCard(t, adv, "ADVANCED", "Everything - all the settings",
             Theme::PURPLE, advTag, now);
    textCentered(t, w / 2, footY, "You pick a mode every time you power on",
                 Theme::blend(Theme::CYAN, Theme::BG, 55), 1, 1);
}

Choice hit(int x, int y, int w, int h) {
    int wmX, wmY, titleY, footY; Card basic, adv;
    layout(w, h, wmX, wmY, titleY, basic, adv, footY);
    auto in = [&](const Card& c) {
        return x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h;
    };
    if (in(basic)) return Choice::BASIC;
    if (in(adv))   return Choice::ADVANCED;
    return Choice::NONE;
}

}  // namespace DonutModePick

// ============================================================================
// DETECTIONS: the log in time order, with dates, and HUNT
// ============================================================================
namespace DonutDetections {

static int s_scroll = 0;          // first row on screen
static int s_open = -1;           // the row whose card is open, -1 none
static Detection s_pick;          // a copy: a black-box row's pointer does not last
static const int HEAD_H = 18;

const Detection& picked() { return s_pick; }

// A row's stored date is believed only between 2025 and a day past now: a
// row kept from a boot whose clock was never set carries nothing useful.
static bool plausible(uint32_t e) {
    if (e < 1735689600u) return false;   // 2025-01-01
    const uint32_t nowE = Clock::isSet() ? Clock::nowEpoch() : 0;
    return !nowE || e <= nowE + 86400u;
}

// This boot's rows, newest first-seen first. The engine's ring is newest
// first by when each row was made; this makes the order the clock's, so a
// row brought back from the black box sorts by its own date.
static const uint8_t kOrderCap = 64;    // the engine's ring (DetectionEngine::LOG_CAP)
static uint8_t s_order[kOrderCap];
static uint8_t s_orderN = 0;
static uint32_t sortKey(const Detection& d, uint32_t now) {
    if (d.restored) return plausible(d.firstSeen) ? d.firstSeen : 0;
    if (Clock::isSet() && Clock::nowEpoch()) return Clock::nowEpoch() - (now - d.firstSeen) / 1000u;
    return 4000000000u + d.firstSeen / 1000u;   // no clock: this boot's rows above every dated one
}
static void buildOrder(const DetectionEngine& eng, uint32_t now) {
    s_orderN = eng.logCount() < kOrderCap ? eng.logCount() : kOrderCap;
    uint32_t key[kOrderCap];
    for (uint8_t i = 0; i < s_orderN; i++) {
        const Detection* d = eng.logAt(i);
        key[i] = d ? sortKey(*d, now) : 0;
        s_order[i] = i;
    }
    for (int i = 1; i < s_orderN; i++) {          // insertion sort, stable, 64 at most
        const uint8_t v = s_order[i];
        int j = i - 1;
        while (j >= 0 && key[s_order[j]] < key[v]) { s_order[j + 1] = s_order[j]; j--; }
        s_order[j + 1] = v;
    }
}
static const Detection* rowAt(const DetectionEngine& eng, int idx) {
    if (idx < s_orderN) return eng.logAt(s_order[idx]);
    return uiLogRow(eng, idx);
}

void init(TFT_eSPI& t) {
    s_scroll = 0; s_open = -1;
    t.fillRect(0, 0, t.width(), t.height(), Theme::BG);
}

// When it was first seen, as a wall-clock date and time where the board
// knows one; otherwise how far into this boot.
static void when(const Detection& d, uint32_t now, char* out, size_t n) {
    uint32_t epoch = 0;
    if (d.restored) {
        if (!plausible(d.firstSeen)) { snprintf(out, n, "EARLIER BOOT"); return; }
        epoch = d.firstSeen;
    }
    else if (Clock::isSet() && Clock::nowEpoch()) {
        const uint32_t ago = (now - d.firstSeen) / 1000u;
        epoch = Clock::nowEpoch() > ago ? Clock::nowEpoch() - ago : 0;
    }
    if (epoch) {
        time_t tt = (time_t)epoch;
        struct tm tmv;
        localtime_r(&tt, &tmv);
        static const char* const M[12] = { "JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC" };
        snprintf(out, n, "%04d %s %02d  %02d:%02d:%02d", tmv.tm_year + 1900, M[tmv.tm_mon % 12], tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    } else {
        const uint32_t s = d.firstSeen / 1000u;
        snprintf(out, n, "BOOT +%02lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60),
                 (unsigned long)(s % 60));
    }
}

struct Geo { int listY, rowH, rows, barY, barH, btnW; };
static Geo geo(int w, int h) {
    Geo g;
    g.listY = HEAD_H + 2;
    g.barH = 26;
    g.barY = h - g.barH - 3;
    g.rowH = 22;
    g.rows = (g.barY - 3 - g.listY) / g.rowH;
    g.btnW = (w - 4 * 6) / 3;
    return g;
}

static void label(const Detection& d, char* out, size_t n) {
    char pb[40];
    const char* nm = d.name[0] ? Privacy::name(d.name, pb, sizeof pb) : nullptr;
    if (nm && nm[0]) snprintf(out, n, "%s  %s", Dex::kind(d.type), nm);
    else             snprintf(out, n, "%s  %s", Dex::kind(d.type), vendorText(d));
}

static void card(TFT_eSPI& t, const Detection& d, uint32_t now, int w, int h) {
    const int x = 10, y = HEAD_H + 6, cw = w - 20, ch = h - y - 8;
    t.fillRect(x, y, cw, ch, Theme::TASKBAR);
    t.drawRect(x, y, cw, ch, Theme::colorFor(d.type));
    t.drawRect(x + 1, y + 1, cw - 2, ch - 2, Theme::colorFor(d.type));
    char b[48];
    int ty = y + 8;
    textAt(t, x + 8, ty, Dex::kind(d.type), Theme::colorFor(d.type), 1, 2); ty += 22;
    char pb[40];
    if (d.name[0]) { textAt(t, x + 8, ty, Privacy::name(d.name, pb, sizeof pb), Theme::WHITE); ty += 12; }
    snprintf(b, sizeof b, "%s  %s", vendorText(d), d.channel == 0 ? "BLUETOOTH" : "WIFI");
    textAt(t, x + 8, ty, b, Theme::CYAN); ty += 14;
    textAt(t, x + 8, ty, "FIRST SEEN", Theme::PURPLE);
    when(d, now, b, sizeof b);
    textAt(t, x + 80, ty, b, Theme::WHITE); ty += 12;
    snprintf(b, sizeof b, "%d dBm   %u hits", (int)d.rssi, (unsigned)d.hits);
    textAt(t, x + 8, ty, "SIGNAL", Theme::PURPLE);
    textAt(t, x + 80, ty, b, Theme::WHITE); ty += 12;
    // HUNT and CLOSE along the bottom of the card.
    const int bw = (cw - 24) / 2, by = y + ch - 32;
    Theme::drawButton(t, x + 8, by, bw, 26, "HUNT", false, 1);
    Theme::drawButton(t, x + 16 + bw, by, bw, 26, "CLOSE", false, 1);
}

void tick(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, Theme::BG);
    const int n = (int)uiLogRowCount(eng);
    buildOrder(eng, now);
    const Geo g = geo(w, h);
    char b[56];
    snprintf(b, sizeof b, "DETECTIONS  %d  NEWEST FIRST", n);
    textCentered(t, w / 2, 4, b, Theme::CYAN, 1, 1);
    t.drawFastHLine(8, 14, w - 16, Theme::PURPLE);

    if (s_open >= 0) { card(t, s_pick, now, w, h); return; }

    if (s_scroll > n - g.rows) s_scroll = n - g.rows;
    if (s_scroll < 0) s_scroll = 0;
    if (n == 0) textCentered(t, w / 2, g.listY + 30, "Nothing detected yet.", Theme::blend(Theme::CYAN, Theme::BG, 60), 1, 1);
    for (int r = 0; r < g.rows && s_scroll + r < n; r++) {
        const Detection* dp = rowAt(eng, s_scroll + r);
        if (!dp) break;
        const Detection d = *dp;
        const int y = g.listY + r * g.rowH;
        if (r & 1) t.fillRect(4, y, w - 8, g.rowH - 1, Theme::TASKBAR);
        t.fillRect(4, y, 3, g.rowH - 1, Theme::colorFor(d.type));
        when(d, now, b, sizeof b);
        textAt(t, 11, y + 2, b, Theme::CYAN);
        snprintf(b, sizeof b, "%d dBm", (int)d.rssi);
        textAt(t, w - 8 - textW(t, b), y + 2, b, Theme::blend(Theme::CYAN, Theme::BG, 70));
        label(d, b, sizeof b);
        textAt(t, 11, y + 12, b, Theme::colorFor(d.type));
        textAt(t, w - 14, y + 12, ">", Theme::PURPLE);
    }
    // NEWER, BACK, OLDER.
    Theme::drawButton(t, 6, g.barY, g.btnW, g.barH, "NEWER", false, 1);
    Theme::drawButton(t, 12 + g.btnW, g.barY, g.btnW, g.barH, "BACK", false, 1);
    Theme::drawButton(t, 18 + 2 * g.btnW, g.barY, g.btnW, g.barH, "OLDER", false, 1);
}

Tap touch(int x, int y, int w, int h, const DetectionEngine& eng) {
    const Geo g = geo(w, h);
    if (s_open >= 0) {
        const int cx = 10, cy = HEAD_H + 6, cw = w - 20, ch = h - cy - 8;
        const int bw = (cw - 24) / 2, by = cy + ch - 32;
        if (y >= by - 4 && y <= by + 30) {
            if (x >= cx + 8 && x <= cx + 8 + bw) return Tap::HUNT;
            if (x >= cx + 16 + bw && x <= cx + 16 + 2 * bw) { s_open = -1; return Tap::NONE; }
        }
        return Tap::NONE;
    }
    if (y >= g.barY - 3) {
        const int k = (x - 6) / (g.btnW + 6);
        if (k == 0) s_scroll -= g.rows;
        else if (k == 1) return Tap::BACK;
        else s_scroll += g.rows;
        if (s_scroll < 0) s_scroll = 0;
        return Tap::NONE;
    }
    if (y >= g.listY) {
        const int r = (y - g.listY) / g.rowH;
        const int idx = s_scroll + r;
        if (r < g.rows && idx < (int)uiLogRowCount(eng)) {
            const Detection* dp = rowAt(eng, idx);
            if (dp) { s_pick = *dp; s_open = idx; }
        }
    }
    return Tap::NONE;
}

}  // namespace DonutDetections

// ============================================================================
// THEMES: every theme in one place
// ============================================================================
namespace DonutThemes {

static const int HEAD_H = 18;
// The CUSTOM accent picker: a strip of swatches above the pinned BACK, shown
// only while CUSTOM is the theme on screen. hit() reports a swatch tap as
// ACCENT_BASE + index so main.cpp can tell it from a theme tap.
static const int PICK_H     = 34;
static const int ACCENT_BASE = 100;

// The live palette for a cell: CUSTOM follows the chosen accent, the rest are
// the fixed table.
static inline const Theme::Palette& palAt(int i) {
    return (i == Theme::PALETTE_CUSTOM) ? Theme::customPalette() : Theme::kPalettes[i];
}
static inline bool pickerOn() { return Settings::paletteIndex() == Theme::PALETTE_CUSTOM; }

void init(TFT_eSPI& t) { t.fillRect(0, 0, t.width(), t.height(), Theme::BG); }

// Two columns, the themes down them. When the CUSTOM picker is showing, the
// grid gives up PICK_H at the bottom so cells and picker never overlap.
static void cell(int i, int w, int h, int& x, int& y, int& cw, int& ch) {
    const int cols = 2;
    const int rows = (Theme::PALETTE_COUNT + cols - 1) / cols;
    int bottom = h - Theme::pinnedBackH(w) - 4;
    if (pickerOn()) bottom -= PICK_H;
    cw = (w - 6 * 3) / cols;
    ch = (bottom - HEAD_H - 2) / rows - 3;
    x = 6 + (i % cols) * (cw + 6);
    y = HEAD_H + 2 + (i / cols) * (ch + 3);
}

// The accent swatches, laid out across the strip above BACK.
static void accentRect(int i, int w, int h, int& x, int& y, int& s) {
    const int n = Theme::CUSTOM_ACCENT_COUNT;
    const int gap = 4;
    s = (w - 12 - gap * (n - 1)) / n;
    if (s > 22) s = 22;
    const int totw = s * n + gap * (n - 1);
    x = (w - totw) / 2 + i * (s + gap);
    y = h - Theme::pinnedBackH(w) - 4 - PICK_H + 13;
}

void tick(TFT_eSPI& t, uint32_t now) {
    (void)now;
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, Theme::BG);
    textCentered(t, w / 2, 4, "THEME  &  ACCENT", Theme::CYAN, 1, 1);
    t.drawFastHLine(8, 14, w - 16, Theme::PURPLE);
    const uint8_t on = Settings::paletteIndex();
    for (int i = 0; i < Theme::PALETTE_COUNT; i++) {
        const Theme::Palette& p = palAt(i);
        int x, y, cw, ch;
        cell(i, w, h, x, y, cw, ch);
        t.fillRect(x, y, cw, ch, p.taskbar);
        t.drawRect(x, y, cw, ch, i == on ? 0xFFFF : p.purple);
        if (i == on) t.drawRect(x + 1, y + 1, cw - 2, ch - 2, 0xFFFF);
        // Its colours: a strip of swatches on the right.
        const uint16_t sw[4] = { p.purple, p.cyan, p.pink, p.green };
        const int s = ch - 8 > 10 ? 10 : (ch - 8 < 4 ? 4 : ch - 8);
        int n = (cw - 12 - textW(t, p.name)) / (s + 2);   // as many as fit beside the name
        if (n > 4) n = 4;
        for (int k = 0; k < n; k++)
            t.fillRect(x + cw - 4 - (n - k) * (s + 2), y + (ch - s) / 2, s, s, sw[k]);
        textAt(t, x + 5, y + (ch - 8) / 2, p.name, i == on ? 0xFFFF : p.cyan);
    }
    // The accent picker, only while CUSTOM is on: pick the accent and the whole
    // UI (this grid included) follows it live.
    if (pickerOn()) {
        const int lblY = h - Theme::pinnedBackH(w) - 4 - PICK_H + 1;
        textAt(t, 6, lblY, "ACCENT", Theme::VAPOR_YELLOW);
        const uint8_t acc = Settings::customAccent();
        textAt(t, 6 + textW(t, "ACCENT") + 6, lblY, Theme::customAccentName(acc), Theme::WHITE);
        for (int i = 0; i < Theme::CUSTOM_ACCENT_COUNT; i++) {
            int x, y, s;
            accentRect(i, w, h, x, y, s);
            t.fillRect(x, y, s, s, Theme::customAccentSwatch(i));
            const bool sel = i == acc;
            t.drawRect(x - 1, y - 1, s + 2, s + 2, sel ? 0xFFFF : Theme::PURPLE);
            if (sel) t.drawRect(x - 2, y - 2, s + 4, s + 4, 0xFFFF);
        }
    }
    Theme::drawPinnedBack(t, "BACK");
}

int hit(int x, int y, int w, int h) {
    if (Theme::pinnedBackHit(x, y, w, h)) return -1;
    if (pickerOn()) {
        for (int i = 0; i < Theme::CUSTOM_ACCENT_COUNT; i++) {
            int ax, ay, s;
            accentRect(i, w, h, ax, ay, s);
            if (x >= ax - 2 && x < ax + s + 2 && y >= ay - 2 && y < ay + s + 2)
                return ACCENT_BASE + i;
        }
    }
    for (int i = 0; i < Theme::PALETTE_COUNT; i++) {
        int cx, cy, cw, ch;
        cell(i, w, h, cx, cy, cw, ch);
        if (x >= cx && x < cx + cw && y >= cy - 1 && y < cy + ch + 2) return i;
    }
    return -2;
}

}  // namespace DonutThemes

// ============================================================================
// SET DATE & TIME
// ============================================================================
namespace DonutSetTime {

enum Field : uint8_t { F_YEAR, F_MONTH, F_DAY, F_HOUR, F_MIN, F_ZONE, F_COUNT };
static const char* const LABEL[F_COUNT] = { "YEAR", "MONTH", "DAY", "HOUR", "MINUTE", "ZONE" };
static const char* const MON[12] = { "JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC" };
static const char* const WDAY[7] = { "SUN","MON","TUE","WED","THU","FRI","SAT" };

static int  s_v[F_ZONE];          // year, month 1..12, day, hour, minute
static bool s_forced = false;
static int8_t s_held = -1;        // button held: field*2 + (0 minus, 1 plus); 20 SET, 21 CANCEL
static uint32_t s_heldAt = 0, s_nextRepeat = 0;
static bool s_wasDown = false;
static uint32_t s_errorUntil = 0;
static char     s_status[40] = {0};   // a WiFi-sync result, shown on the preview row
static uint16_t s_statusCol  = 0;
static uint32_t s_statusUntil = 0;

void setStatus(const char* msg, uint16_t color, uint32_t now) {
    snprintf(s_status, sizeof s_status, "%s", msg ? msg : "");
    s_statusCol  = color;
    s_statusUntil = now + 3500;
}

static int daysIn(int y, int m) {
    static const uint8_t D[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return D[(m - 1) % 12];
}

// The fallback when the clock knows nothing: the day this firmware was built.
static void fromBuildDate() {
    const char* d = __DATE__;   // "Dec 20 2026"
    int m = 1;
    for (int i = 0; i < 12; i++) if (strncasecmp(d, MON[i], 3) == 0) { m = i + 1; break; }
    s_v[F_YEAR] = atoi(d + 7); s_v[F_MONTH] = m; s_v[F_DAY] = atoi(d + 4);
    s_v[F_HOUR] = 12; s_v[F_MIN] = 0;
    if (s_v[F_YEAR] < 2025) s_v[F_YEAR] = 2025;
}

bool forced() { return s_forced; }

void init(TFT_eSPI& t, bool forced) {
    s_forced = forced;
    s_held = -1; s_wasDown = false; s_errorUntil = 0;
    Clock::applyZone(Settings::timeZone());
    const uint32_t e = Clock::nowEpoch();
    if (Clock::isSet() && e) {
        time_t tt = (time_t)e;
        struct tm tmv;
        localtime_r(&tt, &tmv);
        s_v[F_YEAR] = tmv.tm_year + 1900; s_v[F_MONTH] = tmv.tm_mon + 1; s_v[F_DAY] = tmv.tm_mday;
        s_v[F_HOUR] = tmv.tm_hour; s_v[F_MIN] = tmv.tm_min;
        if (s_v[F_YEAR] < 2025) fromBuildDate();
    } else {
        fromBuildDate();
    }
    t.fillRect(0, 0, t.width(), t.height(), Theme::BG);
}

// ---- layout ---------------------------------------------------------------
struct Geo { int top, rowH, labX, minusX, valX, valW, plusX, btnW, btnH, actY, actH; };
static Geo geo(int w, int h) {
    Geo g;
    g.top  = 22;
    g.actH = 28;
    g.actY = h - g.actH - 4;
    const int avail = g.actY - 16 - g.top;        // 16: the preview line
    g.rowH = avail / F_COUNT;
    if (g.rowH > 30) g.rowH = 30;
    g.btnH = g.rowH - 4;
    g.btnW = w >= 300 ? 44 : 38;
    g.labX = 6;
    g.minusX = 6 + 50;
    g.plusX  = w - 6 - g.btnW;
    g.valX = g.minusX + g.btnW + 2;
    g.valW = g.plusX - 2 - g.valX;
    return g;
}
static int rowY(const Geo& g, int f) { return g.top + f * g.rowH; }
// Action buttons. Forced (after calibration): [SYNC][SET TIME AND CONTINUE].
// Otherwise three across: [CANCEL][SYNC][SET].
static void actRects(int w, const Geo& g, int& setX, int& setW, int& canX, int& canW,
                     int& synX, int& synW) {
    const int edge = 12, pad = 8;
    if (s_forced) {
        synX = edge; synW = w >= 300 ? 72 : 60;
        setX = synX + synW + pad; setW = w - edge - setX;
        canX = canW = 0;
        return;
    }
    const int third = (w - 2 * edge - 2 * pad) / 3;
    canX = edge;              canW = third;
    synX = canX + canW + pad; synW = third;
    setX = synX + synW + pad; setW = w - edge - setX;
}

static void valueText(int f, char* out, size_t n) {
    switch (f) {
        case F_YEAR:  snprintf(out, n, "%d", s_v[F_YEAR]); break;
        case F_MONTH: snprintf(out, n, "%s", MON[(s_v[F_MONTH] - 1) % 12]); break;
        case F_ZONE:  snprintf(out, n, "%s", Settings::timeZoneName()); break;
        default:      snprintf(out, n, "%02d", s_v[f]); break;
    }
}

static time_t composed() {
    Clock::applyZone(Settings::timeZone());
    struct tm tmv = {};
    tmv.tm_year = s_v[F_YEAR] - 1900; tmv.tm_mon = s_v[F_MONTH] - 1; tmv.tm_mday = s_v[F_DAY];
    tmv.tm_hour = s_v[F_HOUR]; tmv.tm_min = s_v[F_MIN]; tmv.tm_sec = 0; tmv.tm_isdst = -1;
    return mktime(&tmv);
}

void tick(TFT_eSPI& t, uint32_t now) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, Theme::BG);
    const Geo g = geo(w, h);

    textCentered(t, w / 2, 5, "SET DATE & TIME", Theme::CYAN, 1, 1);
    t.drawFastHLine(8, 16, w - 16, Theme::PURPLE);

    char buf[24];
    for (int f = 0; f < F_COUNT; f++) {
        const int y = rowY(g, f);
        const int cy = y + g.rowH / 2;
        textAt(t, g.labX, cy - 4, LABEL[f], Theme::PURPLE);
        Theme::drawButton(t, g.minusX, y + 2, g.btnW, g.btnH, "-", s_held == f * 2, 2);
        Theme::drawButton(t, g.plusX,  y + 2, g.btnW, g.btnH, "+", s_held == f * 2 + 1, 2);
        valueText(f, buf, sizeof buf);
        const uint8_t sz = (f == F_ZONE || textW(t, buf, 1, 2) > g.valW) ? 1 : 2;
        textCentered(t, g.valX + g.valW / 2, cy - 4 * sz, buf, Theme::WHITE, 1, sz);
    }

    // The preview: what the clock will read, weekday included.
    const int py = rowY(g, F_COUNT) + 3;
    if (now < s_statusUntil && s_status[0]) {
        textCentered(t, w / 2, py, s_status, s_statusCol, 1, 1);
    } else if (now < s_errorUntil) {
        textCentered(t, w / 2, py, "THAT TIME WAS NOT ACCEPTED", Theme::AMBER, 1, 1);
    } else {
        const time_t tt = composed();
        struct tm tmv;
        localtime_r(&tt, &tmv);
        snprintf(buf, sizeof buf, "%s %04d-%02d-%02d %02d:%02d",
                 WDAY[tmv.tm_wday % 7], tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min);
        textCentered(t, w / 2, py, buf, s_forced ? Theme::AMBER : Theme::blend(Theme::CYAN, Theme::BG, 70), 1, 1);
    }

    int setX, setW, canX, canW, synX, synW;
    actRects(w, g, setX, setW, canX, canW, synX, synW);
    if (canW) Theme::drawButton(t, canX, g.actY, canW, g.actH, "CANCEL", s_held == 21, 1);
    Theme::drawButton(t, synX, g.actY, synW, g.actH, "SYNC", s_held == 22, 1);
    Theme::drawButton(t, setX, g.actY, setW, g.actH, s_forced ? "SET TIME AND CONTINUE" : "SET", s_held == 20, 1);
}

static void step(int f, int dir) {
    switch (f) {
        case F_YEAR:  s_v[F_YEAR] += dir; if (s_v[F_YEAR] < 2025) s_v[F_YEAR] = 2099; if (s_v[F_YEAR] > 2099) s_v[F_YEAR] = 2025; break;
        case F_MONTH: s_v[F_MONTH] = (s_v[F_MONTH] - 1 + dir + 12) % 12 + 1; break;
        case F_DAY: { const int dm = daysIn(s_v[F_YEAR], s_v[F_MONTH]);
                      s_v[F_DAY] = (s_v[F_DAY] - 1 + dir + dm) % dm + 1; break; }
        case F_HOUR:  s_v[F_HOUR] = (s_v[F_HOUR] + dir + 24) % 24; break;
        case F_MIN:   s_v[F_MIN]  = (s_v[F_MIN] + dir + 60) % 60; break;
        case F_ZONE:  Settings::stepTimeZone(dir); Clock::applyZone(Settings::timeZone()); break;
    }
    const int dm = daysIn(s_v[F_YEAR], s_v[F_MONTH]);
    if (s_v[F_DAY] > dm) s_v[F_DAY] = dm;
}

static int8_t hit(int x, int y, int w, int h) {
    const Geo g = geo(w, h);
    for (int f = 0; f < F_COUNT; f++) {
        const int ry = rowY(g, f);
        if (y < ry || y >= ry + g.rowH) continue;
        // Generous: the half of the row each button sits in counts.
        if (x < g.valX + g.valW / 3)       return (int8_t)(f * 2);
        if (x > g.valX + g.valW * 2 / 3)   return (int8_t)(f * 2 + 1);
        return -1;
    }
    int setX, setW, canX, canW, synX, synW;
    actRects(w, g, setX, setW, canX, canW, synX, synW);
    if (y >= g.actY - 4 && y <= g.actY + g.actH + 4) {
        if (x >= setX && x <= setX + setW) return 20;
        if (canW && x >= canX && x <= canX + canW) return 21;
        if (x >= synX && x <= synX + synW) return 22;
    }
    return -1;
}

Tap touch(bool down, int x, int y, uint32_t now, int w, int h) {
    Tap out = Tap::NONE;
    if (down && !s_wasDown) {
        s_held = hit(x, y, w, h);
        s_heldAt = now;
        if (s_held >= 0 && s_held < 20) {
            step(s_held / 2, (s_held & 1) ? 1 : -1);
            s_nextRepeat = now + 450;
        }
    } else if (down && s_held >= 0 && s_held < 20) {
        // Held: repeat, faster after a second and a half.
        if (hit(x, y, w, h) != s_held) {
            s_held = -1;
        } else if ((int32_t)(now - s_nextRepeat) >= 0) {
            const int f = s_held / 2;
            int dir = (s_held & 1) ? 1 : -1;
            if (now - s_heldAt > 1500 && (f == F_YEAR || f == F_MIN)) dir *= (f == F_MIN ? 5 : 1);
            step(f, dir);
            s_nextRepeat = now + (now - s_heldAt > 1500 ? 70 : 140);
        }
    } else if (down && s_held >= 20) {
        // Slid off SET or CANCEL: it no longer counts.
        if (hit(x, y, w, h) != s_held) s_held = -1;
    } else if (!down && s_wasDown) {
        // SET and CANCEL act on release over them, like the rest of the UI.
        if (s_held == 20) {
            const time_t tt = composed();
            if (tt > 0 && Clock::setEpoch((uint32_t)tt)) {
                Settings::markTimeZoneChosen();
                out = Tap::SET;
            } else {
                s_errorUntil = now + 2500;
            }
        } else if (s_held == 21) {
            out = Tap::CANCEL;
        } else if (s_held == 22) {
            out = Tap::SYNC;
        }
        s_held = -1;
    }
    s_wasDown = down;
    return out;
}

}  // namespace DonutSetTime

// ============================================================================
// Boot splash
// ============================================================================
namespace DonutBoot {

// The power-on reel, recreated on-device from the Donut Labs concept clip:
// lightning in the dark -> a HUD ring spins up -> a glowing donut forms ->
// it becomes the goggled operator head -> SYSTEM ONLINE. Procedural, so it
// costs no flash and scales to either panel. Lasts BOOT_MS (a tap skips it).
uint32_t durationMs() { return 4500; }
static const uint32_t BOOT_MS = 4500;

// 0..256 ramp of x across [a,b], clamped (our alpha unit; Theme::blend takes
// the same 0..256, 0 = first colour, 256 = second).
static int ramp(uint32_t x, uint32_t a, uint32_t b) {
    if (x <= a) return 0;
    if (x >= b) return 256;
    return (int)((x - a) * 256 / (b - a));
}
static inline uint16_t bl(uint16_t a, uint16_t b, int t) {
    if (t < 0) t = 0; if (t > 256) t = 256;
    return Theme::blend(a, b, (uint16_t)t);   // blend takes 0..256, NOT uint8_t
}

// A jagged bolt from (x0, 0) to the floor: cyan halo under a white core.
static void bolt(TFT_eSPI& t, int x0, int h, int bright, uint32_t seed) {
    randomSeed(seed);
    const int segs = 7;
    int px = x0, py = 0;
    const uint16_t halo = bl(TFT_BLACK, 0x05BF, bright);
    const uint16_t core = bl(TFT_BLACK, 0xFFFF, bright);
    for (int i = 1; i <= segs; i++) {
        const int ny = h * i / segs;
        const int nx = x0 + (int)random(-22, 23) + (i - segs / 2) * (int)random(-6, 7);
        t.drawLine(px - 1, py, nx - 1, ny, halo);
        t.drawLine(px + 1, py, nx + 1, ny, halo);
        t.drawLine(px, py, nx, ny, core);
        px = nx; py = ny;
    }
}

// Fills the top half-ellipse (a dome) from its brow line upward -- the
// helmet shell. Cheap: one horizontal span per row.
static void fillDomeTop(TFT_eSPI& t, int cx, int browY, int rx, int ry, uint16_t col) {
    for (int y = 0; y <= ry; y++) {
        const float fy = (float)y / ry;
        const int hw = (int)(rx * sqrtf(1.0f - fy * fy));
        t.drawFastHLine(cx - hw, browY - y, 2 * hw, col);
    }
}

// A tactical helmet and dual-tube night-vision goggles, laid over the Donut
// Labs logo so the donut itself is the face. `hw`/`hh` are the logo's half
// extents; `a` 0..256 drops/fades the helmet in; `lit` 0..256 powers the
// green NVG lenses up.
static void helmetGoggles(TFT_eSPI& t, int cx, int cy, int hw, int hh, int a, int lit, uint32_t now) {
    if (a <= 4) return;
    const int drop  = (256 - a) * 24 / 256;              // slides down into place
    const int browY = cy - hh * 30 / 100 - drop;         // brow across the upper donut
    const int rx    = hw + 6, ry = hh * 92 / 100;        // dome a touch wider than the donut

    const uint16_t shell  = bl(TFT_BLACK, 0x31A6, a);    // gunmetal
    const uint16_t shellHi= bl(TFT_BLACK, 0x6B4D, a);
    const uint16_t shellLo= bl(TFT_BLACK, 0x18E3, a);
    // dome
    fillDomeTop(t, cx, browY, rx, ry, shell);
    // crown highlight + rim
    fillDomeTop(t, cx, browY - ry * 46 / 100, rx * 60 / 100, ry * 40 / 100, shellHi);
    for (int i = 0; i < ry; i++) {                       // outline the dome edge
        const float fy = (float)i / ry;
        const int xw = (int)(rx * sqrtf(1.0f - fy * fy));
        t.drawPixel(cx - xw, browY - i, shellLo);
        t.drawPixel(cx + xw, browY - i, shellLo);
    }
    t.drawFastHLine(cx - rx + 2, browY, 2 * rx - 4, shellLo);   // brow rim
    t.fillRect(cx - rx, browY - 2, 2 * rx, 3, bl(TFT_BLACK, 0x4228, a));  // brow band
    // side ear-cups
    for (int s = -1; s <= 1; s += 2) {
        t.fillCircle(cx + s * (hw - 2), cy - 2, hh / 7 + 2, shellLo);
        t.fillCircle(cx + s * (hw - 2), cy - 2, hh / 7, shell);
    }

    // NVG goggles: a brow mount plate, a bridge and two tubes with green lenses
    const int eyeY = cy - 1, eyeDX = hw * 36 / 100, tubeR = hh * 24 / 100;
    const uint16_t housing = bl(TFT_BLACK, 0x2965, a);
    const uint16_t hRim    = bl(TFT_BLACK, 0x5aeb, a);
    // mount plate on the brow + arm down to the bridge
    t.fillRoundRect(cx - 9, browY - 3, 18, 8, 2, bl(TFT_BLACK, 0x39E7, a));
    t.fillRect(cx - 3, browY, 6, eyeY - tubeR - browY + 2, housing);
    // bridge between the tubes
    t.fillRoundRect(cx - eyeDX, eyeY - 3, 2 * eyeDX, 6, 3, housing);
    const int pulse = 205 + (int)(50 * sinf(now / 150.0f));
    const int glow  = lit * pulse / 256;
    for (int s = -1; s <= 1; s += 2) {
        const int gx = cx + s * eyeDX;
        t.fillCircle(gx, eyeY, tubeR + 2, hRim);          // housing rim
        t.fillCircle(gx, eyeY, tubeR, housing);           // housing
        // night-vision green lens with a hot centre and a soft bloom
        t.drawCircle(gx, eyeY, tubeR - 1, bl(housing, 0x05E0, glow / 2));
        t.fillCircle(gx, eyeY, tubeR * 62 / 100, bl(housing, 0x2FE6, glow));
        t.fillCircle(gx, eyeY, tubeR * 30 / 100, bl(housing, 0xAFF3, glow));
    }
}

void tick(TFT_eSPI& t, uint32_t now, uint32_t el) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, TFT_BLACK);
    const int cx = w / 2, cy = h / 2 - 4;
    const int R  = (h < 180 ? 40 : 48);     // head / scope radius

    // Faint tech grid, growing in through the whole reel -- the dark HUD
    // backdrop the clip sits on.
    const int gA = ramp(el, 300, 1800) / 6;
    if (gA > 1) {
        const uint16_t g = bl(TFT_BLACK, 0x0208, gA);
        for (int x = (cx % 24); x < w; x += 24) t.drawFastVLine(x, 0, h, g);
        for (int y = (cy % 24); y < h; y += 24) t.drawFastHLine(0, y, w, g);
    }

    // --- Phase 1: lightning in the dark (0 .. ~1100ms) --------------------
    if (el < 1150) {
        const int fade = 256 - ramp(el, 750, 1150);
        // flicker a few times across the phase
        const bool flash = ((now / 80) % 3 == 0);
        if (flash && fade > 0) {
            const int nb = 1 + (int)(now / 97) % 3;
            for (int i = 0; i < nb; i++)
                bolt(t, 30 + (int)((now / 53 + i * 101) % (w - 60)), h, fade, now + i * 7919);
            // the strike lights the whole panel for a frame
            if ((now / 80) % 6 == 0)
                t.fillRect(0, 0, w, h, bl(TFT_BLACK, 0x10A2, fade / 3));
        }
    }

    // --- Phase 2: the HUD ring spins up (600 .. stays) --------------------
    const int aRing = ramp(el, 600, 1500);
    if (aRing > 4) {
        const float rot = now / 320.0f;
        const int baseR = (R + 34) * aRing / 256;   // expands from the centre
        const uint16_t rc = bl(TFT_BLACK, 0x08FF, aRing);
        const uint16_t rd = bl(TFT_BLACK, 0x031F, aRing);
        // three dashed rings at different radii, counter-rotating -- drawn as
        // short plotted arcs (cheap: a handful of points each, no wedge fill).
        for (int k = 0; k < 3; k++) {
            const int rr = baseR - k * 12;
            if (rr < 6) continue;
            const int dir = (k & 1) ? -1 : 1;
            const float off = dir * rot;
            for (int seg = 0; seg < 12; seg++) {           // 12 dashes, gaps between
                const float a0 = seg * 0.5236f + off;      // 30 deg steps
                for (int s = 0; s < 5; s++) {              // ~14 deg dash
                    const float a = a0 + s * 0.05f;
                    t.drawPixel(cx + (int)(cosf(a) * rr), cy + (int)(sinf(a) * rr), rc);
                    t.drawPixel(cx + (int)(cosf(a) * (rr - 1)), cy + (int)(sinf(a) * (rr - 1)), rc);
                }
            }
        }
        // faint full guide ring + a rotating sweep spoke
        t.drawCircle(cx, cy, baseR + 4, rd);
        t.drawLine(cx, cy, cx + (int)(cosf(rot) * baseR), cy + (int)(sinf(rot) * baseR),
                   bl(TFT_BLACK, 0x07FF, aRing));
        // tick marks around the rim
        for (int m = 0; m < 24; m++) {
            const float ma = m * 0.2618f;
            const int r0 = baseR + 6, r1 = baseR + (m % 6 == 0 ? 11 : 8);
            t.drawLine(cx + (int)(cosf(ma) * r0), cy + (int)(sinf(ma) * r0),
                       cx + (int)(cosf(ma) * r1), cy + (int)(sinf(ma) * r1), rd);
        }
    }

    // --- Phase 3: the donut materialises (1500 .. 2800) -------------------
    const int aDon  = ramp(el, 1500, 2300);
    const int aDonOut = 256 - ramp(el, 2500, 2800);   // fades into the real logo
    const int donA  = aDon * aDonOut / 256;
    if (donA > 4) {
        const int pulse = 230 + (int)(25 * sinf(now / 140.0f));
        const int lvl = donA * pulse / 256;
        const int rx = R + 10, ry = (R + 10) * 72 / 100;   // a torus seen at a tilt
        // glowing body: a few stacked ellipse rings
        for (int d = 4; d >= 0; d--) {
            const uint16_t c = bl(TFT_BLACK, d <= 1 ? 0xFFFF : 0x07FF, lvl - d * 24);
            t.drawEllipse(cx, cy, rx - d, ry - d, c);
        }
        // the hole
        t.fillEllipse(cx, cy, rx * 42 / 100, ry * 42 / 100, TFT_BLACK);
        t.drawEllipse(cx, cy, rx * 42 / 100, ry * 42 / 100, bl(TFT_BLACK, 0x05BF, lvl));
    }

    // a bright flash covers the glow->logo cut
    if (el >= 2480 && el < 2660) {
        const int f = 256 - ramp(el, 2480, 2660);
        t.fillRect(0, 0, w, h, bl(TFT_BLACK, 0xC7FF, f));
    }

    // --- Phase 4: the Donut Labs logo in its helmet + NVG goggles ----------
    // The materialised donut becomes the real logo, which is the face; a
    // tactical helmet drops on and the night-vision goggles power up green.
    const int aLogo = ramp(el, 2520, 2760);              // pops in behind the flash
    const int lw = DonutLogo::width(DonutLogo::Img::DONUT_L);
    const int lh = DonutLogo::height(DonutLogo::Img::DONUT_L);
    if (aLogo > 128) DonutLogo::draw(t, DonutLogo::Img::DONUT_L, cx - lw / 2, cy - lh / 2);
    const int aHelm = ramp(el, 2650, 3200);              // helmet drops into place
    const int lit   = ramp(el, 3050, 3750);              // NVG lenses power up
    helmetGoggles(t, cx, cy, lw / 2, lh / 2, aHelm, lit, now);

    // --- Phase 5: SYSTEM ONLINE (3400 .. end) -----------------------------
    const int aSys = ramp(el, 3350, 3650);
    if (aSys > 4) {
        const int barW = w * 2 / 3, bx = (w - barW) / 2, by = h - 18;
        t.drawRect(bx, by, barW, 7, bl(TFT_BLACK, 0x2208, aSys));
        const int fill = (barW - 2) * ramp(el, 3450, 4350) / 256;
        t.fillRect(bx + 1, by + 1, fill, 5, bl(TFT_BLACK, 0x07E6, aSys));
        if (fill > 2) t.fillRect(bx + fill - 2, by + 1, 2, 5, bl(TFT_BLACK, 0xFFFF, aSys));
        t.setTextFont(1);
        t.setTextSize(1);
        t.setTextColor(bl(TFT_BLACK, 0x07E6, aSys));
        const char* s = "SYSTEM ONLINE";
        t.setCursor((w - t.textWidth(s)) / 2, by - 11);
        t.print(s);
    }

    // the DONUT LABS wordmark fades in up top for the last beat
    const int aMark = ramp(el, 3300, 3900);
    if (aMark > 60) {
        const int mw = DonutLogo::width(DonutLogo::Img::WORDMARK);
        DonutLogo::draw(t, DonutLogo::Img::WORDMARK, (w - mw) / 2, 6);
    }
    (void)BOOT_MS;
}

}  // namespace DonutBoot

#endif  // DONUT_LABS
