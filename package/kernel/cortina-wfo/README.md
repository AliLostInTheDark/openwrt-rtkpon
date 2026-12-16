# cortina-wfo

Wi-Fi offload (WFO) for the Cortina Taurus network engine (Realtek RTL9607DQ). It moves the TX and RX
DMA rings of PCIe radios to the engine's two packet engines (PEs), so Wi-Fi data frames reach the NI
without a CPU copy. Tested with an RTL8852CE (5 GHz, HE160) and an RTL8192XBE (2.4 GHz) on the
VSOL HG325AX30, driven by the `rtw89` driver.

## Parts

| Path | What it is |
|---|---|
| `src/` | kernel module `cortina-wfo.ko`: a platform driver bound to the `wifi-offload` node |
| `firmware/` | bare-metal MIPS32 (Taroko) code: `pe-rx.bin` for PE0 (RX), `pe-tx.bin` for PE1 (TX) |
| `src/wfo-pe-abi.h` | mailbox layout shared by the module and the firmware, checked with `_Static_assert` |
| `../../target/linux/taurus/files-6.18/include/linux/soc/cortina/cortina-wfo.h` | the interface rtw89 uses: `cortina_wfo_get()`, `cortina_wfo_put()` and the operation tables |
| `../mac80211/patches/rtl/100-109` | the rtw89 side of the hooks; patches 010-099 do not depend on it |

Source files: `wfo_main.c` (probe, radio lifecycle), `wfo_engine.c` (PE claim, firmware load, address
windows), `wfo_dma.c` (host DMA pause and PE-owned rings), `wfo_rx.c`, `wfo_tx.c`, `wfo_uplink.c`
(uplink shortcut and host reorder state), `wfo_sta.c` (peers, keys, block ack, power save), `wfo_ni.c`
(NI ports and routes), `wfo_irq.c`, `wfo_traffic.c` (100 ms sampler, A-MSDU policy), `wfo_debugfs.c`.

## Device tree

```dts
reserved-memory {
	wfo_pool: wfo-pool@c000000 {
		compatible = "shared-dma-pool";
		reg = <0x0 0x0c000000 0x0 0x3000000>;
		no-map;
	};
};

wifi_offload: wifi-offload {
	compatible = "cortina,taurus-wfo";
	memory-region = <&wfo_pool>;
};

/* in each PCI Wi-Fi node */
cortina,wfo = <&wifi_offload>;
```

The PEs read only the first 256 MiB bank of DRAM, so every buffer the module gives them comes from
this pool (48 MiB here). Bindings: `cortina,taurus-wfo.yaml` and the `cortina,wfo` property in
`realtek,rtw89-pci.yaml`.

## Behaviour to know

- rtw89 looks the block up through the phandle. If the module is not bound yet, the radio probe
  defers; an image with the phandle but without `kmod-cortina-wfo` has no Wi-Fi.
- `rmmod cortina-wfo` is refused while a radio holds the block.
- RX buffers are 12 KiB, taken from 16 KiB pool blocks: 1792 for the 5 GHz radio, 640 for 2.4 GHz.
- Station state (BA window, PN, keys) is seeded from mac80211 and read back, so mac80211 stays in
  step with frames the PE consumed. mac80211 needs the RX shortcut exports (`subsys/520-522`) and
  `IEEE80211_HW_RX_INLINE`.

## Tuning

The module has no parameters. The PE1 queueing limits (`WFO_PS_QUEUE_LIMIT`, `WFO_NI_BURST`,
`WFO_AIRTIME_QUANTUM_NS`, `WFO_AMSDU_*`, `WFO_AQL_US`) are constants in `src/wfo.h` and
`src/wfo_traffic.c`.

## Debugging

`/sys/kernel/debug/ieee80211/<phy>/pe_status` dumps the engine state: PE0 stall counters (`pe0_stall`),
reorder histogram (`pe0_reorder`), RX and TX ring state, RPQ faults. Read single lines with `grep`;
do not walk the debugfs tree.

## Building

`make package/kernel/cortina-wfo/compile`. The firmware needs `clang`, `ld.lld`, `llvm-objcopy`,
`llvm-readelf` and `python3` on the build host. `firmware/check_pe_isa.py` rejects MIPS32 SPECIAL2
and SPECIAL3 instructions that were not validated on the PE. The built `.bin` and `.elf` files are
kept in the tree.

## Measured

RTL8852CE HE160 with a mt76 client: upload 0.8 to 1.0 Gbit/s, download about 1.4 Gbit/s, no RX work
stalls or RDU over the test matrix (cold boots, rejoin stress, two-way load).

## Open items

- Download TCP retransmits (about 900 to 2500 per 10 s) are not analysed.
- A work ring larger than 2048 entries needs the PE0 context layout changed; no failing case yet.
- Pool teardown on unload is untested, because the module cannot unload under a radio.
- Radar detection and TWT are not part of the test matrix.
