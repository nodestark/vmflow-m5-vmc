// Low-level MDB 9-bit transport on ESP32 UART2 (VMC/master side).
// The 9th (mode) bit rides in the parity bit, switched per byte.
#pragma once
#include <Arduino.h>

namespace mdb {

constexpr uint16_t MODE_BIT = 0x100;

// transact() results (>0 means data length, checksum excluded)
enum : int { R_ACK = 0, R_NONE = -1, R_BADCHK = -2, R_NAK = -3 };

void begin(int tx, int rx);
void swapPins();
int pinTx();
int pinRx();

// Sends cmd (first byte gets the mode bit) + checksum, reads the peripheral answer
// into resp (raw bytes incl. checksum), ACKs data answers.
int transact(const uint8_t *cmd, int n, uint8_t *resp, int max, int timeoutMs = 40, int *rawLen = nullptr);

// ok: valid reply; timeout: no reply (absent address, normal while polling
// offline devices); err: NAK or bad checksum (real bus errors).
struct Stats { uint32_t tx, ok, timeout, err; };
extern Stats stats;

typedef void (*TraceFn)(const uint8_t *cmd, int n, const uint8_t *resp, int rn, int res);
extern TraceFn trace;

}  // namespace mdb
