// Vending machine controller logic: products, sale flow, device callbacks,
// action queue (UI buttons + serial CLI) and the MDB bus task.
#pragma once
#include <Arduino.h>
#include "devices.h"

#define FW_VERSION "vmc-emu 1.3.0"

// Identity sent to peripherals in EXPANSION REQUEST ID (MDB 7.4.x / 6.x):
// manufacturer code (3 ASCII), model (12 ASCII), software version (2 bytes BCD,
// kept in step with FW_VERSION: 1.3.0 -> 0x0130). The serial number is derived
// from the ESP32 MAC at runtime so each bench emulator reports a distinct VMC.
#define VMC_ID_MANUF "M5S"
#define VMC_ID_MODEL "M5-VMC-EMU"
#define VMC_ID_VERSION_BCD 0x0130

enum class Mode : uint8_t { Idle, NoCredit, VendWait, Dispensing, Done, Notice };
enum NoticeKind : uint8_t { N_INFO, N_WARN, N_ERR, N_OK };

struct Product {
  char name[14];
  uint16_t cents;
  uint16_t number;  // MDB item number
  uint8_t icon;
};

namespace vmc {

constexpr int NPROD = 6;
constexpr int NDEV = 4;
extern Product products[NPROD];
extern MdbDevice *devices[NDEV];

struct Settings {
  uint32_t dispenseMs;
  bool failNext;        // next vend reports VEND FAILURE
  bool cashSaleReport;  // report cash vends to cashless readers (CASH SALE)
  uint8_t trace;        // 0 off, 1 non-trivial frames, 2 every frame
  bool autoSwap;        // swap TX/RX while nothing was ever online
};
extern Settings settings;

enum ActType : uint8_t {
  A_SELECT, A_NEXT, A_PREV, A_BUY, A_VEND_CASHLESS, A_CANCEL, A_CASH,
  A_RESET, A_DEV_ENABLE, A_RAW, A_DISMISS, A_SWAP
};
struct Action {
  uint8_t type;
  int8_t dev;
  bool reply;
  int32_t a;
  uint8_t rawN;
  uint8_t raw[36];
};

struct DevView { bool enabled, online; uint8_t step; uint8_t sess; };
struct View {
  Mode mode;
  uint32_t modeT0, modeDur;
  int sel, pendIdx, vendDev;
  bool cashVend, vendCancelSent;
  uint32_t cash;
  int sessDev;          // -1 none
  uint16_t sessFunds;   // reader units
  uint32_t sessCents;   // converted; 0xFFFFFFFF = app/unknown
  DevView dev[NDEV];
  char noticeTitle[24], noticeText[64];
  uint8_t noticeKind;
  char toast[40];
  uint32_t toastT;
  uint8_t toastKind;
  uint32_t tx, ok, timeout, err, vends;
  int pinTx, pinRx;
};

void begin();
bool post(const Action &a);
// post and wait for the JSON reply (CLI)
bool call(Action a, char *out, size_t n, uint32_t waitMs = 1200);
void snapshot(View &v);
bool nextEvent(char *out, size_t n);
const char *modeName(Mode m);
int productIndex(int itemOrIdx);
int deviceIndex(const char *id);
void savePrefs();

// device callbacks (bus task)
bool everOnline();
void onResetMiss(MdbDevice *d);
void onDeviceOnline(MdbDevice *d);
void onDeviceOffline(MdbDevice *d);
void onBeginSession(Cashless *c, uint16_t funds);
void onSessionCancelReq(Cashless *c);
void onVendApproved(Cashless *c, uint16_t amount);
void onVendDenied(Cashless *c);
void onSessionEnd(Cashless *c, bool readerCancel);
void onMalfunction(MdbDevice *d, uint8_t code);
void onOutOfSequence(Cashless *c);
void onCommandFailed(MdbDevice *d, const char *what);
void onCashIn(MdbDevice *d, uint32_t cents);
uint32_t maxPriceCents();
uint32_t minPriceCents();

}  // namespace vmc
