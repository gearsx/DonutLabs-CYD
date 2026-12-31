// Donut Attack -- PN532 NFC reader over bit-banged software SPI (see pn532_hat.h).
//
// The NM-RF-HAT wires the PN532 to the shared bit-bang SPI bus (sck=18, miso=19,
// mosi=23, cs=27), exactly like the nRF24 and CC1101, selected by DIP position 3.
// This mirrors Bruce's Adafruit_PN532 software-SPI setup: LSB-first, SPI mode 0,
// ~1 MHz, command bytes DATAWRITE=0x01 / STATREAD=0x02 / DATAREAD=0x03, status
// ready byte 0x01, wake by holding CS low ~2 ms. IO27 is a LEDC backlight pad, so
// we detach LEDC from it before use and release all lines to high-Z when idle,
// so the shared bus and the touchscreen stay free.
#if defined(DONUT_ATTACK)
#include "pn532_hat.h"
#include <Arduino.h>
#include <string.h>

namespace Pn532 {

static int s_sck = DEFAULT_SCK;
static int s_miso = DEFAULT_MISO;
static int s_mosi = DEFAULT_MOSI;
static int s_cs = DEFAULT_CS;
static bool s_busUp = false;
static bool s_present = false;
static uint32_t s_fw = 0;
static char s_diag[64] = "";

static const uint8_t HOSTTOPN532 = 0xD4;
static const uint8_t PN532TOHOST = 0xD5;
static const uint8_t SPI_DATAWRITE = 0x01;
static const uint8_t SPI_STATREAD = 0x02;
static const uint8_t SPI_DATAREAD = 0x03;
static const uint8_t SPI_READY = 0x01;

bool g_pnTrace = false;

// ---- bit-bang software SPI: LSB-first, mode 0 (CPOL=0 idle low, CPHA=0 sample
// on the rising edge). Data is set up while SCK is low, sampled as SCK rises. ---
static inline uint8_t spiXfer(uint8_t out) {
    // Mirrors the proven CC1101 bit-bang primitive on this same bus (no explicit
    // delays; the ESP32 GPIO overhead sets the ~250 kHz rate), but LSB-first for
    // the PN532. Mode 0: MOSI set while SCK low, MISO sampled just after SCK high.
    uint8_t in = 0;
    for (int i = 0; i < 8; i++) { // LSB first
        digitalWrite(s_mosi, ((out >> i) & 1) ? HIGH : LOW);
        digitalWrite(s_sck, HIGH);
        if (digitalRead(s_miso)) in |= (uint8_t)(1 << i);
        digitalWrite(s_sck, LOW);
    }
    return in;
}

static inline void csLow()  { digitalWrite(s_cs, LOW); delayMicroseconds(2); }
static inline void csHigh() { delayMicroseconds(2); digitalWrite(s_cs, HIGH); }

static void busBegin() {
    if (s_busUp) return;
    ledcDetachPin(s_cs); // IO27 is a LEDC backlight pad
    pinMode(s_sck, OUTPUT);
    pinMode(s_mosi, OUTPUT);
    pinMode(s_cs, OUTPUT);
    pinMode(s_miso, INPUT); // plain INPUT, like the working CC1101 driver
    digitalWrite(s_sck, LOW); // mode 0 idle
    digitalWrite(s_mosi, LOW);
    digitalWrite(s_cs, HIGH);
    delayMicroseconds(20);
    s_busUp = true;
}

static void busEnd() {
    // Release the shared bus to high-Z so other radios and the display are free.
    pinMode(s_sck, INPUT);
    pinMode(s_mosi, INPUT);
    pinMode(s_miso, INPUT);
    pinMode(s_cs, INPUT);
    s_busUp = false;
}

// ---- PN532 SPI framing (Adafruit-compatible) --------------------------------
static const uint8_t ACK[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};

static void wakeup() {
    // SPI wake: hold CS low ~2 ms so the chip leaves LowVbat. Do NOT raise CS --
    // Adafruit keeps it asserted straight into the first command (SAMConfig); a
    // raise here re-sleeps the chip. The following writeCommand's csLow is then a
    // no-op and its csHigh ends the combined wake+command transaction.
    digitalWrite(s_cs, LOW);
    delay(2);
}

static bool isReady() {
    csLow();
    spiXfer(SPI_STATREAD);
    uint8_t r = spiXfer(0x00);
    csHigh();
    return r == SPI_READY;
}

static bool waitReady(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (!isReady()) {
        if (millis() - t0 > timeoutMs) return false;
        delay(1);
    }
    return true;
}

static void readData(uint8_t *buf, uint8_t n) {
    csLow();
    spiXfer(SPI_DATAREAD);
    for (uint8_t i = 0; i < n; i++) buf[i] = spiXfer(0x00);
    csHigh();
}

static bool readAck() {
    uint8_t b[6];
    readData(b, 6);
    if (g_pnTrace)
        Serial.printf("[pn532]   ack: %02X %02X %02X %02X %02X %02X\n", b[0], b[1], b[2], b[3], b[4], b[5]);
    return memcmp(b, ACK, 6) == 0;
}

// Send command frame: DATAWRITE then 00 00 FF LEN LCS TFI cmd data... DCS 00.
static void writeCommand(uint8_t cmd, const uint8_t *data, uint8_t dlen) {
    uint8_t len = (uint8_t)(dlen + 2); // TFI + cmd + data
    csLow();
    spiXfer(SPI_DATAWRITE);
    spiXfer(0x00); // preamble
    spiXfer(0x00); // start 1
    spiXfer(0xFF); // start 2
    spiXfer(len);
    spiXfer((uint8_t)(~len + 1)); // LCS
    spiXfer(HOSTTOPN532);
    uint8_t sum = HOSTTOPN532 + cmd;
    spiXfer(cmd);
    for (uint8_t i = 0; i < dlen; i++) { spiXfer(data[i]); sum += data[i]; }
    spiXfer((uint8_t)(~sum + 1)); // DCS
    spiXfer(0x00);                // postamble
    csHigh();
}

static bool sendAndReceive(
    uint8_t cmd, const uint8_t *data, uint8_t dlen, uint8_t *resp, uint8_t maxResp, int *respLen,
    uint32_t timeoutMs
) {
    writeCommand(cmd, data, dlen);
    delay(1);
    if (!waitReady(timeoutMs)) { if (g_pnTrace) Serial.printf("[pn532]   cmd=%02X: no ack-ready\n", cmd); return false; }
    if (!readAck()) { if (g_pnTrace) Serial.printf("[pn532]   cmd=%02X: bad ack\n", cmd); return false; }
    if (!waitReady(timeoutMs)) { if (g_pnTrace) Serial.printf("[pn532]   cmd=%02X: no resp-ready\n", cmd); return false; }
    uint8_t tmp[40];
    uint8_t want = (uint8_t)(maxResp + 8);
    if (want > sizeof(tmp)) want = sizeof(tmp);
    readData(tmp, want);
    if (g_pnTrace) {
        Serial.printf("[pn532]   cmd=%02X resp:", cmd);
        for (int i = 0; i < 14; i++) Serial.printf(" %02X", tmp[i]);
        Serial.printf("\n");
    }
    // tmp: 00 00 FF LEN LCS TFI ... DATA ... DCS 00
    if (tmp[0] != 0x00 || tmp[1] != 0x00 || tmp[2] != 0xFF) return false;
    uint8_t len = tmp[3];
    if ((uint8_t)(tmp[3] + tmp[4]) != 0x00) return false; // LEN+LCS == 0
    if (len > maxResp) len = maxResp;
    for (uint8_t i = 0; i < len; i++) resp[i] = tmp[5 + i]; // from TFI
    if (respLen) *respLen = len;
    return true;
}

// ---- public API -------------------------------------------------------------
void setPins(int sck, int miso, int mosi, int cs) {
    if (sck != s_sck || miso != s_miso || mosi != s_mosi || cs != s_cs) {
        busEnd();
        s_sck = sck; s_miso = miso; s_mosi = mosi; s_cs = cs;
    }
}
int sckPin() { return s_sck; }
int misoPin() { return s_miso; }
int mosiPin() { return s_mosi; }
int csPin() { return s_cs; }
bool present() { return s_present; }
uint32_t firmware() { return s_fw; }
const char *diag() { return s_diag; }

bool begin() {
    g_pnTrace = true; // SPI verification build: trace over serial
    Serial.printf("\n[pn532] === DETECT (SPI %d/%d/%d cs%d) ===\n", s_sck, s_miso, s_mosi, s_cs);
    busBegin();
    s_present = false;
    uint8_t resp[24];
    int n = 0;
    // Raw probe: wake, send GetFirmwareVersion, dump what STATREAD/DATAREAD give.
    {
        wakeup();
        writeCommand(0x02, nullptr, 0);
        delay(2);
        uint8_t st = 0; { csLow(); spiXfer(SPI_STATREAD); st = spiXfer(0x00); csHigh(); }
        uint8_t raw[12]; { csLow(); spiXfer(SPI_DATAREAD); for (int i = 0; i < 12; i++) raw[i] = spiXfer(0x00); csHigh(); }
        Serial.printf("[pn532] raw status=0x%02X data:", st);
        for (int i = 0; i < 12; i++) Serial.printf(" %02X", raw[i]);
        Serial.printf("\n");
    }
    for (int attempt = 0; attempt < 3 && !s_present; attempt++) {
        wakeup(); // CS-low pulse, then SAMConfig keeps it in normal mode
        uint8_t sam[3] = {0x01, 0x14, 0x01}; // normal mode, no timeout, no IRQ
        sendAndReceive(0x14, sam, 3, resp, sizeof(resp), &n, 300);
        bool ok = sendAndReceive(0x02, nullptr, 0, resp, sizeof(resp), &n, 300);
        if (ok && n >= 6 && resp[0] == PN532TOHOST && resp[1] == 0x03) {
            s_fw = ((uint32_t)resp[2] << 24) | ((uint32_t)resp[3] << 16) |
                   ((uint32_t)resp[4] << 8) | resp[5];
            s_present = true;
        } else {
            delay(10);
        }
    }
    busEnd(); // release the shared bus so touch + other radios keep working
    Serial.printf("[pn532] === present=%d fw=0x%08X ===\n", (int)s_present, s_fw);
    g_pnTrace = false;
    return s_present;
}

const char *probeAll() {
    if (begin()) {
        snprintf(s_diag, sizeof s_diag, "PN532 OK fw %u.%u (SPI)",
                 (unsigned)((s_fw >> 16) & 0xFF), (unsigned)((s_fw >> 8) & 0xFF));
        return s_diag;
    }
    snprintf(s_diag, sizeof s_diag, "No PN532 on SPI 18/19/23 cs27 - DIP pos 3?");
    return s_diag;
}

bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs) {
    if (!s_present) return false;
    busBegin();
    uint8_t params[2] = {0x01, 0x00}; // InListPassiveTarget: 1 target, 106k ISO14443A
    uint8_t resp[32];
    int n = 0;
    bool ok = sendAndReceive(0x4A, params, 2, resp, sizeof(resp), &n, timeoutMs);
    busEnd();
    // Body: D5 4B NbTg Tg SENS_RES(2) SEL_RES NFCIDLen NFCID...
    if (!ok || n < 3 || resp[0] != PN532TOHOST || resp[1] != 0x4B) return false;
    if (resp[2] < 1 || n < 8) return false;
    if (atqa) *atqa = ((uint16_t)resp[4] << 8) | resp[5];
    if (sak) *sak = resp[6];
    uint8_t idLen = resp[7];
    if (idLen > 7) idLen = 7;
    if (n < 8 + idLen) return false;
    for (int i = 0; i < idLen; i++) uid[i] = resp[8 + i];
    if (uidLen) *uidLen = idLen;
    return true;
}

void stop() { busEnd(); }

} // namespace Pn532
#endif // DONUT_ATTACK
