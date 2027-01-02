# Fixes for KolibriOS

These patches have nothing to do with wifi or the Eee PC. They fix problems in KolibriOS itself.
They apply to the KolibriOS sources of 2026-12-22, commit `07c49623`. Each file holds one fix as a commit with its
message, ready for a pull request (`arp-wait.patch` and `tcp-reassembly.patch` hold two commits):

    cd kolibrios
    git am --keep-cr .../patches/tcp-retransmit.patch

`patch -p1` works too. The `socket-*` patches change the same functions: apply them in the order of the table, after
`tcp-reassembly.patch` and `tcp-queue.patch`. The other patches do not depend on each other.

| Patch | Changes | Problem it fixes |
|---|---|---|
| `refused-connection.patch` | kernel, TCP | A refused connection crashes the program, then the system |
| `tcp-retransmit.patch` | kernel, TCP | A lost packet can block a connection for ever |
| `tcp-reassembly.patch` | kernel, TCP | Downloads are slow when packets get lost |
| `tcp-queue.patch` | kernel, TCP | The kernel drops packets that come fast |
| `tcp-output-lock.patch` | kernel, TCP | Uploads stop for about a second, again and again |
| `tcp-segment-size.patch` | kernel, TCP | Each full packet is 20 bytes too short |
| `socket-alloc-deadlock.patch` | kernel, sockets | The network stops for ever when two threads open connections at the same moment |
| `socket-free-list.patch` | kernel, sockets | Closing a connection can break the list of connections |
| `socket-queue-leak.patch` | kernel, sockets | The network stops for ever after enough UDP answers that no program reads |
| `socket-input-free.patch` | kernel, sockets | A received packet can use a socket that another thread just freed |
| `socket-process-end.patch` | kernel, sockets | The sockets of a killed program stay for ever |
| `socket-wait-terminate.patch` | kernel, sockets | Restart and shutdown hang while a program waits for the network |
| `arp-wait.patch` | kernel, ARP | The desktop freezes for ever when the router does not answer at the wrong moment |
| `hardware-reset.patch` | kernel, restart | Restart can hang on Intel machines |
| `ide-lba28-dma.patch` | kernel, IDE | Small disks are about ten times too slow |
| `dhcp-resend.patch` | `@ZEROCONF` | No network address if the first requests get no answer |
| `vidintel-panel.patch` | `VIDINTEL.SYS` | Wrong screen size on Intel 915GM and 945GM laptops |
| `synaptics-touchpad.patch` | `PS2MOUSE.SYS` | No scrolling on Synaptics touchpads |
| `usb-power-off.patch` | `EHCI.SYS`, `UHCI.SYS` | The machine stays on after Shutdown |
| `taskbar-layout-label.patch` | `@TASKBAR` | The taskbar shows the wrong keyboard layout after the start |

## refused-connection.patch

When a server refuses a TCP connection, the kernel frees the socket while `connect` still uses it. The program
crashes. About 3 seconds later the connect timer uses the freed memory too, and the main process of the kernel
crashes. The patch marks the socket as closed and lets the program free it. It also stops the connect timer in
every case.

Test: 200 refused connections and 2 that time out, then a normal connection (`tests/refused.py`).

## tcp-retransmit.patch

The kernel must send data again when no answer comes. This did not work, for three reasons:

- The waiting time `t_rxtcur` was never set.
- The timer was not started again when only a part of the data was confirmed.
- When the timer ended, `tcp_output` found nothing new to send, so it sent nothing.

One lost packet at the wrong moment was enough to block a connection. The patch sends again from the first byte
that is not confirmed. It waits twice as long after each attempt, and closes the connection after the
last one.

Test: screen copies over a connection that loses packets ([`tests/tcp_loss.py`](https://github.com/BitOne/kolibrios-eeepc701/blob/main/tests/tcp_loss.py) in kolibrios-eeepc701). Without the patch the connection stops
after 2 lost packets, at 0.3% and at 2% loss. With the patch it keeps working at 0.3%, 2% and 8%.

## tcp-reassembly.patch

When a packet was lost, the kernel threw away all the packets that came after it, and the other side had to send them
again. The patch keeps them until the lost one comes. It is not our work: it is the branch `kernel-tcp-reassembly-queue`
of the KolibriOS repository, by leency, which is not in the main branch yet.

Test: a download in QEMU with 2% of the packets lost goes from 75 to 773 KB/s.

## tcp-queue.patch

Another computer may send about 90 packets before it waits for an answer. The kernel had room for 50 and dropped the
others. The patch makes room for 200.

Test: a download in QEMU goes from 2.2 to 10.7 MB/s with `tcp-reassembly.patch`, and the kernel drops no packet.

## tcp-output-lock.patch

When a program gave the kernel more data than one packet can hold, the kernel unlocked the socket after the first
packet and sent the others without the lock. An answer that came at that moment ran the same code, and both
changed the position in the data. The connection then waited for the retransmission timer. The patch keeps the lock
until the last packet.

Test: on a real Eee PC 701, sending with writes of 8 KB went between 600 and 1700 KB/s, now it stays at about
2000 KB/s. The longest wait goes from 1.2 seconds to 0.02 second.

## tcp-segment-size.patch

The kernel counted the TCP header in the maximum size of the data, so each full packet was 20 bytes too short. The
patch leaves the header out. The kernel still limits the data to 1420 bytes, which the patch does not change.

Test: on a real Eee PC 701, full packets carry 1420 bytes of data instead of 1400.

## socket-alloc-deadlock.patch

`connect` locks the socket, then the list of sockets, to find a free port. `socket` locked the list, then the newest socket. Two threads could wait for each other for ever. After that every network call blocked, and the kernel dropped all received packets. The system and the Wi-Fi link looked fine.

`socket` does not need the lock of the other socket, because the lock of the list protects the links.

Test: eight threads open, connect and close UDP sockets. In QEMU the kernel without the patch lost its network within 30 seconds, two times out of two. With the patch three runs of 15 seconds passed.

## socket-free-list.patch

The comment of `socket_free` asked the callers to lock the list, but no caller did. `socket_free` now takes the lock itself, and removes the socket from the list before it frees anything.

This one comes from reading the code. The test above does not fail without it.

## socket-queue-leak.patch

A UDP socket keeps received packets in a queue until the program reads them. Closing the socket did not give them back. The kernel has 512 packet buffers. When all are lost, nothing can be received until a restart.

Test: a program sends a UDP packet, gets ten answers, and closes the socket without reading them. It uses one socket at a time. Without the patch a real Eee PC 701 lost its network in less than 20 seconds. In QEMU the number of free buffers fell from 448 to 0. With the patch it always comes back to 448.

## socket-input-free.patch

The input of UDP, ICMP, raw IP and PPPoE packets looked for the socket, released the lock of the list, and then used the socket. Another thread could free it in between. The list now stays locked until the packet is in the queue.

This one comes from reading the code. The tests do not fail without it.

## socket-process-end.patch

The kernel did not close the sockets of a program that crashed, was killed, or forgot to close them. The code was there but disabled, because of a deadlock. Each of these sockets kept up to 10 packet buffers. The kernel now closes them when the last thread of the program is gone.

Test in QEMU: start a program with ten threads that use the network, and kill it after about a second. Without the patch the network was dead after 8 to 24 times. With the patch it works after 75 times, and all buffers come back.

## socket-wait-terminate.patch

A program that waits for the network in `recv`, `accept` or `connect` could not be killed. Restart and shutdown wait for all programs to end, so they hung for ever. The desktop stayed on the screen. The thread can now be ended while it waits. The patch also stops the timer of an interrupted `connect`.

Test in QEMU: ten threads wait in `recv`, then the system restarts. Without the patch it was not back after 45 seconds. With the patch it is back after 7 seconds. The same restart with threads that wait in `connect`, and killing such programs, also work.

## arp-wait.patch

To send a packet the kernel needs the hardware address of the router. It asked for it once, then waited up to 20
seconds in a busy loop, in any thread:

- In the main loop of the system the wait never ended, because the same loop counts the time. The desktop froze.
- In a program the CPU was fully busy until the end of the wait.

The first commit asks again every 0.64 second and gives up after about 3 seconds. In the second commit, kernel threads
do not wait, and TCP sends the data again later. Programs sleep while they wait.

Test: QEMU on a Linux network interface that stops answering address requests. Without the patch the desktop is dead
and stays dead when the answers come back. With it the menu opens and the network works again after 2 to 3 seconds. The
CPU use of a program that calls a missing machine goes from 100% to 0%.

## hardware-reset.patch

The kernel often restarts with a jump into the BIOS. The devices are not reset, and some machines hang.
On Intel chipsets the patch first uses the reset control register, port `0xCF9`, which resets the whole machine.
Other machines restart as before.

Test: on a real Eee PC 701, and in QEMU ([`tests/reboot.py`](https://github.com/BitOne/kolibrios-eeepc701/blob/main/tests/reboot.py) in kolibrios-eeepc701).

## ide-lba28-dma.patch

The kernel used DMA only for disks with 48-bit addresses. Smaller and older disks, such as the 4 GB SSD of the Eee PC
701, have 28-bit addresses. The processor then copied all their data itself, two bytes at a time. The patch uses the DMA
commands for 28-bit addresses when DMA is enabled for the disk.

Test: on a real Eee PC 701, reading a file goes from 1.7 to 17.6 MB/s. In QEMU, reads and writes of many sizes give the
right data, with 48-bit addresses, with 28-bit addresses and without DMA.

## dhcp-resend.patch

`@ZEROCONF` computes the time since the last request with the wrong sign. It often stops asking after the
first requests get no answer. The patch corrects the sign.

Test: a DHCP server that starts late (`tests/late_dhcp.py`).

## vidintel-panel.patch

`VIDINTEL.SYS` gives up when the panel does not report its size, which is normal on small laptops. On 915GM
and 945GM the patch reads the size from the timing that the BIOS has set. It also finds out which pipe and
plane the BIOS uses. If the state is unknown, or the pixel size is not the one the kernel draws, it changes nothing.

Test: on a real Eee PC 701, which now runs at 800x480, and with a model of the chip in QEMU (`tests/panel.py`).

## synaptics-touchpad.patch

`PS2MOUSE.SYS` uses a Synaptics touchpad as a mouse without a wheel. If the touchpad can count fingers, the patch
reads the place of the finger instead and makes the mouse events from it:

- One finger moves the pointer.
- A tap is a click. A tap followed by a move is a drag.
- Two fingers scroll, up and down or sideways.

Other mice and touchpads work as before.

Test: `tests/touchpad.py` runs the code of the driver on Linux with made-up packets.
On a real Eee PC 701, scrolling with two fingers works.

## usb-power-off.patch

When the system stops, it tells each driver. The EHCI and UHCI drivers ignored this, so the USB controllers still ran
during the power off. On an Eee PC 701 the screen went black, but the machine and its backlight stayed on. The
drivers now stop their controllers. The OHCI and XHCI drivers have the same gap, they are not changed.

Test: a real Eee PC 701 switches off completely with the patched drivers. Without them it stays on. In QEMU both
controllers are stopped after Shutdown, and a restart works.

## taskbar-layout-label.patch

The taskbar drew the button of the keyboard layout before it loaded the layout set in `lang.ini`. With a start layout
that is not English, the button showed `En` until something else drew it again.

Test: start with `startlng = 5` (French). The button shows `Fr`.

## Known, not fixed

`accept` on a non-blocking socket with no waiting connection returns its result in the wrong registers
(`edx` and `ebp`, not `eax` and `ebx`). [`app/probe.c`](https://github.com/BitOne/kolibrios-eeepc701/blob/main/app/probe.c) in kolibrios-eeepc701 works around it.
