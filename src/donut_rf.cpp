// Donut Attack -- RF HAT screens (nRF24 2.4 GHz).
#if defined(DONUT_ATTACK)
#include "donut_rf.h"
#include "rf_hat.h"
#include "donut_mj.h"
#include "cc1101_hat.h"
#include "pn532_hat.h"
#include "ir_hat.h"
#include "theme.h"
#include "donut_ui.h"
#include <Arduino.h>
#include <Preferences.h>
#include <TFT_eSPI.h>

namespace DonutRf {

enum class Screen : uint8_t {
    HUB,
    // nRF24 (2.4 GHz)
    MENU,
    SPECTRUM,
    SNIFFER,
    SCAN,
    INJECT,
    PINS,
    // CC1101 (sub-GHz)
    C_MENU,
    C_SCAN,
    C_OOK,
    // PN532 (NFC)
    P_MENU,
    P_READ,
    // IR
    I_MENU,
    I_CAPTURE,
};
static Screen s_screen = Screen::HUB;

// MouseJack UI state.
static int s_injTarget = -1;      // index into DonutMj targets for INJECT screen
static bool s_injArmed = false;   // authorization gate passed for this entry
static const char *s_injMsg = ""; // last action result line
static int s_scanCh = 2;          // channel the scan is currently listening on

// ---- CC1101 sub-GHz state ----
static const int CBANDS = 4;
static const float CBAND_LO[CBANDS] = {300.0f, 420.0f, 860.0f, 902.0f};
static const float CBAND_HI[CBANDS] = {348.0f, 450.0f, 879.0f, 928.0f};
static const char *CBAND_NAME[CBANDS] = {"315", "433", "868", "915"};
static int s_cBand = 1; // default 433 MHz
static const int CSPEC_N = 64;
static uint8_t s_cSpec[CSPEC_N]; // 0..100 signal bars
static int s_cPos = 0;
static const char *s_cMsg = "";

// Shared raw edge buffer for CC1101 OOK + IR capture/replay (one at a time).
static const int RAW_MAX = 300;
static uint16_t s_raw[RAW_MAX];
static int s_rawCount = 0;
static float s_rawMhz = 433.92f;

// ---- PN532 NFC state ----
static uint8_t s_uid[7];
static uint8_t s_uidLen = 0;
static uint8_t s_sak = 0;
static uint16_t s_atqa = 0;
static const char *s_pMsg = "Hold a tag to the antenna";

// ---- IR state ----
static const char *s_iMsg = "";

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

static void menuRects(int w, int, R &spec, R &sniff, R &mj, R &pins, R &back) {
    // Two columns so five tools fit in the 320x240 landscape screen.
    const int m = 10, gap = 10, bh = 40;
    int colW = (w - 2 * m - gap) / 2;
    int x0 = m, x1 = m + colW + gap;
    int y0 = 66, y1 = y0 + bh + gap, y2 = y1 + bh + gap;
    spec = {x0, y0, colW, bh};
    sniff = {x1, y0, colW, bh};
    mj = {x0, y1, colW, bh};
    pins = {x1, y1, colW, bh};
    back = {m, y2, w - 2 * m, bh};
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
    R spec, sniff, mj, pins, back;
    menuRects(w, h, spec, sniff, mj, pins, back);
    button(t, spec, "SPECTRUM", Theme::CYAN, false);
    button(t, sniff, "SNIFFER", Theme::AMBER, false);
    button(t, mj, "MOUSEJACK", Theme::GREEN, false);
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

// ---- MouseJack SCAN -----------------------------------------------------
static void scanTargetRect(int i, int w, R &r) { r = {8, 60 + i * 23, w - 16, 21}; }

static void drawScan(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::GREEN, Theme::BG);
    t.drawString("MOUSEJACK  SCAN", 8, 6);
    statusLine(t, w, 24);
    if (!RfHat::present()) {
        t.setTextDatum(MC_DATUM);
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString("No nRF24. DETECT it in nRF24 PINS first.", w / 2, h / 2);
    } else {
        char b[52];
        t.setTextColor(Theme::WHITE, Theme::BG);
        snprintf(b, sizeof b, "CH %d   found %d   (tap to inject)", s_scanCh, DonutMj::targetCount());
        t.drawString(b, 8, 44);
        int n = DonutMj::targetCount();
        for (int i = 0; i < n && i < 7; i++) {
            R r;
            scanTargetRect(i, w, r);
            const DonutMj::Target &tg = DonutMj::target(i);
            t.fillRoundRect(r.x, r.y, r.w, r.h, 4, Theme::blend(Theme::BG, Theme::GREEN, 34));
            char line[52];
            snprintf(
                line, sizeof line, "[%s] %02X:%02X:%02X:%02X:%02X ch%d", DonutMj::typeLabel(tg.type),
                tg.addr[0], tg.addr[1], tg.addr[2], tg.addr[3], tg.addr[4], tg.channel
            );
            t.setTextDatum(ML_DATUM);
            t.setTextColor(Theme::WHITE, Theme::BG);
            t.drawString(line, r.x + 6, r.y + r.h / 2);
            t.setTextDatum(TL_DATUM);
        }
        if (n == 0) {
            t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 120), Theme::BG);
            t.drawString("scanning for vulnerable keyboards", 8, 66);
            t.drawString("& mice (Logitech / Microsoft)...", 8, 80);
        }
    }
    R back;
    spectrumBackRect(w, h, back);
    button(t, back, "BACK", Theme::PINK, false);
}

// ---- MouseJack INJECT (authorization-gated) -----------------------------
static void injectRects(int w, int h, R &arm, R &b1, R &b2, R &back) {
    arm = {10, 118, w - 20, 40}; // shown before arming (below the warning)
    b1 = {10, 92, w - 20, 38};   // shown after arming
    b2 = {10, 136, w - 20, 38};
    back = {10, h - 42, w - 20, 34};
}

static void drawInject(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::GREEN, Theme::BG);
    t.drawString("MOUSEJACK  INJECT", 8, 6);
    const DonutMj::Target &tg = DonutMj::target(s_injTarget);
    char b[52];
    snprintf(
        b, sizeof b, "[%s] %02X:%02X:%02X:%02X:%02X ch%d", DonutMj::typeLabel(tg.type), tg.addr[0],
        tg.addr[1], tg.addr[2], tg.addr[3], tg.addr[4], tg.channel
    );
    t.setTextColor(Theme::WHITE, Theme::BG);
    t.drawString(b, 8, 26);

    R arm, b1, b2, back;
    injectRects(w, h, arm, b1, b2, back);
    if (!s_injArmed) {
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString("Authorized testing only.", 10, 48);
        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 170), Theme::BG);
        t.drawString("Inject HID keystrokes only into", 10, 62);
        t.drawString("hardware you own or are cleared", 10, 74);
        t.drawString("to test.", 10, 86);
        button(t, arm, "I OWN THIS - ARM INJECT", Theme::AMBER, false);
    } else {
        button(t, b1, "BLINK CAPSLOCK x5  (safe proof)", Theme::CYAN, false);
        button(t, b2, "TYPE: \"donut attack\"", Theme::PURPLE, false);
        t.setTextColor(Theme::GREEN, Theme::BG);
        t.drawString(s_injMsg, 10, 182);
    }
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

// ---- generic helpers for the extra radios -------------------------------
// Single-column button i (0-based) for the simple radio menus.
static R vbtn(int i, int w) { return {12, 64 + i * 44, w - 24, 36}; }

static void radioHeader(TFT_eSPI &t, int w, const char *title, const char *dip) {
    t.fillRect(0, 0, w, t.height(), Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::CYAN, Theme::BG);
    t.drawString(title, 8, 6);
    t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
    t.drawString(dip, 8, 22);
}

// ---- HUB (radio picker) -------------------------------------------------
static void hubRects(int w, int, R &a, R &b, R &c, R &d, R &back) {
    const int m = 10, gap = 10, bh = 44;
    int colW = (w - 2 * m - gap) / 2;
    int x0 = m, x1 = m + colW + gap;
    int y0 = 70, y1 = y0 + bh + gap, y2 = y1 + bh + gap;
    a = {x0, y0, colW, bh};
    b = {x1, y0, colW, bh};
    c = {x0, y1, colW, bh};
    d = {x1, y1, colW, bh};
    back = {m, y2, w - 2 * m, 34};
}
static void drawHub(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    header(t, w, "NM-RF-HAT  //  DONUT ATTACK");
    t.setTextDatum(TC_DATUM);
    t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 160), Theme::BG);
    t.drawString("set the hat DIP to the radio you pick", w / 2, 52);
    R a, b, c, d, back;
    hubRects(w, h, a, b, c, d, back);
    button(t, a, "nRF24  2.4GHz", Theme::CYAN, false);
    button(t, b, "CC1101 Sub-GHz", Theme::AMBER, false);
    button(t, c, "NFC  PN532", Theme::GREEN, false);
    button(t, d, "IR", Theme::PURPLE, false);
    button(t, back, "BACK", Theme::PINK, false);
    t.setTextDatum(TL_DATUM);
}

// ---- CC1101 -------------------------------------------------------------
static void ccStatus(TFT_eSPI &t, int w, int y) {
    t.setTextDatum(TC_DATUM);
    t.setTextSize(1);
    char b[44];
    if (Cc1101::present()) {
        snprintf(b, sizeof b, "CC1101 DETECTED  ver 0x%02X", Cc1101::version());
        t.setTextColor(Theme::GREEN, Theme::BG);
    } else {
        snprintf(b, sizeof b, "CC1101 NOT FOUND  (DIP = CC1101?)");
        t.setTextColor(Theme::AMBER, Theme::BG);
    }
    t.drawString(b, w / 2, y);
    t.setTextDatum(TL_DATUM);
}
static void drawCMenu(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "CC1101  SUB-GHZ", "Hat DIP -> CC1101 position");
    ccStatus(t, w, 44);
    button(t, vbtn(0, w), "DETECT", Theme::GREEN, false);
    button(t, vbtn(1, w), "SUB-GHZ SCAN (RSSI)", Theme::CYAN, false);
    button(t, vbtn(2, w), "OOK CAPTURE / REPLAY", Theme::AMBER, false);
    button(t, vbtn(3, w), "BACK", Theme::PINK, false);
}
static void drawCScan(TFT_eSPI &t, int w, int h) {
    t.fillRect(0, 0, w, h, Theme::BG);
    t.setTextDatum(TL_DATUM);
    t.setTextSize(1);
    t.setTextColor(Theme::AMBER, Theme::BG);
    t.drawString("CC1101  SUB-GHZ SCAN", 8, 6);
    // band selector (top-right)
    R band = {w - 92, 2, 86, 22};
    char bb[20];
    snprintf(bb, sizeof bb, "BAND %s >", CBAND_NAME[s_cBand]);
    button(t, band, bb, Theme::CYAN, false);
    ccStatus(t, w, 26);

    const int gx = 8, gy = 46, gw = w - 16, gh = h - 46 - 40;
    t.drawRect(gx, gy, gw, gh, Theme::blend(Theme::BG, Theme::AMBER, 60));
    if (Cc1101::present()) {
        for (int i = 0; i < CSPEC_N; i++) {
            int x = gx + 1 + i * (gw - 2) / CSPEC_N;
            int bw = (gw - 2) / CSPEC_N;
            if (bw < 1) bw = 1;
            int v = s_cSpec[i];
            int bh2 = v * (gh - 2) / 100;
            uint16_t col = Theme::blend(Theme::AMBER, Theme::PINK, (uint16_t)(v * 256 / 100));
            if (bh2 > 0) t.fillRect(x, gy + gh - 1 - bh2, bw, bh2, col);
        }
    } else {
        t.setTextDatum(MC_DATUM);
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString("DETECT the CC1101 first (CC1101 menu).", w / 2, gy + gh / 2);
        t.setTextDatum(TL_DATUM);
    }
    char lo[12], hi[12];
    snprintf(lo, sizeof lo, "%d", (int)CBAND_LO[s_cBand]);
    snprintf(hi, sizeof hi, "%d MHz", (int)CBAND_HI[s_cBand]);
    t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 150), Theme::BG);
    t.drawString(lo, gx, gy + gh + 3);
    t.setTextDatum(TR_DATUM);
    t.drawString(hi, gx + gw, gy + gh + 3);
    t.setTextDatum(TL_DATUM);
    R back;
    spectrumBackRect(w, h, back);
    button(t, back, "BACK", Theme::PINK, false);
}
static void drawCOok(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "CC1101  OOK CAPTURE / REPLAY", "the user's own remotes only");
    ccStatus(t, w, 44);
    t.setTextColor(Theme::WHITE, Theme::BG);
    char b[44];
    snprintf(b, sizeof b, "captured edges: %d   @ %.2f MHz", s_rawCount, s_rawMhz);
    t.drawString(b, 10, 62);
    t.setTextColor(Theme::GREEN, Theme::BG);
    t.drawString(s_cMsg, 10, 78);
    button(t, vbtn(1, w), "CAPTURE (listen ~3s)", Theme::AMBER, false);
    R rep = vbtn(2, w);
    button(t, rep, "REPLAY", s_rawCount > 0 ? Theme::GREEN : Theme::blend(Theme::BG, Theme::WHITE, 60),
           false);
    button(t, vbtn(3, w), "BACK", Theme::PINK, false);
}

// ---- PN532 --------------------------------------------------------------
static void pnStatus(TFT_eSPI &t, int w, int y) {
    t.setTextDatum(TC_DATUM);
    char b[44];
    if (Pn532::present()) {
        snprintf(b, sizeof b, "PN532 DETECTED  fw 0x%08lX", (unsigned long)Pn532::firmware());
        t.setTextColor(Theme::GREEN, Theme::BG);
    } else {
        snprintf(b, sizeof b, "PN532 NOT FOUND  (DIP pos 3 / RFID?)");
        t.setTextColor(Theme::AMBER, Theme::BG);
    }
    t.drawString(b, w / 2, y);
    t.setTextDatum(TL_DATUM);
}
static void drawPMenu(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "PN532  NFC", "Hat DIP -> position 3 (RFID) - SPI 18/19/23 cs27");
    pnStatus(t, w, 44);
    if (!Pn532::present() && Pn532::diag()[0]) {
        t.setTextDatum(TC_DATUM);
        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 170), Theme::BG);
        t.drawString(Pn532::diag(), w / 2, 54);
        t.setTextDatum(TL_DATUM);
    }
    button(t, vbtn(0, w), "DETECT", Theme::GREEN, false);
    button(t, vbtn(1, w), "READ TAG", Theme::CYAN, false);
    button(t, vbtn(2, w), "BACK", Theme::PINK, false);
}
static void drawPRead(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "PN532  READ TAG", "13.56 MHz ISO14443A");
    pnStatus(t, w, 44);
    t.setTextColor(Theme::WHITE, Theme::BG);
    if (s_uidLen > 0) {
        char uid[40];
        int p = 0;
        for (int i = 0; i < s_uidLen && p < (int)sizeof(uid) - 3; i++)
            p += snprintf(uid + p, sizeof(uid) - p, "%02X ", s_uid[i]);
        t.setTextColor(Theme::CYAN, Theme::BG);
        t.drawString("UID:", 10, 66);
        t.setTextColor(Theme::GREEN, Theme::BG);
        t.drawString(uid, 44, 66);
        char meta[44];
        snprintf(meta, sizeof meta, "SAK 0x%02X  ATQA 0x%04X  (%d bytes)", s_sak, s_atqa, s_uidLen);
        t.setTextColor(Theme::blend(Theme::BG, Theme::WHITE, 170), Theme::BG);
        t.drawString(meta, 10, 84);
    } else {
        t.setTextColor(Theme::AMBER, Theme::BG);
        t.drawString(s_pMsg, 10, 70);
    }
    button(t, vbtn(2, w), "SCAN AGAIN", Theme::CYAN, false);
    button(t, vbtn(3, w), "BACK", Theme::PINK, false);
}

// ---- IR -----------------------------------------------------------------
static void drawIMenu(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "INFRARED", "Hat DIP -> IR  (TX22 / RX27)");
    t.setTextColor(Theme::GREEN, Theme::BG);
    t.drawString(s_iMsg, 10, 44);
    button(t, vbtn(0, w), "CAPTURE / REPLAY", Theme::CYAN, false);
    button(t, vbtn(1, w), "TV-B-GONE (power sweep)", Theme::AMBER, false);
    button(t, vbtn(2, w), "BACK", Theme::PINK, false);
}
static void drawICapture(TFT_eSPI &t, int w, int h) {
    radioHeader(t, w, "IR  CAPTURE / REPLAY", "point a remote at the RX, press CAPTURE");
    t.setTextColor(Theme::WHITE, Theme::BG);
    char b[40];
    snprintf(b, sizeof b, "captured edges: %d", s_rawCount);
    t.drawString(b, 10, 46);
    t.setTextColor(Theme::GREEN, Theme::BG);
    t.drawString(s_iMsg, 10, 62);
    button(t, vbtn(1, w), "CAPTURE (listen ~5s)", Theme::AMBER, false);
    button(t, vbtn(2, w), "REPLAY",
           s_rawCount > 0 ? Theme::GREEN : Theme::blend(Theme::BG, Theme::WHITE, 60), false);
    button(t, vbtn(3, w), "BACK", Theme::PINK, false);
}

static float ookFreqForBand() {
    static const float F[CBANDS] = {315.0f, 433.92f, 868.35f, 915.0f};
    return F[s_cBand];
}

// ---- public -------------------------------------------------------------
void init(TFT_eSPI &t) {
    loadPins();
    for (int i = 0; i < 126; i++) s_spec[i] = 0;
    s_scanPos = 0;
    s_screen = Screen::HUB; // top-level radio picker
    drawHub(t, t.width(), t.height());
}

void tick(TFT_eSPI &t, uint32_t) {
    const int w = t.width(), h = t.height();
    switch (s_screen) {
    case Screen::HUB:
        drawHub(t, w, h);
        break;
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
    case Screen::SCAN:
        if (RfHat::present()) s_scanCh = DonutMj::scanStep(5); // 5 channels/frame
        drawScan(t, w, h);
        break;
    case Screen::INJECT:
        drawInject(t, w, h);
        break;
    case Screen::PINS:
        drawPins(t, w, h);
        break;
    case Screen::C_MENU:
        drawCMenu(t, w, h);
        break;
    case Screen::C_SCAN:
        if (Cc1101::present()) {
            float lo = CBAND_LO[s_cBand], hi = CBAND_HI[s_cBand];
            for (int i = 0; i < 6; i++) { // 6 points/frame
                float f = lo + (hi - lo) * s_cPos / (CSPEC_N - 1);
                int dbm = Cc1101::readRssiAt(f);
                int v = (dbm + 110) * 100 / 90;
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                s_cSpec[s_cPos] = (uint8_t)v;
                s_cPos = (s_cPos + 1) % CSPEC_N;
            }
        }
        drawCScan(t, w, h);
        break;
    case Screen::C_OOK:
        drawCOok(t, w, h);
        break;
    case Screen::P_MENU:
        drawPMenu(t, w, h);
        break;
    case Screen::P_READ:
        drawPRead(t, w, h);
        break;
    case Screen::I_MENU:
        drawIMenu(t, w, h);
        break;
    case Screen::I_CAPTURE:
        drawICapture(t, w, h);
        break;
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
    case Screen::HUB: {
        R a, b, c, d, back;
        hubRects(w, h, a, b, c, d, back);
        if (in(a, x, y)) {
            RfHat::begin(); // probe nRF24 (uses saved CE/CSN)
            s_screen = Screen::MENU;
        } else if (in(b, x, y)) {
            Cc1101::setPins(Cc1101::DEFAULT_CS, Cc1101::DEFAULT_GDO0);
            Cc1101::begin();
            s_screen = Screen::C_MENU;
        } else if (in(c, x, y)) {
            Pn532::setPins(Pn532::DEFAULT_SCK, Pn532::DEFAULT_MISO, Pn532::DEFAULT_MOSI, Pn532::DEFAULT_CS);
            // Do NOT probe on entry -- the user taps DETECT to probe (which
            // releases the shared SPI bus afterwards).
            s_screen = Screen::P_MENU;
        } else if (in(d, x, y)) {
            IrHat::setPins(IrHat::DEFAULT_TX, IrHat::DEFAULT_RX);
            s_iMsg = "";
            s_screen = Screen::I_MENU;
        } else if (in(back, x, y)) {
            return true; // leave RF section entirely
        }
        return false;
    }
    case Screen::MENU: {
        R spec, sniff, mj, pins, back;
        menuRects(w, h, spec, sniff, mj, pins, back);
        if (in(spec, x, y)) {
            RfHat::begin(); // restore RX config (sniffer may have changed it)
            s_scanPos = 0;
            s_screen = Screen::SPECTRUM;
        } else if (in(sniff, x, y)) {
            snifferReset();
            RfHat::beginSniff(s_sniffCh); // no-op-safe if not present
            s_screen = Screen::SNIFFER;
        } else if (in(mj, x, y)) {
            s_scanCh = 2;
            DonutMj::scanBegin(); // no-op-safe if not present
            s_screen = Screen::SCAN;
        } else if (in(pins, x, y)) {
            s_screen = Screen::PINS;
        } else if (in(back, x, y)) {
            s_screen = Screen::HUB; // back to radio picker
        }
        return false;
    }
    case Screen::SCAN: {
        R back;
        spectrumBackRect(w, h, back);
        if (in(back, x, y)) {
            DonutMj::scanEnd();
            s_screen = Screen::MENU;
            return false;
        }
        // Tap a target row to open the inject screen for it.
        int n = DonutMj::targetCount();
        for (int i = 0; i < n && i < 7; i++) {
            R r;
            scanTargetRect(i, w, r);
            if (in(r, x, y)) {
                DonutMj::scanEnd(); // stop RX before we switch to TX
                s_injTarget = i;
                s_injArmed = false;
                s_injMsg = "";
                s_screen = Screen::INJECT;
                break;
            }
        }
        return false;
    }
    case Screen::INJECT: {
        R arm, b1, b2, back;
        injectRects(w, h, arm, b1, b2, back);
        if (in(back, x, y)) {
            // back to scanning
            s_scanCh = 2;
            DonutMj::scanBegin();
            s_screen = Screen::SCAN;
            return false;
        }
        if (s_injTarget < 0 || s_injTarget >= DonutMj::targetCount()) return false;
        const DonutMj::Target &tg = DonutMj::target(s_injTarget);
        if (!s_injArmed) {
            if (in(arm, x, y)) s_injArmed = true; // authorization confirmed
        } else {
            if (in(b1, x, y)) {
                DonutMj::blinkCapslock(tg, 5);
                s_injMsg = "Sent CAPSLOCK x5";
            } else if (in(b2, x, y)) {
                DonutMj::injectText(tg, "donut attack");
                s_injMsg = "Typed: donut attack";
            }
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
    // ---- CC1101 ----
    case Screen::C_MENU: {
        if (in(vbtn(0, w), x, y)) {
            Cc1101::begin(); // DETECT
        } else if (in(vbtn(1, w), x, y)) {
            for (int i = 0; i < CSPEC_N; i++) s_cSpec[i] = 0;
            s_cPos = 0;
            s_screen = Screen::C_SCAN;
        } else if (in(vbtn(2, w), x, y)) {
            s_cMsg = "";
            s_screen = Screen::C_OOK;
        } else if (in(vbtn(3, w), x, y)) {
            Cc1101::idle();
            s_screen = Screen::HUB;
        }
        return false;
    }
    case Screen::C_SCAN: {
        R band = {w - 92, 2, 86, 22};
        R back;
        spectrumBackRect(w, h, back);
        if (in(band, x, y)) {
            s_cBand = (s_cBand + 1) % CBANDS;
            for (int i = 0; i < CSPEC_N; i++) s_cSpec[i] = 0;
            s_cPos = 0;
        } else if (in(back, x, y)) {
            Cc1101::idle();
            s_screen = Screen::C_MENU;
        }
        return false;
    }
    case Screen::C_OOK: {
        if (in(vbtn(1, w), x, y)) { // CAPTURE (blocks ~3s)
            s_rawMhz = ookFreqForBand();
            s_rawCount = Cc1101::captureOok(s_rawMhz, s_raw, RAW_MAX, 3000);
            static char m[32];
            snprintf(m, sizeof m, s_rawCount ? "Captured %d edges" : "Nothing captured", s_rawCount);
            s_cMsg = m;
        } else if (in(vbtn(2, w), x, y)) { // REPLAY
            if (s_rawCount > 0) {
                Cc1101::replayOok(s_rawMhz, s_raw, s_rawCount);
                s_cMsg = "Replayed";
            }
        } else if (in(vbtn(3, w), x, y)) {
            Cc1101::idle();
            s_screen = Screen::C_MENU;
        }
        return false;
    }
    // ---- PN532 ----
    case Screen::P_MENU: {
        if (in(vbtn(0, w), x, y)) {
            if (!Pn532::begin()) Pn532::probeAll(); // DETECT, then sweep if absent
        } else if (in(vbtn(1, w), x, y)) {
            s_uidLen = 0;
            s_pMsg = "Hold a tag to the antenna";
            s_screen = Screen::P_READ;
        } else if (in(vbtn(2, w), x, y)) {
            Pn532::stop();
            s_screen = Screen::HUB;
        }
        return false;
    }
    case Screen::P_READ: {
        if (in(vbtn(2, w), x, y)) { // SCAN AGAIN
            s_uidLen = 0;
            s_pMsg = "reading...";
            bool ok = Pn532::readTag(s_uid, &s_uidLen, &s_sak, &s_atqa, 800);
            if (!ok) {
                s_uidLen = 0;
                s_pMsg = "No tag. Hold one to the antenna.";
            }
        } else if (in(vbtn(3, w), x, y)) {
            s_screen = Screen::P_MENU;
        }
        return false;
    }
    // ---- IR ----
    case Screen::I_MENU: {
        if (in(vbtn(0, w), x, y)) {
            s_iMsg = "";
            s_screen = Screen::I_CAPTURE;
        } else if (in(vbtn(1, w), x, y)) {
            int n = IrHat::tvBGone();
            static char m[32];
            snprintf(m, sizeof m, "Sent %d TV power codes", n);
            s_iMsg = m;
        } else if (in(vbtn(2, w), x, y)) {
            s_screen = Screen::HUB;
        }
        return false;
    }
    case Screen::I_CAPTURE: {
        if (in(vbtn(1, w), x, y)) { // CAPTURE
            s_iMsg = "listening ~5s...";
            s_rawCount = IrHat::captureRaw(s_raw, RAW_MAX, 5000);
            static char m[32];
            snprintf(m, sizeof m, s_rawCount ? "Captured %d edges" : "Nothing captured", s_rawCount);
            s_iMsg = m;
        } else if (in(vbtn(2, w), x, y)) { // REPLAY
            if (s_rawCount > 0) {
                IrHat::sendRaw(s_raw, s_rawCount);
                s_iMsg = "Replayed";
            }
        } else if (in(vbtn(3, w), x, y)) {
            s_screen = Screen::I_MENU;
        }
        return false;
    }
    }
    return false;
}

} // namespace DonutRf
#endif // DONUT_ATTACK
