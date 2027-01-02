> The code of this repository was written by AI under human supervision, except the files that come from Linux (see
> [Licences](#licences)).

# Patches and wifi for KolibriOS

Fixes for problems in KolibriOS, and wifi with WPA2, which KolibriOS does not have. Nothing here is tied to one
computer model. [kolibrios-eeepc701](https://github.com/BitOne/kolibrios-eeepc701) uses it to make an image for the Asus Eee PC 701.
That repository also has a probe, to control KolibriOS from another computer.

| Folder | What it holds |
|---|---|
| [`patches`](patches/README.md) | Fixes for TCP, restart, slow disks, address requests, touchpads, the taskbar and the Intel screen driver |
| [`driver`](driver/README.md) | Wifi driver core, which works for any card, and the driver for Atheros AR5007EG |
| `app` | The Wifi window, and test programs |
| `assets` | The wifi icon |
| `tools` | Builders for each part, and card models for QEMU |
| `tests` | Tests in virtual machines |

The patches and the wifi do not depend on each other. You can use one without the other.

The wifi driver contains the code to join networks and encrypt. The rest of the system sees a normal network card.
The only real card supported now is the Atheros AR5007EG (AR2425, PCI `168c:001c`). [`driver/README.md`](driver/README.md)
explains how to add one.

## Status

Used on a real Eee PC 701 on 2026-12-30: joins a WPA2 home network by itself at start, driver load about 1%.
Joining a network stops all programs once for about 0.1 second. A second card in the same computer was only tested
in virtual machines, with a pretend card.

## Wifi

Open System panel, then Wifi. It is also in the menu, under Network. Choose your network, type the password, tick
"Remember on this disk" and click Connect.

The name and password are saved in `wifi.ini`, next to `kolibri.img`, and used at each start.
The password is plain text: anyone who has the disk can read it. Clear the box to delete the file.
Without the box, the settings are gone at power off. `kolibri.img` itself never gets the password.

The window looks for `kolibri.img` in the top folder, `/kolibri` or `/kolibrios` of USB disks first, then
internal disks. It does not write to other disks. The disk should be FAT32, the only type tested.
For a start without such a disk, `tools/set_wifi.py kolibri.img` puts the password inside the image.

### What works

- WPA2 with a password (AES), also on WPA/WPA2 mixed networks, and open networks.
- Hidden networks, channels 1 to 13, 2.4 GHz only, because the card has no 5 GHz radio.
- Reconnecting after the access point was away.

Not supported: WEP, WPA1 only, WPA3 only, 802.11n speeds, power saving, company logins (802.1X).

### If it does not work

Open the Wifi window and note the lines at the bottom.

| Message | Meaning |
|---|---|
| no wifi card found | The card is off or not in `driver/cards.ini`, or the driver did not load |
| not found, N networks in range | Wrong name, 5 GHz only, or no reception if N is 0 |
| security does not match | The network needs WPA3, WEP or WPA1. Allow WPA2 on the router |
| the password is probably wrong | Check it with the Show button. The keyboard layout matters |

If KolibriOS does not start at all, go back to your old image.

The last line shows the load of the driver, the interrupts per second, their causes as a number,
and the longest time one step of the driver has used. It helps to find the cause when the system is slow.

The screen stays at 640x480 if KolibriOS was started in a VGA mode. On the blue screen, choose a
video mode with 32 or 16 bits per pixel. The screen driver changes nothing if it finds a state it does not know.

## Build

You need the KolibriOS sources, commit `07c49623`, and the official `kolibri.img` of 2026-12-22. Other versions may
work, but the patches may not apply.

    git clone https://git.kolibrios.org/KolibriOS/kolibrios.git
    git -C kolibrios checkout 07c49623
    path/to/this/folder/build.sh kolibrios official-kolibri.img

`Dockerfile` lists the packages. The result is `dist/kolibri.img`. The boot screen shows a version that
ends in `-w` when the patched kernel runs.

## Changes to the official image

- Added: `/DRIVERS/ATH5K.SYS`, `/NETWORK/WIFI`, and `/SETTINGS/WIFIDRV.INI`, the list of known cards.
- Added: a Wifi entry in the System panel and in the Network menu, with a new icon in `ICONS32.PNG` and `ICONS18.PNG`.
- Added: a line in `AUTORUN.DAT` that starts `WIFI` with `auto`, to join the saved network.
- `/NETWORK/NETCFG`: knows the cards of `driver/cards.ini`.
- `/KERNEL.MNT`, `/@TASKBAR`, `/DRIVERS/VIDINTEL.SYS`, `/DRIVERS/PS2MOUSE.SYS`, `/DRIVERS/EHCI.SYS`, `/DRIVERS/UHCI.SYS`, `/NETWORK/@ZEROCONF`: the fixes of [`patches`](patches/README.md).

## Tests

`tests/unit.sh` runs on any PC with gcc. It checks the encryption and the 802.11 code.

The other tests run KolibriOS in QEMU, next to a second virtual machine with a Linux access point. They need:

- QEMU 10.1 with `tools/qemu/ath5k_ar2425.c` and `i915gm_panel.c` added to `hw/net`. They are models of the
  wifi card and of the Intel screen chip.
- Linux 6.12 built with `tests/ap/linux.config` and `tests/ap/linux.patch`. The patch is for the tests only. It allows
  channels 12 and 13, and avoids a race when the ath5k driver of Linux finishes sending.
- hostapd and a static busybox, packed by `tests/ap/build.sh`.
- The images made by `tests/build.sh`.

`tests/harness.py` shows where these files must be. Each test has its usage in its first lines.

## Licences

GPL version 2, see `LICENSE`, like KolibriOS and Linux. The files in `driver/ath5k`, and `ath.h`, `reg.h` and `hw.c`, come from
Linux 6.12.60 and keep the licence written in each file, mostly ISC. They are unchanged, except `debug.h`,
which is a short replacement.
