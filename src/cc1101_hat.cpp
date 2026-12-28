// Donut Attack -- CC1101 sub-GHz driver (see cc1101_hat.h).
#if defined(DONUT_ATTACK)
#include "cc1101_hat.h"
#include <Arduino.h>

namespace Cc1101 {

static int s_cs = DEFAULT_CS;
static int s_gdo0 = DEFAULT_GDO0;
static bool s_present = false;
static uint8_t s_version = 0;

// ---- bus (shared, bit-bang, released when idle) -------------------------
static inline void cs(bool hi) { digitalWrite(s_cs, hi ? HIGH : LOW); }

static uint8_t xfer(uint8_t out) {
    uint8_t in = 0;
    for (int i = 7; i >= 0; i--) {
        digitalWrite(MOSI_PIN, ((out >> i) & 1) ? HIGH : LOW);
        digitalWrite(SCK_PIN, HIGH);
        if (digitalRead(MISO_PIN)) in |= (1 << i);
        digitalWrite(SCK_PIN, LOW);
    }
    return in;
}
static void configBus() {
    pinMode(SCK_PIN, OUTPUT);
    digitalWrite(SCK_PIN, LOW);
    pinMode(MOSI_PIN, OUTPUT);
    pinMode(MISO_PIN, INPUT);
}
static void releaseBus() {
    pinMode(SCK_PIN, INPUT);
    pinMode(MOSI_PIN, INPUT);
}

// CC1101 header bits: bit7 read, bit6 burst.
static uint8_t strobe(uint8_t cmd) {
    cs(false);
    uint8_t s = xfer(cmd);
    cs(true);
    return s;
}
static void writeReg(uint8_t addr, uint8_t val) {
    cs(false);
    xfer(addr);
    xfer(val);
    cs(true);
}
static uint8_t readReg(uint8_t addr) { // config register
    cs(false);
    xfer(addr | 0x80);
    uint8_t v = xfer(0xFF);
    cs(true);
    return v;
}
static uint8_t readStatus(uint8_t addr) { // status register (burst bit)
    cs(false);
    xfer(addr | 0xC0);
    uint8_t v = xfer(0xFF);
    cs(true);
    return v;
}
static void writeBurst(uint8_t addr, const uint8_t *data, uint8_t n) {
    cs(false);
    xfer(addr | 0x40);
    for (uint8_t i = 0; i < n; i++) xfer(data[i]);
    cs(true);
}

// Status / strobe commands.
static const uint8_t SRES = 0x30, SRX = 0x34, STX = 0x35, SIDLE = 0x36;
static const uint8_t SFRX = 0x3A, SFTX = 0x3B;
static const uint8_t REG_VERSION = 0x31, REG_RSSI = 0x34;
static const uint8_t REG_FREQ2 = 0x0D, REG_FREQ1 = 0x0E, REG_FREQ0 = 0x0F;
static const uint8_t REG_IOCFG0 = 0x02, REG_PKTCTRL0 = 0x08, REG_MDMCFG2 = 0x12;
static const uint8_t PATABLE = 0x3E;

void setPins(int cs_, int gdo0) {
    s_cs = cs_;
    s_gdo0 = gdo0;
}
int csPin() { return s_cs; }
int gdo0Pin() { return s_gdo0; }
bool present() { return s_present; }
uint8_t version() { return s_version; }

static void reset() {
    cs(true);
    delayMicroseconds(5);
    cs(false);
    delayMicroseconds(10);
    cs(true);
    delayMicroseconds(45);
    cs(false);
    uint32_t t0 = millis();
    while (digitalRead(MISO_PIN)) // wait CHIP_RDYn low
        if (millis() - t0 > 6) break;
    xfer(SRES);
    t0 = millis();
    while (digitalRead(MISO_PIN))
        if (millis() - t0 > 6) break;
    cs(true);
}

// A base ASK/OOK config (ELECHOUSE/SmartRC style). Frequency set separately.
// {addr, val} pairs.
static const uint8_t BASE_CFG[][2] = {
    {0x00, 0x29}, // IOCFG2
    {0x02, 0x0D}, // IOCFG0: async serial data on GDO0
    {0x03, 0x47}, // FIFOTHR
    {0x08, 0x32}, // PKTCTRL0: async serial, infinite length
    {0x0B, 0x06}, // FSCTRL1
    {0x10, 0x87}, // MDMCFG4: RX BW / data rate exp
    {0x11, 0x83}, // MDMCFG3: data rate mantissa
    {0x12, 0x30}, // MDMCFG2: ASK/OOK, no sync
    {0x13, 0x22}, // MDMCFG1
    {0x14, 0xF8}, // MDMCFG0
    {0x15, 0x15}, // DEVIATN
    {0x18, 0x18}, // MCSM0: auto-cal on IDLE->RX/TX
    {0x19, 0x16}, // FOCCFG
    {0x1B, 0x07}, // AGCCTRL2 (OOK)
    {0x1C, 0x00}, // AGCCTRL1
    {0x1D, 0x91}, // AGCCTRL0
    {0x21, 0x56}, // FREND1
    {0x22, 0x11}, // FREND0: use PATABLE[1] for '1'
    {0x23, 0xE9}, // FSCAL3
    {0x24, 0x2A}, // FSCAL2
    {0x25, 0x00}, // FSCAL1
    {0x26, 0x1F}, // FSCAL0
    {0x2C, 0x81}, // TEST2
    {0x2D, 0x35}, // TEST1
    {0x2E, 0x09}, // TEST0
};

static void loadBaseConfig() {
    for (unsigned i = 0; i < sizeof(BASE_CFG) / sizeof(BASE_CFG[0]); i++)
        writeReg(BASE_CFG[i][0], BASE_CFG[i][1]);
    uint8_t pa[2] = {0x00, 0xC0}; // OOK: index0 off, index1 max power
    writeBurst(PATABLE, pa, 2);
}

static void setFreqRegs(float mhz) {
    // FREQ = mhz * 2^16 / 26 (26 MHz crystal)
    uint32_t f = (uint32_t)((mhz * 65536.0f) / 26.0f);
    writeReg(REG_FREQ2, (f >> 16) & 0xFF);
    writeReg(REG_FREQ1, (f >> 8) & 0xFF);
    writeReg(REG_FREQ0, f & 0xFF);
}

bool begin() {
    configBus();
    pinMode(s_cs, OUTPUT);
    cs(true);
    reset();
    loadBaseConfig();
    s_version = readStatus(REG_VERSION);
    // Real CC1101 parts report 0x14; clones report 0x04/0x07/0x17. Reject the
    // open-bus values (0x00 / 0xFF) that a missing or mis-wired chip returns.
    s_present = (s_version != 0x00 && s_version != 0xFF);
    strobe(SIDLE);
    releaseBus();
    return s_present;
}

int readRssiAt(float mhz) {
    if (!s_present) return -200;
    configBus();
    strobe(SIDLE);
    setFreqRegs(mhz);
    strobe(SRX); // auto-cals, enters RX
    delayMicroseconds(900);
    uint8_t raw = readStatus(REG_RSSI);
    strobe(SIDLE);
    releaseBus();
    int dbm = ((raw >= 128) ? ((int)raw - 256) : (int)raw) / 2 - 74;
    return dbm;
}

void idle() {
    configBus();
    strobe(SIDLE);
    releaseBus();
}

// ---- OOK capture / replay ----------------------------------------------
int captureOok(float mhz, uint16_t *durs, int maxDurs, uint32_t timeoutMs) {
    if (!s_present || !durs || maxDurs <= 0) return 0;
    configBus();
    strobe(SIDLE);
    writeReg(REG_IOCFG0, 0x0D);   // async serial data output on GDO0
    writeReg(REG_PKTCTRL0, 0x32); // async serial mode
    writeReg(REG_MDMCFG2, 0x30);  // ASK/OOK
    setFreqRegs(mhz);
    strobe(SFRX);
    strobe(SRX);
    releaseBus(); // sampling GDO0 (a plain GPIO) needs no SPI clocking

    pinMode(s_gdo0, INPUT);
    uint32_t deadline = millis() + timeoutMs;
    // Wait for first edge (activity) or timeout.
    int last = digitalRead(s_gdo0);
    while (digitalRead(s_gdo0) == last) {
        if (millis() >= deadline) {
            idle();
            return 0;
        }
    }
    int n = 0;
    uint32_t tPrev = micros();
    last = digitalRead(s_gdo0);
    uint32_t idleStart = micros();
    while (n < maxDurs) {
        int cur = digitalRead(s_gdo0);
        if (cur != last) {
            uint32_t now = micros();
            uint32_t d = now - tPrev;
            if (d > 65535) d = 65535;
            durs[n++] = (uint16_t)d;
            tPrev = now;
            last = cur;
            idleStart = now;
        } else if (micros() - idleStart > 15000) {
            break; // 15ms of silence ends the frame
        }
        if (millis() >= deadline) break;
    }
    idle();
    return n;
}

void replayOok(float mhz, const uint16_t *durs, int count) {
    if (!s_present || !durs || count <= 0) return;
    configBus();
    strobe(SIDLE);
    writeReg(REG_IOCFG0, 0x2D);   // GDO0 = HW0 (we drive the pin as async TX data)
    writeReg(REG_PKTCTRL0, 0x32); // async serial mode
    writeReg(REG_MDMCFG2, 0x30);  // ASK/OOK
    setFreqRegs(mhz);
    releaseBus();

    pinMode(s_gdo0, OUTPUT);
    digitalWrite(s_gdo0, LOW);
    configBus();
    strobe(STX); // enter TX; modulator takes data from GDO0
    releaseBus();

    // durs[] alternate mark/space starting with a mark (carrier on).
    bool level = true;
    for (int i = 0; i < count; i++) {
        digitalWrite(s_gdo0, level ? HIGH : LOW);
        delayMicroseconds(durs[i]);
        level = !level;
    }
    digitalWrite(s_gdo0, LOW);
    pinMode(s_gdo0, INPUT);
    idle();
}

} // namespace Cc1101
#endif // DONUT_ATTACK
