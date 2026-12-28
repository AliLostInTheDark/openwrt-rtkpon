# VSOL HG325AX30

The VSOL HG325AX30 is a GPON router with Wi-Fi 6, four LAN ports and a phone port, based on
the Realtek RTL9607DQ SoC.

OpenWrt runs on it as a **router**. PPPoE, IPoE, NAT, DHCP, IPv6 prefix delegation, the
firewall and Wi-Fi run on the device.

**Warning:** the installation replaces the stock firmware and its bootloaders. The stock
firmware can only be restored from a full backup of the flash. If the bootloader does not
start, the flash can only be written with an SPI programmer. The backup contains the
credentials, the identity and the laser calibration of the unit. Keep it private.

## Contents

- [Hardware](#hardware) and [Flash layout](#flash-layout)
- [Supported functions](#supported-functions), [Limitations](#limitations) and
  [Architecture](#architecture)
- [Comparison with the stock firmware](#comparison-with-the-stock-firmware)
- Installation: [Requirements](#requirements), [Start from RAM](#1-start-openwrt-from-ram),
  [Backup](#2-back-up-the-flash), [Bootloaders](#3-install-the-bootloaders),
  [OpenWrt](#4-install-openwrt)
- [Configuration](#5-configuration)
- [Updates](#updates), [Return to the stock firmware](#return-to-the-stock-firmware) and
  [Recovery](#recovery)
- [Diagnostics](#diagnostics) and [Building](#building)
- [Credits and license](#credits-and-license)

## Hardware

| | |
| --- | --- |
| SoC | Realtek RTL9607DQ, four Cortex-A55 cores, 333 to 1000 MHz |
| RAM | 512 MiB DDR3 |
| Flash | 128 MiB SPI NAND (Fudan FM25S01A) |
| PON | GPON (ITU-T G.984), 2.488 Gbit/s downstream, 1.244 Gbit/s upstream, Semtech GN25L95 laser driver |
| Ethernet | LAN1 to LAN3: 1 Gbit/s (internal PHYs), LAN4: 2.5 Gbit/s (Realtek RTL8221B) |
| Wi-Fi | 2.4 GHz RTL8192XB and 5 GHz RTL8852CE, Wi-Fi 6, PCIe |
| Voice | One FXS port (MaxLinear DXS) |
| USB | One USB 3.0 port |
| Serial console | UART, 3.3 V, 115200 8N1 |

## Flash layout

| Partition | Offset | Size | Contents |
| --- | --- | ---: | --- |
| `partition-table` | `0x000000` | 256 KiB | GPT, which the boot ROM reads to find the FIP slots |
| `fip0` | `0x040000` | 768 KiB | First FIP slot: BL2, BL31 and U-Boot |
| `fip1` | `0x100000` | 768 KiB | Second FIP slot |
| `boot_rest` | `0x1c0000` | 256 KiB | Rest of the boot area |
| `static_conf` | `0x300000` | 256 KiB | Data of the unit: MAC addresses, GPON identity and laser calibration |
| `ubi_device` | `0x340000` | 124 MiB | UBI volumes |

The GPT limits a FIP to 718 KiB. All partitions except `ubi_device` are read-only in Linux.

| UBI volume | Contents |
| --- | --- |
| `fit` | OpenWrt: kernel, device tree and root file system |
| `recovery` | Recovery image, which runs from RAM |
| `rootfs_data` | Settings and installed packages |
| `ubootenv`, `ubootenv2` | U-Boot environment |

## Supported functions

| Function | Details |
| --- | --- |
| GPON activation | PLOAM, with automatic recovery after a loss of signal |
| OMCI | ITU-T G.988 agent in user space (`omcid`) |
| OLT profiles | Automatic, generic, Nokia/ALCL, Huawei, ZTE, FiberHome, Dasan and Genexis |
| Switching | The LAN ports are ports of a DSA switch. Known unicast is forwarded in hardware |
| Routing | PPPoE, IPoE, IPv6 with one or more delegated prefixes |
| Flow offload | Routed IPv4 and IPv6 TCP and UDP flows, with or without NAT, in the packet engine |
| Wi-Fi | 2.4 GHz and 5 GHz, up to 160 MHz on 5 GHz, up to five access points per radio |
| Wi-Fi offload | Routed and bridged traffic between Wi-Fi and the LAN ports, in the packet engine |
| Voice | SIP on the FXS port (`uvoice`, `udsp`), with call statistics and line tests |
| USB | Storage and network adapters |
| PPPoE half-bridge | Passes the PPPoE address to a router on one LAN port |
| TR-069 | Client (`cwmpd`) |
| Bootloader | TF-A 2.14 and U-Boot 2026.10, two FIP slots, TFTP on all LAN ports, USB, boot menu |
| Recovery | Separate recovery image, which starts after three failed starts of a new system |
| SoC | Random number generator, frequency scaling, crypto engine, OTP, temperature sensors |
| Management | LuCI, SSH, `sysupgrade`, `apk` package manager |

## Limitations

| Function | State |
| --- | --- |
| DL OFDMA | Can reduce the total TCP throughput if several clients are active |
| UL OFDMA | Disabled, because it reduces the TCP throughput |
| DL MU-MIMO | Not supported |
| Crypto engine | Slower than the AES instructions of the CPU, which the kernel therefore prefers |
| Voice firmware | Not included in the source tree. It is taken from the stock firmware, see [Building](#building) |

These functions are implemented but not verified:

- Interoperability with OLTs other than Nokia/ALCL
- EPON
- Upstream offload of IPv6 flows
- PPPoE half-bridge
- Radar detection (DFS) on 5 GHz
- Restart of a Wi-Fi driver after its firmware stops responding
- TR-069 with an auto-configuration server
- USB network adapters
- Dying gasp as seen by the OLT

## Architecture

The network interface `eth0` connects the CPU to the switch. DSA provides the LAN ports as
`lan1` to `lan4`. The GPON MAC provides `pon0`, which has a link while the ONU is
registered. Linux controls bridges and routing. The packet engine forwards the flows that
Linux offloads to it.

- The kernel handles the GPON MAC, the optical module and the OMCI channel.
- `omcid` answers the OMCI messages of the OLT. It uses generic netlink to configure the
  services.
- Wi-Fi uses `mac80211` with the `rtw89` drivers.

The boot ROM starts BL2 from the active FIP slot, normally `fip0`. BL2 initializes the
memory and loads BL31 and U-Boot. U-Boot starts OpenWrt from the volume `fit`.

BL2 counts the starts and enables a watchdog of 10 seconds, which U-Boot stops. If a start
does not reach U-Boot, BL2 loads BL31 and U-Boot from the other slot at the next start.

The boot ROM checks the certificates in the FIP, but the SoC contains no root key.
Certificates that are signed with other keys are therefore accepted.

## Comparison with the stock firmware

The stock columns apply to the version V1.0.00.

| | Stock firmware | OpenWrt |
| --- | --- | --- |
| Bootloaders | TF-A 1.5, U-Boot 2022.10 | TF-A 2.14, U-Boot 2026.10 |
| Source code | Closed drivers and applications | Open, except the firmware of Wi-Fi and voice |
| Management | Web interface, TR-069 | LuCI, SSH, TR-069 |
| Update | Vendor image, two system slots | `sysupgrade`, keeps the settings, one system and a recovery image |
| Packages | Fixed | `apk` package manager |
| Identity | Serial number and password from its settings | The same, copied to the settings at the first start |
| Optics | Calibration of the unit | The same calibration |
| Wi-Fi drivers | `rtk_wifi6` | `rtw89` |
| Voice | Vendor SIP application | `uvoice`, `udsp` |

## Requirements

- USB serial adapter with 3.3 V levels
- Ethernet cable and the power supply of the device
- Computer with a serial terminal program, a TFTP server that accepts uploads, and an SSH
  client
- SPI programmer (CH341A) with a WSON8 8x6 mm clip. It is optional for the installation and
  required if the bootloader does not start

The build creates these images in `bin/targets/taurus/rtl9607dq/`. Use images of the same
build. All names start with `openwrt-taurus-rtl9607dq-vsol_hg325ax30-`:

| Image | Purpose |
| --- | --- |
| `initramfs-recovery.itb` | System that runs from RAM, and recovery image |
| `fip.bin` | Bootloaders |
| `erofs-sysupgrade.itb` | System for the flash |

Copy the images to the root directory of the TFTP server without changing their names. The
TFTP server needs the address `192.168.1.100/24`. Connect it to **LAN3**, because the stock
U-Boot uses only this port. The installed U-Boot uses all LAN ports.

Connect GND, RX and TX of the serial adapter, not VCC. Set the terminal to 115200 baud,
8N1, without flow control. Disconnect the fibre until the installation is complete.

Commands in `text` blocks are for the U-Boot prompt.

## 1. Start OpenWrt from RAM

This step does not install anything. After a restart, the stock firmware starts again.

1. Disconnect the power supply for 5 seconds. Only this resets the PHY of LAN4.
2. Connect the power supply and press **Ctrl+A** in the terminal to stop in U-Boot.
3. Load the image. The address `5000000` is required.

```text
tftp 5000000 openwrt-taurus-rtl9607dq-vsol_hg325ax30-initramfs-recovery.itb
```

Start it:

```text
bootm 5000000
```

OpenWrt provides a shell on the serial console and SSH at `root@192.168.1.1`. If the output
stops at `smp: Bringing up secondary CPUs`, disconnect the power supply for 5 seconds and
repeat this step.

## 2. Back up the flash

The most reliable backup is a copy made with an SPI programmer, because it can be restored
even if no bootloader starts. The flash is SPI NAND, which flashrom does not support. Use a
program with support for SPI NAND, for example SNANDer. Read the flash twice and compare the
files.

Without a programmer, copy all partitions from OpenWrt in RAM to the TFTP server:

```sh
for n in $(sed -n 's/^mtd\([0-9]*\):.*/\1/p' /proc/mtd); do
	tftp -p -l /dev/mtd$n -r mtd$n.bin 192.168.1.100
done
cat /proc/mtd
```

Store the output of `cat /proc/mtd` with the files. It lists the name and the size of each
partition. Check that each file has the listed size, and store the backup on another device.

## 3. Install the bootloaders

After this step the stock firmware no longer starts. Continue only with a complete backup.
The bootloaders are required, because the stock U-Boot cannot start the installed OpenWrt.

Restart the device, press **Ctrl+A** to stop in the stock U-Boot, then load the FIP:

```text
tftpboot 0x05000000 openwrt-taurus-rtl9607dq-vsol_hg325ax30-fip.bin
```

Continue only if the transfer is complete and the size is not larger than `b3800`. Do not
disconnect the power supply during these commands:

```text
nand erase 0x40000 0xc0000
nand write 0x05000000 0x40000 ${filesize}
reset
```

The console shows `BL2: v2.14.0`, `BL31: v2.14.0` and `U-Boot 2026.10`. Press a key during
the countdown of 3 seconds to stop at the prompt `RTL9607DQ>`.

If the new bootloaders do not start, the boot ROM uses the stock bootloaders in `fip1`.
Repeat this step from there. If they start, write the second slot:

```text
run boot_tftp_write_fip1
```

## 4. Install OpenWrt

This step removes all UBI volumes of the stock firmware, including its settings.

At the prompt `RTL9607DQ>`, start OpenWrt from RAM:

```text
run boot_tftp
```

In OpenWrt, load the image from the TFTP server:

```sh
cd /tmp
tftp -g -r openwrt-taurus-rtl9607dq-vsol_hg325ax30-erofs-sysupgrade.itb 192.168.1.100
sha256sum openwrt-taurus-rtl9607dq-vsol_hg325ax30-erofs-sysupgrade.itb
```

Continue only if the checksum matches the file `sha256sums` of the build:

```sh
sysupgrade -n openwrt-taurus-rtl9607dq-vsol_hg325ax30-erofs-sysupgrade.itb
```

Do not disconnect the power supply while the LOS LED blinks. When the device restarts, press
a key during the countdown and install the recovery image. This command also removes the
settings of OpenWrt:

```text
setenv noboot 1; setenv replacevol 1; run boot_tftp_recovery; reset
```

## 5. Configuration

The default address is `http://192.168.1.1`. The user is `root`, without a password. Set a
password before you connect the fibre.

### GPON identity

At the first start, OpenWrt copies the GPON serial number and password from `static_conf` to
its settings. To change them, use the GPON settings in LuCI, or the options
`omci.main.serial` and `omci.main.password`. Use only an identity that the network operator
has authorized.

### Network

The LAN ports are in the bridge `br-lan`. The WAN interface uses `pon0`, or a VLAN interface
on it if the operator requires one.

To request more than one IPv6 prefix, add one entry per prefix with its length:

```sh
uci add_list network.wan6.reqprefix='64'
uci add_list network.wan6.reqprefix='64'
uci commit network
```

Assign the prefixes to the other interfaces with the options `ip6assign` and `ip6class`.

### Wi-Fi

Both radios are disabled by default. Set the country before you enable them.

The image disables the regulatory limits of the transmit power in the driver
(`disable_txpwr_lmt=1`). To apply the limits of the selected country, remove this option from
`/etc/modules.d/60-rtw89-options` and restart the device. The operator of the device is
responsible for compliance with the local regulations.

### Flow offload

To enable the offload of routed traffic:

```sh
uci set firewall.@defaults[0].flow_offloading='1'
uci set firewall.@defaults[0].flow_offloading_hw='1'
uci commit firewall
fw4 reload
```

### PPPoE half-bridge

This function passes the PPPoE address to a router on one LAN port through DHCP. The port is
removed from `br-lan`. The function is disabled by default, and no port is selected. The
settings are under **Network -> PPPoE Half-Bridge**.

Create a separate firewall zone for the port, here `lan1`:

```sh
uci add firewall zone
uci set firewall.@zone[-1].name='halfbridge'
uci add_list firewall.@zone[-1].device='lan1'
uci set firewall.@zone[-1].input='DROP'
uci set firewall.@zone[-1].output='ACCEPT'
uci set firewall.@zone[-1].forward='DROP'
uci commit firewall
fw4 reload
```

Select the port and enable the function:

```sh
halfbridge port lan1
halfbridge enable
```

### Voice

The SIP account and the FXS port are configured under **Telephony**.

## Updates

### OpenWrt

Copy the image to the device. Replace the address if it was changed:

```sh
scp -O openwrt-taurus-rtl9607dq-vsol_hg325ax30-erofs-sysupgrade.itb root@192.168.1.1:/tmp/sysupgrade.itb
```

Check and install it on the device:

```sh
sysupgrade -T /tmp/sysupgrade.itb
sysupgrade /tmp/sysupgrade.itb
```

`sysupgrade` keeps the settings and does not change the recovery image. The option `-n`
removes the settings. Do not use the option `-F`, which skips the check of the image. If the
new system fails to start three times, U-Boot starts the recovery image.

### Bootloaders

Update `fip1` first and start it once. `fip0` then keeps a working copy until the new version
has started. Copy the FIP to the root directory of the TFTP server without changing its
name, then run at the U-Boot prompt:

```text
run boot_tftp_write_fip1
```

U-Boot checks the image, writes it and compares the flash with it. If it reports no error,
start `fip1` once:

```text
mw.l 0xf4320198 0x0a62736f; reset
```

If U-Boot starts, write `fip0`:

```text
run boot_tftp_write_fip
```

If U-Boot does not start, disconnect the power supply. The next start uses `fip0` again.

## Return to the stock firmware

**This procedure is not verified.** The installation removes the UBI volumes and the
bootloaders of the stock firmware. The whole flash must be restored from the backup of the
same unit, with an SPI programmer and a program that supports SPI NAND.

## Recovery

U-Boot starts the volume `fit`, then the volume `recovery`. If neither starts, it loads
`initramfs-recovery.itb` from the TFTP server at `192.168.1.100`, writes it to the volume
`recovery` and starts it. It repeats this until it succeeds.

| Symptom | Action |
| --- | --- |
| OpenWrt does not start | Hold the reset button at power-on for 5 seconds. U-Boot starts the recovery image from the flash, or from the TFTP server. Then install OpenWrt with `sysupgrade` |
| OpenWrt does not start, and no TFTP server is available | [Install from a USB drive](#install-from-a-usb-drive) |
| OpenWrt starts, but is not reachable over the network | Run `firstboot -y && reboot` on the serial console. This removes all settings |
| Wi-Fi or LAN4 does not work after a restart | Disconnect the power supply for 5 seconds |
| The output stops after BL2 | Wait 10 seconds. The watchdog restarts the device from the other FIP slot. Then write the defective slot from U-Boot |
| U-Boot starts, but has no network | Run `run boot_serial_write_fip1` or `run boot_serial_write_fip`, then send `fip.bin` with XMODEM |
| No output on the serial console | Check the connection of the serial adapter. If it is correct, write the backup with an SPI programmer |

The command `bootmenu` at the U-Boot prompt offers the same functions in a menu, and can
also load the images from a USB drive.

### Install from a USB drive

This procedure removes all settings.

1. Copy `erofs-sysupgrade.itb` with its full name to the first partition of a USB drive (FAT
   or exFAT).
2. Connect the USB drive and hold the WPS button at power-on for 5 seconds.
3. Wait until the USB LED stops blinking and stays on. Do not disconnect the power supply
   before that. If the red LED blinks, the installation failed.
4. Restart the device.

## Diagnostics

| Command | Output |
| --- | --- |
| `omcictl status` | State of the OMCI agent |
| `omcictl mib show 171` | Instances of an OMCI entity, here the VLAN rules |
| `xpon-report` | One file with all diagnostic data, for a bug report |
| `cat /sys/kernel/debug/cortina-gpon/status` | State of the activation, the OMCI channel and the optical module |
| `cat /sys/kernel/debug/cortina-ni/ppe_entries` | Offloaded flows |
| `ethtool -S eth0` | Counters of the packet engine |
| `logread -e hostapd` | Wi-Fi events |

`xpon-report` masks serial numbers and passwords. Check the file before you publish it.

After a kernel crash, the log is in `/sys/fs/pstore` at the next start, and `pstore display`
shows it in U-Boot. It is lost if the power supply is disconnected.

## Building

The OpenWrt documentation lists the
[requirements of the build system](https://openwrt.org/docs/guide-developer/toolchain/install-buildsystem).

```sh
git clone -b vsol-rtkpon https://github.com/AliLostInTheDark/openwrt-rtkpon.git
cd openwrt-rtkpon
./scripts/feeds update -a
./scripts/feeds install -a
cp docs/hg325ax30/vsol-hg325ax30.diffconfig .config
make defconfig
```

### Files from the stock firmware

The build requires files from the stock firmware that cannot be redistributed. Copy them
from the [backup](#2-back-up-the-flash) to these paths in the source tree:

| Path | Source |
| --- | --- |
| `vsol-local/firmware/hg325ax30-mtd4.bin` | Backup of the stock partition `ubi_device` |
| `vsol-local/firmware/dxs/fw_dxs.bin` | `/image/fw_dxs-2.1.3.bin` in the stock root file system |
| `vsol-local/firmware/dxs/bbd.bin` | `/image/IBB12_R600.BIN` in the stock root file system |

The stock root file system is a SquashFS image in the UBI volume `ubi_r0` or `ubi_r1`. The
build extracts the Wi-Fi tables from the first file and checks all results against known
checksums. The access point firmware of the Wi-Fi chips is downloaded from the GPL release
of the Cudy GP3000. Do not publish the backup, because it contains the settings of the unit.

### Images

```sh
make -j"$(nproc)"
```

The images are created in `bin/targets/taurus/rtl9607dq/`.

An image contains the files from the directory `files/`, and the user name and host name of
the build system. Before you publish an image, remove private files from `files/`, and set
`CONFIG_KERNEL_BUILD_USER` and `CONFIG_KERNEL_BUILD_DOMAIN`.

To build only the bootloaders:

```sh
make package/boot/arm-trusted-firmware-taurus/compile
```

The certificates in the FIP are signed with the public development keys in
`package/boot/arm-trusted-firmware-taurus/files/keys`. To use other keys, set `TFA_KEY_DIR`
to a directory with the same file names.

## Credits and license

Based on OpenWrt, Linux and LuCI.

**Cortina-Access.** The Cortina network engine, GPON and SoC peripheral
drivers trace back to the GPL-2.0 sources released by Cortina-Access Limited
(the `aal_*` datapath code and the CA77xx peripheral drivers).

**BRULE Herman** (https://github.com/alphaonex86/openwrt) ported them to a Linux 6.18
OpenWrt target for the RTL9607F, the sibling of this SoC: the Cortina NI
Ethernet driver, the GPON MAC, BOSA and I2C code, the hardware flow offload,
the GPIO, UART, QSPI and PCIe drivers, the ethtool support and the GPON
protocol core. According to the commit history, the drivers were
reverse-engineered from the stock firmware, including its `ca-ne.ko` module,
with the help of Claude, and published under the GPL.

**AK Sharma** (https://github.com/AKoo7/openwrt/tree/aot5221zy) wrote the Cortina
DSA tag and the NI DSA switch driver for the Zyxel AOT-5221ZY, which this port
uses.

The boot chain uses mainline Trusted Firmware-A (BSD-3-Clause) and mainline
U-Boot. The RTL9607DQ platform code, the U-Boot board support and its drivers were
written for this tree. The Cortina QSPI and serial code is credited in the headers.

Other sources: `uvoice` and `udsp` come from `cmonroe/uvoice`; the
`xpon-agent` and `luci-app-xpon` packages descend from the Airoha GPON OMCI
packages by Matheus Sampaio Queiroga; Wi-Fi uses the upstream `rtw89` driver
and `linux-firmware`, and the RTL8192XB driver was written for this tree from
the upstream code and Realtek's GPL release.

Original authorship and file-level license notices are retained.

OpenWrt is licensed under GPL-2.0; component licenses remain applicable.
