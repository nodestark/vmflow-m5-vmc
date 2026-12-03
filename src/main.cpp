// VMflow VMC emulator for M5Stack Core (ESP32): MDB master with a vending
// machine UI and a line-based serial CLI (115200) for scripted / AI-agent tests.
//
// Wiring (direct GPIO to the VMflow board ESP32-S3):
//   M5 GPIO17 (TX) -> VMflow GPIO4 (MDB RX)
//   M5 GPIO16 (RX) <- VMflow GPIO5 (MDB TX)
//   GND shared.
//
// Serial protocol: one command per line. Every reply is one JSON line with
// "ok"; asynchronous events are JSON lines with "evt"; human text starts with '#'.

#include <M5Unified.h>
#include "mdb_bus.h"
#include "ui.h"
#include "vmc.h"

static vmc::Action act(uint8_t type, int32_t a = 0, int8_t dev = -1) {
  vmc::Action x{};
  x.type = type;
  x.a = a;
  x.dev = dev;
  return x;
}

static void out(const char *s) { Serial.println(s); }

static void outCall(const vmc::Action &a) {
  char buf[256];
  vmc::call(a, buf, sizeof(buf));
  out(buf);
}

// ------------------------------------------------------------------ JSON views
static void printStatus() {
  vmc::View v;
  vmc::snapshot(v);
  String s;
  s.reserve(1200);
  char b[200];
  const Product &p = vmc::products[v.sel];
  snprintf(b, sizeof(b), "{\"ok\":true,\"fw\":\"%s\",\"mode\":\"%s\",\"sel\":{\"idx\":%d,\"item\":%u,\"name\":\"%s\",\"price\":%u}",
           FW_VERSION, vmc::modeName(v.mode), v.sel, p.number, p.name, p.cents);
  s += b;
  if (v.pendIdx >= 0) snprintf(b, sizeof(b), ",\"pending_item\":%u", vmc::products[v.pendIdx].number);
  else snprintf(b, sizeof(b), ",\"pending_item\":null");
  s += b;
  if (v.mode != Mode::Idle) {
    uint32_t el = millis() - v.modeT0;
    snprintf(b, sizeof(b), ",\"mode_ms_left\":%lu", (unsigned long)(v.modeDur > el ? v.modeDur - el : 0));
    s += b;
  }
  if (v.mode == Mode::Notice) {
    snprintf(b, sizeof(b), ",\"notice\":\"%s\"", v.noticeTitle);
    s += b;
  }
  snprintf(b, sizeof(b), ",\"cash\":%lu", (unsigned long)v.cash);
  s += b;
  if (v.sessDev >= 0) {
    if (v.sessCents == 0xFFFFFFFF) snprintf(b, sizeof(b), ",\"session\":{\"dev\":\"%s\",\"funds\":%u,\"cents\":null}", vmc::devices[v.sessDev]->id, v.sessFunds);
    else snprintf(b, sizeof(b), ",\"session\":{\"dev\":\"%s\",\"funds\":%u,\"cents\":%lu}", vmc::devices[v.sessDev]->id, v.sessFunds, (unsigned long)v.sessCents);
  } else snprintf(b, sizeof(b), ",\"session\":null");
  s += b;
  snprintf(b, sizeof(b), ",\"vends\":%lu,\"pins\":{\"tx\":%d,\"rx\":%d},\"bus\":{\"tx\":%lu,\"ok\":%lu,\"timeout\":%lu,\"err\":%lu},\"devices\":[",
           (unsigned long)v.vends, v.pinTx, v.pinRx, (unsigned long)v.tx, (unsigned long)v.ok, (unsigned long)v.timeout, (unsigned long)v.err);
  s += b;
  for (int i = 0; i < vmc::NDEV; i++) {
    MdbDevice *d = vmc::devices[i];
    snprintf(b, sizeof(b), "%s{\"id\":\"%s\",\"label\":\"%s\",\"addr\":%u,\"enabled\":%s,\"state\":\"%s\"", i ? "," : "",
             d->id, d->label, d->addr, v.dev[i].enabled ? "true" : "false", d->stateName());
    s += b;
    if (v.dev[i].online) {
      snprintf(b, sizeof(b), ",\"level\":%u,\"currency\":%u,\"scale\":%u,\"decimals\":%u,\"manuf\":\"%s\",\"serial\":\"%s\",\"model\":\"%s\",\"version\":\"%04X\"",
               d->level, d->currency, d->scale, d->decimals, d->manuf, d->serial, d->model, d->version);
      s += b;
    }
    if (d->kind == DevKind::Cashless) {
      snprintf(b, sizeof(b), ",\"session\":\"%s\"", ((Cashless *)d)->sessName());
      s += b;
    }
    s += "}";
  }
  s += "]}";
  Serial.println(s);
}

static void printProducts() {
  String s = "{\"ok\":true,\"products\":[";
  char b[100];
  for (int i = 0; i < vmc::NPROD; i++) {
    const Product &p = vmc::products[i];
    snprintf(b, sizeof(b), "%s{\"idx\":%d,\"item\":%u,\"name\":\"%s\",\"price\":%u}", i ? "," : "", i, p.number, p.name, p.cents);
    s += b;
  }
  s += "]}";
  Serial.println(s);
}

static void printSettings() {
  char b[256];
  auto &st = vmc::settings;
  snprintf(b, sizeof(b), "{\"ok\":true,\"dispense_ms\":%lu,\"fail_next\":%s,\"cashsale\":%s,\"trace\":%u,\"autoswap\":%s}",
           (unsigned long)st.dispenseMs, st.failNext ? "true" : "false", st.cashSaleReport ? "true" : "false", st.trace,
           st.autoSwap ? "true" : "false");
  out(b);
}

static void printHelp() {
  static const char *h[] = {
      "# VMC emulator CLI - one command per line, JSON replies",
      "# status | products | settings | ping | help",
      "# select <item>          choose product (item number e.g. 12, or index 0-5)",
      "# next | prev            move selection (cancels popup/vend when busy)",
      "# buy [item]             same as key B: vend on open session, cash, or open SEM SALDO popup",
      "# vend_cashless <item> [cl1|cl2]   VEND REQUEST on an open cashless session",
      "# cancel                 cancel popup / vend, or end the open session",
      "# ok                     dismiss the current alert",
      "# cash <cents>           simulate coins/notes inserted (local only)",
      "# price <item> <cents>   change a product price (saved)",
      "# dev <cl1|cl2|coin|bill> on|off   enable/disable polling of an address",
      "# reset [dev]            restart MDB init (all devices or one)",
      "# swap                   swap TX/RX pins",
      "# mdb <hex bytes>        raw transaction, e.g. 'mdb 12' (mode bit + checksum auto)",
      "# btn a|b|c              press a key",
      "# screenshot             current frame, base64 RGB332 320x240",
      "# set dispense_ms <ms> | fail_next 1 | cashsale on|off | trace 0|1|2 | autoswap on|off",
      "# events: {\"evt\":...} device_online/offline begin_session no_credit vend_request vend_approved",
      "#         vend_denied dispensing dispensed session_end cash_in frame ...",
  };
  for (auto *l : h) out(l);
  out("{\"ok\":true}");
}

// ------------------------------------------------------------------ command dispatch
static bool isOn(const char *s) { return !strcasecmp(s, "on") || !strcmp(s, "1") || !strcasecmp(s, "true"); }

static int itemArg(const char *s) {
  if (*s == '#') s++;
  return vmc::productIndex(atoi(s));
}

static void pressKey(int k) {
  ui_keyFlash(k);
  M5.Speaker.tone(k == 1 ? 1600 : 1200, 25);
}

static void handleLine(char *line) {
  char *argv[24];
  int argc = 0;
  char *save = nullptr;
  for (char *t = strtok_r(line, " \t", &save); t && argc < 24; t = strtok_r(nullptr, " \t", &save)) argv[argc++] = t;
  if (!argc) return;
  char *cmd = argv[0];
  for (char *c = cmd; *c; c++) *c = tolower(*c);

  char b[200];
  if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) printHelp();
  else if (!strcmp(cmd, "status")) printStatus();
  else if (!strcmp(cmd, "products")) printProducts();
  else if (!strcmp(cmd, "settings") || !strcmp(cmd, "get")) printSettings();
  else if (!strcmp(cmd, "screenshot")) {
    Serial.print("{\"ok\":true,\"fmt\":\"rgb332\",\"w\":320,\"h\":240,\"data_b64\":\"");
    bool ok = ui_screenshot(Serial);
    Serial.println(ok ? "\"}" : "\",\"err\":\"no_buffer\"}");
  }
  else if (!strcmp(cmd, "ping")) { snprintf(b, sizeof(b), "{\"ok\":true,\"pong\":%lu}", (unsigned long)millis()); out(b); }
  else if (!strcmp(cmd, "select")) {
    if (argc < 2) { out("{\"ok\":false,\"err\":\"usage: select <item>\"}"); return; }
    int i = itemArg(argv[1]);
    if (i < 0) { out("{\"ok\":false,\"err\":\"bad_item\"}"); return; }
    outCall(act(vmc::A_SELECT, i));
  }
  else if (!strcmp(cmd, "next")) outCall(act(vmc::A_NEXT));
  else if (!strcmp(cmd, "prev")) outCall(act(vmc::A_PREV));
  else if (!strcmp(cmd, "buy")) {
    if (argc >= 2) {
      int i = itemArg(argv[1]);
      if (i < 0) { out("{\"ok\":false,\"err\":\"bad_item\"}"); return; }
      char r[256];
      vmc::call(act(vmc::A_SELECT, i), r, sizeof(r));
      if (!strstr(r, "\"ok\":true")) { out(r); return; }
    }
    outCall(act(vmc::A_BUY));
  }
  else if (!strcmp(cmd, "vend_cashless") || !strcmp(cmd, "vend")) {
    if (argc < 2) { out("{\"ok\":false,\"err\":\"usage: vend_cashless <item> [cl1|cl2]\"}"); return; }
    int i = itemArg(argv[1]);
    if (i < 0) { out("{\"ok\":false,\"err\":\"bad_item\"}"); return; }
    int d = -1;
    if (argc >= 3) {
      d = vmc::deviceIndex(argv[2]);
      if (d < 0 || d > 1) { out("{\"ok\":false,\"err\":\"bad_device\"}"); return; }
    }
    outCall(act(vmc::A_VEND_CASHLESS, i, d));
  }
  else if (!strcmp(cmd, "cancel")) outCall(act(vmc::A_CANCEL));
  else if (!strcmp(cmd, "ok") || !strcmp(cmd, "dismiss")) outCall(act(vmc::A_DISMISS));
  else if (!strcmp(cmd, "cash")) {
    int c = argc >= 2 ? atoi(argv[1]) : 0;
    if (c <= 0) { out("{\"ok\":false,\"err\":\"usage: cash <cents>\"}"); return; }
    outCall(act(vmc::A_CASH, c));
  }
  else if (!strcmp(cmd, "price")) {
    int i = argc >= 3 ? itemArg(argv[1]) : -1;
    int c = argc >= 3 ? atoi(argv[2]) : 0;
    if (i < 0 || c <= 0 || c > 65535) { out("{\"ok\":false,\"err\":\"usage: price <item> <cents>\"}"); return; }
    vmc::products[i].cents = c;
    vmc::savePrefs();
    snprintf(b, sizeof(b), "{\"ok\":true,\"item\":%u,\"price\":%d}", vmc::products[i].number, c);
    out(b);
  }
  else if (!strcmp(cmd, "dev")) {
    int d = argc >= 3 ? vmc::deviceIndex(argv[1]) : -1;
    if (d < 0) { out("{\"ok\":false,\"err\":\"usage: dev <cl1|cl2|coin|bill> on|off\"}"); return; }
    outCall(act(vmc::A_DEV_ENABLE, isOn(argv[2]), d));
  }
  else if (!strcmp(cmd, "reset")) {
    int d = -1;
    if (argc >= 2 && strcasecmp(argv[1], "all")) {
      d = vmc::deviceIndex(argv[1]);
      if (d < 0) { out("{\"ok\":false,\"err\":\"bad_device\"}"); return; }
    }
    outCall(act(vmc::A_RESET, 0, d));
  }
  else if (!strcmp(cmd, "swap")) outCall(act(vmc::A_SWAP));
  else if (!strcmp(cmd, "mdb") || !strcmp(cmd, "raw")) {
    vmc::Action a = act(vmc::A_RAW);
    for (int i = 1; i < argc; i++) {
      const char *h = argv[i];
      if (!strncasecmp(h, "0x", 2)) h += 2;
      size_t L = strlen(h);
      for (size_t k = 0; k < L && a.rawN < sizeof(a.raw); k += 2) {  // accepts "1300" or "13 00"
        char two[3] = {h[k], k + 1 < L ? h[k + 1] : (char)0, 0};
        a.raw[a.rawN++] = strtoul(two, nullptr, 16);
      }
    }
    if (!a.rawN) { out("{\"ok\":false,\"err\":\"usage: mdb <hex bytes>\"}"); return; }
    outCall(a);
  }
  else if (!strcmp(cmd, "btn")) {
    if (argc < 2) { out("{\"ok\":false,\"err\":\"usage: btn a|b|c\"}"); return; }
    char k = tolower(argv[1][0]);
    if (k == 'a') { pressKey(0); outCall(act(vmc::A_PREV)); }
    else if (k == 'b') { pressKey(1); outCall(act(vmc::A_BUY)); }
    else if (k == 'c') { pressKey(2); outCall(act(vmc::A_NEXT)); }
    else out("{\"ok\":false,\"err\":\"bad_key\"}");
  }
  else if (!strcmp(cmd, "set")) {
    if (argc < 3) { out("{\"ok\":false,\"err\":\"usage: set <key> <value>\"}"); return; }
    auto &st = vmc::settings;
    const char *k = argv[1], *val = argv[2];
    if (!strcmp(k, "dispense_ms")) st.dispenseMs = constrain(atoi(val), 300, 20000);
    else if (!strcmp(k, "fail_next")) st.failNext = isOn(val);
    else if (!strcmp(k, "cashsale")) st.cashSaleReport = isOn(val);
    else if (!strcmp(k, "trace")) st.trace = constrain(atoi(val), 0, 2);
    else if (!strcmp(k, "autoswap")) st.autoSwap = isOn(val);
    else { out("{\"ok\":false,\"err\":\"unknown_setting\"}"); return; }
    vmc::savePrefs();
    printSettings();
  }
  else {
    snprintf(b, sizeof(b), "{\"ok\":false,\"err\":\"unknown_command\",\"cmd\":\"%.40s\"}", cmd);
    out(b);
  }
}

static void pollSerial() {
  static char buf[200];
  static size_t n = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (n) {
        buf[n] = 0;
        handleLine(buf);
        n = 0;
      }
    } else if (n < sizeof(buf) - 1) buf[n++] = c;
  }
}

// ------------------------------------------------------------------ sounds on events
static void eventSound(const char *e) {
  if (strstr(e, "\"begin_session\"") || strstr(e, "\"cash_in\"")) M5.Speaker.tone(2000, 90);
  else if (strstr(e, "\"vend_approved\"")) M5.Speaker.tone(2500, 70);
  else if (strstr(e, "\"dispensed\"")) M5.Speaker.tone(3000, 160);
  else if (strstr(e, "\"vend_denied\"") || strstr(e, "\"vend_failure\"") || strstr(e, "\"credit_timeout\"")) M5.Speaker.tone(400, 300);
  else if (strstr(e, "\"no_credit\"")) M5.Speaker.tone(900, 80);
}

// ------------------------------------------------------------------ main
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Speaker.setVolume(70);
  ui_begin();
  vmc::begin();
  Serial.printf("# %s - type 'help'\n", FW_VERSION);
  Serial.printf("{\"evt\":\"boot\",\"fw\":\"%s\",\"board\":%d,\"lcd\":\"%dx%d\",\"rot\":%d,\"t\":%lu}\n", FW_VERSION,
                (int)M5.getBoard(), M5.Display.width(), M5.Display.height(), M5.Display.getRotation(), (unsigned long)millis());
}

void loop() {
  M5.update();
  if (M5.BtnA.wasClicked()) { pressKey(0); vmc::post(act(vmc::A_PREV)); }
  if (M5.BtnB.wasClicked()) { pressKey(1); vmc::post(act(vmc::A_BUY)); }
  if (M5.BtnC.wasClicked()) { pressKey(2); vmc::post(act(vmc::A_NEXT)); }
  if (M5.BtnB.wasHold()) { M5.Speaker.tone(800, 200); vmc::post(act(vmc::A_RESET)); }

  pollSerial();

  char e[256];
  while (vmc::nextEvent(e, sizeof(e))) {
    out(e);
    eventSound(e);
  }

  static uint32_t lastDraw = 0;
  if (millis() - lastDraw >= 50) {
    lastDraw = millis();
    vmc::View v;
    vmc::snapshot(v);
    ui_draw(v);
  }
  delay(2);
}
