// Donut Attack -- NM-RF-HAT nRF24L01+ driver (2.4 GHz)
//
// The NM-RF-HAT brings its SPI radios out on the CYD's VSPI/SD header:
//   SCK = GPIO18, MISO = GPIO19, MOSI = GPIO23, shared CS (TF_CS) = GPIO5.
// That is a different SPI peripheral from the HSPI display bus, so the two
// never contend. The hat selects the active radio with a physical DIP switch
// (position 2 = nRF24) and a 74HC4051 mux, so the nRF24 CE/CSN lines are not
// fixed in the published pinout -- they are configurable here and confirmed
// on the real board (RF HAT > nRF24 pins). SCK/MISO/MOSI are fixed by the hat.
//
// This module is compiled only in the DONUT_ATTACK build. It never assumes the
// hat is present: begin() reports whether the chip actually answered, and every
// call is safe when it did not.
#pragma once
#include <stdint.h>

namespace RfHat {

// Fixed hat SPI bus pins (VSPI header on the CYD).
static const int SCK_PIN = 18;
static const int MISO_PIN = 19;
static const int MOSI_PIN = 23;

// Configurable control pins. Defaults confirmed on real NM-RF-HAT hardware
// (RF HAT > nRF24 PINS auto-detect): CE on GPIO22, CSN on GPIO27. Still
// re-confirmable on the board in case a hat revision wires them differently.
static const int DEFAULT_CSN = 27;
static const int DEFAULT_CE = 22;

void setPins(int ce, int csn); // in RAM; persistence is the caller's job
int cePin();
int csnPin();

// (Re)initialise VSPI + the radio on the current pins. Returns true only when
// the chip is actually present and answered. Safe to call repeatedly.
bool begin();
bool present(); // last-known chip-present state
void end();

// 2.4 GHz spectrum sweep: for each of the 126 channels (2400..2525 MHz), take
// `samplesPerChan` short listens and count how many saw a carrier (RPD). Fills
// out[0..125] with those counts (0..samplesPerChan). No-op-safe if not present.
void scanSpectrum(uint8_t out[126], uint8_t samplesPerChan = 60);

// Sample a single channel (0..125): how many of `samples` short listens saw a
// carrier. Lets the UI sweep a few channels per frame and stay responsive.
// Returns 0 when the radio is not present.
uint8_t sampleChannel(int ch, uint8_t samples = 40);

// Channel -> MHz helper (2400 + ch).
static inline int channelMHz(int ch) { return 2400 + ch; }

// ---- Promiscuous sniffing (receive-only) --------------------------------
// Classic address-less promiscuous mode (Goodspeed/MouseJack technique): a
// 2-byte "illegal" address width with a 0x55 match word and CRC off, so the
// radio reports essentially any on-air ESB packet whose bits line up with the
// preamble. Used to see live 2.4 GHz traffic and, with validation, to find
// Nordic/Logitech wireless keyboards & mice. Receive only -- transmits nothing.

// Put the radio into promiscuous RX on channel `ch` and start listening.
// Returns false if the chip is not present. CE is left high (listening).
bool beginSniff(int ch);

// Re-tune the listening radio to another channel (for channel hopping).
void sniffSetChannel(int ch);

// Drain the RX FIFO. Copies up to `maxPkts` captured frames into `buf`
// (32 bytes per frame, frame i at buf + i*32) and returns how many were read.
// Call once per UI frame; between calls the bus is released so touch survives.
int readSniff(uint8_t *buf, int maxPkts);

// Stop the radio (CE low, powered down) and release the shared bus.
void stopRadio();

// ---- MouseJack scan + inject (nRF24) ------------------------------------
// MouseJack (Bastille CVE-2016-*) finds and, for authorized testing, injects
// HID keystrokes into vulnerable Nordic-based wireless keyboards & mice.

// Promiscuous RX tuned for MouseJack: 2-byte address width, six "noise"
// reading pipes, CRC off, 2 Mbps, 32-byte payloads. Start listening on `ch`.
// Drain with readSniff() and retune with sniffSetChannel(), same as the
// sniffer. Returns false if the chip is not present.
bool beginMouseScan(int ch);

// Switch to transmit toward a 5-byte ESB address on channel `ch`: PRIM_TX,
// auto-ack off, 2 Mbps, max PA, 5-byte address width, no retransmit.
void beginMouseTx(const uint8_t addr[5], int ch);

// Transmit one payload `repeats` times as a no-ack (multicast) ESB frame.
// Call only after beginMouseTx(). Pulses CE per frame; blocks ~1ms total.
void mouseTx(const uint8_t *buf, uint8_t len, int repeats);

} // namespace RfHat
