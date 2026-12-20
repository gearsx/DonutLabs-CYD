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
#include <Arduino.h>
#include <math.h>

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "unknown"
#endif
#ifndef SQW_ENV
#define SQW_ENV "donutlabs-cyd"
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
        case Img::WORDMARK: default:
                            return { WORDMARK_W, WORDMARK_H, WORDMARK_PAL, WORDMARK_RLE, WORDMARK_LEN };
    }
}
}  // namespace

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
}  // namespace DonutLogo

// ============================================================================
// Theme styles
// ============================================================================
namespace DonutTheme {
Id current() {
    const uint8_t i = Settings::paletteIndex();
    return i < COUNT ? (Id)i : CYBERPUNK;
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
    Rect  status;
    Rect  metric[3];
    Rect  tile[4];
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
    const int bottom = barY - gap;
    if (L.wide) {
        const int tw = (w - 2 * m - 3 * gap) / 4;
        for (int i = 0; i < 4; i++)
            L.tile[i] = { (int16_t)(m + i * (tw + gap)), (int16_t)y, (int16_t)tw, (int16_t)(bottom - y) };
    } else {
        const int tw = (w - 2 * m - gap) / 2, th = (bottom - y - gap) / 2;
        for (int i = 0; i < 4; i++)
            L.tile[i] = { (int16_t)(m + (i & 1) * (tw + gap)), (int16_t)(y + (i >> 1) * (th + gap)), (int16_t)tw, (int16_t)th };
    }
    return L;
}

DonutHome::Tile s_pressTile = DonutHome::Tile::NONE;
uint32_t        s_pressAt   = 0;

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
    static const Tile order[4] = { Tile::SETTINGS, Tile::THEME, Tile::SYSTEM, Tile::ABOUT };
    for (int i = 0; i < 4; i++)
        if (inRect(L.tile[i], x, y)) return order[i];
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
    DonutLogo::draw(t, DonutLogo::Img::DONUT_S, lx, 1);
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
    }

    // ---- navigation tiles --------------------------------------------------
    static const char* const labels[4] = { "SETTINGS", "THEME", "SYSTEM", "ABOUT" };
    static const Tile order[4] = { Tile::SETTINGS, Tile::THEME, Tile::SYSTEM, Tile::ABOUT };
    const bool pressLive = s_pressTile != Tile::NONE && now - s_pressAt < 180;
    for (int i = 0; i < 4; i++) {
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

    char buf[56];
    struct Row { const char* k; const char* v; };
    snprintf(buf, sizeof buf, "%s", FIRMWARE_VERSION);
    const Row rows[] = {
        { "FIRMWARE", "Donut Labs " DONUT_FW_VERSION },
        { "BASED ON", nullptr },          // filled from buf below
        { "BOARD",    "ESP32-2432S028 CYD" },
        { "DISPLAY",  "2.8in ST7789 320x240" },
        { "TOUCH",    capTouch ? "capacitive CST816" : "XPT2046 resistive" },
        { "BUILD",    SQW_ENV },
        { "THEME",    DonutTheme::name(DonutTheme::current()) },
    };
    for (const Row& r : rows) {
        if (y + 9 > bottom - 30) break;
        textAt(t, textX, y, r.k, Theme::PURPLE);
        if (r.v) textAt(t, textX + 58, y, r.v, Theme::WHITE);
        else {
            char b2[72];
            snprintf(b2, sizeof b2, "SquachWatch %s", buf);
            textAt(t, textX + 58, y, b2, Theme::WHITE);
        }
        y += 10;
    }
    // Credits: the original project first. GPL-3.0 travels with the code.
    y += 2;
    const char* credits[] = {
        "Built on SquachWatch-CYD by",
        "skizzophrenic (GPL-3.0).",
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
// Boot splash
// ============================================================================
namespace DonutBoot {

void tick(TFT_eSPI& t, uint32_t now, uint32_t el) {
    const int w = t.width(), h = t.height();
    t.fillRect(0, 0, w, h, TFT_BLACK);
    const int lw = DonutLogo::width(DonutLogo::Img::LOCKUP);
    const int lh = DonutLogo::height(DonutLogo::Img::LOCKUP);
    const int lx = (w - lw) / 2;
    const int ly = (h - 30 - lh) / 2 > 2 ? (h - 30 - lh) / 2 : 2;
    DonutLogo::draw(t, DonutLogo::Img::LOCKUP, lx, ly);

    // A progress rail under the logo: the 3 s the splash is up.
    const int barW = w * 2 / 3, bx = (w - barW) / 2, by = h - 20;
    t.drawRect(bx, by, barW, 6, 0x2104);
    const uint32_t f = el > 3000 ? 3000 : el;
    const int fill = (int)((barW - 2) * f / 3000);
    t.fillRect(bx + 1, by + 1, fill, 4, 0x04FF);
    if (fill > 2) t.fillRect(bx + fill - 2, by + 1, 2, 4, TFT_WHITE);

    static const char* const STEPS[] = { "INITIALIZING DISPLAY", "LOADING SIGNATURES", "STARTING RADIOS", "READY" };
    const char* s = STEPS[f * 4 / 3001];
    t.setTextFont(1);
    t.setTextSize(1);
    t.setTextColor(0x8410);
    t.setCursor((w - t.textWidth(s)) / 2, by + 9);
    t.print(s);
    (void)now;
}

}  // namespace DonutBoot

#endif  // DONUT_LABS
