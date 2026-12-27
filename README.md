# OpenWrt for Realtek xPON ONUs

OpenWrt with Linux 6.18 for GPON ONU and ONT devices built on Realtek PON SoCs.
The GPON stack, a userspace OMCI daemon and its LuCI pages are shared by all
devices; each SoC family has its own target.

## Devices

| Device | SoC | Target | Status | Guide |
| --- | --- | --- | --- | --- |
| VSOL HG325AX30 | RTL9607DQ "Taurus", quad Cortex-A55 | `taurus/rtl9607dq` | Daily use: GPON router with Wi-Fi 6, 2.5 Gbit/s LAN, FXS, open boot chain | [docs/hg325ax30](docs/hg325ax30/README.md) |
| VSOL V2802RH | RTL9601D, MIPS RLX (big-endian) | `realtek/rtl9601` | Bridge ONU on a live GPON line: switching in hardware, open drivers and boot chain; multicast and long runs not tested | [docs/v2802rh](docs/v2802rh/README.md) |

Installing either replaces the stock firmware. Read the device guide, and take a
full flash backup first.

## Building

```bash
git clone -b vsol-rtkpon https://github.com/AliLostInTheDark/openwrt-rtkpon.git
cd openwrt-rtkpon
./scripts/feeds update -a && ./scripts/feeds install -a
cp diffconfig/vsol-hg325ax30.diffconfig .config   # or docs/v2802rh/vsol-v2802rh.diffconfig
make defconfig
make -j$(nproc)
```

Images are in `bin/targets/<target>/<subtarget>/`. The device guides list what
else a build needs (stock firmware blobs, the FIP for the HG325AX30).

The build puts the user and host name of the PC into the kernel. Set
`CONFIG_KERNEL_BUILD_USER` and `CONFIG_KERNEL_BUILD_DOMAIN` before you share an
image, and don't share one built with private settings in `files/`.

The `luci` and `packages` feeds come from
[AliLostInTheDark/luci](https://github.com/AliLostInTheDark/luci) and
[AliLostInTheDark/packages](https://github.com/AliLostInTheDark/packages),
branches `master` and `vsol-rtkpon`: upstream plus a few changes these devices
use.

## Layout

| Path | What |
| --- | --- |
| `target/linux/taurus` | RTL9607DQ target: Cortina NI Ethernet and DSA, GPON MAC, hardware offload, SoC drivers |
| `target/linux/realtek` | RTL9601D subtarget `rtl9601`: Ethernet, DSA switch, GPON MAC |
| `target/linux/generic/files/net/xpon` | xPON core: PLOAM activation, T-CONTs, GEM ports, VLAN rules, OMCI transport, netlink interface. Used by the RTL9601D; the RTL9607DQ has its own in its target |
| `target/linux/generic/files/drivers/net/bob`, `drivers/phy/xpon` | Laser drivers (GN25L95) and PON PHYs for that core |
| `package/utils/xpon` | OMCI daemon (`omcid`), `libomci-protocol`, `xpon-agent`, `luci-app-xpon`, VLAN scan, `xpon-report` |
| `package/telephony/uvoice`, `package/telephony/udsp` | Voice (FXS) stack |
| `package/utils/cwmpd` | TR-069 client |
| `package/boot/arm-trusted-firmware-taurus`, `package/boot/uboot-taurus` | HG325AX30 boot chain (TF-A BL2/BL31, U-Boot BL33) |
| `package/boot/uboot-realtek` | V2802RH boot chain (SPL and U-Boot) |

## Credits and license

Based on OpenWrt, Linux and LuCI. The device guides credit the work each port
builds on; original authorship and file-level license notices are retained.
OpenWrt is licensed under GPL-2.0; component licenses remain applicable.
