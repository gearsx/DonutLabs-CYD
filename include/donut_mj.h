// Donut Attack -- MouseJack scan + HID injection over the NM-RF-HAT nRF24.
//
// MouseJack (Bastille Research, CVE-2016-10761 and siblings) exploits Nordic
// nRF24-based wireless keyboards & mice that accept unencrypted or unsigned
// HID frames. This module:
//   - scans promiscuously, validates captured frames as ESB (CRC16-CCITT),
//     and fingerprints Microsoft / Logitech keyboards & mice;
//   - injects HID keystrokes toward a chosen device (authorized testing only).
//
// The scanning and frame/checksum logic follow Bastille's reference and the
// Bruce firmware implementation; here they are adapted to the bit-bang nRF24
// driver (RfHat) and a frame-driven UI, so scanning is incremental and never
// blocks the touchscreen. Compiled only in the DONUT_ATTACK build.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace DonutMj {

enum Type : uint8_t { UNKNOWN = 0, MICROSOFT = 1, MS_CRYPT = 2, LOGITECH = 3 };

struct Target {
    uint8_t addr[5];
    uint8_t channel;
    uint8_t type; // Type
};

static const int MAX_TARGETS = 16;

// --- scanning (incremental, non-blocking) ---
// Start a fresh scan: clears targets and begins promiscuous RX at channel 2.
// Returns false if the radio is not present.
bool scanBegin();
// Advance the sweep by `channels` channels (dwelling + validating on each).
// Accumulates vulnerable targets; wraps around 2..84 to keep finding more.
// Call once per UI frame. Returns the channel currently being listened on.
int scanStep(int channels);
// Stop scanning and power the radio down.
void scanEnd();

int targetCount();
const Target &target(int i);
const char *typeLabel(uint8_t type);

// --- injection (authorized testing only) ---
// Type an ASCII string as HID keystrokes toward `t`. Blocks for the duration
// (short). Powers the radio down when finished. No-op if radio not present.
void injectText(const Target &t, const char *text);

// Benign proof-of-injection: toggle CAPS LOCK `times` times. On a real target
// the keyboard's Caps Lock LED blinks -- visible confirmation that injection
// works, without typing anything. Powers the radio down when finished.
void blinkCapslock(const Target &t, int times);

} // namespace DonutMj
#endif // DONUT_ATTACK
