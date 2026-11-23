# VMflow VMC emulator (M5Stack Core)

Turns an M5Stack Core (ESP32) into an MDB **VMC** (vending machine controller /
bus master) with a vending-machine UI, to bench-test VMflow cashless boards.

![Bench setup: M5Stack Core running the VMC emulator, wired to a VMflow cashless board](docs/bench-setup.jpg)

*Bench setup: the M5Stack Core (left) is the VMC, and the VMflow board (right, ESP32-S3 + SIM7080G) is the cashless reader on address 0x10 (`CL10` online).*

## Screenshots

| Idle | No credit (waiting for VMflow) | Vending |
|---|---|---|
| ![idle](docs/screenshots/idle.png) | ![no credit](docs/screenshots/no-credit.png) | ![vending](docs/screenshots/vending.png) |

| Product released | Notice |
|---|---|
| ![product released](docs/screenshots/product-released.png) | ![notice](docs/screenshots/notice.png) |

Captured from the device with the `screenshot` CLI command (RGB332 frame, upscaled 2x).

## Wiring (direct GPIO, 9600 baud, 3.3 V logic)

| M5Stack | VMflow board (ESP32-S3) |
|---|---|
| GPIO17 (TX) | GPIO4 (MDB RX) |
| GPIO16 (RX) | GPIO5 (MDB TX) |
| GND | GND |

TX/RX are auto-swapped at boot while nothing has answered yet (`set autoswap off` to disable).

## Build / flash

```bash
pio run -t upload        # /dev/ttyUSB0
```

## Bus model

`src/devices.*` holds one object per MDB address; the bus task (core 0) round-robins them:

| id | label | addr | status |
|---|---|---|---|
| `cl1` | CL10 | 0x10 | cashless #1, tested with the VMflow slave |
| `cl2` | CL60 | 0x60 | cashless #2 (same code, other address) |
| `coin` | COIN | 0x08 | coin changer: reset/setup/coin type/poll credit — not yet tested on hardware |
| `bill` | BILL | 0x30 | bill validator: reset/setup/bill type/escrow/poll credit — not yet tested on hardware |

Absent addresses are retried every 3 s. The status bar dots show each one: green online, purple offline, grey disabled.

## UI

- UI text in English; prices shown as `$x.xx` (cents, decimal point).

- Landscape 320x240: rotation 0 on this unit's ILI9342 (code falls back automatically if rotation 1 reports portrait; boot event shows `lcd`/`rot`).
- Product window (6 slots), delivery flap at the bottom, control column on the right (LCD + keys A/B/C).
- **A** previous · **B** buy · **C** next · hold **B** = MDB reset.
- **B** with an open cashless session sends VEND REQUEST. With enough cash it vends from cash. Otherwise it opens the **NO CREDIT** popup ("approve the payment in the VMflow app", countdown 60 s): when the VMflow reader opens a session (or cash arrives) the vend continues automatically and approval comes from VMflow.
- Alerts: NO CREDIT, PROCESSING (waiting for approval), PRODUCT RELEASED (+ lit flap), and notices (denied, cancelled, timeout, reader offline).

## Serial CLI (115200, for scripts / AI agents)

One command per line. Replies are one JSON line with `"ok"`; async events are JSON lines with `"evt"`; human text starts with `#`.

| command | effect |
|---|---|
| `status` | full state JSON (mode, selection, session, cash, devices, bus counters `tx`/`ok`/`timeout`/`err`) |
| `products` / `settings` / `ping` / `help` | info |
| `select <item>` | choose product by item number (11..23) or index (0..5) |
| `next` / `prev` | move selection (cancels when an alert is open) |
| `buy [item]` | key B: cashless vend, cash vend, or NO CREDIT popup |
| `vend_cashless <item> [cl1\|cl2]` | VEND REQUEST on an open session (`no_session` error otherwise) |
| `cancel` | cancel popup/vend, or end the open session (SESSION COMPLETE) |
| `ok` | dismiss alert |
| `cash <cents>` | simulate coins/notes (local only) |
| `price <item> <cents>` | change price (saved in NVS) |
| `dev <id> on\|off` | enable/disable an address |
| `reset [id]` | restart MDB init |
| `swap` | swap TX/RX |
| `mdb <hex…>` | raw transaction, e.g. `mdb 12` → `{"ok":true,"result":"ack","resp":"00"}` |
| `btn a\|b\|c` | press a key |
| `screenshot` | `{"fmt":"rgb332","w":320,"h":240,"data_b64":…}` (~9 s at 115200) |
| `set dispense_ms <ms>` · `fail_next 1` · `cashsale on\|off` · `trace 0\|1\|2` · `autoswap on\|off` | settings |

Events: `boot`, `device_online`, `device_offline`, `select`, `no_credit`, `credit_timeout`, `credit_cancel`,
`begin_session`, `vend_request`, `vend_approved`, `vend_denied`, `vend_timeout` (no answer in 30 s, VEND CANCEL sent),
`vend_cancel_sent`, `dispensing`, `dispensed`, `vend_failure`, `session_complete_sent`, `session_end`, `reader_cancelled`,
`session_cancel_request`, `cash_in`, `cash_refund`, `command_failed`, `out_of_sequence`, `malfunction`, `pins_swapped`,
`warn`, `frame` (with `trace`).

Bus counters: `timeout` counts polls with no reply (expected for absent addresses, retried every 3 s);
`err` counts NAKs and bad checksums only, so a non-zero rate there means a real wiring/timing problem.

Typical cashless flow:

```
> buy 12                      {"ok":true,"action":"no_credit","item":12}  (NO CREDIT popup)
  (payment approved in VMflow app)  {"evt":"begin_session","dev":"cl1",...}
                               {"evt":"vend_request","dev":"cl1","item":12,...}
                               {"evt":"vend_approved",...} {"evt":"dispensing",...} {"evt":"dispensed",...}
                               {"evt":"session_end","dev":"cl1"}
```

**Production caution:** the VMflow slave publishes `vend_success`, `vend_fail` and `sale` to the production MQTT.
That is why `cashsale` is off by default. `set fail_next 1` sends a real VEND FAILURE, so use it only on purpose.

**Opening the serial port may reboot the M5Stack** (CP2104 DTR/RTS auto-reset on Linux, even with DTR/RTS deasserted in pyserial).
Keep one connection open for the whole test session and wait for `{"evt":"boot"}` + `device_online` (~0.7 s) before sending commands.
