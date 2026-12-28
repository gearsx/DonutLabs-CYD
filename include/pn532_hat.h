// Donut Attack -- NM-RF-HAT PN532 NFC reader (13.56 MHz) over I2C.
//
// Per the NMTech hat manual (3.4): the PN532 speaks I2C, not SPI. On an ESP32-D0
// board (this CYD) the hat wires SCL->IO22, SDA->IO27 -- matching Bruce's
// i2c_bus{sda27, scl22} -- reached when the DIP switch is in position 3 (RFID).
// We drive it on the secondary I2C peripheral (Wire1) so it never touches the
// display (VSPI) or touch (HSPI). 7-bit address 0x24.
//
// Compiled only in the DONUT_ATTACK build. begin() reports whether the chip
// answered (firmware-version handshake); every call is safe when it did not.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace Pn532 {

static const int DEFAULT_SDA = 27;
static const int DEFAULT_SCL = 22;
static const uint8_t I2C_ADDR = 0x24;

void setPins(int sda, int scl);
int sdaPin();
int sclPin();

// Wake + GetFirmwareVersion handshake. Returns true if the PN532 answered.
bool begin();
bool present();
uint32_t firmware(); // packed IC/Ver/Rev/Support from the last begin()

// Diagnostic for when begin() fails: scans the I2C bus on SDA27/SCL22 and
// reports what (if anything) acknowledged. diag() returns the last line.
const char *probeAll();
const char *diag();

// Poll once for an ISO14443A tag (MIFARE/NTAG). On success fills uid[0..len-1]
// and *uidLen (4 or 7), *sak, *atqa and returns true. Waits up to timeoutMs.
bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs);

// Release the I2C bus.
void stop();

} // namespace Pn532
#endif // DONUT_ATTACK
