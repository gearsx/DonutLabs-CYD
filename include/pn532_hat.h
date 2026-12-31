// Donut Attack -- NM-RF-HAT PN532 NFC reader (13.56 MHz) over software SPI.
//
// The NM-RF-HAT routes the PN532 through the same shared bit-bang SPI bus as the
// other radios (sck=18, miso=19, mosi=23), with CS on IO27, selected by the DIP
// switch in position 3 (RFID) -- exactly as Bruce drives it (PN532_bus =
// {18,19,23,27}, Adafruit_PN532 software-SPI, LSB-first, SPI mode 0). The hat's
// documented "I2C" option is not how this board is wired; SPI is. We bit-bang it
// so it never touches the display (VSPI) or touch (HSPI), detaching the LEDC
// backlight channel from IO27 first and releasing every line to high-Z when idle.
//
// Compiled only in the DONUT_ATTACK build. begin() reports whether the chip
// answered (GetFirmwareVersion handshake); every call is safe when it did not.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace Pn532 {

static const int DEFAULT_SCK = 18;
static const int DEFAULT_MISO = 19;
static const int DEFAULT_MOSI = 23;
static const int DEFAULT_CS = 27;

void setPins(int sck, int miso, int mosi, int cs);
int sckPin();
int misoPin();
int mosiPin();
int csPin();

// Wake + GetFirmwareVersion handshake. Returns true if the PN532 answered.
bool begin();
bool present();
uint32_t firmware(); // packed IC/Ver/Rev/Support from the last begin()

// Diagnostic for when begin() fails. diag() returns the last line.
const char *probeAll();
const char *diag();

// Poll once for an ISO14443A tag (MIFARE/NTAG). On success fills uid[0..len-1]
// and *uidLen (4 or 7), *sak, *atqa and returns true. Waits up to timeoutMs.
bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs);

// Release the SPI bus (all lines high-Z).
void stop();

} // namespace Pn532
#endif // DONUT_ATTACK
