# Wifi drivers

A driver file has three parts:

| Part | Files | Role |
|---|---|---|
| Core | `core.c`, `core.h`, `kos.S` | Talks to KolibriOS: network packets, interrupts, the thread, the log, the settings |
| 802.11 | `net80211/` | Finds and joins networks, WPA2, encryption, speed choice |
| Card | `ath5k_card.c` and `ath5k/`, or `sim_card.c` | Moves frames to and from one kind of card, tunes its radio |

Only the card part changes from one driver to another. `sim_card.c` is the smallest example. It pretends to be a card
with one open network, and needs no radio.

## Add a card

1. Write `xxx_card.c` with a `const struct wifi_card card`. The functions are below.
2. In `Makefile`, add `XXX = xxx_card.c ...` and add `XXX` to `DRIVERS`. This makes `XXX.SYS`.
3. In `cards.ini`, add a line `vendor:device=XXX` for each PCI card, in lower case hexadecimal.
   The build puts this list in `NETCFG` and in the image, where the WIFI program reads it.
4. Give the file to `tools/make_image.sh`, and check that the image still has room.

The WIFI program needs no change. If the computer has cards for two drivers, it shows a button to change card.

## struct wifi_card

| Member | What it does |
|---|---|
| `service` | Name of the driver file without `.SYS`, in capitals |
| `name` | Name of the card, shown by the system |
| `attach` | Start the card and give its address. Returns 0 on success |
| `reset` | Start the card again on its current channel, and clear `need_reset`. Returns 0 on success |
| `irq` | Runs in the interrupt handler. Returns 1 if the card caused the interrupt, after silencing it |
| `irq_on` | Allow interrupts again |
| `events` | Handle the causes of the last interrupts. Returns them as bits, for the status line |
| `receive` | Report sent frames with `sta_tx_done`, give received frames to `sta_rx` |
| `room` | Number of frames that can be sent now |
| `calibrate` | Regular tuning, not called during a scan. Can be `NULL` |
| `tx` | Send one 802.11 frame at the given speeds |
| `set_channel` | Tune to a channel |
| `set_bss` | Use this access point: address, slot time, beacon interval |

All of them run in the driver thread, except `irq` and `attach`. The thread wakes up at each interrupt and at least
every 10 ms. A card sets `need_reset` when it needs a reset, and the core then calls `reset`.

`core.h` lists the helpers: PCI access, `map_registers`, `dma_pages`, `dma_address`, `now_ms`, `drv_log`.
Call `breathe` in long loops, so that programs do not wait. There is one card per driver, and memory from
`dma_pages` is never given back.

Limits of the 802.11 part: 2.4 GHz, speeds up to 54 Mbit/s, encryption done by the processor.

## Calls for programs

`wifi_api.h` has the numbers and structures. A program loads the driver with function 68.16 and calls it with 68.17.
A driver that does not use this core can also work with the WIFI program if it answers these calls.

| Call | Input | Output |
|---|---|---|
| `WIFI_VERSION` | | 32-bit version. The upper half must match |
| `WIFI_HOOK` | bytes 1, bus, device and function | Starts the card. Returns the network device number |
| `WIFI_STATUS` | | `struct wifi_status` |
| `WIFI_LOG` | | Last lines of the log, as text |
| `WIFI_CONFIG` | `struct wifi_config` | Joins a network. An empty password means an open network |
| `WIFI_LIST` | | Array of `struct wifi_net`. Returns their number |

All return -1 on an error. The fields of `wifi_status` from `load_permille` on are for finding problems.
A driver that does not measure them leaves them at 0, and the WIFI program hides that line.
