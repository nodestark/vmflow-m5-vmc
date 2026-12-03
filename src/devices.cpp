#include "devices.h"
#include "mdb_bus.h"
#include "vmc.h"

// ------------------------------------------------------------------ base

// MDB ID fields are fixed-width ASCII, space padded.
static void padAscii(uint8_t *dst, const char *src, size_t n) {
  memset(dst, ' ', n);
  memcpy(dst, src, strnlen(src, n));
}

// Copy a fixed-width ID field into a C string (dst holds n + 1), dropping
// trailing spaces/NULs and replacing non-printables so it is safe in JSON.
static void copyAscii(char *dst, const uint8_t *src, size_t n) {
  while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == 0)) n--;
  for (size_t i = 0; i < n; i++) dst[i] = (src[i] >= 0x20 && src[i] < 0x7f && src[i] != '"' && src[i] != '\\') ? src[i] : '_';
  dst[n] = 0;
}

const char *MdbDevice::stateName() const {
  if (!enabled) return "disabled";
  if (online) return "online";
  return step == 0 ? "offline" : "init";
}

int MdbDevice::xfer(const uint8_t *cmd, int n, int timeoutMs) {
  return mdb::transact(cmd, n, rx, sizeof(rx), timeoutMs);
}

void MdbDevice::resetLink(uint32_t retryAt) {
  bool was = online;
  online = false;
  step = 0;
  stepFails = 0;
  pollFails = 0;
  nextTry = retryAt;
  if (was) vmc::onDeviceOffline(this);
}

void MdbDevice::goOnline() {
  online = true;
  pollFails = 0;
  stepFails = 0;
  vmc::onDeviceOnline(this);
}

void MdbDevice::initFail(uint32_t now) {
  if (++stepFails >= 5) resetLink(now + 1000);
}

void MdbDevice::resetMiss(uint32_t now) {
  vmc::onResetMiss(this);
  // absent device: retry slowly once something is alive on the bus
  nextTry = now + (vmc::everOnline() ? 3000 : 300);
}

static uint32_t pow10u(uint8_t d) {
  uint32_t p = 1;
  while (d--) p *= 10;
  return p;
}

uint16_t MdbDevice::toUnits(uint32_t cents) const {
  uint32_t den = 100UL * (scale ? scale : 1);
  return (uint16_t)(cents * pow10u(decimals) / den);
}

uint32_t MdbDevice::toCents(uint32_t units) const {
  return units * (scale ? scale : 1) * 100UL / pow10u(decimals);
}

// ------------------------------------------------------------------ cashless (0x10 / 0x60)

const char *Cashless::sessName() const {
  switch (sess) {
    case S_IDLE: return "idle";
    case S_VEND: return "vend";
    default: return "none";
  }
}

void Cashless::init(uint32_t now) {
  int r;
  switch (step) {
    case 0: {  // RESET
      uint8_t c[] = {(uint8_t)(addr | 0x00)};
      r = xfer(c, 1);
      if (r >= 0) { step = 1; stepFails = 0; }
      else resetMiss(now);
      break;
    }
    case 1: {  // POLL until JUST RESET
      uint8_t c[] = {(uint8_t)(addr | 0x02)};
      r = xfer(c, 1);
      if (r > 0 && rx[0] == 0x00) { step = 2; stepFails = 0; }
      else if (r >= 0) { if (++stepFails >= 5) { step = 2; stepFails = 0; } }
      else initFail(now);
      break;
    }
    case 2: {  // SETUP config data: VMC level 1, 16x2 display
      uint8_t c[] = {(uint8_t)(addr | 0x01), 0x00, 0x01, 16, 2, 0x01};
      r = xfer(c, 6, 150);
      if (r >= 8 && rx[0] == 0x01) {
        level = rx[1];
        currency = (rx[2] << 8) | rx[3];
        scale = rx[4];
        decimals = rx[5];
        step = 3; stepFails = 0;
      } else initFail(now);
      break;
    }
    case 3: {  // SETUP max/min prices
      uint16_t mx = toUnits(vmc::maxPriceCents()), mn = toUnits(vmc::minPriceCents());
      uint8_t c[] = {(uint8_t)(addr | 0x01), 0x01, (uint8_t)(mx >> 8), (uint8_t)mx, (uint8_t)(mn >> 8), (uint8_t)mn};
      r = xfer(c, 6, 80);
      if (r >= 0) { step = 4; stepFails = 0; }
      else initFail(now);
      break;
    }
    case 4: {  // EXPANSION REQUEST ID (optional)
      uint8_t c[31] = {(uint8_t)(addr | 0x07), 0x00};
      // getEfuseMac() packs the MAC little-endian: byte 0 of the MAC is bits 0-7.
      char idSerial[13];
      uint64_t mac = ESP.getEfuseMac();
      for (int i = 0; i < 6; i++) snprintf(idSerial + 2 * i, 3, "%02X", (unsigned)((mac >> (8 * i)) & 0xff));
      padAscii(c + 2, VMC_ID_MANUF, 3);
      padAscii(c + 5, idSerial, 12);
      padAscii(c + 17, VMC_ID_MODEL, 12);
      c[29] = VMC_ID_VERSION_BCD >> 8; c[30] = VMC_ID_VERSION_BCD & 0xff;
      r = xfer(c, 31, 200);
      if (r >= 30 && rx[0] == 0x09) {
        copyAscii(manuf, rx + 1, 3);
        copyAscii(serial, rx + 4, 12);
        copyAscii(model, rx + 16, 12);
        version = (rx[28] << 8) | rx[29];
        step = 5; stepFails = 0;
      } else if (r == 0 || ++stepFails >= 3) { step = 5; stepFails = 0; }
      break;
    }
    case 5: {  // READER ENABLE
      uint8_t c[] = {(uint8_t)(addr | 0x04), 0x01};
      r = xfer(c, 2, 80);
      if (r >= 0) { sess = S_NONE; funds = 0; clearPending(); goOnline(); }
      else initFail(now);
      break;
    }
  }
}

bool Cashless::sendPending(uint32_t now) {
  uint8_t c[6];
  int n = 0;
  bool *flag = nullptr;
  const char *what = "";
  if (pVend) {
    c[0] = addr | 0x03; c[1] = 0x00; c[2] = vPrice >> 8; c[3] = vPrice; c[4] = vItem >> 8; c[5] = vItem;
    n = 6; flag = &pVend; what = "vend_request";
  } else if (pVendCancel) {
    c[0] = addr | 0x03; c[1] = 0x01; n = 2; flag = &pVendCancel; what = "vend_cancel";
  } else if (pSuccess) {
    c[0] = addr | 0x03; c[1] = 0x02; c[2] = vItem >> 8; c[3] = vItem; n = 4; flag = &pSuccess; what = "vend_success";
  } else if (pFailure) {
    c[0] = addr | 0x03; c[1] = 0x03; n = 2; flag = &pFailure; what = "vend_failure";
  } else if (pComplete) {
    c[0] = addr | 0x03; c[1] = 0x04; n = 2; flag = &pComplete; what = "session_complete";
  } else if (pCashSale) {
    c[0] = addr | 0x03; c[1] = 0x05; c[2] = cPrice >> 8; c[3] = cPrice; c[4] = cItem >> 8; c[5] = cItem;
    n = 6; flag = &pCashSale; what = "cash_sale";
  } else {
    return false;
  }

  int r = xfer(c, n, 80);
  if (r >= 0) {
    *flag = false;
    pRetries = 0;
    if (flag == &pVend) sess = S_VEND;
    if (flag == &pSuccess || flag == &pFailure) sess = S_IDLE;
    if (r > 0) parsePoll(rx, r, now);  // some readers answer with data right away
  } else if (++pRetries >= 5) {
    *flag = false;
    pRetries = 0;
    vmc::onCommandFailed(this, what);
  }
  return true;
}

void Cashless::parsePoll(const uint8_t *d, int n, uint32_t now) {
  int i = 0;
  while (i < n) {
    switch (d[i]) {
      case 0x00:  // JUST RESET: reader lost its setup
        sess = S_NONE;
        resetLink(now);
        return;
      case 0x01:  // reader config
        if (i + 8 <= n) { level = d[i + 1]; currency = (d[i + 2] << 8) | d[i + 3]; scale = d[i + 4]; decimals = d[i + 5]; }
        i += 8;
        break;
      case 0x02: i += 34; break;  // display request
      case 0x03:  // begin session
        funds = (d[i + 1] << 8) | d[i + 2];
        sess = S_IDLE;
        vmc::onBeginSession(this, funds);
        i += 3;
        break;
      case 0x04: vmc::onSessionCancelReq(this); i += 1; break;
      case 0x05: {
        uint16_t amt = (d[i + 1] << 8) | d[i + 2];
        vmc::onVendApproved(this, amt);
        i += 3;
        break;
      }
      case 0x06: sess = S_IDLE; vmc::onVendDenied(this); i += 1; break;
      case 0x07: sess = S_NONE; funds = 0; clearPending(); vmc::onSessionEnd(this, false); i += 1; break;
      case 0x08: sess = S_NONE; funds = 0; clearPending(); vmc::onSessionEnd(this, true); i += 1; break;
      case 0x09: i += 30; break;
      case 0x0A: vmc::onMalfunction(this, i + 1 < n ? d[i + 1] : 0); i += 2; break;
      case 0x0B:
        sess = S_NONE;
        clearPending();
        vmc::onOutOfSequence(this);
        resetLink(now);
        return;
      default: return;  // unknown/level-3 data: stop parsing
    }
  }
}

void Cashless::tick(uint32_t now) {
  if (!online) { init(now); return; }
  if (sendPending(now)) return;
  if (now - lastPoll < 100) return;
  lastPoll = now;
  uint8_t c[] = {(uint8_t)(addr | 0x02)};
  int r = xfer(c, 1);
  if (r > 0) parsePoll(rx, r, now);
  if (r < 0) {
    if (++pollFails > 8) { sess = S_NONE; clearPending(); resetLink(now + 500); }
  } else pollFails = 0;
}

// ------------------------------------------------------------------ coin changer (0x08)
// Untested against real hardware yet: RESET / SETUP / COIN TYPE / POLL credit.

void CoinChanger::tick(uint32_t now) {
  int r;
  if (!online) {
    switch (step) {
      case 0: { uint8_t c[] = {0x08}; r = xfer(c, 1); if (r >= 0) { step = 1; stepFails = 0; } else resetMiss(now); break; }
      case 1: {
        uint8_t c[] = {0x0B}; r = xfer(c, 1);
        if (r > 0 && memchr(rx, 0x0B, r)) { step = 2; stepFails = 0; }
        else if (r >= 0) { if (++stepFails >= 5) { step = 2; stepFails = 0; } }
        else initFail(now);
        break;
      }
      case 2: {
        uint8_t c[] = {0x09}; r = xfer(c, 1, 150);
        if (r >= 7) {
          level = rx[0]; currency = (rx[1] << 8) | rx[2]; scale = rx[3]; decimals = rx[4];
          routing = (rx[5] << 8) | rx[6];
          for (int k = 0; k < 16; k++) coinCredit[k] = (7 + k < r) ? rx[7 + k] : 0;
          step = 3; stepFails = 0;
        } else initFail(now);
        break;
      }
      case 3: {  // COIN TYPE: accept all, no manual dispense
        uint8_t c[] = {0x0C, 0xFF, 0xFF, 0x00, 0x00}; r = xfer(c, 5, 80);
        if (r >= 0) goOnline(); else initFail(now);
        break;
      }
    }
    return;
  }
  if (now - lastPoll < 150) return;
  lastPoll = now;
  uint8_t c[] = {0x0B};
  r = xfer(c, 1);
  if (r < 0) { if (++pollFails > 8) resetLink(now + 500); return; }
  pollFails = 0;
  for (int i = 0; i < r;) {
    uint8_t b = rx[i];
    if (b & 0x80) i += 2;  // coins dispensed manually
    else if ((b & 0xC0) == 0x40) {  // coin deposited
      uint8_t route = (b >> 4) & 0x03, type = b & 0x0F;
      if (route < 2 && coinCredit[type]) vmc::onCashIn(this, toCents(coinCredit[type]));
      i += 2;
    } else if ((b & 0xE0) == 0x20) i += 1;  // slug
    else {
      if (b == 0x0B) { resetLink(now); return; }  // changer was reset
      i += 1;
    }
  }
}

// ------------------------------------------------------------------ bill validator (0x30)
// Untested against real hardware yet: RESET / SETUP / BILL TYPE / ESCROW / POLL credit.

void BillValidator::tick(uint32_t now) {
  int r;
  if (!online) {
    switch (step) {
      case 0: { uint8_t c[] = {0x30}; r = xfer(c, 1); if (r >= 0) { step = 1; stepFails = 0; } else resetMiss(now); break; }
      case 1: {
        uint8_t c[] = {0x33}; r = xfer(c, 1);
        if (r > 0 && memchr(rx, 0x06, r)) { step = 2; stepFails = 0; }
        else if (r >= 0) { if (++stepFails >= 5) { step = 2; stepFails = 0; } }
        else initFail(now);
        break;
      }
      case 2: {
        uint8_t c[] = {0x31}; r = xfer(c, 1, 150);
        if (r >= 11) {
          level = rx[0]; currency = (rx[1] << 8) | rx[2]; scale = (rx[3] << 8) | rx[4]; decimals = rx[5];
          for (int k = 0; k < 16; k++) billCredit[k] = (11 + k < r) ? rx[11 + k] : 0;
          step = 3; stepFails = 0;
        } else initFail(now);
        break;
      }
      case 3: {  // BILL TYPE: enable all, escrow all
        uint8_t c[] = {0x34, 0xFF, 0xFF, 0xFF, 0xFF}; r = xfer(c, 5, 80);
        if (r >= 0) { pStack = false; goOnline(); } else initFail(now);
        break;
      }
    }
    return;
  }
  if (pStack) {  // ESCROW: stack the bill held in escrow
    uint8_t c[] = {0x35, 0x01};
    if (xfer(c, 2, 80) >= 0) pStack = false;
    return;
  }
  if (now - lastPoll < 150) return;
  lastPoll = now;
  uint8_t c[] = {0x33};
  r = xfer(c, 1);
  if (r < 0) { if (++pollFails > 8) resetLink(now + 500); return; }
  pollFails = 0;
  for (int i = 0; i < r; i++) {
    uint8_t b = rx[i];
    if (b & 0x80) {
      uint8_t route = (b >> 4) & 0x07, type = b & 0x0F;
      if (route == 0 && billCredit[type]) vmc::onCashIn(this, toCents(billCredit[type]));  // stacked
      else if (route == 1) pStack = true;                                                   // in escrow
    } else if (b == 0x06) { resetLink(now); return; }  // validator was reset
  }
}
