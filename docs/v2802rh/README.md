# VSOL V2802RH

The VSOL V2802RH is a GPON ONU with two LAN ports, based on the Realtek RTL9601D SoC.

OpenWrt runs on it as a **bridge** between the fibre and the LAN ports. PPPoE, DHCP, NAT
and the firewall run on a router behind the ONU.

**Warning:** the installation replaces the stock firmware and its bootloader. The stock
firmware can only be restored from a full backup of the flash. If the bootloader does not
start, the flash can only be written with an SPI programmer. The backup contains the
identity and the laser calibration of the unit. Keep it private.

## Contents

- [Hardware](#hardware) and [Flash layout](#flash-layout)
- [Supported functions](#supported-functions), [Limitations](#limitations) and
  [Architecture](#architecture)
- [Comparison with the stock firmware](#comparison-with-the-stock-firmware)
- Installation: [Requirements](#requirements), [Backup](#1-back-up-the-flash),
  [U-Boot](#2-install-u-boot), [OpenWrt](#3-install-openwrt)
- [Configuration](#4-configuration)
- [Updates](#updates), [Return to the stock firmware](#return-to-the-stock-firmware) and
  [Recovery](#recovery)
- [Diagnostics](#diagnostics) and [Building](#building)
- [Credits and license](#credits-and-license)

## Hardware

| | |
| --- | --- |
| SoC | Realtek RTL9601D, one RLX5281 core at 300 MHz (MIPS, big-endian) |
| RAM | 32 MiB DDR2 |
| Flash | 4 MiB SPI NOR (Zbit ZB25VQ32) |
| PON | GPON (ITU-T G.984), 2.488 Gbit/s downstream, 1.244 Gbit/s upstream, Semtech GN25L95 laser driver |
| Ethernet | LAN1: 1 Gbit/s (internal PHY), LAN2: 2.5 Gbit/s (Realtek RTL8221B) |
| Serial console | UART, 3.3 V, 115200 8N1 |

## Flash layout

| Partition | Offset | Size | Contents |
| --- | --- | ---: | --- |
| `u-boot` | `0x000000` | 172 KiB | SPL, and U-Boot from `0x7000` |
| `u-boot-env` | `0x02b000` | 4 KiB | U-Boot environment, with the MAC address |
| `factory` | `0x02c000` | 16 KiB | Data of the unit: identity and laser calibration |
| `firmware` | `0x030000` | 3904 KiB | Kernel, root file system and overlay |

The stock flash has no `factory` partition. It is created during the
[installation of U-Boot](#2-install-u-boot) from these areas of the stock flash:

| Offset in `factory` | Offset in the stock flash | Contents |
| --- | --- | --- |
| `0x0000` | `0x025000` | MAC address, GPON serial number, vendor ID and equipment ID |
| `0x1000` | `0x3f0000` | PLOAM password and software versions |
| `0x3c00` | `0x3e3030` | Laser calibration |

`u-boot` and `factory` are read-only in Linux. Do not write the backup of one unit to
another unit.

## Supported functions

| Function | Details |
| --- | --- |
| GPON activation | PLOAM, states O1 to O7, with automatic recovery after a loss of signal |
| OMCI | ITU-T G.988 agent in user space (`omcid`) |
| OLT profiles | Automatic, generic, Nokia/ALCL, Huawei, ZTE, FiberHome, Dasan and Genexis |
| Switching | LAN and PON ports are ports of a DSA switch and forward in hardware |
| Throughput | Full GPON rate downstream and upstream on LAN2. LAN1 is limited to 1 Gbit/s |
| VLAN | One 802.1Q tag: pass, add, remove or translate, for all ports or per port. An S-tag can be added before it |
| Upstream scheduling | Four queues per T-CONT with strict priority or weights, and a rate limit per queue, as set by the OLT |
| Multicast | IGMP snooping with access lists, group limit and immediate leave, as set by the OLT |
| Upstream mapping | By VLAN ID and 802.1p priority to GEM ports, up to 96 classifier rows |
| Loop detection | Blocks a looped LAN port until 30 seconds after the loop is removed |
| Storm control | Broadcast and DHCP frames, 256 frames per second and port each. The OLT can set limits for broadcast, multicast and unknown unicast frames |
| Optics | Calibrated from the data of the unit. The transmitter can be switched off |
| Monitoring | Temperature of the SoC and the optical module, received and transmitted power |
| Dying gasp | Sent by the hardware on loss of power |
| Bootloader | U-Boot with SPL, TFTP boot and recovery on both LAN ports, boot menu |
| Management | LuCI, SSH, `sysupgrade` |

## Limitations

| Function | State |
| --- | --- |
| QinQ | The ONU can add an S-tag with TPID `0x88a8`, also together with a C-tag. Rules that match two tags or use another outer TPID are refused and listed by `xpon-diag rejects` |
| Multicast | IPv4 only. One multicast profile applies to both LAN ports. IGMP proxy, preview and bandwidth limits, source addresses in access lists and downstream tag adding are not supported. An access list is applied if it has up to 8 entries |
| Rate limits | Downstream limits and burst sizes of GEM ports are not applied. GEM ports that share a queue share the sum of their upstream limits |
| Vendor-specific OMCI entities | Stored and readable, not applied |
| Performance counters | Transmitted undersize and oversize frames, SQE errors and filtered PPPoE frames read 0 |
| Cable test | LAN1 only |
| SoC temperature | The scale of the sensor is not calibrated |
| EPON | Not supported by the driver |
| OMCI software download | Acknowledged, but the image is discarded. The ONU keeps its firmware and the version that it reports |
| VoIP | Not supported on the ONU. Voice traffic passes in its VLAN |
| Routing, firewall, IPv6, TR-069 | Not included in the image |

These functions are implemented but not verified:

- Interoperability with OLTs other than Nokia/ALCL
- **OLT managed** mode, VLAN translation and the upstream priority per LAN port
- Mapping of 802.1p priorities to separate GEM ports
- VEIP slots other than `0x0601`
- Rate limits, MAC address limits and MAC ageing set by the OLT
- Storm control limits set by the OLT, the DHCP part of storm control, and dying gasp as seen by the OLT
- Multicast services, access lists and group limits set by the OLT
- S-tags, and priority queues of a T-CONT
- Performance counters of the switch and OMCI software download with an OLT
- The distance to a fault in the cable test
- Restoring the stock firmware

## Architecture

The switch of the SoC has the ports `lan1`, `lan2` and `pon0`. Linux controls them through
DSA and joins them in the bridge `br-lan`. Frames between these ports do not pass through
the CPU. The classifier of the switch assigns upstream frames to GEM ports and edits the
VLAN tags.

GPON has a line rate of 2.488 Gbit/s downstream and 1.244 Gbit/s upstream. The usable
throughput is lower because of the GPON framing and forward error correction. All ONUs on
the same PON port of the OLT share it. A LAN port needs a 2.5 Gbit/s link to carry the full
downstream rate, which only LAN2 supports.

- The xPON core in the kernel handles PLOAM and holds the tables of T-CONTs, GEM ports and
  VLAN rules.
- `omcid` answers the OMCI messages of the OLT and configures the services through the
  generic netlink family `pon`. Traffic continues while it restarts.
- `xpon-agent` provides the ubus interface for LuCI and the command line tools.

The kernel drops frames from the PON side that are addressed to the ONU, so its management
interfaces are not reachable from the PON side.

SPL initializes the memory and starts U-Boot, which starts the kernel from the `firmware`
partition. The MAC address comes from the U-Boot environment. `pon0` uses the following
address.

## Comparison with the stock firmware

The stock columns apply to the versions V1.1.8 and V1.2.0.

| | Stock firmware | OpenWrt |
| --- | --- | --- |
| Bootloader | U-Boot 2011.12 | U-Boot 2026.10 with SPL |
| Source code | Closed | Open |
| Mode | Router or bridge | Bridge |
| Management | Web interface, Telnet, TR-069 | LuCI, SSH |
| Update | Vendor image | `sysupgrade`, keeps the settings |
| Identity | Serial number, PLOAM password, LOID, versions | The same, from the `factory` partition or the settings |
| VLAN | VLAN and port mapping pages | One VLAN for all ports, or a table per port |
| Multicast | IGMP proxy, MLD | IGMP snooping as set by the OLT. Flooded without a multicast profile |
| OMCI tools | `omcicli` | `omcictl`, `xpon-diag`, `xpon-report`, LuCI |

Default values of OMCI entities that the ONU creates:

| Entity | Stock firmware | OpenWrt |
| --- | --- | --- |
| ONU2-G, OMCC version | `0xA0` | `0xA0`, configurable |
| ONU-G, traffic management option | 2 | 0, configurable |
| PPTP Ethernet UNI, instances | 2 | 4, configurable |
| VEIP, instance | `0x0601` | `0x0601`, then the instance that the OLT refers to, configurable |

These functions of the stock firmware are not available: WAN connections, NAT, DMZ, port
forwarding, routing, tunnels, DHCP server, DNS, UPnP, firewall, access lists, IP QoS,
TR-069, IGMP proxy, MLD, port mirroring, Telnet, and the settings of the LEDs and the
reset button.

## Requirements

- USB serial adapter with 3.3 V levels
- Ethernet cable and the power supply of the ONU
- Computer with a serial terminal program, a TFTP server, Python 3 and an SSH client
- SPI programmer (CH341A) with a SOIC-8 clip. It is optional for the installation and
  required if the bootloader does not start

The build creates these images in `bin/targets/realtek/rtl9601/`. Use images of the same
build. All names start with `openwrt-realtek-rtl9601-vsol_v2802rh-`:

| Image | Purpose |
| --- | --- |
| `u-boot-with-spl.bin` | Bootloader |
| `initramfs-kernel.bin` | System that runs from RAM |
| `squashfs-sysupgrade.bin` | System for the flash |
| `u-boot.img` | Recovery over the serial console |

Connect GND, RX and TX of the serial adapter, not VCC. Set the terminal to 115200 baud,
8N1, without flow control. To reach the bootloader prompt, press a key during the countdown
after power-on. The prompt is `9601D#` in the stock U-Boot and `U-Boot>` in the installed
one.

In the commands below, replace names in angle brackets, such as `<serial port>`. Commands
in `text` blocks are for the bootloader prompt.

## 1. Back up the flash

Create the backup while the stock firmware is still installed. Both methods produce a file
of 4194304 bytes. Store it on another device.

Do not create the backup from OpenWrt running in RAM: on the stock flash, OpenWrt can
format a partition that it takes for its overlay.

### Method A: SPI programmer

- **Disconnect the power supply and the fibre.** Do not attach the clip to a powered board.
- **Use 3.3 V.** Some CH341A programmers drive the data lines with 5 V, even if the supply
  is set to 3.3 V. Measure the lines first.
- Identify the flash by its marking `ZB25VQ32`. Align pin 1 of the clip with the dot on the
  chip. A reversed clip can destroy the chip.

| Pin | Signal | Pin | Signal |
| ---: | --- | ---: | --- |
| 1 | CS# | 8 | VCC |
| 2 | DO | 7 | HOLD# |
| 3 | WP# | 6 | CLK |
| 4 | GND | 5 | DI |

The programmer also supplies the SoC through the clip, and the SoC can then access the
flash at the same time. If the chip is not detected reliably, reattach the clip. If that
does not help, disconnect the VCC pin of the chip from the board or remove the chip.

Read the flash twice and compare the files:

```sh
flashrom -p ch341a_spi -r v2802rh-backup.bin
flashrom -p ch341a_spi -r v2802rh-backup-2.bin
cmp v2802rh-backup.bin v2802rh-backup-2.bin
```

Continue only if `cmp` reports no difference and the size is 4194304 bytes. A file that
contains only `0xFF` or `0x00` bytes is not valid.

flashrom 1.7 has no entry for the ZB25VQ32 and detects it only through SFDP. If detection
fails, use a program that allows a manual selection of the chip, and select a 4 MiB
25-series type. The JEDEC ID of the chip is `5E 40 16`. Before you write with a manually
selected type, confirm that a read with it matches the [CRC of the flash](#check-the-backup).

### Method B: serial console

The transfer takes about 30 minutes. Enable logging to the file `v2802rh-backup.log` in the
terminal program, then read a small area:

```text
md.b b4000000 40
```

If the console stops responding, use method A. Do not read other addresses, because an
invalid address stops the SoC. Otherwise read the whole flash, and do not type until it is
complete:

```text
md.b b4000000 400000
```

Convert the log on the computer:

```sh
python3 -c "
import re,sys
out=bytearray()
for l in open(sys.argv[1],errors='ignore'):
    m=re.match(r'\s*([0-9a-f]{8}): ((?:[0-9a-f]{2} ){16})',l)
    if m and int(m[1],16)==0xb4000000+len(out): out+=bytes.fromhex(m[2])
assert len(out)==0x400000,len(out)
open(sys.argv[2],'wb').write(out)
" v2802rh-backup.log v2802rh-backup.bin
```

### Check the backup

Calculate the CRC of the flash at the bootloader prompt:

```text
crc32 b4000000 400000
```

Calculate the CRC of the file on the computer:

```sh
python3 -c "import sys,zlib;print('%08x'%zlib.crc32(open(sys.argv[1],'rb').read()))" v2802rh-backup.bin
```

Both values must be the same.

## 2. Install U-Boot

After this step the stock firmware no longer starts. Continue only with a backup whose CRC
matches the flash. Do not disconnect the power supply until the last check of this step has
passed.

### Create the `factory` partition

At the `9601D#` prompt, copy the data of the unit to its new location:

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

`cmp.b` must report that 16384 bytes were the same. If not, repeat the last three commands.

### Write the bootloader

Copy the image to the root directory of the TFTP server without changing its name. Print
its size and CRC in hexadecimal:

```sh
python3 -c "import sys,zlib;d=open(sys.argv[1],'rb').read();print('%x %08x'%(len(d),zlib.crc32(d)))" openwrt-realtek-rtl9601-vsol_v2802rh-u-boot-with-spl.bin
```

Set the addresses of the ONU and the TFTP server, then load the image:

```text
setenv ipaddr 192.168.1.1
setenv serverip 192.168.1.100
tftp 81000000 openwrt-realtek-rtl9601-vsol_v2802rh-u-boot-with-spl.bin
crc32 81000000 ${filesize}
```

Continue only if the size and the CRC match and the size is not larger than `21000`:

```text
sf erase 0 21000
sf write 81000000 0 ${filesize}
cmp.b 81000000 b4000000 ${filesize}
```

If `cmp.b` reports a difference, repeat these three commands. The image is still in RAM. If
it reports no difference, run `reset`.

On its first start, the new U-Boot reads the MAC address from the `factory` partition and
saves it in its environment.

## 3. Install OpenWrt

U-Boot uses the address `192.168.1.1` and expects the TFTP server at `192.168.1.100`. Copy
the images to the root directory of the TFTP server without changing their names.

If the flash contains no system, U-Boot loads and writes `squashfs-sysupgrade.bin`
automatically. Press a key during the countdown to prevent this.

To start OpenWrt from RAM without writing it to the flash:

```text
run boot_tftp
```

To write OpenWrt to the flash:

```text
run boot_tftp_write_production
```

U-Boot checks the image, writes it and compares the flash with it. If it reports no error,
run `reset`. The first start takes longer, because OpenWrt formats the overlay. Do not
disconnect the power supply during this time.

## 4. Configuration

The default address is `http://192.168.1.1`. The user is `root`, without a password. Set a
password first. If the router behind the ONU also uses `192.168.1.0/24`, change the address
of the ONU. A computer or router needs an address in the same subnet to reach the ONU.

The GPON settings are under **PON -> GPON -> Settings**, the settings of the LAN ports under
**PON -> GPON -> LAN VLANs**.

### Identification

If no serial number is set, the ONU uses the identity from the `factory` partition: serial
number, vendor ID, equipment ID, PLOAM password and versions.

To use another identity, enter it under **Settings -> Identification**. If a serial number is
set, the values from the `factory` partition are ignored. Use only an identity that the
network operator has authorized.

| Setting | Meaning | Required if |
| --- | --- | --- |
| GPON serial number | Identifies the ONU to the OLT | The operator registered another serial number |
| PLOAM password | Also known as SLID or registration ID | The operator authenticates by password |
| LOID, LOID password | Logical ONU ID in the ONU-G entity | The operator authenticates by LOID |
| Vendor ID, equipment ID, hardware and software versions | Reported in OMCI | The OLT checks these values |

### VLAN modes

The OLT defines the VLANs of the line. The settings of the ONU define how a LAN port carries
them. The VLAN IDs are available from the network operator, from the VLAN scan, or from the
VLAN rules of the OLT, which `omcictl mib show 171` displays.

| Mode of a LAN port | Function of the ONU | Frames on the LAN port |
| --- | --- | --- |
| **Transparent (tagged by the router)** | Passes the VLAN tag unchanged | Tagged |
| **Tagged (by the ONU)** | Adds the VLAN tag upstream and removes it downstream | Untagged |

Only one device may add the tag. If the router also adds it on a port in Tagged mode, the
frames have two tags and do not match the service.

**LAN VLANs -> VLAN control** selects one of two methods. Only the selected method
is active. The top of the page shows the mode in use and the VLAN that the router needs.

| | One mode for all LAN ports | VLAN table |
| --- | --- | --- |
| Purpose | One service on both ports | Several services, or different VLANs per port |
| Access to the ONU | Untagged on the LAN ports | In each VLAN with **ONU (CPU)** selected |

Both methods forward in the switch. An incorrect VLAN table can make the ONU unreachable
over the network. The serial console remains available.

### One mode for all LAN ports

| Mode | Setting on the ONU | Setting on the router |
| --- | --- | --- |
| **Transparent** | None | VLAN interface on the WAN port |
| **Tagged** | VLAN ID, and the priority if the operator requires one | WAN port without a VLAN |
| **OLT managed** | None | Depends on the rules of the OLT |

- **Automatic** selects Transparent on this device.
- **Tagged** uses the VLAN untagged on both LAN ports. It replaces the rows of the VLAN
  table. Tagged frames of other VLANs are not forwarded.
- **OLT managed** applies the rules of the OLT (OMCI entity 171), including VLAN
  translation. If the OLT has rules for tagged frames only, the ONU passes the tags
  unchanged, and the router must add the tag.
- **VLAN scan** searches for replies to DHCP and PPPoE requests. It does not find services
  that use only static addresses or IPv6.

### VLAN table

Each row defines one VLAN. The table uses the VLAN filtering of the Linux bridge
(`bridge-vlan` sections in `/etc/config/network`), which the switch applies in hardware.

| Column | Value | Meaning |
| --- | --- | --- |
| PON | Carried, Not carried | Defines whether the VLAN is forwarded to the OLT |
| LAN1, LAN2 | Not a member | The port does not carry the VLAN |
| | Transparent (tagged by the router) | The port carries the VLAN tagged. Several VLANs per port are possible |
| | Tagged (by the ONU) | The port carries the VLAN untagged. One VLAN per port is possible |
| ONU (CPU) | Selected | The ONU is reachable in this VLAN. At least one VLAN must have it selected |

Example: VLAN 10 is untagged on LAN1 and tagged on LAN2.

| VLAN | ONU (CPU) | LAN1 | LAN2 | PON |
| --- | --- | --- | --- | --- |
| 10 | Selected | Tagged | Transparent | Carried |

In this example the ONU is reachable with untagged frames on LAN1 and with frames of VLAN 10
on LAN2.

The address of the ONU is on the bridge `br-mgmt`. This bridge connects the VLANs that have
**ONU (CPU)** selected and does not forward between them.

If the table is empty, LuCI adds VLAN 1 as Tagged on both LAN ports when the settings are
saved. If LuCI cannot reach the ONU after a change, it restores the previous settings.

### Priority and translation

| Setting | Meaning |
| --- | --- |
| LAN1, LAN2 upstream priority | Replaces the 802.1p priority of the frames that the port sends to the OLT |
| Provider VLAN:LAN VLAN | Uses another VLAN ID on the LAN ports. `10:20` presents VLAN 10 of the provider as VLAN 20 |

Untagged frames have priority 0.

### Connected devices

| Device | ONU port in Transparent mode | ONU port in Tagged mode |
| --- | --- | --- |
| Router | One VLAN interface per service on the WAN port | WAN port without a VLAN |
| Computer | VLAN interface on the network adapter | Network adapter without a VLAN |
| Managed switch | Tagged member of each service VLAN | Untagged member of one VLAN, with the same PVID |

PPPoE, DHCP or a static address is configured on the interface named in the table.

To reach the ONU from a router with the method **One mode for all LAN ports**, assign an
address in the subnet of the ONU to the WAN port itself, not to its VLAN interface. With the
VLAN table, use a VLAN that has **ONU (CPU)** selected.

### Behaviour

These settings are under **Settings -> OMCI behaviour**.

| Setting | Meaning |
| --- | --- |
| OMCI processing | Starts `omcid`. Without it the OLT cannot configure services |
| Permissive OMCI processing | Accepts requests of the OLT that deviate from ITU-T G.988. On by default |
| Acknowledge unsupported requests | Reports success for requests that are not supported. Off by default |
| Accept OMCI Reboot | Allows the OLT to restart the ONU. Off by default |
| Optical transmitter | Off disables the laser. The ONU then only receives |
| OLT profile | Selects the behaviour for the vendor of the OLT. Automatic uses the vendor that the OLT reports |

### Capabilities

These settings are under **Settings -> Capabilities**. They change the values that
the ONU reports to the OLT. They do not change the function of the hardware.

| Setting | Meaning |
| --- | --- |
| OMCC version | Version of the OMCC protocol in the ONU2-G entity |
| Upstream traffic management | Priority control, rate control, or both |
| Status reporting DBA | Sends queue status reports (DBRu) for the upstream bandwidth allocation |
| ONU type | Type of the ONU, for example SFU or HGU |
| Number of Ethernet UNIs | Number of Ethernet UNIs reported to the OLT |
| VEIP slot | Automatic starts with slot 6 and then uses the slot that the OLT refers to |

### Time synchronization

The ONU sets its clock when the OLT sends the time of day (OMCI Synchronize Time). The time
is read as local time, so set the time zone under **System -> System**. If the clock is
synchronized with an NTP server, the time from the OLT is ignored.

The ONU has no default route. Use an NTP server in the subnet of the ONU, for example the
router, and allow UDP port 123 from the ONU to it. The server is set under
**System -> System -> Time Synchronization**.

### Connect the fibre

After the fibre is connected, check the state on the ONU:

```sh
xpon-diag state
xpon-diag rejects
```

`xpon-diag state` shows activation state O5 when the ONU is registered. After the OLT has
configured the services, it also shows T-CONTs, GEM ports and VLAN rules. `xpon-diag rejects`
lists the requests that the OLT or the ONU refused. Refused requests for optional OMCI
entities do not affect the service.

**PON -> GPON -> Overview** shows the received optical power. The rated range of the receiver
is -27 dBm to -8 dBm.

## Updates

Copy the image to the ONU. Replace the address if it was changed:

```sh
scp -O openwrt-realtek-rtl9601-vsol_v2802rh-squashfs-sysupgrade.bin root@192.168.1.1:/tmp/sysupgrade.bin
```

Check and install it on the ONU:

```sh
sysupgrade -T /tmp/sysupgrade.bin
sysupgrade /tmp/sysupgrade.bin
```

`sysupgrade` keeps the settings. The option `-n` removes them. Do not use the option `-F`,
which skips the check of the image. Do not disconnect the power supply until the ONU is
reachable again.

To update U-Boot, copy `u-boot-with-spl.bin` to the root directory of the TFTP server
without changing its name, then run at the `U-Boot>` prompt:

```text
run boot_tftp_write_uboot
```

If U-Boot reports no error, run `reset`.

## Return to the stock firmware

**This procedure is not verified.** The whole flash must be restored from the backup of the
same unit.

### With U-Boot

Disconnect the fibre. Copy the backup to the root directory of the TFTP server as
`v2802rh-backup.bin`, then run at the `U-Boot>` prompt:

```text
tftpboot 0x81000000 v2802rh-backup.bin
crc32 0x81000000 0x400000
```

Continue only if the size is 4194304 bytes and the CRC matches the backup:

```text
sf probe
sf update 0x81000000 0 0x400000
cmp.b 0x81000000 0xb4000000 0x400000
```

If `cmp.b` reports a difference, repeat these commands. If it reports no difference, run
`reset`. Then delete the backup from the TFTP server.

### With an SPI programmer

Attach the programmer as described in [Method A](#method-a-spi-programmer), then write the
backup:

```sh
flashrom -p ch341a_spi -w v2802rh-backup.bin
```

## Recovery

| Symptom | Action |
| --- | --- |
| OpenWrt does not start | Hold the reset button at power-on. U-Boot loads `squashfs-sysupgrade.bin` over TFTP and writes it. It repeats this until it succeeds |
| OpenWrt starts, but is not reachable over the network | Run `firstboot -y && reboot` on the serial console. This removes all settings |
| OpenWrt has no Ethernet interfaces | Run `printenv ethaddr` in U-Boot. If the variable is not defined, run `eraseenv`, then `reset` |
| SPL starts, but U-Boot does not | Hold the `y` key in the terminal at power-on, then send `u-boot.img` with YMODEM |
| No output on the serial console | Check the connection of the serial adapter. If it is correct, write the backup with an SPI programmer |
| The ONU does not register, or has no service | Run `xpon-diag state` and `xpon-diag rejects` |

If the verification after a write fails, do not disconnect the power supply. The image is
still in RAM and can be written again.

## Diagnostics

| Command | Output |
| --- | --- |
| `xpon-diag state` | State of the activation, OMCI channel, T-CONTs, GEM ports and VLAN rules |
| `xpon-diag rejects` | Refused requests, with the refused message |
| `omcictl status` | State of the OMCI agent |
| `omcictl mib show 171` | Instances of an OMCI entity, here the VLAN rules |
| `xpon-report` | One file with all diagnostic data, for a bug report |

The command `cable-test lan1` tests the four wire pairs of the cable on LAN1 and gives the
distance to a fault in centimetres. The link is down for some seconds during the test.

LuCI shows the port counters, the cable test, the state and the refused requests under
**PON -> Diagnostics**, and the OMCI entities under **PON -> GPON -> MIB**, with an
explanation of each entity and attribute.

`xpon-report` masks serial numbers and passwords. Check the file before you publish it.

The ONU records all PLOAM and OMCI messages in a buffer in RAM, from the start of the
registration. When the buffer of 256 KiB is full, the oldest messages are removed. A
restart clears it. A broadcast that the OLT repeats is recorded at the 1st, 2nd, 4th and 8th
time and so on, with its count, for example `x8`.

| Command | Output |
| --- | --- |
| `xpon-diag report` | Decoded messages, failures and the services that the OLT has configured |
| `xpon-diag trace` | All messages with their contents, the changes of the activation state, T-CONTs and GEM ports |
| `xpon-diag pcap <file>` | OMCI messages as a capture file for Wireshark |
| `xpon-diag boot off` | Disables the recording from the next start |

LuCI provides the same functions under **PON -> Diagnostics**. `xpon-diag report` and
`xpon-diag trace` mask the values that can identify the subscriber. The capture file is not
masked. Do not publish it.

The kernel log shows each change of the activation state, for example `GPON O4 -> O5`.

## Building

The OpenWrt documentation lists the
[requirements of the build system](https://openwrt.org/docs/guide-developer/toolchain/install-buildsystem).

```sh
git clone -b vsol-rtkpon https://github.com/AliLostInTheDark/openwrt-rtkpon.git
cd openwrt-rtkpon
./scripts/feeds update -a
./scripts/feeds install -a
cp docs/v2802rh/vsol-v2802rh.diffconfig .config
make defconfig
make -j"$(nproc)"
```

The images are created in `bin/targets/realtek/rtl9601/`.

An image contains the files from the directory `files/`, and the user name and host name of
the build system. Before you publish an image, remove private files from `files/`, and set
`CONFIG_KERNEL_BUILD_USER` and `CONFIG_KERNEL_BUILD_DOMAIN`.

## Credits and license

Based on OpenWrt, Linux and LuCI.

The `rtl9601` target builds on the `realtek` target of OpenWrt and its `rtl960x`
drivers. The xPON core and the GN25L95 driver come from the Airoha community tree of
[@Sirherobrine23](https://github.com/Sirherobrine23) (**Matheus Sampaio Queiroga**), with
work by **idiazraz**, **Cristian Papa**, **Ifran Ali**, **Gia Nguyen**, **AK Sharma** and
**Adilov Rustam**. The GPON activation was written for this tree, with
[odi-oss](https://github.com/AndreZiviani/odi-oss) by **Andre Ziviani** as a reference for
the behaviour of OLTs.

The first support for this device was based on the OpenWrt port by **Herman Brule**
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
