// Donut Attack -- PN532 NFC reader (see pn532_hat.h).
#if defined(DONUT_ATTACK)
#include "pn532_hat.h"
#include <Arduino.h>
#include <string.h>

namespace Pn532 {

static int s_cs = DEFAULT_CS;
static bool s_present = false;
static uint32_t s_fw = 0;

static const uint8_t PN532_PREAMBLE = 0x00;
static const uint8_t PN532_STARTCODE2 = 0xFF;
static const uint8_t PN532_HOSTTOPN532 = 0xD4;
static const uint8_t SPI_DATAWRITE = 0x01;
static const uint8_t SPI_STATREAD = 0x02;
static const uint8_t SPI_DATAREAD = 0x03;
static const uint8_t SPI_READY = 0x01;

static inline void cs(bool hi) { digitalWrite(s_cs, hi ? HIGH : LOW); }

// PN532 SPI is LSB-first, mode 0.
static uint8_t xfer(uint8_t out) {
    uint8_t in = 0;
    for (int i = 0; i < 8; i++) {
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

void setPins(int cs_) { s_cs = cs_; }
int csPin() { return s_cs; }
bool present() { return s_present; }
uint32_t firmware() { return s_fw; }

static bool isReady() {
    cs(false);
    xfer(SPI_STATREAD);
    uint8_t s = xfer(0x00);
    cs(true);
    return (s & SPI_READY) != 0;
}
static bool waitReady(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (!isReady()) {
        if (millis() - t0 > timeoutMs) return false;
        delay(1);
    }
    return true;
}

// Send a command frame (TFI=D4, cmd, data...).
static void writeCommand(uint8_t cmd, const uint8_t *data, uint8_t dlen) {
    uint8_t len = dlen + 2; // TFI + cmd + data
    uint8_t lcs = (uint8_t)(~len + 1);
    cs(false);
    delayMicroseconds(2);
    xfer(SPI_DATAWRITE);
    xfer(PN532_PREAMBLE);
    xfer(PN532_PREAMBLE);
    xfer(PN532_STARTCODE2);
    xfer(len);
    xfer(lcs);
    xfer(PN532_HOSTTOPN532);
    uint8_t sum = PN532_HOSTTOPN532 + cmd;
    xfer(cmd);
    for (uint8_t i = 0; i < dlen; i++) {
        xfer(data[i]);
        sum += data[i];
    }
    uint8_t dcs = (uint8_t)(~sum + 1);
    xfer(dcs);
    xfer(PN532_PREAMBLE);
    cs(true);
}

// Read the 6-byte ACK and verify it.
static bool readAck() {
    static const uint8_t ACK[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    uint8_t buf[6];
    cs(false);
    delayMicroseconds(2);
    xfer(SPI_DATAREAD);
    for (int i = 0; i < 6; i++) buf[i] = xfer(0x00);
    cs(true);
    return memcmp(buf, ACK, 6) == 0;
}

// Read a response frame body into buf (returns payload length incl TFI+cmd, or
// -1 on framing error). buf receives bytes starting at TFI(0xD5).
static int readResponse(uint8_t *buf, uint8_t maxLen) {
    uint8_t hdr[6];
    cs(false);
    delayMicroseconds(2);
    xfer(SPI_DATAREAD);
    for (int i = 0; i < 5; i++) hdr[i] = xfer(0x00);
    // hdr: 00 00 FF LEN LCS
    if (hdr[0] != 0x00 || hdr[1] != 0x00 || hdr[2] != 0xFF) {
        cs(true);
        return -1;
    }
    uint8_t len = hdr[3];
    if (((uint8_t)(hdr[3] + hdr[4])) != 0x00) {
        cs(true);
        return -1;
    }
    if (len > maxLen) len = maxLen;
    for (int i = 0; i < len; i++) buf[i] = xfer(0x00);
    xfer(0x00); // DCS
    xfer(0x00); // postamble
    cs(true);
    return len;
}

static bool sendAndReceive(
    uint8_t cmd, const uint8_t *data, uint8_t dlen, uint8_t *resp, uint8_t maxResp, int *respLen,
    uint32_t timeoutMs
) {
    writeCommand(cmd, data, dlen);
    if (!waitReady(timeoutMs)) return false;
    if (!readAck()) return false;
    if (!waitReady(timeoutMs)) return false;
    int n = readResponse(resp, maxResp);
    if (n < 0) return false;
    if (respLen) *respLen = n;
    return true;
}

bool begin() {
    configBus();
    pinMode(s_cs, OUTPUT);
    cs(true);
    delay(5);

    s_present = false;
    uint8_t resp[20];
    int n = 0;

    // Adafruit SPI wake sequence (datasheet p.209): from LowVbat the PN532 only
    // wakes if CS is held low ~2ms and SAMConfiguration is sent as the FIRST
    // command. GetFirmwareVersion before that is ignored (why it read as absent).
    // Retry a few times -- the first wake after cold boot is often dropped.
    for (int attempt = 0; attempt < 3 && !s_present; attempt++) {
        cs(false);
        delay(2); // hold CS low to wake; keep it low into the first command
        uint8_t sam[3] = {0x01, 0x14, 0x01}; // normal mode, no timeout, no IRQ
        sendAndReceive(0x14, sam, 3, resp, sizeof(resp), &n, 100);
        // Now ask who you are: GetFirmwareVersion (0x02) -> D5 03 IC Ver Rev Supp
        bool ok = sendAndReceive(0x02, nullptr, 0, resp, sizeof(resp), &n, 100);
        if (ok && n >= 6 && resp[0] == 0xD5 && resp[1] == 0x03) {
            s_fw = ((uint32_t)resp[2] << 24) | ((uint32_t)resp[3] << 16) |
                   ((uint32_t)resp[4] << 8) | resp[5];
            s_present = true;
        } else {
            cs(true);
            delay(10);
        }
    }
    releaseBus();
    return s_present;
}

bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs) {
    if (!s_present) return false;
    configBus();
    // InListPassiveTarget: 1 target, 106 kbps ISO14443A.
    uint8_t params[2] = {0x01, 0x00};
    uint8_t resp[32];
    int n = 0;
    bool ok = sendAndReceive(0x4A, params, 2, resp, sizeof(resp), &n, timeoutMs);
    releaseBus();
    // Response: D5 4B NbTg [Tg SENS_RES(2) SEL_RES NFCIDLen NFCID...]
    if (!ok || n < 3 || resp[0] != 0xD5 || resp[1] != 0x4B) return false;
    uint8_t nbTg = resp[2];
    if (nbTg < 1 || n < 8) return false;
    if (atqa) *atqa = ((uint16_t)resp[4] << 8) | resp[5];
    if (sak) *sak = resp[6];
    uint8_t idLen = resp[7];
    if (idLen > 7) idLen = 7;
    if (n < 8 + idLen) return false;
    for (int i = 0; i < idLen; i++) uid[i] = resp[8 + i];
    if (uidLen) *uidLen = idLen;
    return true;
}

void stop() {
    configBus();
    cs(true);
    releaseBus();
}

} // namespace Pn532
#endif // DONUT_ATTACK
