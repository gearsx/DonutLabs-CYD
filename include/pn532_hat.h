// Donut Attack -- NM-RF-HAT PN532 NFC reader (13.56 MHz) over SPI.
//
// Bit-banged SPI on the shared hat bus (SCK18/MISO19/MOSI23), chip-select on
// GPIO27 -- the SPI wiring Bruce documents for this CYD + hat, reached when the
// DIP switch selects the PN532. Bit-bang (not Adafruit_PN532) for the same
// reason as the other radios: both hardware SPI hosts are taken by the display
// and touch. NOTE: the PN532's SPI link is LSB-first, unlike the nRF24/CC1101.
// The bus is released to high-Z between transactions so touch keeps working.
//
// Compiled only in the DONUT_ATTACK build. begin() reports whether the chip
// answered (firmware-version handshake); every call is safe when it did not.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace Pn532 {

static const int SCK_PIN = 18;
static const int MISO_PIN = 19;
static const int MOSI_PIN = 23;
static const int DEFAULT_CS = 27;

void setPins(int cs);
int csPin();

// Wake + GetFirmwareVersion handshake. Returns true if the PN532 answered.
bool begin();
bool present();
uint32_t firmware(); // packed IC/Ver/Rev/Support from the last begin()

// Poll once for an ISO14443A tag (MIFARE/NTAG). On success fills uid[0..len-1]
// and *uidLen (4 or 7), *sak, *atqa and returns true. Non-blocking-ish: waits
// up to timeoutMs. Returns false if no tag or chip absent.
bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs);

// Power down comms and release the shared bus.
void stop();

} // namespace Pn532
#endif // DONUT_ATTACK
