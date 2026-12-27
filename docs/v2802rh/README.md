# OpenWrt for the VSOL V2802RH (Realtek RTL9601D)

OpenWrt with Linux 6.18 for the **VSOL V2802RH**, a GPON ONU with two LAN ports, built on
the Realtek RTL9601D. It connects a fibre line to your router or PC, with GPON and OMCI in
open code, switching in hardware and settings in LuCI. It runs on a live GPON line with a
Nokia OLT.

The device is a **bridge**: PPPoE/IPoE, NAT, DHCP and the firewall belong on a router behind
it. What the OLT provisions, and how it authenticates an ONU, varies by ISP.

**Before you start:** the install replaces the stock firmware and its bootloader. The only
way back is a full backup of the flash, and the only way to write it to a board whose U-Boot
does not start is a CH341A programmer. The backup holds the identity and the laser
calibration of your unit: keep it private.

## Supported hardware

| | VSOL V2802RH |
| --- | --- |
| SoC | Realtek RTL9601D, one RLX5281 core at 300 MHz (MIPS, big-endian) |
| Memory | 32 MiB DDR2, 4 MiB SPI NOR (Zbit ZB25VQ32) |
| PON | GPON, Semtech GN25L95 laser driver, calibration from the factory data |
| Ethernet | LAN1 at 1 Gbit/s (internal PHY), LAN2 at 2.5 Gbit/s (Realtek RTL8221B) |
| Serial | UART, 115200 8N1, 3.3 V |

## Contents

- [Status](#status) and [How it works](#how-it-works)
- [Stock firmware compared](#stock-firmware-compared) and [Flash layout](#flash-layout)
- Installation: [Requirements](#requirements), [backup](#1-back-up-the-whole-flash),
  [U-Boot](#2-install-u-boot), [OpenWrt](#3-install-openwrt)
- [Configuration](#4-configuration), with the [VLANs](#vlans-read-this-first)
- [Updates](#updates), [Back to stock](#back-to-stock) and [Recovery](#recovery)
- [Diagnostics](#diagnostics) and [Building](#building)
- [Credits and license](#credits-and-license)

## Status

### Working

Tested on a board, the PON features on a line with a Nokia OLT.

| Feature | Notes |
| --- | --- |
| GPON registration and OMCI | Reaches O5 in about 9 s; Internet over the VLAN of the OLT, also with PPPoE |
| Hardware switching | The CPU stays at 0 to 1 % at 300 Mbit/s |
| Transparent and Tagged modes | One service VLAN, tagged by the router or by the ONU |
| VLAN table per port | LAN1 and LAN2 in different VLANs, the ONU reachable from both |
| LAN1 at 1G, LAN2 at 2.5G | DSA switch ports |
| Loop detection | Blocks one of the looped ports, frees it 30 s after the loop is gone |
| Broadcast limit | 256 frames per second and port |
| Fibre outage recovery | Forwards again about 6 s after the light is back, after outages of 5 s to 105 s |
| Power cut recovery | Comes back by itself, and so does a PPPoE session behind it |
| Optics | GN25L95 with the calibration of the unit; the laser can be switched off |
| Temperature sensors | SoC and optical module, in LuCI and `/sys`. The scale of the SoC sensor is not calibrated |
| U-Boot 2026.10 with its own SPL | TFTP boot and recovery on both LAN ports, boot menu |
| Boot from flash, `sysupgrade` | An update over SSH takes about 2 minutes and keeps the settings |
| MAC address | From the U-Boot environment; `pon0` uses the next one |
| LuCI | Overview, settings, LAN VLANs, MIB, diagnostics and PON mode pages |

### Implemented, needs testing

| Feature | What's missing |
| --- | --- |
| Install from the stock U-Boot | The steps have been run on one unit, from the U-Boot of this firmware |
| Back to stock, CH341A restore | Not run on a board |
| Long runs, OLT reboot | Tested for hours, not for days |
| OLTs of other vendors | The profiles exist, only a Nokia OLT was available |
| P-bit to GEM mapping | Needs a line with one GEM port per priority |
| Control by OLT mode, VLAN translation, upstream priority per port | Need traffic |
| Multicast | A stream floods to both LAN ports with the tag of the OLT. With IGMP snooping in the bridge, the switch limits it to the ports that asked. Not tried with IPTV |
| VEIP learning | Any slot, kept across reboots; needs a line that uses another one |
| Rate limits, MAC limits and ageing from the OLT | Need an OLT that sets them |
| DHCP limit | 256 frames per second and port |
| Dying gasp | Sent by the hardware; needs an OLT-side check |

### Not implemented

| Feature | Notes |
| --- | --- |
| QinQ | The classifier handles one 802.1Q tag; other rules are refused and listed |
| Multicast access lists and multicast tags from OMCI | Stored only |
| Vendor entities of VSOL, Huawei, ZTE, FiberHome and China Unicom OLTs | Stored and read back, but not applied |
| Some performance counters | Broadcast, undersize, oversize and frame size counts read 0 |
| EPON | The LuCI switch exists, the driver is GPON only |
| OMCI software download | |
| VoIP on the ONU | Voice passes through on its VLAN to a phone or router |
| Routing, firewall, IPv6, TR-069 | Left out on purpose: the ONU is a bridge |

### Measured performance

| Test | Result |
| --- | --- |
| Airtel, 300/300 plan, PC on LAN1 | 300 Mbit/s down, 299 Mbit/s up |
| LAN1 to LAN2, with the VLAN table | 941 Mbit/s |
| Power-on to the LAN ports | 28 s |
| Power-on to O5 | 30 s |
| Power-on to all services | 45 s |

The plan was the limit of the speed test. A gigabit line has not been measured.

## How it works

The switch of the SoC has the ports `lan1`, `lan2` and `pon0`, which Linux sees through DSA
and joins in the bridge `br-lan`. Traffic between them stays in the switch. Its classifier
puts each frame into the GEM port the OLT chose for its VLAN and priority, and adds or
changes the VLAN tag.

The CPU handles only the management of the ONU and the control messages:

- The xPON core in the kernel registers the ONU with the OLT (PLOAM, states O1 to O7) and
  keeps the tables of T-CONTs, GEM ports and VLAN rules.
- `omcid` answers the OMCI messages of the OLT and installs the services through the netlink
  family `pon`. It can restart without interrupting the traffic.
- `xpon-agent` connects both to ubus, LuCI and the command line tools.

Frames from the PON side that are addressed to the ONU itself are dropped in the kernel, so
the management can't be reached from there, without a firewall.

At power-on, SPL sets up the memory and starts U-Boot, which boots the kernel from the
`firmware` partition. The MAC address comes from the U-Boot environment, the GPON identity
and the laser calibration from the `factory` partition.

## Stock firmware compared

Stock details come from its V1.1.8 image, a V1.2.0 unit's OMCI dump and registers, and
flash backups. A web page in the image shows a feature is offered, not that it works.
"Not measured" means this project hasn't examined that behaviour on stock. What this
firmware does is described as implemented; see [Status](#status) for what is tested.

### Platform

| | Stock firmware | This firmware |
| --- | --- | --- |
| Base system | Closed RTOS, V1.1.8 or V1.2.0 on these units | OpenWrt, Linux 6.18, musl, LuCI |
| Bootloader | Realtek U-Boot 2011.12 | U-Boot 2026.10 with its own SPL |
| Source | Closed | All drivers and daemons are source |
| Management | Vendor web interface, Telnet, TR-069 | LuCI, ubus, SSH |
| Image | Vendor format, about 2.2 MiB | OpenWrt sysupgrade, about 3.5 MiB of the 3904 KiB limit |
| Updates | Vendor images | `sysupgrade`, settings kept |
| Clock | NTP | NTP |
| System log | Log page | `logread` |

### PON stack

| | Stock firmware | This firmware |
| --- | --- | --- |
| GPON activation and PLOAM | Closed | Open xPON core, with a log of what was refused |
| EPON | Pages present | Not supported by the driver |
| OMCI | Closed; `omcicli` | `omcid`, restartable, inspected with `omcictl` and LuCI |
| OLT interoperability | Not shown in its web pages | Auto detect, Nokia/ALCL, Huawei, ZTE, FiberHome, Dasan, Genexis, generic. Tested with Nokia only |
| Identity | Serial, PLOAM password, LOID, OMCI versions | Taken from the stock data, or set in LuCI |
| Service provisioning | Stored OMCI configuration plus the OLT's | Only what the OLT sends |
| OLT reboot request | Not measured | Refused by default, can be allowed |
| Software download from the OLT | Not measured | Not implemented |
| Optics | Stock calibration | The same per-unit GN25L95 calibration |
| Access from the PON side | Not measured | Dropped in the kernel, no firewall needed |

### OMCI MIB as seen by the OLT

ONU-created entities. Stock values are from a live V1.2.0 unit.

| Entity | Stock firmware | This firmware |
| --- | --- | --- |
| ONU2-G OMCC version | `0xA0` | `0xA0` by default, configurable |
| ANI-G T-CONTs | Not measured | 8 |
| PPTP Ethernet UNIs | 2 | 4 by default, configurable |
| VEIP | `0x0601` | `0x0601`, then the one the OLT refers to, or set in LuCI |
| ONU-G traffic management option | 2 | 0 by default, configurable |
| Private entities | Vendor `VsWan*` | Those of the OLT profile |

### Datapath

| | Stock firmware | This firmware |
| --- | --- | --- |
| Mode | Router or bridge | Bridge only |
| Forwarding | Vendor switch rules; the captured line forwarded one service | In the switch, from the rules the OLT provisions |
| Multiple VLAN services | Not measured | Yes, up to 96 classifier rows |
| LAN VLAN control | VLAN and port mapping pages | Simple modes or a per-port VLAN table |
| P-bit to GEM split | Not shown in its web pages | In hardware |
| VLAN translation | VLAN mapping page | One tag, for the OLT or set in LuCI |
| QinQ | Not shown in its web pages | Not supported |
| Loop detection | Off in the captured registers | On, blocks the port |
| Storm control | Not measured | Broadcast and DHCP, 256 frames per second and port |
| Multicast | IGMP proxy, MLD | Flooded; IGMP snooping possible, off by default |

### Diagnostics

| | Stock firmware | This firmware |
| --- | --- | --- |
| Tools | `omcicli`, vendor CLI, ping and traceroute pages | `omcictl`, `xpon-diag`, `xpon-report`, ping |
| OMCI capture | Log download page | On-demand trace |
| Provisioned services | Basic OMCI page | Full LuCI MIB views, with OLT-written objects marked |
| Bug report | - | One file, identifiers masked |
| Refused messages | - | `xpon-diag rejects`, with hints |

### In stock only

This firmware is a bridge by design, so a router behind it does these jobs: WAN (PPPoE,
DHCP, static), NAT, DMZ, port forwarding, routing, tunnels, DHCP server, DNS, UPnP,
firewall and DoS filters, ACLs, IP QoS. Also not carried over: TR-069, IGMP proxy, MLD,
port mirror, EPON, Telnet, and LED and reset button settings.

Neither firmware has VoIP. Voice passes through on its VLAN to a phone or router.

## Flash layout

| Partition | Offset | Size | Contents |
| --- | --- | ---: | --- |
| `u-boot` | `0x000000` | 172 KiB | SPL, and U-Boot from `0x7000` |
| `u-boot-env` | `0x02b000` | 4 KiB | U-Boot environment, with the MAC address |
| `factory` | `0x02c000` | 16 KiB | **Per-unit data:** copies of the stock settings and the optics calibration |
| `firmware` | `0x030000` | 3904 KiB | Kernel, rootfs, overlay |

The `factory` partition does not exist on a stock unit. Step 2 creates it from these
areas of the stock flash:

| In `factory` | From stock | Contents |
| --- | --- | --- |
| `0x0000` | `0x025000` | Device settings: MAC address, GPON serial, vendor and equipment ID |
| `0x1000` | `0x3f0000` | User settings: PLOAM password, software versions |
| `0x3c00` | `0x3e3030` | Laser calibration |

Linux keeps `u-boot` and `factory` read-only. Never write one unit's backup to
another: the calibration and identity belong to that unit.

## Requirements

- A 3.3 V USB-UART adapter, Ethernet cable and the normal power supply.
- A PC with a serial terminal and a TFTP server.
- A CH341A programmer with a SOIC-8 clip, for the fastest backup and for recovery.
- These images from the same build, in `bin/targets/realtek/rtl9601/`. All names start
  with `openwrt-realtek-rtl9601-vsol_v2802rh-`:
  - `u-boot-with-spl.bin`, the bootloader
  - `initramfs-kernel.bin`, for a test from RAM
  - `squashfs-sysupgrade.bin`, for the flash
  - `u-boot.img`, only for recovery over serial

Serial runs at **115200, 8N1, no flow control**; do not connect the adapter's VCC.
Press a key during the 3-second countdown to reach the prompt. It is `9601D#` in the
stock U-Boot and `U-Boot>` in that of this firmware.

## 1. Back up the whole flash

Do this before anything else, while stock is intact. Both methods produce the same
4194304-byte file. Keep it off the device and private: it holds the unit's serial,
MACs and calibration.

Do not take this backup from RAM-booted OpenWrt. If it finds a `rootfs_data`
partition its overlay setup could format it, and this has not been ruled out on an
untouched stock flash.

### Option A: CH341A (fastest)

A 4 MiB read typically takes about a minute, against 30 minutes over serial, and
needs no working firmware or bootloader. It is also the only recovery if U-Boot is
ever damaged.

**Wiring and safety**

- **Remove power and fibre.** Never clip onto a powered board.
- **Use 3.3 V.** Many black CH341A boards put about 5 V on the data lines even with
  the 3.3 V jumper set. Measure them, and use a 3.3 V modded board or adapter if so.
- Find the flash by reading its marking (`ZB25VQ32`), and line up clip pin 1 with
  the dot on the chip. A reversed clip can kill the chip.

| Pin | Signal | Pin | Signal |
| ---: | --- | ---: | --- |
| 1 | CS# | 8 | VCC |
| 2 | DO | 7 | HOLD# |
| 3 | WP# | 6 | CLK |
| 4 | GND | 5 | DI |

The programmer powers the board's 3.3 V rail through the clip, so the SoC can also
wake and hold the bus. If detection is unreliable, reseat the clip, or as a last
resort lift the chip's VCC pin or desolder it.

**Read it twice and compare:**

```sh
flashrom -p ch341a_spi
flashrom -p ch341a_spi -r v2802rh-a.bin
flashrom -p ch341a_spi -r v2802rh-b.bin
cmp v2802rh-a.bin v2802rh-b.bin && sha256sum v2802rh-a.bin
wc -c v2802rh-a.bin
```

Stop unless the files match and the size is exactly 4194304. Bad clip contact can
read back consistently wrong, so check that it isn't all `FF` or all `00`.

**If flashrom doesn't detect the chip:** flashrom 1.7 has no entry for the Zbit
ZB25VQ32 and can only use it through its generic SFDP detection, if the chip
answers that. Otherwise use a tool that accepts a manual chip choice, such as
NeoProgrammer or AsProgrammer, set to a 4 MiB 25-series part. The ID should read
`5E 40 16`. Don't force a different chip name for a write without first confirming
that a read matches the serial CRC below.

### Option B: serial from U-Boot (no programmer)

Read-only, about 30 minutes at 115200. Log the session to a file:

```bash
picocom -b 115200 --logfile v2802rh-dump.log /dev/ttyUSB0
```

Test a small read first. If it hangs, stop; don't try other addresses, because a
bad read can hang this chip.

```text
md.b b4000000 40
crc32 b4000000 400000
md.b b4000000 400000
```

Don't type during the dump. Note the CRC, then convert the log on the PC:

```bash
python3 -c "
import re,sys,zlib
out=bytearray()
for l in open(sys.argv[1],errors='ignore'):
    m=re.match(r'\s*([0-9a-f]{8}): ((?:[0-9a-f]{2} ){16})',l)
    if m and int(m[1],16)==0xb4000000+len(out): out+=bytes.fromhex(m[2])
assert len(out)==0x400000,len(out)
open(sys.argv[2],'wb').write(out); print('%08x'%zlib.crc32(out))
" v2802rh-dump.log v2802rh-full-backup.bin
```

It must print the same CRC as the board.

### Check any backup against the board

```text
crc32 b4000000 400000
```

```bash
python3 -c "import sys,zlib;print('%08x'%zlib.crc32(open(sys.argv[1],'rb').read()))" v2802rh-full-backup.bin
```

## 2. Install U-Boot

From here on the stock firmware no longer boots. Do not continue without a backup
that matches the CRC of the board. Keep the power on until the last check of this
step has passed.

### Save the per-unit data

At the `9601D#` prompt, collect the stock data in RAM and write it to the
`factory` partition:

```text
sf probe 0
mw.b 81000000 ff 4000
sf read 81000000 25000 1000
sf read 81001000 3f0000 2c00
sf read 81003c00 3e3030 400
sf erase 2c000 4000
sf write 81000000 2c000 4000
cmp.b 81000000 b402c000 4000
```

`cmp.b` must report that all 16384 bytes were the same. If not, repeat the erase and
write.

### Write the bootloader

Copy the image into the TFTP root under its full name and work out its size and CRC:

```bash
python3 -c "import sys,zlib;d=open(sys.argv[1],'rb').read();print('%x %08x'%(len(d),zlib.crc32(d)))" /srv/tftp/openwrt-realtek-rtl9601-vsol_v2802rh-u-boot-with-spl.bin
```

Load it, with `setenv ipaddr ...` and `setenv serverip ...` first if needed:

```text
tftp 81000000 openwrt-realtek-rtl9601-vsol_v2802rh-u-boot-with-spl.bin
crc32 81000000 ${filesize}
```

Stop unless the size and CRC match and the size is at most `21000`. Then:

```text
sf erase 0 21000
sf write 81000000 0 ${filesize}
cmp.b 81000000 b4000000 ${filesize}
```

Only run `reset` when `cmp.b` reports no difference. Otherwise, repeat the erase and
write from the same RAM copy.

On its first start, this U-Boot reads the MAC address from `factory` and saves it
in its environment. Linux has no network without it, so nothing has to be set by hand.

## 3. Install OpenWrt

U-Boot has the address `192.168.1.1` and expects the TFTP server at
`192.168.1.100`. Serve the images under their full names. Without a system in the
flash, it fetches and writes `squashfs-sysupgrade.bin` by itself, so press a key
during the countdown if you want to test first.

**Test from RAM.** This does not write a system to the flash:

```text
run boot_tftp
```

**Write to flash.** U-Boot checks the image, writes it and compares the result:

```text
run boot_tftp_write_production
```

If it reports no error, run `reset`. The first boot formats the overlay, which can
take a minute or two. Keep serial connected until it finishes.

Do not upload these images through the stock web interface.

## 4. Configuration

The default address is `http://192.168.1.1`, user `root` with no password. Set a
password first. If your router also uses `192.168.1.0/24`, change the ONU's address.
Keep an address in the ONU's subnet on your PC or router so you can reach it.

The GPON settings are under **PON -> GPON -> Settings**, those of the LAN side under
**PON -> GPON -> LAN VLANs**.

### Identity

Without a serial number in the settings, the ONU uses the identity of its stock
firmware from the `factory` partition: serial number, vendor and equipment ID, PLOAM
password and versions. Nothing has to be entered for the unit your ISP supplied.

To replace another ONT, enter its values under **Settings -> ONU Identity**. As soon as a
serial number is set there, the stock values are ignored. Enter only what your
ISP has authorized.

| Setting | What it does | When to set it |
| --- | --- | --- |
| GPON serial number | What the OLT registers the ONU by | If the ISP registered another serial |
| SLID / GPON password | PLOAM password | If the ISP uses one |
| LOID, LOID password | Logical ID in ONU-G | If the ISP authenticates by LOID |
| Vendor ID, equipment ID, hardware and software versions | Identity reported over OMCI | When the OLT checks these against the ONT being replaced |

Local files in `files/` are built into an image, so an image built with a
`files/etc/config/omci` carries that serial. Don't share such an image.

### VLANs: read this first

The OLT decides which VLANs exist on your line. These settings only decide how each
one reaches your equipment. **Work out the VLAN IDs first:** ask your ISP, read
**LAN VLANs -> VLAN scan**, or run `omcictl mib show 171`.

The labels describe who does the tagging, and they're easy to misread:

| LuCI label | On the ONU | Your equipment on that port |
| --- | --- | --- |
| **Transparent (router tags)** | Passes the tag unchanged | Sends and receives **tagged** frames |
| **Tagged (router untagged)** | Adds the tag towards the OLT, removes it towards you | Sends and receives **plain** frames |

Only one side may tag. If both do, the frame carries two tags and won't match the service
you meant it for.

Choose under **LAN VLANs -> VLAN control -> Control mode**. Only the selected mode
applies. The settings below the control mode are the same for both.

| | One service VLAN (simple) | VLAN table (per port) |
| --- | --- | --- |
| Use it for | One service, the same on both ports | Several services, or ports that differ |
| Forwarding | In the switch | In the switch |
| Management | Reached untagged on the LAN ports | In every VLAN with ONU (CPU) ticked |
| Risk | Low | You can lock yourself out, so keep serial handy |

### Simple mode

| Mode | ONU | Router or PC |
| --- | --- | --- |
| **Transparent** (what Automatic selects on this board) | Nothing to set | WAN on a VLAN device, for example `wan.<vid>` |
| **Tagged** | Set the VLAN ID, and the priority if the ISP asks | Plain WAN, no VLAN |
| **Control by OLT** | Nothing to set | Plain WAN if the OLT gives untagged traffic a VLAN; otherwise like Transparent |

- **Control by OLT** follows ME 171. If the OLT only provisions tagged traffic, the ONU
  stays transparent, and the router must tag. The switch carries out these rules itself,
  also those that translate a VLAN.
- **Tagged** is a VLAN of the bridge that both LAN ports use untagged. It replaces the
  rows of the VLAN table, and tagged frames of other VLANs do not pass.
- **VLAN scan** probes for DHCP and PPPoE replies and offers **Use tagged** or **Use
  transparent** on each result. It can't detect a service that uses a static address or
  IPv6 only, so no reply doesn't rule a VLAN out.

### VLAN table

Each row is one VLAN. This is the VLAN filtering of the Linux bridge (`bridge-vlan`
sections in `/etc/config/network`), which the switch does in hardware.

| Column | Choice | Meaning |
| --- | --- | --- |
| PON | Carried, or Not carried | Whether the VLAN goes to the OLT. Service VLANs must be Carried |
| LAN1, LAN2 | Not a member | The port doesn't get this VLAN |
| | Transparent (router tags) | Tagged on the cable. A port can carry many like this |
| | Tagged (router untagged) | Plain on the cable. **One VLAN per port** |
| ONU (CPU) | Ticked | The ONU can be reached in this VLAN. At least one VLAN needs it |

For example, with internet on VLAN 100 for a plain router on LAN1, and a router on
LAN2 that tags for itself:

| VLAN | ONU (CPU) | LAN1 | LAN2 | PON |
| --- | --- | --- | --- | --- |
| 100 | Ticked | Tagged | Transparent | Carried |

A port reaches the ONU in each of its VLANs that has ONU (CPU) ticked: with plain frames
in the VLAN set to Tagged, and with a tag in the others. In the example, LAN1 reaches it
with plain frames and LAN2 with VLAN 100. This also works when each port is Tagged into a
different VLAN. The address of the ONU is on the bridge `br-mgmt`, which joins these VLANs
without forwarding between them. The ONU can't be reached from the PON side in any VLAN.

If the table is empty, saving adds VLAN 1 as Tagged on both LAN ports, so that the ONU
stays reachable. LuCI undoes the change if it can't reach the ONU afterwards.

### Priority and translation

| Setting | What it does |
| --- | --- |
| LAN1, LAN2 upstream priority | Replaces the 802.1p priority of what this port sends to the OLT |
| Network VLAN:LAN VLAN | Gives a VLAN of the network another ID on the LAN, for example `100:10` |

An untagged frame has priority 0. If the OLT has one GEM port per priority, it uses
the one for priority 0. Keep multicast snooping off on `br-lan`.

### Setting up what's behind the ONU

**Router:**

| ONU port | Router WAN |
| --- | --- |
| Transparent | VLAN device on WAN (`wan.<vid>`), with PPPoE, DHCP or static on it. One device per VLAN |
| Tagged | Plain `wan`, with PPPoE, DHCP or static on it |

Put extra services such as voice on their own interface with no default route, in
their own firewall zone, with static routes to the ISP's servers if needed. If the
router shapes traffic on the port, one queue covers all VLANs on it.

**Reaching the ONU from the router:** in simple mode management is untagged, so give the
plain `wan` device of the router an address in the ONU's subnet. With the VLAN table,
use a VLAN with ONU (CPU) ticked, tagged or plain as set for the port.

**Managed switch between the ONU and your devices:**

| Switch port | Setting |
| --- | --- |
| To a Transparent ONU port | Tagged member of each VLAN (trunk) |
| To a Tagged ONU port | Untagged member of one local VLAN, with PVID the same |
| To a router or PC that tags | Tagged member of its VLANs |
| To a device that doesn't tag | Untagged member of one VLAN, with PVID the same |
| Management, ONU untagged | Untagged on the ONU port in a separate local VLAN, kept apart from the service VLANs |

**IP phone or other single-service device:** either the switch port is untagged with
that VLAN as PVID and the phone stays untagged, or the port is tagged and the phone
tags. Don't do both.

**PC:** plain NIC on a Tagged port. For a Transparent port, create a VLAN interface
on the NIC.

### Other GPON settings

**Settings -> Agent.** Defaults suit almost every line.

| Setting | What it does | Change it when |
| --- | --- | --- |
| Enable OMCI Agent | Runs OMCI | Leave on, unless you're debugging |
| Permissive Mode | Accepts OLT behaviour outside G.988 where a workaround exists | Try off only if a workaround misbehaves |
| Acknowledge Unsupported OMCI Messages | Answers success for unsupported requests | An OLT stalls on an unsupported ME |
| Allow OLT-Initiated Reboot | Lets the OLT reboot the ONU | The ISP needs remote reboots |
| Optical Transmitter | Off turns the laser off, and the ONU only receives | Measuring the signal of a fibre |
| OLT Interoperability Profile | Workarounds for the vendor of the OLT; Auto follows what the OLT reports | Auto picks the wrong vendor |

**Settings -> Advertised Capabilities.** These change what the OLT is told and leave the hardware as
it is. Set them only to match an ONT you're replacing or an ISP's instruction.

| Setting | What it does |
| --- | --- |
| OMCC version | OMCI version in ONU2-G. Some OLTs expect that of the ONT being replaced |
| Traffic Management Option | Priority, rate, or both. Doesn't enable shaping |
| DBA Status Reporting | On sends DBRu reports. Turn off only if upstream allocation misbehaves |
| ONU Type | SFU, HGU and so on |
| UNI Count | UNIs advertised. It doesn't add ports |
| VEIP Slot | Auto starts with slot 6 and follows the OLT. Fix it only if the OLT rejects the uploaded slot |

### Clock

The ONU has no default route, so its NTP server must be on its own subnet, usually
the router, with UDP 123 allowed from the ONU in the router's firewall. Set the server
under **System -> System -> Time Synchronization**.

### Connect the fibre

```sh
omcictl status
xpon-diag state
xpon-diag rejects
```

`xpon-diag state` should show the ONU in O5, the OMCI channel and, once the OLT has
provisioned the line, T-CONTs, GEM ports and VLAN rules. `xpon-diag rejects` lists what the
OLT or the ONU refused, with hints. A few refusals of optional entities are normal if the
line works.

**PON -> GPON -> Overview** shows the received power. The rated limit of the receiver is
-27 dBm. A value close to it works, but leaves no reserve for a worse splice or a bent
fibre.

## Updates

From a PC, with the address of your ONU:

```sh
scp -O openwrt-realtek-rtl9601-vsol_v2802rh-squashfs-sysupgrade.bin root@192.168.1.1:/tmp/sysupgrade.bin
```

On the ONU:

```sh
sysupgrade -T /tmp/sysupgrade.bin
sysupgrade /tmp/sysupgrade.bin
```

Use `-n` for clean settings, and don't use `-F`.

To update U-Boot, serve its `u-boot-with-spl.bin` over TFTP and run this at the
`U-Boot>` prompt:

```text
run boot_tftp_write_uboot
```

Run `reset` only if it reports no difference.

## Back to stock

**This procedure is untested on this board.** The install replaces the bootloader and
parts of the stock data, so the whole flash has to be restored, from **this unit's**
backup.

### From U-Boot

Copy the backup into the TFTP root as `v2802rh-full-backup.bin`. Disconnect the fibre,
then at the `U-Boot>` prompt:

```text
tftpboot 0x81000000 v2802rh-full-backup.bin
crc32 0x81000000 0x400000
```

Stop unless the size is 4194304 bytes and the CRC is that of the backup. Then:

```text
sf probe
sf update 0x81000000 0 0x400000
cmp.b 0x81000000 0xb4000000 0x400000
```

`cmp.b` must report no difference before you run `reset`. If it does, keep the power on
and write again. Remove the backup from the TFTP root afterwards: it holds the unit's
identity.

### With a CH341A

Use this if U-Boot won't start. Power off, clip on, then write the full backup and let
flashrom verify:

```sh
flashrom -p ch341a_spi -w v2802rh-full-backup.bin
```

## Recovery

| Symptom | What to do |
| --- | --- |
| OpenWrt won't boot | Hold the reset button at power-on. U-Boot then fetches the sysupgrade image over TFTP and writes it, until it succeeds |
| No network but serial works | Run `firstboot -y && reboot` in the console, or write the image again from U-Boot |
| Linux has no Ethernet at all | Run `printenv ethaddr` in U-Boot. If it is missing, run `eraseenv` and `reset` |
| SPL starts but U-Boot doesn't | Hold `y` in the terminal at power-on and send `u-boot.img` over YMODEM |
| Nothing on serial | Check the wiring, then write the full backup with a CH341A |
| Not registering, or no OMCI | Run `xpon-diag state` and `xpon-diag rejects`, and send an `xpon-report` |

If a check after a write fails, keep the power on and the serial session open. The RAM
copy is still good to write again.

## Diagnostics

```sh
xpon-report            # one masked file for bug reports
xpon-diag state
xpon-diag rejects
omcictl status
omcictl mib show 171
```

The refusals and the state are also under **PON -> Diagnostics** in LuCI, and the OMCI
entities under **PON -> GPON -> MIB**.

Reports mask serials and passwords, but check them before sharing. The decoded trace of
every PLOAM and OMCI message needs the kernel module `kmod-xpon-diag`, which is not in the
image. The ONU has no package manager, so set `CONFIG_PACKAGE_kmod-xpon-diag=y` and build
an image with it. Run `xpon-diag` without arguments for its commands.

## Building

On an OpenWrt build host:

```sh
git clone -b vsol-rtkpon https://github.com/AliLostInTheDark/openwrt-rtkpon.git
cd openwrt-rtkpon
./scripts/feeds update -a
./scripts/feeds install -a
cp docs/v2802rh/vsol-v2802rh.diffconfig .config
make defconfig
make -j"$(nproc)"
```

The images are in `bin/targets/realtek/rtl9601/`. The first build also builds the
toolchain for the RLX5281 core. Save any existing `.config` first. Don't publish
factory backups, logs with serials or images built with private settings in `files/`. To
keep the user and host name of your PC out of an image, set `CONFIG_KERNEL_BUILD_USER` and
`CONFIG_KERNEL_BUILD_DOMAIN`.

## Credits and license

Based on OpenWrt, Linux and LuCI.

The `rtl9601` target builds on the `realtek` target of OpenWrt and its `rtl960x`
drivers. The xPON core and the GN25L95 driver come from the Airoha community tree of
[@Sirherobrine23](https://github.com/Sirherobrine23) (**Matheus Sampaio Queiroga**), with
work by **idiazraz**, **Cristian Papa**, **Ifran Ali**, **Gia Nguyen**, **AK Sharma** and
**Adilov Rustam**. The GPON activation is written for this tree, with
[odi-oss](https://github.com/AndreZiviani/odi-oss) by **Andre Ziviani** as a reference for
how OLTs behave in the field.

The board was first brought up on the OpenWrt port by **Herman Brule**
([@alphaonex86](https://github.com/alphaonex86),
[alphaonex86/openwrt](https://github.com/alphaonex86/openwrt)), with the RTL8221B PHY reset
and SerDes handling and the LAN configuration by **yesrab**
([@yesrab](https://github.com/yesrab)).

The `xpon-agent` and `luci-app-xpon` packages descend from the original Airoha GPON
OMCI packages by [@Sirherobrine23](https://github.com/Sirherobrine23) (**Matheus
Sampaio Queiroga**).

The optical power gauges, activation stages, apply-cost badges, line status in the
header and diagnostic report download on the GPON pages follow ideas from
[odi-ui](https://github.com/AndreZiviani/odi-ui) by
[@AndreZiviani](https://github.com/AndreZiviani) (**Andre Ziviani**). No code was
copied.

Original authorship and file-level license notices are retained. OpenWrt is licensed
under GPL-2.0; component licenses remain applicable.
