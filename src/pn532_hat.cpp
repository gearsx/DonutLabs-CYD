// Donut Attack -- PN532 NFC reader using Bruce's own Adafruit_PN532 fork.
//
// The NM-RF-HAT's PN532 is known-good on this exact CYD + hat under Bruce, which
// drives it with its forked Adafruit_PN532 (+ BusIO) over I2C on sda=27/scl=22
// (DIP position 3). We use that same library here. One board-specific wrinkle
// Bruce doesn't hit: on this build GPIO27 is a LEDC backlight pad, so we detach
// LEDC from it (and 22) before handing the pins to I2C, or the bus hangs. If I2C
// finds nothing we fall back to the hat's SPI wiring (18/19/23 cs27).
#if defined(DONUT_ATTACK)
#include "pn532_hat.h"
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_PN532.h>

namespace Pn532 {

// I2C pins for the PN532 on this hat (Bruce i2c_bus = {sda27, scl22}).
static const int I2C_SDA = 27;
static const int I2C_SCL = 22;

static int s_sck = DEFAULT_SCK;
static int s_miso = DEFAULT_MISO;
static int s_mosi = DEFAULT_MOSI;
static int s_cs = DEFAULT_CS;
static bool s_present = false;
static bool s_spi = false; // which interface answered
static uint32_t s_fw = 0;
static char s_diag[64] = "";

static Adafruit_PN532 nfc = Adafruit_PN532(); // Bruce fork: no-arg ctor + setInterface

static void detachPads() {
    // GPIO27 (I2C SDA / SPI CS) is a LEDC backlight pad on this board; the I2C/SPI
    // peripheral can't own it while LEDC drives it. Detach before use.
    ledcDetachPin(I2C_SDA);
    ledcDetachPin(I2C_SCL);
    ledcDetachPin(s_cs);
}

static bool tryHandshake() {
    nfc.begin();
    delay(10);
    uint32_t v = nfc.getFirmwareVersion();
    if (!v) return false;
    s_fw = v;
    nfc.SAMConfig();
    return true;
}

// ---- public API -------------------------------------------------------------
void setPins(int sck, int miso, int mosi, int cs) {
    s_sck = sck; s_miso = miso; s_mosi = mosi; s_cs = cs;
}
int sckPin() { return s_sck; }
int misoPin() { return s_miso; }
int mosiPin() { return s_mosi; }
int csPin() { return s_cs; }
bool present() { return s_present; }
uint32_t firmware() { return s_fw; }
const char *diag() { return s_diag; }

static void i2cScan(TwoWire &bus, const char *name, int sda, int scl) {
    bus.begin(sda, scl, 100000);
    bus.setTimeOut(50);
    int hits = 0;
    Serial.printf("[pn532] I2C scan %s on %d/%d:", name, sda, scl);
    for (uint8_t a = 0x08; a <= 0x77; a++) {
        bus.beginTransmission(a);
        if (bus.endTransmission() == 0) { Serial.printf(" 0x%02X", a); hits++; }
    }
    Serial.printf("  (%d device%s)\n", hits, hits == 1 ? "" : "s");
}

bool begin() {
    detachPads();
    s_present = false;
    s_fw = 0;
    // Diagnostic: does anything (esp. PN532 @0x24) ACK on either I2C controller?
    i2cScan(Wire, "Wire0", I2C_SDA, I2C_SCL);
    i2cScan(Wire1, "Wire1", I2C_SDA, I2C_SCL);
    Wire.end(); Wire1.end();
    detachPads();
    Serial.printf("\n[pn532] DETECT: trying I2C %d/%d ...\n", I2C_SDA, I2C_SCL);
    // Primary: I2C on 27/22, exactly as Bruce selects "PN532 (I2C)".
    nfc.setInterface((uint8_t)I2C_SDA, (uint8_t)I2C_SCL);
    if (tryHandshake()) {
        s_present = true; s_spi = false;
        Serial.printf("[pn532] I2C OK fw=0x%08X\n", s_fw);
    } else {
        // Fallback: SPI on the shared radio bus (18/19/23 cs27).
        Serial.printf("[pn532] I2C none; trying SPI %d/%d/%d cs%d ...\n", s_sck, s_miso, s_mosi, s_cs);
        nfc.setInterface((uint8_t)s_sck, (uint8_t)s_miso, (uint8_t)s_mosi, (uint8_t)s_cs);
        if (tryHandshake()) {
            s_present = true; s_spi = true;
            Serial.printf("[pn532] SPI OK fw=0x%08X\n", s_fw);
        }
    }
    Serial.printf("[pn532] present=%d fw=0x%08X iface=%s\n", (int)s_present, s_fw, s_spi ? "SPI" : "I2C");
    return s_present;
}

const char *probeAll() {
    if (begin()) {
        snprintf(s_diag, sizeof s_diag, "PN532 OK fw %u.%u (%s)",
                 (unsigned)((s_fw >> 16) & 0xFF), (unsigned)((s_fw >> 8) & 0xFF), s_spi ? "SPI" : "I2C");
    } else {
        snprintf(s_diag, sizeof s_diag, "No PN532 on I2C 27/22 or SPI - DIP pos 3?");
    }
    return s_diag;
}

bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs) {
    if (!s_present) return false;
    detachPads();
    uint8_t u[7] = {0};
    uint8_t ulen = 0;
    bool ok = nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, u, &ulen, (uint16_t)timeoutMs);
    if (!ok || ulen == 0) return false;
    if (ulen > 7) ulen = 7;
    for (int i = 0; i < ulen; i++) uid[i] = u[i];
    if (uidLen) *uidLen = ulen;
    if (sak) *sak = 0;   // readPassiveTargetID does not surface SAK/ATQA
    if (atqa) *atqa = 0;
    return true;
}

void stop() {
    // Release the shared pins so the other radios / backlight can use them again.
    Wire.end();
    pinMode(I2C_SDA, INPUT);
    pinMode(I2C_SCL, INPUT);
    pinMode(s_sck, INPUT);
    pinMode(s_miso, INPUT);
    pinMode(s_mosi, INPUT);
    pinMode(s_cs, INPUT);
}

} // namespace Pn532
#endif // DONUT_ATTACK
