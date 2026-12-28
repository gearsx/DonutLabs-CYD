// Donut Attack -- RF HAT screens (nRF24 2.4 GHz).
#if defined(DONUT_ATTACK)
#include "donut_rf.h"
#include "rf_hat.h"
#include "theme.h"
#include "donut_ui.h"
#include <Arduino.h>
#include <Preferences.h>
#include <TFT_eSPI.h>

namespace DonutRf {

enum class Screen : uint8_t { MENU, SPECTRUM, SNIFFER, PINS };
static Screen s_screen = Screen::MENU;

// Per-channel sample depth for the sweep; bars scale against this.
static const uint8_t SPEC_SAMPLES = 40;
static uint8_t s_spec[126];
static int s_scanPos = 0;

// ---- sniffer state ------------------------------------------------------
struct Addr {
    uint8_t b[5];
    uint16_t hits;
};
static Addr s_addrs[8];
static int s_addrN = 0;
static uint32_t s_pktTotal = 0;
static uint32_t s_pktWindow = 0; // packets since last rate tick
static uint32_t s_rateMs = 0;
static int s_pps = 0;
static uint8_t s_lastPkt[32];
// Channels to hop while sniffing -- spread across the 2.4 GHz band.
static const uint8_t HOP[] = {2, 8, 14, 20, 26, 32, 38, 44, 50, 56, 62, 68, 74, 80};
static const int HOP_N = sizeof(HOP) / sizeof(HOP[0]);
static int s_hopIdx = 0;
static int s_sniffCh = 2;
static uint32_t s_hopMs = 0;

// Record a candidate address (first 5 bytes of a captured frame). Repeated
// addresses bubble up; noise (seen once) is evicted first when the table fills.
static void addObserve(const uint8_t *p) {
    for (int i = 0; i < s_addrN; i++) {
        bool same = true;
        for (int k = 0; k < 5; k++)
            if (s_addrs[i].b[k] != p[k]) { same = false; break; }
        if (same) {
            if (s_addrs[i].hits < 0xFFFF) s_addrs[i].hits++;
            return;
        }
    }
    int slot = s_addrN;
    if (s_addrN < (int)(sizeof(s_addrs) / sizeof(s_addrs[0]))) {
        s_addrN++;
    } else {
        // evict the lowest-hit entry (most likely noise)
        slot = 0;
        for (int i = 1; i < s_addrN; i++)
            if (s_addrs[i].hits < s_addrs[slot].hits) slot = i;
    }
    for (int k = 0; k < 5; k++) s_addrs[slot].b[k] = p[k];
    s_addrs[slot].hits = 1;
}
static void snifferReset() {
    s_addrN = 0;
    s_pktTotal = 0;
    s_pktWindow = 0;
    s_pps = 0;
    s_hopIdx = 0;
    s_sniffCh = HOP[0];
    memset(s_lastPkt, 0, sizeof(s_lastPkt));
    s_rateMs = s_hopMs = millis();
}

// Candidate GPIOs offered on the pin-config screen -- pins the NM-RF-HAT can
// plausibly land CE/CSN on for the CYD. The user cycles to whatever actually
// makes the chip answer. SCK/MISO/MOSI are fixed by the hat.
// Free GPIOs only -- the display (12/13/14/15), touch (25/32/33/39) and
// backlight (21) pins are excluded so a pin change can never break the screen.
static const int CAND[] = {4, 5, 16, 17, 22, 26, 27};
static const int CAND_N = sizeof(CAND) / sizeof(CAND[0]);
static int s_ce = RfHat::DEFAULT_CE;
static int s_csn = RfHat::DEFAULT_CSN;

static int s_tapX = -1, s_tapY = -1;
void noteTap(int x, int y) {
    s_tapX = x;
    s_tapY = y;
}

static Preferences s_prefs;
static void loadPins() {
    s_prefs.begin("rfhat", true);
    s_ce = s_prefs.getInt("ce", RfHat::DEFAULT_CE);
    s_csn = s_prefs.getInt("csn", RfHat::DEFAULT_CSN);
    s_prefs.end();
}
static void savePins() {
    s_prefs.begin("rfhat", false);
    s_prefs.putInt("ce", s_ce);
    s_prefs.putInt("csn", s_csn);
    s_prefs.end();
}
// Try every plausible CE/CSN pairing until the chip answers. One DETECT press
// finds the hat's wiring without the user hand-cycling every combination.
static bool detectSweep() {
    static const int csnCand[] = {5, 22, 27};
    for (unsigned i = 0; i < sizeof(csnCand) / sizeof(csnCand[0]); i++) {
        for (int j = 0; j < CAND_N; j++) {
            int ce = CAND[j], cs = csnCand[i];
            if (ce == cs) continue;
            RfHat::setPins(ce, cs);
            if (RfHat::begin()) {
                s_ce = ce;
                s_csn = cs;
                savePins();
                return true;
            }
        }
    }
    s_ce = RfHat::DEFAULT_CE;
    s_csn = RfHat::DEFAULT_CSN;
    RfHat::setPins(s_ce, s_csn);
    return false;
}

// ---- layout -------------------------------------------------------------
struct R {
    int x, y, w, h;
};
static inline bool in(const R &r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void menuRects(int w, int, R &spec, R &sniff, R &pins, R &back) {
    const int m = 12, bh = 36, gap = 9;
    int y = 72;
    spec = {m, y, w - 2 * m, bh};
    y += bh + gap;
    sniff = {m, y, w - 2 * m, bh};
    y += bh + gap;
    pins = {m, y, w - 2 * m, bh};
    y += bh + gap;
    back = {m, y, w - 2 * m, bh};
}

static void pinsRects(int w, int h, R &ceL, R &ceR, R &csL, R &csR, R &detect, R &back) {
    const int m = 12;
    const int aw = 46; // arrow button width
    int yc = 66, ys = 110;
    ceL = {m, yc, aw, 36};
    ceR = {w - m - aw, yc, aw, 36};
    csL = {m, ys, aw, 36};
    csR = {w - m - aw, ys, aw, 36};
    detect = {m, h - 86, w - 2 * m, 36};
    back = {m, h - 44, w - 2 * m, 34};
}

static void spectrumBackRect(int w, int h, R &back) {
    back = {w - 90, h - 32, 82, 26};
}

// ---- drawing helpers ----------------------------------------------------
static void button(TFT_eSPI &t, const R &r, const char *label, uint16_t accent, bool filled) {
    uint16_t bg = filled ? accent : Theme::blend(Theme::BG, accent, 34);
    t.fillRoundRect(r.x, r.y, r.w, r.h, 6, bg);
    t.drawRoundRect(r.x, r.y, r.w, r.h, 6, accent);
    t.setTextDatum(MC_DATUM);
    t.setTextSize(1);
    t.setTextColor(filled ? Theme::BG : Theme::WHITE, bg);
    t.drawString(label, r.x + r.w / 2, r.y + r.h / 2);
}

static void header(TFT_eSPI &t, int w, const char *title) {
    DonutLogo::draw(t, DonutLogo::Img::WORDMARK, (w - DonutLogo::width(DonutLogo::Img::WORDMARK)) / 2, 6);
    t.setTextDatum(TC_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::CYAN, Theme::BG);
    t.drawString(title, w / 2, 34);
}

static void statusLine(TFT_eSPI &t, int w, int y) {
    char buf[48];
    t.setTextDatum(TC_DATUM);
    t.setTextSize(1);
    if (RfHat::present()) {
        snprintf(buf, sizeof buf, "nRF24 DETECTED  CE%d CSN%d", RfHat::cePin(), RfHat::csnPin());
        t.setTextColor(Theme::GREEN, Theme::BG);
    } else {
        snprintf(buf, sizeof buf, "nRF24 NOT FOUND  set pins");
        t.setTextColor(Theme::AMBER, Theme::BG);
    }
    t.drawString(buf, w / 2, y);
}

// ---- screens ------------------------------------------------------------
static void drawMenu(TFT_eSPI &t, int w, int h) {
    // fillRect, not fillScreen: on the frame sprite fillScreen() uses the
    // base-class (portrait) size and clears only a corner -- see DonutAbout.
    t.fillRect(0, 0, w, h, Theme::BG);
    header(t, w, "RF HAT  //  DONUT ATTACK");
    statusLine(t, w, 52);
    R spec, sniff, pins, back;
    menuRects(w, h, spec, sniff, pins, back);
    button(t, spec, "2.4 GHz SPECTRUM", Theme::CYAN, false);
    button(t, sniff, "SNIFFER", Theme::AMBER, false);
    button(t, pins, "nRF24 PINS", Theme::PURPLE, false);
    button(t, back, "BACK", Theme::PINK, false);
}

static void drawSpectrum(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::CYAN, Theme::BG);
    t.drawString("2.4 GHz SPECTRUM", 8, 6);
    statusLine(t, w, 24);

    const int gx = 8, gy = 44, gw = w - 16, gh = h - 44 - 40;
    t.drawRect(gx, gy, gw, gh, Theme::blend(Theme::BG, Theme::CYAN, 60));
    if (!RfHat::present()) {
        t.setTextDatum(MC_DATUM);
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString("No nRF24. Open nRF24 PINS and", w / 2, gy + gh / 2 - 8);
        t.drawString("cycle CE/CSN until it is DETECTED.", w / 2, gy + gh / 2 + 8);
    } else {
        for (int ch = 0; ch < 126; ch++) {
            int x = gx + 1 + ch * (gw - 2) / 126;
            int bw = (gw - 2) / 126;
            if (bw < 1) bw = 1;
            int v = s_spec[ch];
            if (v > SPEC_SAMPLES) v = SPEC_SAMPLES;
            int bh = v * (gh - 2) / SPEC_SAMPLES;
            uint16_t col = Theme::blend(Theme::CYAN, Theme::PINK, (uint16_t)(v * 256 / SPEC_SAMPLES));
            if (bh > 0) t.fillRect(x, gy + gh - 1 - bh, bw, bh, col);
        }
    }
    // Axis labels.
    t.setTextDatum(TL_DATUM);
    t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
    t.drawString("2400", gx, gy + gh + 3);
    t.setTextDatum(TC_DATUM);
    t.drawString("2.45G", gx + gw / 2, gy + gh + 3);
    t.setTextDatum(TR_DATUM);
    t.drawString("2525 MHz", gx + gw, gy + gh + 3);

    R back;
    spectrumBackRect(w, h, back);
    button(t, back, "BACK", Theme::PINK, false);
}

static void drawSniffer(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::AMBER, Theme::BG);
    t.drawString("SNIFFER  2.4 GHz", 8, 6);
    statusLine(t, w, 24);

    if (!RfHat::present()) {
        t.setTextDatum(MC_DATUM);
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString("No nRF24. DETECT it in nRF24 PINS first.", w / 2, h / 2);
    } else {
        char b[52];
        t.setTextDatum(TL_DATUM);
        t.setTextColor(Theme::WHITE, Theme::BG);
        snprintf(b, sizeof b, "CH %d  %d MHz   %d pkt/s", s_sniffCh, 2400 + s_sniffCh, s_pps);
        t.drawString(b, 8, 44);
        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 170), Theme::BG);
        snprintf(b, sizeof b, "total %lu   addrs %d", (unsigned long)s_pktTotal, s_addrN);
        t.drawString(b, 8, 58);

        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
        t.drawString("TOP ADDRESSES", 8, 78);
        // order by hits, descending
        int order[8];
        for (int i = 0; i < s_addrN; i++) order[i] = i;
        for (int i = 0; i < s_addrN; i++)
            for (int j = i + 1; j < s_addrN; j++)
                if (s_addrs[order[j]].hits > s_addrs[order[i]].hits) {
                    int tmp = order[i];
                    order[i] = order[j];
                    order[j] = tmp;
                }
        int yy = 92;
        int shown = s_addrN < 6 ? s_addrN : 6;
        for (int i = 0; i < shown; i++) {
            Addr &a = s_addrs[order[i]];
            snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X  x%u", a.b[0], a.b[1], a.b[2], a.b[3], a.b[4], a.hits);
            t.setTextColor(a.hits > 1 ? Theme::GREEN : Theme::blend(Theme::BG, Theme::WHITE, 130), Theme::BG);
            t.drawString(b, 8, yy);
            yy += 13;
        }
        if (s_addrN == 0) {
            t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 120), Theme::BG);
            t.drawString("(listening...)", 8, yy);
        }
        // last raw payload (first 10 bytes)
        int ly = h - 54;
        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
        t.drawString("LAST", 8, ly);
        char hx[40];
        int p = 0;
        for (int i = 0; i < 10 && p < (int)sizeof(hx) - 3; i++)
            p += snprintf(hx + p, sizeof(hx) - p, "%02X ", s_lastPkt[i]);
        t.setTextColor(Theme::CYAN, Theme::BG);
        t.drawString(hx, 44, ly);
    }

    R back;
    spectrumBackRect(w, h, back); // same bottom-right BACK placement
    button(t, back, "BACK", Theme::PINK, false);
}

static void drawPins(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    header(t, w, "nRF24 PINS");
    t.setTextDatum(TC_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
    t.drawString("SCK 18  MISO 19  MOSI 23  (fixed)", w / 2, 50);

    R ceL, ceR, csL, csR, detect, back;
    pinsRects(w, h, ceL, ceR, csL, csR, detect, back);
    char v[12];
    // CE row
    button(t, ceL, "<", Theme::CYAN, false);
    button(t, ceR, ">", Theme::CYAN, false);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(Theme::WHITE, Theme::BG);
    snprintf(v, sizeof v, "CE  %d", s_ce);
    t.drawString(v, w / 2, ceL.y + ceL.h / 2);
    // CSN row
    button(t, csL, "<", Theme::PURPLE, false);
    button(t, csR, ">", Theme::PURPLE, false);
    t.setTextDatum(MC_DATUM);
    t.setTextColor(Theme::WHITE, Theme::BG);
    snprintf(v, sizeof v, "CSN  %d", s_csn);
    t.drawString(v, w / 2, csL.y + csL.h / 2);

    button(t, detect, "APPLY + DETECT", Theme::GREEN, false);
    button(t, back, "BACK", Theme::PINK, false);
    statusLine(t, w, detect.y - 14);
}

// ---- public -------------------------------------------------------------
void init(TFT_eSPI &t) {
    loadPins();
    // NOTE: deliberately NOT probing the radio on entry while we isolate the
    // touch problem -- nothing RF-related runs until APPLY + DETECT is pressed.
    for (int i = 0; i < 126; i++) s_spec[i] = 0;
    s_scanPos = 0;
    s_screen = Screen::MENU;
    drawMenu(t, t.width(), t.height());
}

void tick(TFT_eSPI &t, uint32_t) {
    const int w = t.width(), h = t.height();
    switch (s_screen) {
    case Screen::MENU:
        drawMenu(t, w, h);
        break;
    case Screen::SPECTRUM:
        // Sweep a handful of channels per frame so the display stays live and
        // touch (BACK) is still sampled promptly.
        if (RfHat::present()) {
            for (int i = 0; i < 14; i++) {
                s_spec[s_scanPos] = RfHat::sampleChannel(s_scanPos, SPEC_SAMPLES);
                s_scanPos = (s_scanPos + 1) % 126;
            }
        }
        drawSpectrum(t, w, h);
        break;
    case Screen::SNIFFER:
        if (RfHat::present()) {
            uint8_t buf[8 * 32];
            int n = RfHat::readSniff(buf, 8);
            for (int i = 0; i < n; i++) {
                s_pktTotal++;
                s_pktWindow++;
                memcpy(s_lastPkt, buf + i * 32, 32);
                addObserve(buf + i * 32);
            }
            uint32_t m = millis();
            if (m - s_rateMs >= 1000) {
                s_pps = (int)s_pktWindow;
                s_pktWindow = 0;
                s_rateMs = m;
            }
            if (m - s_hopMs >= 120) { // dwell ~120ms per channel
                s_hopIdx = (s_hopIdx + 1) % HOP_N;
                s_sniffCh = HOP[s_hopIdx];
                RfHat::sniffSetChannel(s_sniffCh);
                s_hopMs = m;
            }
        }
        drawSniffer(t, w, h);
        break;
    case Screen::PINS:
        drawPins(t, w, h);
        break;
    }
    // Camera-free touch debug: the last raw tap and this screen's size, so a
    // mismatch between where you tap and where buttons are is visible on-device.
    {
        char dbg[32];
        snprintf(dbg, sizeof dbg, "T:%d,%d  %dx%d", s_tapX, s_tapY, w, h);
        t.setTextDatum(BL_DATUM);
        t.setTextSize(1);
        t.setTextColor(Theme::GREEN, Theme::BG);
        t.drawString(dbg, 4, h - 2);
    }
    t.setTextDatum(TL_DATUM); // leave the datum as other screens expect it
}

static int cycleCand(int cur, int dir) {
    int idx = 0;
    for (int i = 0; i < CAND_N; i++)
        if (CAND[i] == cur) {
            idx = i;
            break;
        }
    idx = (idx + dir + CAND_N) % CAND_N;
    return CAND[idx];
}

bool handleTouch(int x, int y, int w, int h, uint32_t) {
    switch (s_screen) {
    case Screen::MENU: {
        R spec, sniff, pins, back;
        menuRects(w, h, spec, sniff, pins, back);
        if (in(spec, x, y)) {
            RfHat::begin(); // restore RX config (sniffer may have changed it)
            s_scanPos = 0;
            s_screen = Screen::SPECTRUM;
        } else if (in(sniff, x, y)) {
            snifferReset();
            RfHat::beginSniff(s_sniffCh); // no-op-safe if not present
            s_screen = Screen::SNIFFER;
        } else if (in(pins, x, y)) {
            s_screen = Screen::PINS;
        } else if (in(back, x, y)) {
            return true; // leave RF section
        }
        return false;
    }
    case Screen::SPECTRUM: {
        R back;
        spectrumBackRect(w, h, back);
        if (in(back, x, y)) s_screen = Screen::MENU;
        return false;
    }
    case Screen::SNIFFER: {
        R back;
        spectrumBackRect(w, h, back);
        if (in(back, x, y)) {
            RfHat::stopRadio(); // power down, release bus
            s_screen = Screen::MENU;
        }
        return false;
    }
    case Screen::PINS: {
        R ceL, ceR, csL, csR, detect, back;
        pinsRects(w, h, ceL, ceR, csL, csR, detect, back);
        if (in(ceL, x, y)) {
            s_ce = cycleCand(s_ce, -1);
            savePins();
        } else if (in(ceR, x, y)) {
            s_ce = cycleCand(s_ce, +1);
            savePins();
        } else if (in(csL, x, y)) {
            s_csn = cycleCand(s_csn, -1);
            savePins();
        } else if (in(csR, x, y)) {
            s_csn = cycleCand(s_csn, +1);
            savePins();
        } else if (in(detect, x, y)) {
            detectSweep();
        } else if (in(back, x, y)) {
            s_screen = Screen::MENU;
        }
        return false;
    }
    }
    return false;
}

} // namespace DonutRf
#endif // DONUT_ATTACK
