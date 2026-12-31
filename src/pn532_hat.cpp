// Donut Attack -- PN532 NFC reader over I2C (see pn532_hat.h).
#if defined(DONUT_ATTACK)
#include "pn532_hat.h"
#include <Arduino.h>
#include <Wire.h>
#include <string.h>

namespace Pn532 {

static int s_sda = DEFAULT_SDA;
static int s_scl = DEFAULT_SCL;
static bool s_present = false;
static bool s_wireUp = false;
static uint32_t s_fw = 0;
static char s_diag[64] = "";

static const uint8_t PREAMBLE = 0x00;
static const uint8_t STARTCODE2 = 0xFF;
static const uint8_t HOSTTOPN532 = 0xD4;
static const uint8_t PN532TOHOST = 0xD5;
static const uint8_t I2C_READY = 0x01;

void setPins(int sda, int scl) {
    if (sda != s_sda || scl != s_scl) {
        if (s_wireUp) {
            Wire1.end();
            s_wireUp = false;
        }
        s_sda = sda;
        s_scl = scl;
    }
}
int sdaPin() { return s_sda; }
int sclPin() { return s_scl; }
bool present() { return s_present; }
uint32_t firmware() { return s_fw; }
const char *diag() { return s_diag; }

// Free a wedged bus: if a slave is holding SDA low mid-byte, clock SCL until it
// lets go, then issue a STOP. Done with plain GPIO before the I2C peripheral
// takes the pins.
static void i2cRecover() {
    pinMode(s_scl, OUTPUT);
    pinMode(s_sda, INPUT_PULLUP);
    for (int i = 0; i < 9 && digitalRead(s_sda) == LOW; i++) {
        digitalWrite(s_scl, LOW);
        delayMicroseconds(6);
        digitalWrite(s_scl, HIGH);
        delayMicroseconds(6);
    }
    // STOP: SDA low->high while SCL high.
    pinMode(s_sda, OUTPUT);
    digitalWrite(s_sda, LOW);
    delayMicroseconds(6);
    digitalWrite(s_scl, HIGH);
    delayMicroseconds(6);
    digitalWrite(s_sda, HIGH);
    delayMicroseconds(6);
    pinMode(s_sda, INPUT);
    pinMode(s_scl, INPUT);
}

static void wireBegin() {
    if (!s_wireUp) {
        // GPIO27 (SDA here) is bound to a LEDC backlight channel at boot. The
        // I2C peripheral cannot own the pad while LEDC drives it, which hangs the
        // bus -- so detach any LEDC channel from both pins first.
        ledcDetachPin(s_sda);
        ledcDetachPin(s_scl);
        i2cRecover(); // clear any bus left wedged by a prior failed transaction
        Wire1.begin(s_sda, s_scl, 100000);
        // The PN532 clock-stretches during its wake/SAMConfig; a short timeout
        // makes the read fail and wedges the bus. Give it room.
        Wire1.setTimeOut(250);
        s_wireUp = true;
    }
}
// Release SDA/SCL back to high-Z between operations. Leaving the I2C peripheral
// holding 27/22 is what stalled the touchscreen on this screen -- same class of
// bug the bit-bang radios avoid by releasing the shared bus when idle.
static void wireEnd() {
    if (s_wireUp) {
        Wire1.end();
        s_wireUp = false;
    }
    pinMode(s_sda, INPUT);
    pinMode(s_scl, INPUT);
}

// Read n data bytes from the PN532. The first I2C byte is the ready/status byte
// and is discarded. Returns false if the bus returned too little.
static bool readData(uint8_t *buf, uint8_t n) {
    uint8_t want = n + 1;
    Wire1.requestFrom((uint8_t)I2C_ADDR, want);
    if (Wire1.available() < want) {
        while (Wire1.available()) Wire1.read();
        return false;
    }
    Wire1.read(); // RDY byte
    for (uint8_t i = 0; i < n; i++) buf[i] = Wire1.read();
    return true;
}

static bool isReady() {
    Wire1.requestFrom((uint8_t)I2C_ADDR, (uint8_t)1);
    if (Wire1.available() < 1) return false;
    return Wire1.read() == I2C_READY;
}
static bool waitReady(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (!isReady()) {
        if (millis() - t0 > timeoutMs) return false;
        delay(1);
    }
    return true;
}

// Send a command frame (TFI=D4, cmd, data...). Returns false on I2C NACK.
static bool writeCommand(uint8_t cmd, const uint8_t *data, uint8_t dlen) {
    uint8_t len = dlen + 2; // TFI + cmd + data
    uint8_t lcs = (uint8_t)(~len + 1);
    Wire1.beginTransmission(I2C_ADDR);
    Wire1.write(PREAMBLE);
    Wire1.write(PREAMBLE);
    Wire1.write(STARTCODE2);
    Wire1.write(len);
    Wire1.write(lcs);
    Wire1.write(HOSTTOPN532);
    uint8_t sum = HOSTTOPN532 + cmd;
    Wire1.write(cmd);
    for (uint8_t i = 0; i < dlen; i++) {
        Wire1.write(data[i]);
        sum += data[i];
    }
    Wire1.write((uint8_t)(~sum + 1)); // DCS
    Wire1.write(PREAMBLE);
    extern bool g_pnTrace;
    uint8_t ec = Wire1.endTransmission();
    if (g_pnTrace) {
        // Also probe the bare address so we can tell an address-NACK from a
        // data-NACK / stretch-timeout on the full write.
        Wire1.beginTransmission(I2C_ADDR);
        uint8_t ac = Wire1.endTransmission();
        Serial.printf("[pn532]   endTx=%u (addrProbe=%u) [0=ok 2=addrNACK 3=dataNACK 5=timeout]\n", ec, ac);
    }
    return ec == 0;
}

static const uint8_t ACK[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
static bool readAck() {
    uint8_t b[6];
    if (!readData(b, 6)) return false;
    return memcmp(b, ACK, 6) == 0;
}

// Read a response frame; buf receives the body starting at TFI (0xD5). Returns
// the body length, or -1 on framing error.
static int readResponse(uint8_t *buf, uint8_t maxLen) {
    uint8_t tmp[40];
    uint8_t want = maxLen + 8;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    if (!readData(tmp, want)) return -1;
    // tmp: 00 00 FF LEN LCS TFI ... DATA ... DCS 00
    if (tmp[0] != 0x00 || tmp[1] != 0x00 || tmp[2] != 0xFF) return -1;
    uint8_t len = tmp[3];
    if ((uint8_t)(tmp[3] + tmp[4]) != 0x00) return -1; // LEN+LCS must be 0
    if (len > maxLen) len = maxLen;
    for (uint8_t i = 0; i < len; i++) buf[i] = tmp[5 + i];
    return len;
}

bool g_pnTrace = false;

// Like readAck but reports the raw bytes for tracing.
static int readAckTrace(uint8_t b[6]) {
    uint8_t want = 7;
    Wire1.requestFrom((uint8_t)I2C_ADDR, want);
    int got = 0;
    uint8_t rdy = 0xEE;
    if (Wire1.available()) rdy = Wire1.read();
    while (Wire1.available() && got < 6) b[got++] = Wire1.read();
    while (Wire1.available()) Wire1.read();
    if (g_pnTrace)
        Serial.printf("[pn532] ACK rdy=%02X n=%d: %02X %02X %02X %02X %02X %02X\n",
                      rdy, got, b[0], b[1], b[2], b[3], b[4], b[5]);
    return got;
}

static bool sendAndReceive(
    uint8_t cmd, const uint8_t *data, uint8_t dlen, uint8_t *resp, uint8_t maxResp, int *respLen,
    uint32_t timeoutMs
) {
    bool wok = writeCommand(cmd, data, dlen);
    if (g_pnTrace) Serial.printf("[pn532] cmd=%02X write=%d\n", cmd, (int)wok);
    if (!wok) return false;
    delay(1); // let the PN532 latch the command before we poll (Adafruit does this)
    bool r1 = waitReady(timeoutMs);
    if (g_pnTrace) Serial.printf("[pn532] waitReady(ack)=%d\n", (int)r1);
    if (!r1) return false;
    uint8_t ab[6] = {0};
    int an = readAckTrace(ab);
    if (an != 6 || memcmp(ab, ACK, 6) != 0) return false;
    bool r2 = waitReady(timeoutMs);
    if (g_pnTrace) Serial.printf("[pn532] waitReady(resp)=%d\n", (int)r2);
    if (!r2) return false;
    uint8_t tmp[40];
    uint8_t want = maxResp + 8;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    Wire1.requestFrom((uint8_t)I2C_ADDR, want);
    int got = 0;
    while (Wire1.available() && got < (int)sizeof(tmp)) tmp[got++] = Wire1.read();
    if (g_pnTrace) {
        Serial.printf("[pn532] resp n=%d:", got);
        for (int i = 0; i < got && i < 20; i++) Serial.printf(" %02X", tmp[i]);
        Serial.printf("\n");
    }
    // tmp[0]=RDY, then 00 00 FF LEN LCS TFI ...
    if (got < 8 || tmp[1] != 0x00 || tmp[2] != 0x00 || tmp[3] != 0xFF) return false;
    uint8_t len = tmp[4];
    if ((uint8_t)(tmp[4] + tmp[5]) != 0x00) return false;
    if (len > maxResp) len = maxResp;
    for (uint8_t i = 0; i < len; i++) resp[i] = tmp[6 + i];
    if (respLen) *respLen = len;
    return true;
}

// Real bus scan on one pin ordering: 1-byte writes (reliable address-ACK, unlike
// zero-length writes which the ESP32 reports as success) plus read probes at the
// PN532 addresses. Logs everything over serial.
static void scanOne(int sda, int scl) {
    ledcDetachPin(sda);
    ledcDetachPin(scl);
    Wire1.begin(sda, scl, 100000);
    Wire1.setTimeOut(50);
    Serial.printf("[scan] --- SDA=%d SCL=%d ---\n", sda, scl);
    int acks = 0;
    for (uint8_t a = 0x08; a <= 0x77; a++) {
        Wire1.beginTransmission(a);
        Wire1.write((uint8_t)0x00); // force a real data phase
        if (Wire1.endTransmission() == 0) {
            Serial.printf("[scan]   write-ACK at 0x%02X\n", a);
            acks++;
        }
    }
    uint8_t probe[3] = {0x24, 0x48, 0x49};
    for (int i = 0; i < 3; i++) {
        int got = Wire1.requestFrom(probe[i], (uint8_t)1);
        Serial.printf("[scan]   read 0x%02X -> %d byte(s)\n", probe[i], got);
        while (Wire1.available()) Wire1.read();
    }
    Serial.printf("[scan]   total write-ACKs: %d\n", acks);
    Wire1.end();
    pinMode(sda, INPUT);
    pinMode(scl, INPUT);
    delay(5);
}

bool begin() {
    extern bool g_pnTrace;
    g_pnTrace = true;
    Serial.printf("\n[pn532] === DETECT begin: SDA=%d SCL=%d addr=0x%02X ===\n", s_sda, s_scl, I2C_ADDR);
    scanOne(27, 22); // manual wiring: SDA=27 SCL=22
    scanOne(22, 27); // swapped, in case SDA/SCL are reversed
    wireBegin();
    s_present = false;
    uint8_t resp[24];
    int n = 0;
    // I2C wake: the chip clock-stretches during SAMConfiguration, so send it
    // first, then ask GetFirmwareVersion. Retry for the dropped cold-boot wake.
    for (int attempt = 0; attempt < 4 && !s_present; attempt++) {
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
    wireEnd(); // release 27/22 so touch keeps working
    Serial.printf("[pn532] === DETECT end: present=%d fw=0x%08X ===\n", (int)s_present, s_fw);
    g_pnTrace = false;
    return s_present;
}

const char *probeAll() {
    if (begin()) { // begin() releases the bus on its own
        snprintf(s_diag, sizeof s_diag, "PN532 I2C OK on SDA%d/SCL%d", s_sda, s_scl);
        return s_diag;
    }
    // begin() failed: just probe the PN532's own address (0x24) so a wedged bus
    // can't drag a full 127-address scan out for many seconds.
    wireBegin();
    Wire1.beginTransmission(I2C_ADDR);
    bool at24 = (Wire1.endTransmission() == 0);
    wireEnd();
    if (at24)
        snprintf(s_diag, sizeof s_diag, "0x24 acks, handshake failed - retry DETECT");
    else
        snprintf(s_diag, sizeof s_diag, "No 0x24 on 27/22 - set DIP to pos 3 (RFID)");
    return s_diag;
}

bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs) {
    if (!s_present) return false;
    wireBegin();
    // InListPassiveTarget: 1 target, 106 kbps ISO14443A.
    uint8_t params[2] = {0x01, 0x00};
    uint8_t resp[32];
    int n = 0;
    bool ok = sendAndReceive(0x4A, params, 2, resp, sizeof(resp), &n, timeoutMs);
    wireEnd(); // release 27/22 so touch keeps working
    // Response body: D5 4B NbTg Tg SENS_RES(2) SEL_RES NFCIDLen NFCID...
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

void stop() { wireEnd(); }

} // namespace Pn532
#endif // DONUT_ATTACK
