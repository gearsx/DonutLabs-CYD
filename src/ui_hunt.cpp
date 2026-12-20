// SquachWatch-CYD — HUNT MODE screen implementation
#include "ui_hunt.h"
#include "theme.h"
#include "privacy.h"
#include "squachy.h"
#if defined(DONUT_LABS)
#include "settings.h"
#include <math.h>
#include <string.h>
#endif
#include <Arduino.h>

// -100..-30 dBm covers "barely there" to "right next to it" for both
// BLE and WiFi -- same clamp range ui_watchalert.cpp's sparkline uses,
// so a reading means the same thing on both screens.
static const int RSSI_LO = -100, RSSI_HI = -30;

// Two buttons now, not one: BACK leaves the screen with the hunt still
// running (which is the point -- you can go look at something else and come
// back), and STOP ends it. Until STOP existed, clearHunt() had no caller in
// any screen and a hunt could only be replaced or rebooted away.
static void backButtonRect(int screenW, int screenH, int& x, int& y, int& w, int& h) {
    Theme::ButtonBarGeom g = Theme::computeButtonBar(screenW, screenH);
    w = 110;
    h = g.h;
    // The pair sits centred as a unit: BACK left of centre, STOP right.
    x = screenW / 2 - w - 5;
    y = g.y;
}

static void stopButtonRect(int screenW, int screenH, int& x, int& y, int& w, int& h) {
    backButtonRect(screenW, screenH, x, y, w, h);
    x = screenW / 2 + 5;
}

// Tracks quip-worthy transitions across ticks -- see the trend block
// in uiHuntTick(). Reset on every fresh entry to the screen so a new
// hunt always gets its own STARTED line and a clean slate for
// warmer/colder/hot instead of carrying over whatever the last target
// left behind.
enum class TrendState : uint8_t { NONE, WARMER, COLDER, STEADY };
static TrendState s_lastTrend    = TrendState::NONE;
static bool       s_hotFired     = false;
static bool       s_everHot      = false;  // gates STALLED -- no point razzing someone who already found it
static bool       s_gotFirstSignal = false;
static uint32_t   s_enterMs        = 0;
static bool       s_stalledFired   = false;
static const uint32_t STALLED_MS = 60000;

// The catch. HOT fires his line at the top of the gauge, but a needle in
// the green is easy to miss with two boards in your hands, so the screen
// says it outright: two samples running at arm's length or closer, and
// CAUGHT! takes the trend line, held for a few seconds so a single dip
// does not take it away again. -48 dBm is what two of these boards read
// at about a metre; touching, they read -30 to -40.
static const int8_t   CAUGHT_DBM  = -48;
static const uint32_t CAUGHT_HOLD = 5000;
static uint32_t s_caughtUntil = 0;
static bool     s_caughtFired = false;

void uiHuntInit(TFT_eSPI& t) {
    t.fillRect(0, 0, t.width(), t.height(), Theme::BG);
    s_lastTrend       = TrendState::NONE;
    s_hotFired        = false;
    s_everHot         = false;
    s_gotFirstSignal  = false;
    s_enterMs         = millis();
    s_stalledFired    = false;
    s_caughtUntil     = 0;
    s_caughtFired     = false;
    Squachy::huntReaction(Squachy::HuntMoment::STARTED);
}

bool uiHuntHitBack(int x, int y, int screenW, int screenH) {
    int bx, by, bw, bh;
    backButtonRect(screenW, screenH, bx, by, bw, bh);
    return x >= bx && x <= bx + bw && y >= by && y <= by + bh;
}

bool uiHuntCaught() { return (int32_t)(s_caughtUntil - millis()) > 0; }

bool uiHuntHitStop(int x, int y, int screenW, int screenH) {
    int bx, by, bw, bh;
    stopButtonRect(screenW, screenH, bx, by, bw, bh);
    return x >= bx && x <= bx + bw && y >= by && y <= by + bh;
}

// Semicircle strength gauge -- sweeps left (weak) to right (strong)
// over the top, speedometer-style. Deliberately not a compass: theta
// is driven purely by current signal strength, not a heading, so the
// "direction" only comes from the user physically turning/moving
// while watching which way the needle swings.
static void drawGauge(TFT_eSPI& t, int cx, int cy, int r, float frac, uint16_t needleColor) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    // Track: a 9-point arc outline plus a short radial tick at each
    // point, dim purple to read as scale rather than signal.
    const uint8_t TICKS = 8;
    int px = cx - r, py = cy;
    for (uint8_t i = 1; i <= TICKS; i++) {
        float theta = (float)i * (PI / TICKS);
        int x = cx + (int)(r * cosf(theta) * -1.0f);
        int y = cy - (int)(r * sinf(theta));
        t.drawLine(px, py, x, y, Theme::PURPLE);
        int tx = cx + (int)((r - 6) * cosf(theta) * -1.0f);
        int ty = cy - (int)((r - 6) * sinf(theta));
        t.drawLine(x, y, tx, ty, Theme::PURPLE);
        px = x;
        py = y;
    }

    // Needle: theta=0 at frac=0 (left/weak), theta=PI at frac=1
    // (right/strong) -- same theta(0..PI) -> left..right sweep as the
    // track loop above.
    float needleTheta = PI * frac;
    int nx = cx + (int)((r - 10) * cosf(needleTheta) * -1.0f);
    int ny = cy - (int)((r - 10) * sinf(needleTheta));
    t.drawLine(cx, cy, nx, ny, needleColor);
    t.drawLine(cx + 1, cy, nx + 1, ny, needleColor);
    t.fillCircle(cx, cy, 4, needleColor);
}

static void drawButtons(TFT_eSPI& t, int w, int h, bool ask) {
    int bx, by, bw, bh;
    backButtonRect(w, h, bx, by, bw, bh);
    Theme::drawButton(t, bx, by, bw, bh, ask ? "[ NO ]" : "[ BACK ]", false);
    stopButtonRect(w, h, bx, by, bw, bh);
    Theme::drawButton(t, bx, by, bw, bh, ask ? "[ YES ]" : "[ STOP ]", false);
}

#if defined(DONUT_LABS)
// ---- HUNT RADAR (DONUT LABS) ---------------------------------------------
// A detection-instrument take on the hunt gauge. Everything it shows is a real
// reading from the engine. It is HONEST about one antenna: there is no bearing,
// so the scope does not point anywhere. RADIUS is a proximity ESTIMATE from
// signal strength (strong -> near the centre); the target rides a RANGE RING,
// because with range only it could be at any bearing on that ring. The way to
// narrow a search is to move and watch the ring shrink (WARMER) or grow
// (COLDER) -- which the readout spells out. No direction is invented.
static void rtext(TFT_eSPI& t, int x, int y, const char* s, uint16_t fg, uint8_t size, uint8_t align = 0) {
    t.setTextFont(1); t.setTextSize(size); t.setTextWrap(false);
    const int tw = t.textWidth(s);
    t.setTextColor(fg);
    t.setCursor(align == 1 ? x - tw / 2 : (align == 2 ? x - tw : x), y);
    t.print(s);
}

static void drawHuntRadar(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng, int bodyTop, int bodyBottom) {
    const int W = t.width();
    const uint8_t rssiN = eng.huntRssiCount();

    int8_t latestRssi = RSSI_LO;
    float frac = 0.0f;
    if (rssiN > 0) {
        latestRssi = eng.huntRssiAt(rssiN - 1);
        int v = latestRssi; if (v < RSSI_LO) v = RSSI_LO; if (v > RSSI_HI) v = RSSI_HI;
        frac = (float)(v - RSSI_LO) / (float)(RSSI_HI - RSSI_LO);
    }
    const bool haveSig = rssiN > 0;

    // ---- reaction / trend / caught logic (shared statics, as the gauge) ----
    if (rssiN > 0 && !s_gotFirstSignal) { s_gotFirstSignal = true; Squachy::huntReaction(Squachy::HuntMoment::FIRST_SIGNAL); }
    if (!s_everHot && !s_stalledFired && (now - s_enterMs) >= STALLED_MS) { s_stalledFired = true; Squachy::huntReaction(Squachy::HuntMoment::STALLED); }
    if (rssiN > 0 && frac >= 0.92f) { if (!s_hotFired) { Squachy::huntReaction(Squachy::HuntMoment::HOT); s_hotFired = true; } s_everHot = true; }
    else s_hotFired = false;
    if (rssiN >= 2 && latestRssi >= CAUGHT_DBM && eng.huntRssiAt(rssiN - 2) >= CAUGHT_DBM) {
        s_caughtUntil = now + CAUGHT_HOLD;
        if (!s_caughtFired) { s_caughtFired = true; Squachy::huntReaction(Squachy::HuntMoment::HOT); }
    } else if (rssiN >= 1 && latestRssi < CAUGHT_DBM - 10 && !uiHuntCaught()) s_caughtFired = false;
    const bool caught = uiHuntCaught();

    const char* trend = "ACQUIRING SIGNAL";
    uint16_t trendCol = Theme::VAPOR_PURPLE;
    const char* arrow = "";
    if (rssiN >= 2) {
        const uint8_t backIdx = (rssiN > 6) ? (rssiN - 6) : 0;
        const int delta = (int)latestRssi - (int)eng.huntRssiAt(backIdx);
        TrendState cur;
        if (delta > 3)       { trend = "WARMER";  trendCol = Theme::GREEN; arrow = "\x18"; cur = TrendState::WARMER; }
        else if (delta < -3) { trend = "COLDER";  trendCol = Theme::RED;   arrow = "\x19"; cur = TrendState::COLDER; }
        else                 { trend = "STEADY";  trendCol = Theme::CYAN;  arrow = "\x7E"; cur = TrendState::STEADY; }
        if (cur != s_lastTrend) {
            if (cur == TrendState::WARMER) Squachy::huntReaction(Squachy::HuntMoment::WARMER);
            else if (cur == TrendState::COLDER) Squachy::huntReaction(Squachy::HuntMoment::COLDER);
            s_lastTrend = cur;
        }
    }

    // proximity estimate from RSSI
    const char* prox = "NO SIGNAL"; uint16_t proxCol = Theme::VAPOR_PURPLE;
    if (haveSig) {
        if (latestRssi >= -55)      { prox = "NEAR";   proxCol = Theme::GREEN; }
        else if (latestRssi >= -75) { prox = "MEDIUM"; proxCol = Theme::AMBER; }
        else                        { prox = "FAR";    proxCol = Theme::RED;   }
    }

    // ---- the scope ----
    const int R = 84;
    const int cx = R + 8;
    const int cy = (bodyTop + bodyBottom) / 2;
    const int rpx = cx + R + 12;            // readout column
    const uint16_t dimP = Theme::blend(Theme::BG, Theme::PURPLE, 70);
    t.fillCircle(cx, cy, R, Theme::blend(Theme::BG, Theme::PURPLE, 10));
    for (int k = 1; k <= 3; k++) t.drawCircle(cx, cy, R * k / 3, dimP);
    for (int a = 0; a < 8; a++) {
        const float an = a * 0.785398f;
        t.drawLine(cx, cy, cx + (int)lroundf(cosf(an) * R), cy + (int)lroundf(sinf(an) * R), Theme::blend(Theme::BG, Theme::PURPLE, 40));
    }
    t.drawCircle(cx, cy, R, Theme::blend(Theme::BG, Theme::CYAN, 110));
    rtext(t, cx + R / 3 + 2, cy - 8, "NEAR", Theme::blend(Theme::BG, Theme::WHITE, 90), 1);
    rtext(t, cx + 2 * R / 3 + 2, cy - 8, "FAR", Theme::blend(Theme::BG, Theme::WHITE, 90), 1);

    const uint16_t needle = (frac < 0.5f)
        ? Theme::blend(Theme::RED, Theme::AMBER, (uint16_t)(frac * 2.0f * 256))
        : Theme::blend(Theme::AMBER, Theme::GREEN, (uint16_t)((frac - 0.5f) * 2.0f * 256));

    // sweep hand with phosphor trail (decorative; not a bearing)
    const float hand = (float)(now % 2600) / 2600.0f * 6.28318f - 1.5708f;
    for (int k = 20; k >= 1; k--) {
        const int al = 64 - k * 3; if (al <= 0) continue;
        const float a = hand - k * 0.03f;
        t.drawLine(cx, cy, cx + (int)lroundf(cosf(a) * R), cy + (int)lroundf(sinf(a) * R), Theme::blend(Theme::BG, Theme::GREEN, al));
    }
    t.drawLine(cx, cy, cx + (int)lroundf(cosf(hand) * R), cy + (int)lroundf(sinf(hand) * R), Theme::blend(Theme::BG, Theme::GREEN, 220));

    // target range ring: a glowing circle at the estimated distance, with the
    // blip painted where the sweep crosses it (phosphor), plus faint echoes
    // around the ring -- the target could be at any bearing on it.
    if (haveSig) {
        const int tr = 8 + (int)((R - 8) * (1.0f - frac));
        const int pulse = (int)(1.5f + 1.5f * sinf(now / 220.0f));
        t.drawCircle(cx, cy, tr, Theme::blend(Theme::BG, needle, 150));
        t.drawCircle(cx, cy, tr + pulse, Theme::blend(Theme::BG, needle, 70));
        for (int e = 0; e < 6; e++) {
            const float ea = hand - e * 1.0472f;                 // echoes trailing the sweep
            const int al = 150 - e * 24; if (al <= 0) continue;
            const int ex = cx + (int)lroundf(cosf(ea) * tr), ey = cy + (int)lroundf(sinf(ea) * tr);
            t.fillCircle(ex, ey, e == 0 ? 3 : 2, Theme::blend(Theme::BG, e == 0 ? Theme::WHITE : needle, al));
        }
    } else {
        rtext(t, cx, cy - 16, "ACQUIRING", Theme::blend(Theme::BG, Theme::WHITE, 150), 1, 1);
        rtext(t, cx, cy - 4, "TARGET", Theme::blend(Theme::BG, Theme::WHITE, 110), 1, 1);
    }

    // centre: the instrument (you)
    const int cr = 3 + (int)(1.5f * (0.5f + 0.5f * sinf(now / 300.0f)));
    t.fillCircle(cx, cy, cr + 2, Theme::blend(Theme::BG, Theme::CYAN, 90));
    t.fillCircle(cx, cy, cr, Theme::CYAN);
    rtext(t, cx - R, bodyTop - 0, "HUNT RADAR", Theme::blend(Theme::BG, Theme::CYAN, 160), 1);

    // ---- readout column ----
    char pv[40];
    const char* name = Privacy::name(eng.huntLabel(), pv, sizeof pv);
    const int pw = W - rpx - 4;
    int ry = bodyTop + 2;
    const uint8_t nfs = ((int)strlen(name) * 12 <= pw) ? 2 : 1;
    rtext(t, rpx, ry, name, Theme::CYAN, nfs); ry += nfs == 2 ? 20 : 11;

    // MAC (BLE only, and not in Privacy Mode)
    if (eng.huntIsBle() && !Settings::privacyMode()) {
        const uint8_t* m = eng.huntMac();
        char mac[20]; snprintf(mac, sizeof mac, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
        rtext(t, rpx, ry, mac, Theme::blend(Theme::BG, Theme::VAPOR_PURPLE, 230), 1);
    } else if (!haveSig) {
        rtext(t, rpx, ry, "waiting for a ping", Theme::blend(Theme::BG, Theme::WHITE, 150), 1);
    }
    ry += 14;

    // big RSSI + trend arrow
    char rb[16]; if (haveSig) snprintf(rb, sizeof rb, "%d", (int)latestRssi); else snprintf(rb, sizeof rb, "--");
    t.setTextFont(1); t.setTextSize(3); t.setTextColor(Theme::WHITE); t.setTextWrap(false);
    t.setCursor(rpx, ry); t.print(rb);
    const int numW = t.textWidth(rb);
    rtext(t, rpx + numW + 4, ry + 12, "dBm", Theme::blend(Theme::BG, Theme::WHITE, 200), 1);
    if (haveSig && arrow[0]) rtext(t, rpx + numW + 4, ry, arrow, trendCol, 2);
    ry += 26;

    // proximity (estimate) + trend word
    { char b[28]; snprintf(b, sizeof b, "%s", prox); rtext(t, rpx, ry, b, proxCol, 2);
      rtext(t, rpx, ry + 16, "proximity (est.)", Theme::blend(Theme::BG, Theme::WHITE, 120), 1); }
    ry += 30;
    { char b[20]; snprintf(b, sizeof b, "%s %s", arrow, trend); rtext(t, rpx, ry, b, trendCol, 1); }
    ry += 12;

    // a little RSSI sparkline of the recent history
    if (rssiN >= 2) {
        const int sw = pw, sh = 18, sx = rpx, sy = ry;
        t.drawFastHLine(sx, sy + sh, sw, dimP);
        const int show = rssiN < 24 ? rssiN : 24;
        int lpx = -1, lpy = 0;
        for (int i = 0; i < show; i++) {
            const int idx = rssiN - show + i;
            int v = eng.huntRssiAt((uint8_t)idx); if (v < RSSI_LO) v = RSSI_LO; if (v > RSSI_HI) v = RSSI_HI;
            const int px = sx + i * sw / (show - 1);
            const int py = sy + sh - (v - RSSI_LO) * sh / (RSSI_HI - RSSI_LO);
            if (lpx >= 0) t.drawLine(lpx, lpy, px, py, Theme::blend(Theme::BG, Theme::CYAN, 200));
            lpx = px; lpy = py;
        }
    }

    // honest footnote: distance is an estimate; there is no direction
    rtext(t, rpx, bodyBottom - 18, "distance = estimate", Theme::blend(Theme::BG, Theme::WHITE, 120), 1);
    rtext(t, rpx, bodyBottom - 8,  "no bearing info", Theme::blend(Theme::BG, Theme::WHITE, 120), 1);

    // CAUGHT! overlay, as the gauge has it
    if (caught) {
        t.setTextFont(1); t.setTextSize(2);
        const int cw2 = t.textWidth("CAUGHT!") + 16, ch2 = t.fontHeight() + 6;
        const int bx = cx - cw2 / 2, by = cy - ch2 / 2;
        t.fillRect(bx, by, cw2, ch2, Theme::GREEN);
        t.drawRect(bx - 1, by - 1, cw2 + 2, ch2 + 2, Theme::WHITE);
        t.setTextColor(Theme::BLACK, Theme::GREEN);
        t.setCursor(bx + 8, by + 3); t.print("CAUGHT!");
    }
}
#endif  // DONUT_LABS

void uiHuntTick(TFT_eSPI& t, uint32_t now, const DetectionEngine& eng, bool advance) {
    int w = t.width(), h = t.height();

    Theme::ButtonBarGeom bar = Theme::computeButtonBar(w, h);
    int bodyTop = 16, bodyBottom = bar.y - 4;

    // The top band from the background first, as every other screen with
    // this bar does: Squachy's bubble reaches up over it, and the body clear
    // below starts under it, so each bubble's edges stayed there and piled up
    // (#77).
    t.fillRect(0, 0, w, bodyTop, Theme::BG);
    Theme::drawTitleBar(t, ">> HUNT MODE <<");

    // A phone that went quiet and a new address of its kind that turned up
    // (DetectionEngine::checkHuntSwap): the gauge and Squachy give way to the
    // question, and the bar's buttons answer it -- NO where BACK is, so a
    // BACK key is the safe answer.
    if (eng.huntSwapOffered()) {
        t.fillRect(0, bodyTop, w, bar.y - bodyTop, Theme::BG);
        char pv[40], l2[48], l3[32];
        snprintf(l2, sizeof l2, "A new %s turned up", Privacy::name(eng.huntLabel(), pv, sizeof pv));
        snprintf(l3, sizeof l3, "at %d dBm. Follow it?", (int)eng.huntSwapRssi());
        const char* lines[4] = { "IT WENT QUIET.", "Phones change their ID.", l2, l3 };
        Theme::bodyFontOn(t);
        t.setTextWrap(false);
        const int lh = t.fontHeight() + (Theme::compact() ? 1 : 4);
        int y = bodyTop + ((bodyBottom - bodyTop) - 4 * lh) / 2;
        for (int i = 0; i < 4; i++, y += lh) {
            t.setTextColor(i == 0 ? Theme::AMBER : Theme::WHITE, Theme::BG);
            t.setCursor((w - t.textWidth(lines[i])) / 2, y);
            t.print(lines[i]);
        }
        Theme::bodyFontOff(t);
        drawButtons(t, w, h, true);
        return;
    }
    t.fillRect(0, bodyTop, w, bodyBottom - bodyTop, Theme::BG);

#if defined(DONUT_LABS)
    // DONUT LABS: the hunt is a radar instrument, not the speedometer gauge.
    (void)advance;
    drawHuntRadar(t, now, eng, bodyTop, bodyBottom);
    drawButtons(t, w, h, false);
    return;
#endif

    // Mini Squachy cameo, same reduced-header-strip reuse ui_rawscan.cpp
    // and ui_watchalert.cpp already use -- his normal idle tick, just
    // given a small box instead of the whole screen. scanningFx ties
    // his little "ping" animation to the hunting theme.
    // A compact screen (240x135) puts him in a column on the left and the
    // gauge in the rest, centred in it, instead of one above the other.
    const bool tiny = Theme::compact();
    const int colX = tiny ? 70 : 0, colW = w - colX;
    const int sqH = tiny ? bodyBottom - bodyTop - 6 : 44;
#if defined(SQW_SMALL)
    // His bubble gets a band of its own across the top (over the title),
    // and the name and gauge start under it: at the band's usual place it
    // sat on both.
    const int BAND = 27;
    Squachy::setBubbleSinkTo(BAND);
    Squachy::tick(t, 36, bodyTop, sqH, now, advance, 0.6f, true);
    Squachy::setBubbleSinkTo(-1);
#else
    Squachy::tick(t, tiny ? 36 : w / 2, bodyTop, sqH, now, advance, 0.6f, true);
#endif

    Theme::bodyFontOn(t);
    t.setTextWrap(false);
    t.setTextColor(Theme::CYAN, Theme::BG);
#if defined(SQW_SMALL)
    int labelY = BAND + 1;
#else
    int labelY = tiny ? bodyTop + 2 : bodyTop + sqH + 2;
#endif
    char pv[40];
    const char* label = Privacy::name(eng.huntLabel(), pv, sizeof pv);
    int lw = t.textWidth(label);
    int maxLw = colW - 16;
    t.setCursor(colX + (colW - (lw < maxLw ? lw : maxLw)) / 2, labelY);
#if defined(SQW_SMALL)
    // A two-line bubble reaches past the band: the name waits it out
    // rather than printing through his words.
    int bbx, bby, bbw, bbh;
    if (!(Squachy::ownBubble(bbx, bby, bbw, bbh) && bby + bbh > labelY))
#endif
    t.print(label);

    uint8_t rssiN = eng.huntRssiCount();

    // First-ever sample for this target -- fires once, well before
    // there's enough history for a warmer/colder trend (needs 2+).
    if (rssiN > 0 && !s_gotFirstSignal) {
        s_gotFirstSignal = true;
        Squachy::huntReaction(Squachy::HuntMoment::FIRST_SIGNAL);
    }

    // A hunt that's dragged on a while without ever reaching HOT gets
    // one (only one) impatient nudge -- pure flavor, checked once a
    // tick is cheap enough not to bother gating further.
    if (!s_everHot && !s_stalledFired && (now - s_enterMs) >= STALLED_MS) {
        s_stalledFired = true;
        Squachy::huntReaction(Squachy::HuntMoment::STALLED);
    }

    // Taller on the large panels: a size-3 readout over a body-font trend.
#if defined(SQW_SMALL)
    int textBlockH = 29;   // readout + trend, clear of the buttons
#else
    int textBlockH = tiny ? 26 : Theme::large() ? 52 : 36;
#endif
    int gaugeTop = labelY + t.fontHeight() + 4;
    int gaugeBottom = bodyBottom - textBlockH;
    int r = gaugeBottom - gaugeTop;
    int maxRw = (colW - 40) / 2;
    if (r > maxRw) r = maxRw;
#if defined(SQW_SMALL)
    if (r < 24) r = 24;
#else
    if (r < 30) r = 30;
#endif
    int cx = colX + colW / 2, cy = gaugeBottom;

    float frac = 0.0f;
    int8_t latestRssi = RSSI_LO;
    if (rssiN > 0) {
        latestRssi = eng.huntRssiAt(rssiN - 1);
        int v = latestRssi;
        if (v < RSSI_LO) v = RSSI_LO;
        if (v > RSSI_HI) v = RSSI_HI;
        frac = (float)(v - RSSI_LO) / (float)(RSSI_HI - RSSI_LO);
    }
    uint16_t needleColor = (frac < 0.5f)
        ? Theme::blend(Theme::RED, Theme::AMBER, (uint16_t)(frac * 2.0f * 256))
        : Theme::blend(Theme::AMBER, Theme::GREEN, (uint16_t)((frac - 0.5f) * 2.0f * 256));
    drawGauge(t, cx, cy, r, frac, needleColor);

    // Fires once per visit to "basically on top of it" territory, not
    // every tick it stays there -- re-arms if the signal drops back out
    // so a genuine re-approach (walked away, came back) can fire again.
    if (rssiN > 0 && frac >= 0.92f) {
        if (!s_hotFired) { Squachy::huntReaction(Squachy::HuntMoment::HOT); s_hotFired = true; }
        s_everHot = true;
    } else {
        s_hotFired = false;
    }
    // The catch: this sample and the one before both at arm's length.
    if (rssiN >= 2 && latestRssi >= CAUGHT_DBM && eng.huntRssiAt(rssiN - 2) >= CAUGHT_DBM) {
        s_caughtUntil = now + CAUGHT_HOLD;
        if (!s_caughtFired) {
            s_caughtFired = true;
            Squachy::huntReaction(Squachy::HuntMoment::HOT);
        }
    } else if (rssiN >= 1 && latestRssi < CAUGHT_DBM - 10 && !uiHuntCaught()) {
        s_caughtFired = false;         // walked off again: the next catch counts
    }
    const bool caught = uiHuntCaught();

    // Numeric readout + warmer/colder trend, compared against a sample
    // from ~6 ticks (roughly 12s) back so a single noisy reading can't
    // flip it -- a hard deadband on top of that for the same reason.
    char rbuf[16];
    if (rssiN > 0) snprintf(rbuf, sizeof(rbuf), "%d dBm", (int)latestRssi);
    else           snprintf(rbuf, sizeof(rbuf), "-- dBm");
    t.setTextFont(1); t.setTextSize(Theme::upSize(2));
    int rw = t.textWidth(rbuf);
    t.setTextColor(Theme::WHITE, Theme::BG);
    const int readY = tiny ? cy + 4 : cy + 8;
    t.setCursor(colX + (colW - rw) / 2, readY);
    if (!caught) t.print(rbuf);
    // fontHeight() no-arg reads back the size-2 metrics just set above
    // -- fontHeight(int) takes a FONT INDEX, not a size multiplier, and
    // would silently query the wrong thing here.
    int readoutH = t.fontHeight();

    const char* trend = "WAITING FOR SIGNAL...";
    uint16_t trendColor = Theme::WHITE;
    if (rssiN >= 2) {
        uint8_t backIdx = (rssiN > 6) ? (rssiN - 6) : 0;
        int delta = (int)latestRssi - (int)eng.huntRssiAt(backIdx);
        TrendState cur;
        if (delta > 3)       { trend = "GETTING WARMER";  trendColor = Theme::GREEN; cur = TrendState::WARMER; }
        else if (delta < -3) { trend = "GETTING COLDER";  trendColor = Theme::RED;   cur = TrendState::COLDER; }
        else                 { trend = "HOLDING STEADY";  trendColor = Theme::CYAN;  cur = TrendState::STEADY; }
        // Only on an actual change -- not every tick the trend still
        // reads the same way, or he'd never shut up.
        if (cur != s_lastTrend) {
            if (cur == TrendState::WARMER) Squachy::huntReaction(Squachy::HuntMoment::WARMER);
            else if (cur == TrendState::COLDER) Squachy::huntReaction(Squachy::HuntMoment::COLDER);
            s_lastTrend = cur;
        }
    }
    // Caught: the word takes the readout's row, in a green box the eye cannot
    // miss from across a table, and the number moves down to the trend line.
    if (caught) {
        t.setTextSize(2);
        const int cw2 = t.textWidth("CAUGHT!") + 16, ch2 = t.fontHeight() + 4;
        const int cx2 = colX + (colW - cw2) / 2, cy2 = readY - 2;
        t.fillRect(cx2, cy2, cw2, ch2, Theme::GREEN);
        t.setTextColor(Theme::BLACK, Theme::GREEN);
        t.setCursor(cx2 + 8, cy2 + 2);
        t.print("CAUGHT!");
        trend = rbuf;
        trendColor = Theme::GREEN;
    }
    Theme::bodyFontOn(t);
    int tw = t.textWidth(trend);
    t.setTextColor(trendColor, Theme::BG);
    t.setCursor(colX + (colW - tw) / 2, readY + readoutH + (tiny ? 1 : 2));
    t.print(trend);
    Theme::bodyFontOff(t);

    drawButtons(t, w, h, false);
}
