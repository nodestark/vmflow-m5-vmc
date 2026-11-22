#include "mdb_bus.h"
#include "driver/uart.h"

namespace mdb {

static const uart_port_t U = UART_NUM_2;
static int sTx = 17, sRx = 16;
static bool installed = false;

Stats stats = {0, 0, 0};
TraceFn trace = nullptr;

int pinTx() { return sTx; }
int pinRx() { return sRx; }

void begin(int tx, int rx) {
  sTx = tx;
  sRx = rx;
  if (installed) uart_driver_delete(U);
  uart_config_t c = {};
  c.baud_rate = 9600;
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_EVEN;
  c.stop_bits = UART_STOP_BITS_1;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_APB;
  uart_driver_install(U, 512, 0, 0, NULL, 0);
  uart_param_config(U, &c);
  uart_set_pin(U, sTx, sRx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  uart_set_line_inverse(U, 0);  // direct GPIO link to the reader: normal polarity
  gpio_pullup_en((gpio_num_t)sRx);
  installed = true;
}

void swapPins() { begin(sRx, sTx); }

static void write9(uint16_t v) {
  uint8_t b = v & 0xff;
  bool odd = __builtin_popcount(b) & 1;
  bool mode = v & MODE_BIT;
  uart_wait_tx_done(U, pdMS_TO_TICKS(50));
  // even parity bit = odd ? 1 : 0  -> pick the parity that yields the wanted 9th bit
  if (mode) uart_set_parity(U, odd ? UART_PARITY_EVEN : UART_PARITY_ODD);
  else      uart_set_parity(U, odd ? UART_PARITY_ODD : UART_PARITY_EVEN);
  uart_write_bytes(U, (const char *)&b, 1);
  uart_wait_tx_done(U, pdMS_TO_TICKS(50));
}

static int readResp(uint8_t *buf, int max, int firstMs) {
  int n = 0;
  while (n < max) {
    int got = uart_read_bytes(U, buf + n, 1, pdMS_TO_TICKS(n == 0 ? firstMs : 4));
    if (got <= 0) break;
    n++;
  }
  return n;
}

int transact(const uint8_t *cmd, int n, uint8_t *resp, int max, int timeoutMs, int *rawLen) {
  uart_flush_input(U);
  uint8_t chk = 0;
  for (int i = 0; i < n; i++) {
    chk += cmd[i];
    write9(i == 0 ? (cmd[i] | MODE_BIT) : cmd[i]);
  }
  write9(chk);
  stats.tx++;

  int r = readResp(resp, max, timeoutMs);
  int res;
  if (r == 0) res = R_NONE;
  else if (r == 1 && resp[0] == 0x00) res = R_ACK;
  else if (r == 1 && resp[0] == 0xFF) res = R_NAK;
  else if (r == 1) res = R_BADCHK;
  else {
    uint8_t s = 0;
    for (int i = 0; i < r - 1; i++) s += resp[i];
    res = (s == resp[r - 1]) ? r - 1 : R_BADCHK;
  }
  if (res > 0) write9(0x00);  // VMC ACK

  if (res >= 0) stats.ok++;
  else if (res == R_NONE) stats.timeout++;
  else stats.err++;
  if (rawLen) *rawLen = r;
  if (trace) trace(cmd, n, resp, r, res);
  return res;
}

}  // namespace mdb
