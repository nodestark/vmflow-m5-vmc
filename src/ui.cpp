// Vending machine look: product window on the left, control panel column on
// the right (LCD + A/B/C keys), delivery flap at the bottom, status bar on top.
#include "ui.h"
#include <M5Unified.h>

static M5Canvas cv(&M5.Display);
static uint32_t keyT[3] = {0, 0, 0};

static inline uint32_t RGB(uint8_t r, uint8_t g, uint8_t b) { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b; }

// palette (picked on the RGB332 grid so the 8-bit canvas renders it exactly)
static const uint32_t C_BLACK = RGB(0, 0, 0), C_WHITE = RGB(255, 255, 255);
static const uint32_t K_BODY = RGB(73, 0, 85), K_BODY_HI = RGB(146, 36, 170), K_BODY_LO = RGB(36, 0, 85);
static const uint32_t K_GLASS = RGB(0, 0, 85), K_GLASS_HI = RGB(0, 36, 170);
static const uint32_t K_SHELF = RGB(109, 109, 170), K_SHELF_HI = RGB(182, 182, 255), K_SPIRAL = RGB(182, 182, 170);
static const uint32_t K_YELLOW = RGB(255, 219, 0), K_ORANGE = RGB(255, 146, 0), K_RED = RGB(255, 36, 0);
static const uint32_t K_PANEL = RGB(146, 146, 170), K_PANEL_LO = RGB(73, 73, 85), K_PANEL_HI = RGB(219, 219, 255);
static const uint32_t K_LCD_BG = RGB(0, 36, 0), K_LCD_FG = RGB(0, 255, 0), K_LCD_DIM = RGB(0, 146, 0);
static const uint32_t K_ONLINE = RGB(0, 219, 0), K_OFFLINE = RGB(146, 36, 255), K_DISABLED = RGB(73, 73, 85);
static const uint32_t K_CARD = RGB(0, 0, 85), K_TEXT2 = RGB(182, 182, 255), K_GREY = RGB(146, 146, 146);
static const uint32_t K_PURPLE = RGB(146, 36, 255), K_GREEN = RGB(0, 182, 0), K_DKGREEN = RGB(0, 109, 0);

// geometry
static const int GX = 6, GY = 23, SW = 68, SH = 86;  // product grid
static const int FX = 6, FY = 200, FW = 206, FH = 36;  // delivery flap
static const int PX = 218;                             // control panel x
static const int CX = 24, CY = 30, CW = 272, CH = 164;  // alert card

void ui_begin() {
  // landscape: ILI9342 is 320x240 at rotation 0 (rotation 1 gives portrait on this unit)
  M5.Display.setRotation(1);
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(0);
  cv.setColorDepth(8);
  cv.createSprite(320, 240);
}

void ui_keyFlash(int k) {
  if (k >= 0 && k < 3) keyT[k] = millis();
}

static int S(float v, float s) { return (int)lroundf(v * s); }

static void moneyStr(char *o, size_t n, uint32_t cents, bool prefix = true) {
  if (prefix) snprintf(o, n, "$%lu.%02lu", (unsigned long)(cents / 100), (unsigned long)(cents % 100));
  else snprintf(o, n, "%lu.%02lu", (unsigned long)(cents / 100), (unsigned long)(cents % 100));
}

// ------------------------------------------------------------------ product art
static void icon(int k, int cx, int cy, float s) {
  switch (k) {
    case 0: {  // water bottle
      cv.fillRoundRect(cx - S(9, s), cy - S(12, s), S(18, s), S(30, s), S(5, s), RGB(0, 146, 255));
      cv.fillRect(cx - S(5, s), cy - S(18, s), S(10, s), S(7, s), RGB(0, 182, 255));
      cv.fillRoundRect(cx - S(6, s), cy - S(22, s), S(12, s), S(5, s), S(1, s), RGB(0, 73, 170));
      cv.fillRect(cx - S(9, s), cy - S(2, s), S(18, s), S(8, s), C_WHITE);
      cv.fillRect(cx - S(5, s), cy, S(10, s), S(3, s), RGB(0, 109, 255));
      cv.fillRect(cx - S(6, s), cy - S(9, s), S(2, s), S(6, s), RGB(146, 219, 255));
      cv.fillRect(cx - S(6, s), cy + S(7, s), S(2, s), S(8, s), RGB(146, 219, 255));
      break;
    }
    case 1: {  // soda can
      int w = S(20, s), h = S(32, s), x = cx - w / 2, y = cy - S(16, s);
      cv.fillRoundRect(x, y, w, h, S(3, s), RGB(219, 0, 0));
      cv.fillRect(x + S(1, s), y, w - S(2, s), S(3, s), RGB(182, 182, 170));
      cv.fillRect(x + S(1, s), y + h - S(3, s), w - S(2, s), S(3, s), RGB(146, 146, 170));
      cv.fillRect(x, cy - S(2, s), w, S(4, s), C_WHITE);
      cv.fillRect(x + w / 2, cy + S(2, s), w / 2, S(2, s), C_WHITE);
      cv.fillRect(x + S(3, s), y + S(5, s), S(2, s), h - S(10, s), RGB(255, 109, 85));
      break;
    }
    case 2: {  // juice box
      int w = S(22, s), h = S(28, s), x = cx - w / 2, y = cy - S(12, s);
      cv.fillTriangle(x, y, x + w - 1, y, cx, y - S(6, s), RGB(255, 182, 85));
      cv.fillRect(x, y, w, h, K_ORANGE);
      cv.fillRect(x, y, w, S(3, s), RGB(219, 109, 0));
      cv.fillRect(cx + S(4, s), y - S(14, s), S(2, s), S(12, s), C_WHITE);
      cv.fillRect(cx + S(4, s), y - S(14, s), S(6, s), S(2, s), C_WHITE);
      cv.fillCircle(cx, cy + S(5, s), S(6, s), K_YELLOW);
      cv.fillCircle(cx + S(4, s), cy - S(2, s), S(2, s), K_GREEN);
      break;
    }
    case 3: {  // chips bag
      int w = S(24, s), h = S(32, s), x = cx - w / 2, y = cy - S(16, s);
      cv.fillRoundRect(x, y + S(3, s), w, h - S(6, s), S(4, s), K_YELLOW);
      for (int i = 0; i < 4; i++) {
        int tx = x + i * w / 4;
        cv.fillTriangle(tx, y + S(4, s), tx + w / 4, y + S(4, s), tx + w / 8, y, K_YELLOW);
        cv.fillTriangle(tx, y + h - S(4, s), tx + w / 4, y + h - S(4, s), tx + w / 8, y + h, K_YELLOW);
      }
      cv.fillEllipse(cx, cy, S(8, s), S(6, s), RGB(219, 0, 0));
      cv.fillEllipse(cx, cy, S(5, s), S(3, s), K_ORANGE);
      cv.fillRect(x + S(3, s), y + S(6, s), S(2, s), h - S(12, s), RGB(255, 255, 170));
      break;
    }
    case 4: {  // chocolate bar
      int w = S(34, s), h = S(18, s), x = cx - w / 2, y = cy - h / 2;
      int foil = S(7, s);
      cv.fillRect(x, y, w, h, RGB(109, 36, 0));
      cv.fillRect(x + w - foil, y, foil, h, RGB(182, 182, 170));
      for (int i = 0; i < h; i += S(4, s) + 1) cv.drawFastVLine(x + w - 1, y + i, S(2, s), RGB(73, 73, 85));
      cv.fillRect(x, y + S(6, s), w - foil, S(6, s), RGB(219, 182, 0));
      for (int i = 1; i < 3; i++) cv.drawFastVLine(x + i * (w - foil) / 3, y, h, RGB(73, 0, 0));
      break;
    }
    default: {  // coffee cup
      int tw = S(22, s), bw = S(16, s), h = S(24, s), y = cy - S(10, s);
      cv.fillTriangle(cx - tw / 2, y, cx + tw / 2, y, cx - bw / 2, y + h, C_WHITE);
      cv.fillTriangle(cx + tw / 2, y, cx + bw / 2, y + h, cx - bw / 2, y + h, C_WHITE);
      cv.fillRect(cx - S(9, s), y + S(8, s), S(18, s), S(8, s), RGB(146, 73, 0));
      cv.fillRoundRect(cx - tw / 2 - S(1, s), y - S(4, s), tw + S(2, s), S(5, s), S(2, s), RGB(73, 36, 0));
      for (int k = -1; k <= 1; k++) {
        int sx = cx + k * S(5, s);
        cv.drawLine(sx, y - S(6, s), sx + S(2, s), y - S(10, s), K_GREY);
        cv.drawLine(sx + S(2, s), y - S(10, s), sx, y - S(14, s), K_GREY);
      }
      break;
    }
  }
}

// ------------------------------------------------------------------ pieces
static void statusBar(const vmc::View &v, uint32_t now) {
  cv.fillRect(0, 0, 320, 18, C_BLACK);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(middle_left);
  cv.setTextColor(RGB(182, 109, 255));
  cv.drawString("VMflow", 4, 9);
  cv.setFont(&fonts::Font0);
  cv.setTextColor(K_GREY);
  cv.drawString("VMC", 56, 10);
  for (int i = 0; i < vmc::NDEV; i++) {
    int x = 134 + i * 46;
    const vmc::DevView &d = v.dev[i];
    uint32_t c = !d.enabled ? K_DISABLED : d.online ? K_ONLINE : K_OFFLINE;
    bool initBlink = d.enabled && !d.online && d.step > 0 && ((now / 250) & 1);
    if (d.online) cv.drawCircle(x + 6, 9, 6, K_DKGREEN);
    if (!initBlink) cv.fillCircle(x + 6, 9, 4, c);
    else cv.drawCircle(x + 6, 9, 4, c);
    cv.setTextColor(d.enabled ? RGB(219, 219, 219) : K_DISABLED);
    cv.drawString(vmc::devices[i]->label, x + 14, 10);
  }
}

static bool productHidden(const vmc::View &v, int i, uint32_t now) {
  if (i != v.pendIdx) return false;
  if (v.mode == Mode::Done) return true;
  if (v.mode == Mode::Dispensing) return (now - v.modeT0) > v.modeDur * 55 / 100;
  return false;
}

static void slot(const vmc::View &v, int i, uint32_t now) {
  int col = i % 3, row = i / 3;
  int sx = GX + col * SW, sy = GY + row * SH;
  const Product &p = vmc::products[i];
  bool spinning = v.mode == Mode::Dispensing && i == v.pendIdx;
  float prog = spinning ? (float)(now - v.modeT0) / v.modeDur : 0;

  // spiral (rotates while vending)
  int ph = spinning && prog < 0.55f ? (now / 50) % 6 : 0;
  int y0 = sy + 50;
  for (int x = sx + 8 - 6 + ph; x < sx + SW - 14; x += 6) {
    if (x < sx + 6) continue;
    cv.drawLine(x, y0, x + 3, y0 + 6, K_SPIRAL);
    cv.drawLine(x + 3, y0 + 6, x + 6, y0, K_SHELF);
  }
  // shelf
  cv.fillRect(sx + 3, sy + 57, SW - 6, 3, K_SHELF);
  cv.drawFastHLine(sx + 3, sy + 57, SW - 6, K_SHELF_HI);

  if (!productHidden(v, i, now)) {
    int jig = (spinning && prog < 0.55f) ? (int)(sinf(now / 40.0f) * 2) : 0;
    int fwd = spinning ? (int)(prog / 0.55f * 4) : 0;
    icon(p.icon, sx + SW / 2 + jig, sy + 30 + fwd, 0.95f);
  }

  // price plate
  cv.fillRoundRect(sx + 5, sy + 63, SW - 10, 19, 3, C_BLACK);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(middle_left);
  cv.setTextColor(K_YELLOW);
  char b[12];
  snprintf(b, sizeof(b), "%u", p.number);
  cv.drawString(b, sx + 9, sy + 73);
  cv.setTextDatum(middle_right);
  cv.setTextColor(C_WHITE);
  moneyStr(b, sizeof(b), p.cents, false);
  cv.drawString(b, sx + SW - 9, sy + 73);

  bool selected = (v.mode == Mode::Idle) ? i == v.sel : i == v.pendIdx;
  if (selected) {
    uint32_t c = ((now / 300) & 1) ? K_YELLOW : K_ORANGE;
    cv.drawRoundRect(sx + 1, sy + 1, SW - 2, SH - 2, 6, c);
    cv.drawRoundRect(sx + 2, sy + 2, SW - 4, SH - 4, 5, c);
  }
}

static void flap(const vmc::View &v, uint32_t now);

static void cabinet(const vmc::View &v, uint32_t now) {
  cv.fillRect(0, 18, PX, 222, K_BODY);
  cv.drawFastVLine(0, 18, 222, K_BODY_HI);
  cv.drawFastVLine(PX - 1, 18, 222, K_BODY_LO);
  // glass
  cv.fillRoundRect(4, 21, 210, 177, 5, K_BODY_LO);
  cv.fillRect(5, 22, 208, 175, K_GLASS);
  for (int r = 1; r < 2; r++) cv.drawFastHLine(5, GY + r * SH - 1, 208, K_BODY_LO);
  for (int c = 1; c < 3; c++) cv.drawFastVLine(GX + c * SW - 1, 22, 175, RGB(0, 0, 170));
  // glass reflections (behind the products)
  cv.drawLine(150, 22, 120, 196, K_GLASS_HI);
  cv.drawLine(158, 22, 128, 196, K_GLASS_HI);
  cv.drawLine(40, 22, 20, 120, K_GLASS_HI);
  for (int i = 0; i < vmc::NPROD; i++) slot(v, i, now);

  // falling product
  if (v.mode == Mode::Dispensing && v.pendIdx >= 0) {
    float prog = (float)(now - v.modeT0) / v.modeDur;
    if (prog > 0.55f) {
      float t = min(1.0f, (prog - 0.55f) / 0.45f);
      int col = v.pendIdx % 3, row = v.pendIdx / 3;
      int x0 = GX + col * SW + SW / 2, ys = GY + row * SH + 30;
      int yf = FY + 14;
      icon(vmc::products[v.pendIdx].icon, x0, ys + (int)((yf - ys) * t * t), 0.95f);
    }
  }

  flap(v, now);
}

static void flap(const vmc::View &v, uint32_t now) {
  bool ready = v.mode == Mode::Done;
  uint32_t border = ready ? (((now / 250) & 1) ? K_ORANGE : K_YELLOW) : K_BODY_HI;
  cv.fillRoundRect(FX - 2, FY - 2, FW + 4, FH + 4, 7, K_BODY_LO);
  cv.fillRoundRect(FX, FY, FW, FH, 6, ready ? RGB(73, 36, 0) : C_BLACK);
  cv.drawRoundRect(FX, FY, FW, FH, 6, border);
  cv.drawFastHLine(FX + 6, FY + 4, FW - 12, ready ? RGB(146, 73, 0) : RGB(36, 36, 36));
  if (ready && v.pendIdx >= 0) {
    icon(vmc::products[v.pendIdx].icon, FX + 30, FY + 19, 0.7f);
    cv.setFont(&fonts::Font2);
    cv.setTextDatum(middle_left);
    cv.setTextColor(K_YELLOW);
    cv.drawString("TAKE YOUR PRODUCT", FX + 54, FY + 18);
  } else {
    cv.setFont(&fonts::Font0);
    cv.setTextDatum(middle_center);
    cv.setTextColor(RGB(109, 109, 109));
    cv.drawString("PUSH  -  TAKE HERE", FX + FW / 2, FY + 20);
  }
}

static void lcd(const vmc::View &v, uint32_t now) {
  const int X = 224, Y = 22, W = 92, H = 62;
  cv.fillRoundRect(X, Y, W, H, 4, C_BLACK);
  cv.fillRect(X + 3, Y + 3, W - 6, H - 6, K_LCD_BG);
  for (int y = Y + 4; y < Y + H - 3; y += 3) cv.drawFastHLine(X + 3, y, W - 6, RGB(0, 36, 0));
  char b[20];
  int lx = X + 7, rx = X + W - 7;

  if (v.mode == Mode::Dispensing) {
    cv.setFont(&fonts::Font2);
    cv.setTextDatum(top_left);
    cv.setTextColor(K_LCD_FG);
    cv.drawString("VENDING", lx, Y + 7);
    float prog = min(1.0f, (float)(now - v.modeT0) / v.modeDur);
    cv.drawRect(lx, Y + 28, W - 14, 9, K_LCD_FG);
    cv.fillRect(lx + 2, Y + 30, (int)((W - 18) * prog), 5, K_LCD_FG);
    cv.setFont(&fonts::Font0);
    cv.setTextColor(K_LCD_DIM);
    snprintf(b, sizeof(b), "#%u %d%%", v.pendIdx >= 0 ? vmc::products[v.pendIdx].number : 0, (int)(prog * 100));
    cv.drawString(b, lx, Y + 44);
    return;
  }
  if (v.mode == Mode::Done) {
    cv.setFont(&fonts::Font2);
    cv.setTextDatum(top_left);
    cv.setTextColor(((now / 400) & 1) ? K_LCD_FG : K_LCD_DIM);
    cv.drawString("TAKE YOUR", lx, Y + 8);
    cv.drawString("PRODUCT", lx, Y + 24);
    cv.setFont(&fonts::Font0);
    cv.setTextColor(K_LCD_DIM);
    cv.drawString("THANK YOU!", lx, Y + 44);
    return;
  }

  int idx = (v.mode == Mode::Idle || v.pendIdx < 0) ? v.sel : v.pendIdx;
  const Product &p = vmc::products[idx];
  cv.setFont(&fonts::Font0);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_LCD_DIM);
  cv.drawString("SEL", lx, Y + 6);
  cv.setTextDatum(top_right);
  cv.drawString("PRICE", rx, Y + 6);
  cv.setFont(&fonts::Font4);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_LCD_FG);
  snprintf(b, sizeof(b), "%u", p.number);
  cv.drawString(b, lx, Y + 15);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_right);
  moneyStr(b, sizeof(b), p.cents, false);
  cv.drawString(b, rx, Y + 20);

  for (int x = lx; x < rx; x += 3) cv.drawPixel(x, Y + 42, K_LCD_DIM);
  cv.setFont(&fonts::Font0);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_LCD_DIM);
  cv.drawString("CREDIT", lx, Y + 48);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_right);
  cv.setTextColor(K_LCD_FG);
  if (v.sessDev >= 0 && v.sessCents == 0xFFFFFFFF) snprintf(b, sizeof(b), "APP");
  else if (v.sessDev >= 0) moneyStr(b, sizeof(b), v.sessCents, false);
  else moneyStr(b, sizeof(b), v.cash, false);
  cv.drawString(b, rx, Y + 44);
}

static void key(int k, int y, const char *letter, const char *label, int arrow, uint32_t face, uint32_t faceHi, uint32_t now) {
  const int x = 225, w = 90, h = 38;
  bool pressed = now - keyT[k] < 160;
  int off = pressed ? 2 : 0;
  cv.fillRoundRect(x, y + 3, w, h, 8, K_PANEL_LO);
  cv.fillRoundRect(x, y + off, w, h - 1, 8, pressed ? faceHi : face);
  cv.drawFastHLine(x + 8, y + off + 2, w - 16, faceHi);
  int cy = y + off + h / 2;
  cv.fillCircle(x + 16, cy, 10, K_PANEL_HI);
  cv.drawCircle(x + 16, cy, 10, K_PANEL_LO);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(middle_center);
  cv.setTextColor(RGB(36, 0, 85));
  cv.drawString(letter, x + 16, cy + 1);
  int tx = x + 32;
  if (arrow) {
    int ax = x + 38;
    if (arrow < 0) cv.fillTriangle(ax - 5, cy + 3, ax + 5, cy + 3, ax, cy - 4, C_WHITE);
    else cv.fillTriangle(ax - 5, cy - 3, ax + 5, cy - 3, ax, cy + 4, C_WHITE);
    tx = x + 48;
  }
  cv.setTextDatum(middle_left);
  cv.setTextColor(C_WHITE);
  cv.drawString(label, tx, cy + 1);
}

static void panel(const vmc::View &v, uint32_t now) {
  cv.fillRect(PX, 18, 320 - PX, 222, K_PANEL);
  cv.drawFastVLine(PX, 18, 222, K_PANEL_LO);
  cv.drawFastVLine(PX + 1, 18, 222, K_PANEL_HI);
  const int screws[4][2] = {{222, 22}, {316, 22}, {222, 236}, {316, 236}};
  for (auto &s : screws) { cv.fillCircle(s[0], s[1], 2, K_PANEL_LO); cv.drawPixel(s[0], s[1], K_PANEL_HI); }
  lcd(v, now);

  const uint32_t KEY = RGB(36, 36, 85), KEY_HI = RGB(73, 73, 170);
  switch (v.mode) {
    case Mode::Idle:
      key(0, 90, "A", "PREV", -1, KEY, KEY_HI, now);
      key(1, 134, "B", "BUY", 0, K_DKGREEN, K_GREEN, now);
      key(2, 178, "C", "NEXT", 1, KEY, KEY_HI, now);
      break;
    case Mode::NoCredit:
    case Mode::VendWait:
      key(0, 90, "A", "CANCEL", 0, RGB(146, 0, 0), K_RED, now);
      key(1, 134, "B", "...", 0, K_PANEL_LO, K_GREY, now);
      key(2, 178, "C", "CANCEL", 0, RGB(146, 0, 0), K_RED, now);
      break;
    case Mode::Dispensing:
      key(0, 90, "A", "-", 0, K_PANEL_LO, K_GREY, now);
      key(1, 134, "B", "WAIT", 0, K_PANEL_LO, K_GREY, now);
      key(2, 178, "C", "-", 0, K_PANEL_LO, K_GREY, now);
      break;
    default:
      key(0, 90, "A", "BACK", 0, KEY, KEY_HI, now);
      key(1, 134, "B", "OK", 0, K_DKGREEN, K_GREEN, now);
      key(2, 178, "C", "BACK", 0, KEY, KEY_HI, now);
      break;
  }
  // coin + bill slots
  cv.fillRoundRect(230, 222, 26, 13, 4, K_PANEL_LO);
  cv.fillRoundRect(232, 224, 22, 9, 3, C_BLACK);
  cv.fillRect(242, 225, 2, 7, K_SPIRAL);
  cv.fillRoundRect(264, 224, 46, 10, 3, K_PANEL_LO);
  cv.fillRect(268, 228, 38, 2, C_BLACK);
  bool cashLed = v.cash > 0;
  cv.fillCircle(260, 229, 2, cashLed ? K_ONLINE : K_PANEL_LO);
}

static void toast(const vmc::View &v, uint32_t now) {
  if (!v.toast[0] || now - v.toastT > 2500) return;
  cv.setFont(&fonts::Font2);
  int w = cv.textWidth(v.toast) + 22;
  int x = 109 - w / 2, y = 26;
  uint32_t c = v.toastKind == N_ERR ? K_RED : v.toastKind == N_WARN ? K_ORANGE : v.toastKind == N_OK ? K_ONLINE : K_PURPLE;
  cv.fillRoundRect(x, y, w, 20, 10, C_BLACK);
  cv.drawRoundRect(x, y, w, 20, 10, c);
  cv.fillCircle(x + 10, y + 10, 3, c);
  cv.setTextDatum(middle_left);
  cv.setTextColor(C_WHITE);
  cv.drawString(v.toast, x + 17, y + 10);
}

// ------------------------------------------------------------------ alert cards
static void dim() {
  for (int y = 18; y < 240; y += 2) cv.drawFastHLine(0, y, 320, C_BLACK);
  for (int x = 0; x < 320; x += 2) cv.drawFastVLine(x, 19, 221, C_BLACK);
}

static void card(const char *title, uint32_t hdr, const char *right = nullptr) {
  cv.fillRoundRect(CX + 4, CY + 5, CW, CH, 10, C_BLACK);
  cv.fillRoundRect(CX, CY, CW, CH, 10, K_CARD);
  cv.fillRoundRect(CX, CY, CW, 28, 10, hdr);
  cv.fillRect(CX, CY + 18, CW, 10, hdr);
  cv.drawRoundRect(CX, CY, CW, CH, 10, hdr);
  cv.setFont(&fonts::FreeSansBold9pt7b);
  cv.setTextDatum(middle_left);
  cv.setTextColor(C_WHITE);
  cv.drawString(title, CX + 12, CY + 14);
  if (right) {
    cv.setFont(&fonts::Font2);
    cv.setTextDatum(middle_right);
    cv.drawString(right, CX + CW - 12, CY + 14);
  }
}

static void footer(const char *s) {
  cv.setFont(&fonts::Font0);
  cv.setTextDatum(bottom_right);
  cv.setTextColor(K_TEXT2);
  cv.drawString(s, CX + CW - 10, CY + CH - 6);
}

static void lines(const char *text, int x, int y, int lh, uint32_t color) {
  char buf[64];
  strncpy(buf, text, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_left);
  cv.setTextColor(color);
  char *save = nullptr;
  for (char *l = strtok_r(buf, "\n", &save); l; l = strtok_r(nullptr, "\n", &save), y += lh) cv.drawString(l, x, y);
}

static void productTitle(const Product &p, int x, int y) {
  char b[24];
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_YELLOW);
  snprintf(b, sizeof(b), "#%u %s", p.number, p.name);
  cv.drawString(b, x, y);
  cv.setFont(&fonts::FreeSansBold12pt7b);
  cv.setTextColor(C_WHITE);
  moneyStr(b, sizeof(b), p.cents);
  cv.drawString(b, x, y + 18);
}

static void spinner(int cx, int cy, int r, uint32_t now) {
  int head = (now / 90) % 10;
  for (int i = 0; i < 10; i++) {
    float a = i * 0.6283f - 1.5708f;
    int d = (head - i + 10) % 10;
    uint32_t c = d == 0 ? K_YELLOW : d == 1 ? K_ORANGE : d == 2 ? RGB(146, 73, 0) : RGB(36, 36, 85);
    cv.fillCircle(cx + (int)(cosf(a) * r), cy + (int)(sinf(a) * r), d < 3 ? 4 : 3, c);
  }
}

// phone with VMflow "pay" screen
static void phoneIcon(int x, int y, uint32_t now) {
  cv.fillRoundRect(x, y, 56, 92, 8, RGB(36, 36, 36));
  cv.drawRoundRect(x, y, 56, 92, 8, K_GREY);
  cv.fillRect(x + 5, y + 10, 46, 68, RGB(0, 0, 85));
  cv.fillRoundRect(x + 20, y + 4, 16, 3, 1, K_GREY);
  cv.fillCircle(x + 28, y + 85, 3, K_GREY);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_center);
  cv.setTextColor(C_WHITE);
  cv.drawString("VMflow", x + 28, y + 14);
  // pulsing signal arcs
  int ph = (now / 300) % 4;
  for (int i = 0; i < 3; i++) {
    uint32_t c = i < ph ? K_GREEN : RGB(36, 73, 36);
    cv.drawArc(x + 28, y + 62, 8 + i * 7, 6 + i * 7, 225, 315, c);
  }
  cv.fillCircle(x + 28, y + 62, 3, K_GREEN);
}

static void noCreditCard(const vmc::View &v, uint32_t now) {
  const Product &p = vmc::products[v.pendIdx];
  uint32_t left = v.modeDur > (now - v.modeT0) ? v.modeDur - (now - v.modeT0) : 0;
  char r[12];
  snprintf(r, sizeof(r), "%lus", (unsigned long)((left + 999) / 1000));
  card("NO CREDIT", K_PURPLE, r);
  phoneIcon(CX + 26, CY + 36, now);
  int tx = CX + 112;
  productTitle(p, tx, CY + 36);
  lines("Approve the payment\nin the VMflow app", tx, CY + 82, 16, K_TEXT2);
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_LCD_FG);
  char w[24] = "waiting for VMflow";
  int dots = (now / 350) % 4;
  for (int i = 0; i < dots; i++) strcat(w, ".");
  cv.drawString(w, tx, CY + 118);
  // countdown bar
  int bw = CW - 20;
  cv.fillRoundRect(CX + 10, CY + 136, bw, 8, 4, RGB(36, 0, 85));
  cv.fillRoundRect(CX + 10, CY + 136, max(8, (int)(bw * (float)left / v.modeDur)), 8, 4, K_PURPLE);
  footer("A / C  cancel");
}

static void vendWaitCard(const vmc::View &v, uint32_t now) {
  const Product &p = vmc::products[v.pendIdx];
  card(v.vendCancelSent ? "CANCELLING" : "PROCESSING", RGB(182, 146, 0));
  cv.fillCircle(CX + 56, CY + 88, 34, RGB(0, 0, 36));
  spinner(CX + 56, CY + 88, 24, now);
  icon(p.icon, CX + 56, CY + 88, 0.6f);
  int tx = CX + 112;
  productTitle(p, tx, CY + 38);
  char b[40];
  snprintf(b, sizeof(b), "Waiting for approval\nfrom reader %s", v.vendDev >= 0 ? vmc::devices[v.vendDev]->label : "");
  lines(b, tx, CY + 86, 16, K_TEXT2);
  footer("A / C  cancel");
}

static void doneCard(const vmc::View &v, uint32_t now) {
  const Product &p = vmc::products[v.pendIdx];
  card("PRODUCT RELEASED", K_GREEN);
  cv.fillCircle(CX + 56, CY + 90, 36, RGB(0, 73, 0));
  cv.drawCircle(CX + 56, CY + 90, 38, K_GREEN);
  icon(p.icon, CX + 56, CY + 92, 1.5f);
  int tx = CX + 112;
  cv.setFont(&fonts::Font2);
  cv.setTextDatum(top_left);
  cv.setTextColor(K_YELLOW);
  char b[24];
  snprintf(b, sizeof(b), "#%u %s", p.number, p.name);
  cv.drawString(b, tx, CY + 38);
  cv.setFont(&fonts::FreeSansBold12pt7b);
  cv.setTextColor(C_WHITE);
  cv.drawString("Take your", tx, CY + 58);
  cv.drawString("product", tx, CY + 82);
  lines("from the door below", tx, CY + 110, 16, K_TEXT2);
  if ((now / 300) & 1) {
    int ax = CX + CW / 2, ay = CY + CH - 16;
    cv.fillTriangle(ax - 9, ay - 5, ax + 9, ay - 5, ax, ay + 5, K_YELLOW);
  }
  footer("B  ok");
}

static void noticeCard(const vmc::View &v) {
  uint32_t c = v.noticeKind == N_ERR ? RGB(182, 0, 0) : v.noticeKind == N_WARN ? RGB(219, 109, 0) : v.noticeKind == N_OK ? K_GREEN : K_PURPLE;
  card(v.noticeTitle, c);
  int ix = CX + 50, iy = CY + 88;
  cv.fillCircle(ix, iy, 28, c);
  cv.drawCircle(ix, iy, 31, c);
  if (v.noticeKind == N_ERR) {
    for (int d = -2; d <= 2; d++) {
      cv.drawLine(ix - 12 + d, iy - 12, ix + 12 + d, iy + 12, C_WHITE);
      cv.drawLine(ix + 12 + d, iy - 12, ix - 12 + d, iy + 12, C_WHITE);
    }
  } else {
    cv.setFont(&fonts::FreeSansBold12pt7b);
    cv.setTextDatum(middle_center);
    cv.setTextColor(C_WHITE);
    cv.drawString(v.noticeKind == N_INFO ? "i" : "!", ix, iy + 1);
  }
  int nl = 1;
  for (const char *p = v.noticeText; *p; p++) if (*p == '\n') nl++;
  int ty = iy - ((nl - 1) * 18) / 2 - 8;
  lines(v.noticeText, CX + 96, ty, 18, C_WHITE);
  footer("B  ok");
}

// ------------------------------------------------------------------ frame
void ui_draw(const vmc::View &v) {
  uint32_t now = millis();
  cabinet(v, now);
  panel(v, now);
  statusBar(v, now);

  switch (v.mode) {
    case Mode::NoCredit: dim(); noCreditCard(v, now); break;
    case Mode::VendWait: dim(); vendWaitCard(v, now); break;
    case Mode::Done: dim(); flap(v, now); doneCard(v, now); break;
    case Mode::Notice: dim(); noticeCard(v); break;
    default: break;
  }
  if (v.mode == Mode::Idle || v.mode == Mode::Dispensing) toast(v, now);
  cv.pushSprite(0, 0);
}

// Raw RGB332 frame (320x240, 1 byte/pixel) as base64 over serial, for agents / docs.
bool ui_screenshot(Print &out) {
  const uint8_t *d = (const uint8_t *)cv.getBuffer();
  if (!d) return false;
  const size_t len = 320 * 240;
  static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  char q[257];
  size_t qn = 0;
  for (size_t i = 0; i < len; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < len ? d[i + 1] << 8 : 0) | (i + 2 < len ? d[i + 2] : 0);
    q[qn++] = T[(v >> 18) & 63];
    q[qn++] = T[(v >> 12) & 63];
    q[qn++] = i + 1 < len ? T[(v >> 6) & 63] : '=';
    q[qn++] = i + 2 < len ? T[v & 63] : '=';
    if (qn >= 256) { q[qn] = 0; out.print(q); qn = 0; }
  }
  q[qn] = 0;
  out.print(q);
  return true;
}
