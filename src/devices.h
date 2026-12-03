// MDB peripherals seen from the VMC. One object per bus address.
// Every tick() performs at most one bus transaction, so the bus task can
// round-robin all devices.
#pragma once
#include <Arduino.h>

enum class DevKind : uint8_t { Cashless, Coin, Bill };

struct MdbDevice {
  const char *id;     // cli id: cl1, cl2, coin, bill
  const char *label;  // short UI label
  uint8_t addr;
  DevKind kind;

  bool enabled = true;
  bool online = false;
  uint8_t step = 0;        // init sequence position while offline
  uint8_t stepFails = 0;
  uint8_t pollFails = 0;
  uint32_t nextTry = 0;
  uint32_t lastPoll = 0;

  // from SETUP / EXPANSION ID
  uint8_t level = 0;
  uint16_t currency = 0;
  uint16_t scale = 1;
  uint8_t decimals = 2;
  char manuf[4] = "---";
  char serial[13] = "";
  char model[13] = "";
  uint16_t version = 0;

  uint8_t rx[40];

  MdbDevice(const char *i, const char *l, uint8_t a, DevKind k) : id(i), label(l), addr(a), kind(k) {}
  virtual ~MdbDevice() {}
  virtual void tick(uint32_t now) = 0;
  virtual const char *stateName() const;

  void resetLink(uint32_t retryAt);
  uint16_t toUnits(uint32_t cents) const;
  uint32_t toCents(uint32_t units) const;

 protected:
  int xfer(const uint8_t *cmd, int n, int timeoutMs = 40);
  void goOnline();
  void initFail(uint32_t now);
  void resetMiss(uint32_t now);
};

struct Cashless : MdbDevice {
  enum Sess : uint8_t { S_NONE, S_IDLE, S_VEND };
  Sess sess = S_NONE;
  uint16_t funds = 0;  // reader units; 0xFFFF = unknown (app approves)

  // queued commands, sent before the next POLL (in this order)
  bool pVend = false, pVendCancel = false, pSuccess = false, pFailure = false, pComplete = false, pCashSale = false;
  uint16_t vPrice = 0, vItem = 0, cPrice = 0, cItem = 0;
  uint8_t pRetries = 0;

  Cashless(const char *i, const char *l, uint8_t a) : MdbDevice(i, l, a, DevKind::Cashless) {}
  void tick(uint32_t now) override;
  const char *sessName() const;
  void clearPending() { pVend = pVendCancel = pSuccess = pFailure = pComplete = pCashSale = false; }

 private:
  void init(uint32_t now);
  bool sendPending(uint32_t now);
  void parsePoll(const uint8_t *d, int n, uint32_t now);
};

struct CoinChanger : MdbDevice {
  uint8_t coinCredit[16] = {0};
  uint16_t routing = 0;
  CoinChanger() : MdbDevice("coin", "COIN", 0x08, DevKind::Coin) {}
  void tick(uint32_t now) override;
};

struct BillValidator : MdbDevice {
  uint8_t billCredit[16] = {0};
  bool pStack = false;
  BillValidator() : MdbDevice("bill", "BILL", 0x30, DevKind::Bill) {}
  void tick(uint32_t now) override;
};
