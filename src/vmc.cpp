#include "vmc.h"
#include <Preferences.h>
#include "mdb_bus.h"

namespace vmc {

Product products[NPROD] = {
    {"Water", 350, 11, 0},       {"Soda", 500, 12, 1}, {"Juice", 600, 13, 2},
    {"Chips", 450, 21, 3}, {"Chocolate", 300, 22, 4},    {"Coffee", 250, 23, 5},
};

static Cashless cl1("cl1", "CL10", 0x10);
static Cashless cl2("cl2", "CL60", 0x60);
static CoinChanger coin;
static BillValidator bill;
MdbDevice *devices[NDEV] = {&cl1, &cl2, &coin, &bill};

Settings settings = {2500, false, false, 0, true};

// ------------------------------------------------------------------ machine state (bus task only)
static Mode mode = Mode::Idle;
static uint32_t modeT0 = 0, modeDur = 0;
static int sel = 0, pendIdx = -1;
static Cashless *vendDev = nullptr;
static bool cashVend = false, vendCancelSent = false;
static uint32_t cashCents = 0, vendCount = 0;
static char noticeTitle[24] = "", noticeText[64] = "";
static uint8_t noticeKind = N_INFO;
static char toast[40] = "";
static uint32_t toastT = 0;
static uint8_t toastKind = N_INFO;
static bool sEverOnline = false;
static int resetMisses = 0;

static QueueHandle_t actQ, evtQ, replyQ;
static SemaphoreHandle_t viewMux;
static View view;

static char rep[256];  // reply of the action being handled

// ------------------------------------------------------------------ helpers
const char *modeName(Mode m) {
  switch (m) {
    case Mode::Idle: return "idle";
    case Mode::NoCredit: return "no_credit";
    case Mode::VendWait: return "vend_wait";
    case Mode::Dispensing: return "dispensing";
    case Mode::Done: return "done";
    case Mode::Notice: return "notice";
  }
  return "?";
}

static void emit(const char *fmt, ...) {
  char buf[256];
  int p = snprintf(buf, sizeof(buf), "{\"evt\":");
  va_list ap;
  va_start(ap, fmt);
  p += vsnprintf(buf + p, sizeof(buf) - p, fmt, ap);
  va_end(ap);
  snprintf(buf + p, sizeof(buf) - p, ",\"t\":%lu}", (unsigned long)millis());
  xQueueSend(evtQ, buf, 0);
}

static void R(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(rep, sizeof(rep), fmt, ap);
  va_end(ap);
}

static void setMode(Mode m, uint32_t dur) {
  mode = m;
  modeT0 = millis();
  modeDur = dur;
}

static void notice(uint8_t kind, const char *title, const char *text, uint32_t dur) {
  strncpy(noticeTitle, title, sizeof(noticeTitle) - 1);
  strncpy(noticeText, text, sizeof(noticeText) - 1);
  noticeKind = kind;
  setMode(Mode::Notice, dur);
}

static void setToast(uint8_t kind, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(toast, sizeof(toast), fmt, ap);
  va_end(ap);
  toastKind = kind;
  toastT = millis();
}

static void money(char *o, size_t n, uint32_t cents) {
  snprintf(o, n, "$%lu.%02lu", (unsigned long)(cents / 100), (unsigned long)(cents % 100));
}

int productIndex(int v) {
  for (int i = 0; i < NPROD; i++)
    if (products[i].number == v) return i;
  return (v >= 0 && v < NPROD) ? v : -1;
}

int deviceIndex(const char *id) {
  for (int i = 0; i < NDEV; i++)
    if (!strcasecmp(id, devices[i]->id) || !strcasecmp(id, devices[i]->label)) return i;
  if (!strcmp(id, "10")) return 0;
  if (!strcmp(id, "60")) return 1;
  return -1;
}

static int devIdx(MdbDevice *d) {
  for (int i = 0; i < NDEV; i++)
    if (devices[i] == d) return i;
  return -1;
}

uint32_t maxPriceCents() {
  uint32_t m = 0;
  for (auto &p : products) m = max<uint32_t>(m, p.cents);
  return m;
}
uint32_t minPriceCents() {
  uint32_t m = 0xFFFFFFFF;
  for (auto &p : products) m = min<uint32_t>(m, p.cents);
  return m;
}

static Cashless *activeSession() {
  Cashless *c[] = {&cl1, &cl2};
  for (auto *x : c)
    if (x->enabled && x->online && x->sess == Cashless::S_IDLE) return x;
  return nullptr;
}

static Cashless *firstOnlineCashless() {
  if (cl1.enabled && cl1.online) return &cl1;
  if (cl2.enabled && cl2.online) return &cl2;
  return nullptr;
}

static uint32_t sessionCents(Cashless *c) {
  if (!c) return 0;
  return c->funds == 0xFFFF ? 0xFFFFFFFF : c->toCents(c->funds);
}

// ------------------------------------------------------------------ sale flow
static void startCashlessVend(Cashless *c, int idx) {
  Product &p = products[idx];
  c->vPrice = c->toUnits(p.cents);
  c->vItem = p.number;
  c->pVend = true;
  vendDev = c;
  cashVend = false;
  vendCancelSent = false;
  pendIdx = idx;
  setMode(Mode::VendWait, 30000);
  emit("\"vend_request\",\"dev\":\"%s\",\"item\":%u,\"price\":%u,\"units\":%u", c->id, p.number, p.cents, c->vPrice);
}

static void startCashVend(int idx) {
  cashVend = true;
  vendDev = nullptr;
  pendIdx = idx;
  setMode(Mode::Dispensing, settings.dispenseMs);
  emit("\"dispensing\",\"source\":\"cash\",\"item\":%u", products[idx].number);
}

static void finishDispense() {
  Product &p = products[pendIdx];
  bool fail = settings.failNext;
  settings.failNext = false;
  if (cashVend) {
    if (!fail) {
      cashCents -= min<uint32_t>(cashCents, p.cents);
      Cashless *c = settings.cashSaleReport ? firstOnlineCashless() : nullptr;
      if (c) {
        c->cPrice = c->toUnits(p.cents);
        c->cItem = p.number;
        c->pCashSale = true;
      }
    }
  } else if (vendDev) {
    if (fail) vendDev->pFailure = true;
    else vendDev->pSuccess = true;
    vendDev->pComplete = true;
  }
  if (fail) {
    notice(N_ERR, "DISPENSE FAILED", "Product not released.\nVEND FAILURE sent.", 3500);
    emit("\"vend_failure\",\"item\":%u", p.number);
  } else {
    vendCount++;
    setMode(Mode::Done, 5000);
    emit("\"dispensed\",\"item\":%u,\"price\":%u,\"source\":\"%s\"", p.number, p.cents, cashVend ? "cash" : vendDev->id);
  }
}

static void machineTick(uint32_t now) {
  uint32_t el = now - modeT0;
  switch (mode) {
    case Mode::NoCredit:
      if (el >= modeDur) {
        pendIdx = -1;
        notice(N_WARN, "TIMEOUT", "No credit received.", 2500);
        emit("\"credit_timeout\"");
      }
      break;
    case Mode::VendWait:
      if (el >= modeDur) {
        if (!vendCancelSent && vendDev) {
          vendDev->pVendCancel = true;
          vendCancelSent = true;
          modeDur += 10000;
          emit("\"vend_timeout\",\"dev\":\"%s\"", vendDev->id);
        } else {
          notice(N_ERR, "NO RESPONSE", "Reader did not answer\nthe vend.", 3000);
        }
      }
      break;
    case Mode::Dispensing:
      if (el >= modeDur) finishDispense();
      break;
    case Mode::Done:
    case Mode::Notice:
      if (el >= modeDur) setMode(Mode::Idle, 0);
      break;
    default: break;
  }
}

static void doBuy() {
  if (mode == Mode::Done || mode == Mode::Notice) { setMode(Mode::Idle, 0); R("{\"ok\":true,\"action\":\"dismiss\"}"); return; }
  if (mode != Mode::Idle) { R("{\"ok\":false,\"err\":\"busy\",\"mode\":\"%s\"}", modeName(mode)); return; }
  Product &p = products[sel];
  Cashless *c = activeSession();
  if (c) {
    startCashlessVend(c, sel);
    R("{\"ok\":true,\"action\":\"vend_request\",\"dev\":\"%s\",\"item\":%u}", c->id, p.number);
  } else if (cashCents >= p.cents) {
    startCashVend(sel);
    R("{\"ok\":true,\"action\":\"cash_vend\",\"item\":%u}", p.number);
  } else {
    pendIdx = sel;
    setMode(Mode::NoCredit, 60000);
    emit("\"no_credit\",\"item\":%u,\"price\":%u,\"timeout_ms\":60000", p.number, p.cents);
    R("{\"ok\":true,\"action\":\"no_credit\",\"item\":%u}", p.number);
  }
}

static void doCancel() {
  switch (mode) {
    case Mode::NoCredit:
      pendIdx = -1;
      notice(N_INFO, "CANCELLED", "Purchase cancelled.", 1500);
      emit("\"credit_cancel\"");
      R("{\"ok\":true,\"action\":\"credit_cancel\"}");
      break;
    case Mode::VendWait:
      if (vendDev) vendDev->pVendCancel = true;
      vendCancelSent = true;
      emit("\"vend_cancel_sent\"");
      R("{\"ok\":true,\"action\":\"vend_cancel\"}");
      break;
    case Mode::Idle: {
      Cashless *c = activeSession();
      if (c) {
        c->pComplete = true;
        emit("\"session_complete_sent\",\"dev\":\"%s\"", c->id);
        R("{\"ok\":true,\"action\":\"session_complete\",\"dev\":\"%s\"}", c->id);
      } else if (cashCents) {
        emit("\"cash_refund\",\"cents\":%lu", (unsigned long)cashCents);
        setToast(N_INFO, "Change returned");
        cashCents = 0;  // TODO: pay out via coin changer DISPENSE
        R("{\"ok\":true,\"action\":\"cash_refund\"}");
      } else R("{\"ok\":true,\"action\":\"none\"}");
      break;
    }
    case Mode::Done:
    case Mode::Notice:
      setMode(Mode::Idle, 0);
      R("{\"ok\":true,\"action\":\"dismiss\"}");
      break;
    default:
      R("{\"ok\":false,\"err\":\"busy\",\"mode\":\"%s\"}", modeName(mode));
  }
}

static void selMove(int d) {
  if (mode == Mode::Idle) {
    sel = (sel + NPROD + d) % NPROD;
    R("{\"ok\":true,\"sel\":%u}", products[sel].number);
    emit("\"select\",\"item\":%u", products[sel].number);
  } else if (mode == Mode::NoCredit || mode == Mode::VendWait || mode == Mode::Done || mode == Mode::Notice) {
    doCancel();
  } else R("{\"ok\":false,\"err\":\"busy\",\"mode\":\"%s\"}", modeName(mode));
}

static void hexs(char *o, size_t n, const uint8_t *b, int len) {
  size_t p = 0;
  o[0] = 0;
  for (int i = 0; i < len && p + 3 < n; i++) p += snprintf(o + p, n - p, "%02X", b[i]);
}

static void handle(const Action &a) {
  R("{\"ok\":true}");
  switch (a.type) {
    case A_NEXT: selMove(+1); break;
    case A_PREV: selMove(-1); break;
    case A_SELECT:
      if (mode != Mode::Idle) R("{\"ok\":false,\"err\":\"busy\",\"mode\":\"%s\"}", modeName(mode));
      else if (a.a < 0 || a.a >= NPROD) R("{\"ok\":false,\"err\":\"bad_item\"}");
      else { sel = a.a; R("{\"ok\":true,\"sel\":%u,\"name\":\"%s\",\"price\":%u}", products[sel].number, products[sel].name, products[sel].cents); emit("\"select\",\"item\":%u", products[sel].number); }
      break;
    case A_BUY: doBuy(); break;
    case A_VEND_CASHLESS: {
      if (mode != Mode::Idle) { R("{\"ok\":false,\"err\":\"busy\",\"mode\":\"%s\"}", modeName(mode)); break; }
      if (a.a < 0 || a.a >= NPROD) { R("{\"ok\":false,\"err\":\"bad_item\"}"); break; }
      Cashless *c = (a.dev >= 0 && a.dev < 2) ? (Cashless *)devices[a.dev] : activeSession();
      if (!c && a.dev < 0) c = firstOnlineCashless();
      if (!c || !c->online) { R("{\"ok\":false,\"err\":\"reader_offline\"}"); break; }
      if (c->sess != Cashless::S_IDLE) { R("{\"ok\":false,\"err\":\"no_session\",\"hint\":\"send credit via app/RPC first, or use 'buy' to open the no-credit popup and wait\"}"); break; }
      sel = a.a;
      startCashlessVend(c, sel);
      R("{\"ok\":true,\"action\":\"vend_request\",\"dev\":\"%s\",\"item\":%u}", c->id, products[sel].number);
      break;
    }
    case A_CANCEL: doCancel(); break;
    case A_CASH: onCashIn(nullptr, a.a); R("{\"ok\":true,\"cash\":%lu}", (unsigned long)cashCents); break;
    case A_RESET:
      for (int i = 0; i < NDEV; i++)
        if (a.dev < 0 || a.dev == i) devices[i]->resetLink(0);
      R("{\"ok\":true,\"action\":\"reset\"}");
      break;
    case A_DEV_ENABLE: {
      MdbDevice *d = devices[a.dev];
      if (!a.a) d->resetLink(0);
      d->enabled = a.a;
      R("{\"ok\":true,\"dev\":\"%s\",\"enabled\":%s}", d->id, a.a ? "true" : "false");
      break;
    }
    case A_RAW: {
      uint8_t resp[40];
      int raw = 0;
      int r = mdb::transact(a.raw, a.rawN, resp, sizeof(resp), 200, &raw);
      char hx[90];
      hexs(hx, sizeof(hx), resp, raw);
      const char *rs = r == mdb::R_ACK ? "ack" : r == mdb::R_NONE ? "timeout" : r == mdb::R_NAK ? "nak" : r == mdb::R_BADCHK ? "bad_checksum" : "data";
      R("{\"ok\":%s,\"result\":\"%s\",\"resp\":\"%s\"}", r >= 0 ? "true" : "false", rs, hx);
      break;
    }
    case A_DISMISS:
      if (mode == Mode::Done || mode == Mode::Notice) setMode(Mode::Idle, 0);
      break;
    case A_SWAP:
      mdb::swapPins();
      for (auto *d : devices) d->resetLink(0);
      R("{\"ok\":true,\"tx\":%d,\"rx\":%d}", mdb::pinTx(), mdb::pinRx());
      break;
  }
  if (a.reply) xQueueOverwrite(replyQ, rep);
}

// ------------------------------------------------------------------ device callbacks
bool everOnline() { return sEverOnline; }

void onResetMiss(MdbDevice *d) {
  if (sEverOnline || !settings.autoSwap || d != &cl1) return;
  if (++resetMisses >= 6) {
    resetMisses = 0;
    mdb::swapPins();
    emit("\"pins_swapped\",\"tx\":%d,\"rx\":%d", mdb::pinTx(), mdb::pinRx());
  }
}

void onDeviceOnline(MdbDevice *d) {
  sEverOnline = true;
  emit("\"device_online\",\"dev\":\"%s\",\"addr\":%u,\"level\":%u,\"currency\":%u,\"scale\":%u,\"decimals\":%u,\"manuf\":\"%s\","
       "\"serial\":\"%s\",\"model\":\"%s\",\"version\":\"%04X\"",
       d->id, d->addr, d->level, d->currency, d->scale, d->decimals, d->manuf, d->serial, d->model, d->version);
  setToast(N_OK, "%s connected", d->label);
}

void onDeviceOffline(MdbDevice *d) {
  emit("\"device_offline\",\"dev\":\"%s\"", d->id);
  setToast(N_ERR, "%s disconnected", d->label);
  if (d == vendDev && (mode == Mode::VendWait || mode == Mode::Dispensing)) {
    vendDev = nullptr;
    notice(N_ERR, "READER OFFLINE", "MDB link lost\nduring the vend.", 3000);
  }
}

void onBeginSession(Cashless *c, uint16_t funds) {
  uint32_t cents = sessionCents(c);
  if (cents == 0xFFFFFFFF) {
    emit("\"begin_session\",\"dev\":\"%s\",\"funds\":%u,\"cents\":null", c->id, funds);
    setToast(N_OK, "Credit via app");
  } else {
    char m[20];
    money(m, sizeof(m), cents);
    emit("\"begin_session\",\"dev\":\"%s\",\"funds\":%u,\"cents\":%lu", c->id, funds, (unsigned long)cents);
    setToast(N_OK, "Balance %s", m);
  }
  if (mode == Mode::NoCredit && pendIdx >= 0) startCashlessVend(c, pendIdx);
}

void onSessionCancelReq(Cashless *c) {
  c->pComplete = true;
  emit("\"session_cancel_request\",\"dev\":\"%s\"", c->id);
  if (mode == Mode::VendWait && c == vendDev) notice(N_WARN, "SESSION CANCELLED", "Cancelled by reader.", 2500);
  else setToast(N_WARN, "Session cancelled");
}

void onVendApproved(Cashless *c, uint16_t amount) {
  emit("\"vend_approved\",\"dev\":\"%s\",\"amount\":%u", c->id, amount);
  if (mode == Mode::VendWait && c == vendDev) {
    setMode(Mode::Dispensing, settings.dispenseMs);
    emit("\"dispensing\",\"source\":\"%s\",\"item\":%u", c->id, products[pendIdx].number);
  } else {
    c->pFailure = true;  // approval we did not ask for: refuse it
    emit("\"warn\",\"msg\":\"unexpected vend_approved\"");
  }
}

void onVendDenied(Cashless *c) {
  emit("\"vend_denied\",\"dev\":\"%s\"", c->id);
  if (mode == Mode::VendWait && c == vendDev) {
    if (vendCancelSent) notice(N_INFO, "VEND CANCELLED", "Vend cancelled.", 2000);
    else notice(N_ERR, "VEND DENIED", "Insufficient funds or\ndeclined by reader.", 3000);
  }
}

void onSessionEnd(Cashless *c, bool readerCancel) {
  emit("\"%s\",\"dev\":\"%s\"", readerCancel ? "reader_cancelled" : "session_end", c->id);
  if (mode == Mode::VendWait && c == vendDev) notice(N_WARN, "SESSION ENDED", "Reader ended\nthe session.", 2500);
}

void onMalfunction(MdbDevice *d, uint8_t code) { emit("\"malfunction\",\"dev\":\"%s\",\"code\":%u", d->id, code); }

void onOutOfSequence(Cashless *c) {
  emit("\"out_of_sequence\",\"dev\":\"%s\"", c->id);
  if (c == vendDev && (mode == Mode::VendWait || mode == Mode::Dispensing)) {
    vendDev = nullptr;
    notice(N_ERR, "OUT OF SEQUENCE", "Reader requested\na reset.", 3000);
  }
}

void onCommandFailed(MdbDevice *d, const char *what) {
  emit("\"command_failed\",\"dev\":\"%s\",\"cmd\":\"%s\"", d->id, what);
  if (!strcmp(what, "vend_request") && mode == Mode::VendWait) notice(N_ERR, "MDB FAILURE", "No reader answer\nto VEND REQUEST.", 3000);
}

void onCashIn(MdbDevice *d, uint32_t cents) {
  cashCents += cents;
  char m[20];
  money(m, sizeof(m), cents);
  setToast(N_OK, "+ %s", m);
  emit("\"cash_in\",\"source\":\"%s\",\"cents\":%lu,\"total\":%lu", d ? d->id : "sim", (unsigned long)cents, (unsigned long)cashCents);
  if (mode == Mode::NoCredit && pendIdx >= 0 && cashCents >= products[pendIdx].cents) startCashVend(pendIdx);
}

// ------------------------------------------------------------------ trace
static void traceFn(const uint8_t *cmd, int n, const uint8_t *resp, int rn, int res) {
  if (!settings.trace) return;
  bool isPoll = n == 1 && (cmd[0] & 0x07) == 0x02 && (cmd[0] & 0xF8) != 0x08;
  bool trivial = (isPoll || (n == 1 && cmd[0] == 0x0B) || (n == 1 && cmd[0] == 0x33)) && res == mdb::R_ACK;
  bool absent = res == mdb::R_NONE && everOnline();
  if (settings.trace < 2 && (trivial || absent)) return;
  char c[80], r[90];
  hexs(c, sizeof(c), cmd, n);
  hexs(r, sizeof(r), resp, rn);
  emit("\"frame\",\"tx\":\"%s\",\"rx\":\"%s\",\"res\":%d", c, r, res);
}

// ------------------------------------------------------------------ bus task / API
static void publishView() {
  xSemaphoreTake(viewMux, portMAX_DELAY);
  View &v = view;
  v.mode = mode; v.modeT0 = modeT0; v.modeDur = modeDur;
  v.sel = sel; v.pendIdx = pendIdx; v.vendDev = devIdx(vendDev);
  v.cashVend = cashVend; v.vendCancelSent = vendCancelSent;
  v.cash = cashCents;
  Cashless *s = activeSession();
  if (!s && vendDev && vendDev->sess != Cashless::S_NONE) s = vendDev;
  v.sessDev = devIdx(s);
  v.sessFunds = s ? s->funds : 0;
  v.sessCents = sessionCents(s);
  for (int i = 0; i < NDEV; i++) {
    v.dev[i].enabled = devices[i]->enabled;
    v.dev[i].online = devices[i]->online;
    v.dev[i].step = devices[i]->step;
    v.dev[i].sess = devices[i]->kind == DevKind::Cashless ? ((Cashless *)devices[i])->sess : 0;
  }
  memcpy(v.noticeTitle, noticeTitle, sizeof(noticeTitle));
  memcpy(v.noticeText, noticeText, sizeof(noticeText));
  v.noticeKind = noticeKind;
  memcpy(v.toast, toast, sizeof(toast));
  v.toastT = toastT; v.toastKind = toastKind;
  v.tx = mdb::stats.tx; v.ok = mdb::stats.ok; v.timeout = mdb::stats.timeout; v.err = mdb::stats.err; v.vends = vendCount;
  v.pinTx = mdb::pinTx(); v.pinRx = mdb::pinRx();
  xSemaphoreGive(viewMux);
}

static void busTask(void *) {
  for (;;) {
    Action a;
    while (xQueueReceive(actQ, &a, 0) == pdTRUE) handle(a);
    uint32_t now = millis();
    machineTick(now);
    for (auto *d : devices)
      if (d->enabled && (int32_t)(now - d->nextTry) >= 0) d->tick(millis());
    publishView();
    vTaskDelay(pdMS_TO_TICKS(8));
  }
}

void savePrefs() {
  Preferences p;
  p.begin("vmc", false);
  for (int i = 0; i < NPROD; i++) {
    char k[4] = {'p', (char)('0' + i), 0};
    p.putUShort(k, products[i].cents);
  }
  p.putUInt("disp", settings.dispenseMs);
  p.putBool("cashrep", settings.cashSaleReport);
  p.end();
}

static void loadPrefs() {
  Preferences p;
  p.begin("vmc", true);
  for (int i = 0; i < NPROD; i++) {
    char k[4] = {'p', (char)('0' + i), 0};
    products[i].cents = p.getUShort(k, products[i].cents);
  }
  settings.dispenseMs = p.getUInt("disp", settings.dispenseMs);
  settings.cashSaleReport = p.getBool("cashrep", settings.cashSaleReport);
  p.end();
}

void begin() {
  loadPrefs();
  actQ = xQueueCreate(16, sizeof(Action));
  evtQ = xQueueCreate(32, 256);
  replyQ = xQueueCreate(1, sizeof(rep));
  viewMux = xSemaphoreCreateMutex();
  mdb::begin(17, 16);
  mdb::trace = traceFn;
  publishView();
  xTaskCreatePinnedToCore(busTask, "mdb_bus", 6144, nullptr, 5, nullptr, 0);
}

bool post(const Action &a) { return xQueueSend(actQ, &a, 0) == pdTRUE; }

bool call(Action a, char *out, size_t n, uint32_t waitMs) {
  char buf[sizeof(rep)];
  a.reply = true;
  xQueueReset(replyQ);
  if (!post(a)) { snprintf(out, n, "{\"ok\":false,\"err\":\"queue_full\"}"); return false; }
  if (xQueueReceive(replyQ, buf, pdMS_TO_TICKS(waitMs)) != pdTRUE) { snprintf(out, n, "{\"ok\":false,\"err\":\"timeout\"}"); return false; }
  strncpy(out, buf, n - 1);
  out[n - 1] = 0;
  return true;
}

void snapshot(View &v) {
  xSemaphoreTake(viewMux, portMAX_DELAY);
  v = view;
  xSemaphoreGive(viewMux);
}

bool nextEvent(char *out, size_t n) {
  char buf[256];
  if (xQueueReceive(evtQ, buf, 0) != pdTRUE) return false;
  strncpy(out, buf, n - 1);
  out[n - 1] = 0;
  return true;
}

}  // namespace vmc
