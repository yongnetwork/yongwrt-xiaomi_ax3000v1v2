![Yongwrt for Xiaomi AX3000 V1 / V2](https://www.getpicion.com/wp-content/uploads/2026/12/image-9.png)

# Yongwrt for Xiaomi AX3000 V1 / V2

[简体中文](README.md) | [繁體中文](README.zh-TW.md) | **English**

Yongwrt firmware source for the Xiaomi AX3000 (RA80 / RA80V2, IPQ5018), based on the [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) openwrt-25.12 branch (upstream commit `3a0f609352e0`). The original ImmortalWrt readme is in [README-ImmortalWrt.md](README-ImmortalWrt.md).

This repository holds the firmware source only. It does not include U-Boot.

**Firmware downloads: <https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/releases/latest>**

**Flashing guide: <https://www.getpicion.com/archives/3856>**

## V1 or V2?

V1 and V2 use different switch chips, so **their firmware is not interchangeable**. Check the system version in the stock web admin: model **RA80** is V1, **RA80V2** is V2.

| | V1 (RA80) | V2 (RA80V2) |
| --- | --- | --- |
| SoC | Qualcomm IPQ5018, dual-core Cortex-A53 | same |
| RAM / flash | 256 MiB / 128 MiB NAND | same |
| Switch | Qualcomm QCA8337 | Motorcomm YT9215S |
| Wireless | IPQ5018 2.4 GHz + QCN6122 5 GHz (ath11k) | same |
| Ports | WAN + LAN1-3, all gigabit | same |
| LEDs | system / network, white and yellow each | system / network, white and orange each |
| Image names | `*-xiaomi_ax3000-v1-*` | `*-xiaomi_ax3000-v2-*` |

## Changes

- **Device support**: `ipq5018-ax3000.dtsi` with `ipq5018-ax3000-v1.dts` / `-v2.dts`, UBI layout. The first-install image comes as `factory-kernel.ubi` plus `factory-rootfs.ubi`.
- **V2 switch**: a new Motorcomm YT921x DSA driver. WAN uses its own second CPU conduit instead of sharing bandwidth with the LAN ports.
- **Switch reset**: the device tree now uses `reset-delay-us` / `reset-post-delay-us`, the names the MDIO bus reads, so the switch really gets reset at boot (10 ms low, 50 ms settle).
- **Ports and MACs**: WAN takes its own MAC address from ART instead of sharing the LAN one. The V1 ART holds only two MACs, so only ART offsets 0 and 6 are used.
- **Wireless**: new `ipq-wifi-xiaomi_ax3000-v1` / `-v2` board data, each taken from that version's own stock files (the two have different PA calibration and cannot be swapped).
- **256 MiB RAM**: smaller ath11k data path rings; zram swap on by default.
- **V1**: fixed console pins and buttons, added the fourth LED. On both versions the WAN LED follows the WAN port.
- **NAND**: falls back to 4-bit ECC on flash with a small OOB (the W25N01GW in some newer V2 units).
- **U-Boot environment**: `fw_printenv` / `fw_setenv` detect the environment size automatically.
- **Default hostname**: Yongwrt.
- **Kernel module feed**: a new `CONFIG_KMODS_REPO` option points the image's kmods feed at a self-hosted repository, see below.
- **Multicast isolation (V2)**: IGMP and MLD frames on the YT9215S no longer bypass port isolation. Before, reports from LAN devices left through the WAN port and multicast queries from the WAN side reached the LAN ports. Ordinary broadcast and multicast data was already isolated.
- **FullCone NAT**: a firewall reload no longer removes the conntrack notifier another module (such as the NSS ECM) registered. Patch by fabio ([#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1)).

The tree also carries the same author's changes for other qualcommax devices (AX1800, AX6000, Redmi AX5400, CMCC MR3000D-CI and others). They share kernel patches with the AX3000, so they are kept.

## Test results

Both V1 and V2 were flashed and tested (V2 on 2026-12-07, V1 on 2026-12-15) on the same internet line (about 400/45 Mbps):

| Speed test (down / up, Mbps) | V1 | V2 |
| --- | --- | --- |
| Wired | 386.10 / 47.71 | 406.18 / 45.33 |
| 5 GHz | 202.81 / 45.00 (297.66 / 44.80 at 2 m) | 350.59 / 45.18 |
| 2.4 GHz | 85.58 / 45.19 (132.34 / 42.60 at 2 m) | 105.45 / 38.80 |

The two units were not tested on the same day or at the same spot, so the wireless numbers only compare roughly.

Both passed the acceptance checks: WAN came up at 1 Gbps on each of 3 cold boots; holding the reset button for 10 seconds restores the defaults; `sysupgrade` keeping settings works.

## NSS build (optional)

The V1 and the V2 each also have an NSS build: wired forwarding and both Wi-Fi bands are handed to the NSS network processor in the IPQ5018, so the router CPU has almost nothing to do. The V1 and V2 NSS images are **not interchangeable** either.

The source is on the [`nss` branch](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/tree/nss), based on [#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1) by fabio. On top of it: the usual wireless defaults are kept (country CN, 5 GHz at 80 MHz), the 1200/1296 MHz overclock is dropped, and the NSS memory reservation only applies to the NSS build. The V1's QCA8337 switch uses an 802.1Q tagging mode (`qca-8021q`) to hand each port to NSS; the tagger is ported from [kuncy7's openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q).

| | Standard build | NSS build |
| --- | --- | --- |
| Wired NAT | Kernel forwarding + software flow offload | NSS 12.5 + ECM acceleration, PPPoE included |
| Wireless | Kernel forwarding | ath11k NSS offload (2.4 GHz and 5 GHz) |
| Free memory after boot (V2) | About 45 MiB | About 35 MiB |
| Image file names | `*-xiaomi_ax3000-v1-*`<br>`*-xiaomi_ax3000-v2-*` | `*-xiaomi_ax3000-v1-nss-*`<br>`*-xiaomi_ax3000-v2-nss-*` |

Measured on the same V2 with the same phone in the same spot (2026-12-24, wired PC and 5 GHz phone on the LAN):

| | Standard build | NSS build |
| --- | --- | --- |
| Wired → phone | 226 Mbps | 247 Mbps |
| Phone → wired | 301 Mbps | 329 Mbps |
| Router CPU | 30–47% | 2–7% |

On both builds the phone limits the wireless speed (250–400 Mbps); the main gain of the NSS build is the low CPU load. Also tested: 14 hours of continuous running with no reboot and steady memory; ECM acceleration still working after firewall reloads; WAN/LAN isolation (broadcast, multicast, IGMP) checked with the switch port counters; 3 reboots; switching between the standard and NSS builds with `sysupgrade`, keeping settings. **PPPoE dial-up was not tested**, and it has only been flashed on a V2 with the stock U-Boot.

V1 NSS build, measured on 2026-12-24 (China Mobile 300M broadband; internet tests are capped by the line): 4-stream wired download 330.7 Mbps at about 6% router CPU (standard build: 355.5 Mbps at about 34%); phone at 2–3 m: 5 GHz 355.61 / 45.15 Mbps, 2.4 GHz 199.75 / 42.98 Mbps. Also tested: more than 11 hours of continuous running with no reboot and steady memory; WAN/LAN isolation (broadcast, multicast, IGMP) checked with the switch port counters; upgrading from the standard build with settings kept. The V1 build has only been flashed on a unit with our own U-Boot.

Notes:

- The NSS build turns off software flow offload and lets ECM accelerate instead. After going back from the NSS build to the standard build, flow offload stays off; turn it on again under Network → Firewall if you want it.
- The NSS build is meant for a plain LAN bridge and does not support a VLAN-filtering bridge. Use the standard build if you need VLANs.
- On the V1, WAN and LAN share one 1 Gbps link to the CPU, so gigabit broadband running full speed in both directions at once is limited by that link.
- The NSS kernel configuration differs from the standard one, so its kmods are a separate set. They are on the same self-hosted repository, and the image already points there.

To build the NSS image:

```sh
git clone -b nss https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2.git
cd yongwrt-xiaomi_ax3000v1v2
bash scripts/build-ra80v2-nss.sh
```

The script rewrites `feeds.conf` and `.config`, applies the NSS patches and builds. The NSS components come from [qosmio's NSS 12.5 feed](https://github.com/qosmio/nss-packages/tree/0d970dbf0185e3f53709bd803e8a466598023c57), the wireless patches from [qosmio's ath11k NSS work](https://github.com/qosmio/openwrt-ipq/tree/92a2d104145c8d265851c4b388a41bd8e9c21cd9/package/kernel/mac80211/patches/nss); the QCN6122 dual-radio fixes follow [ADCDS's IPQ5018 port](https://github.com/ADCDS/openwrt-xiaomi-ax3000t-rd03v2/blob/492a85d13569cf73f049db4f0a1d00b3e946910b/docs/nss-wifi-validation.md), and the switch 802.1Q tagging follows [ExtremeBoy's YT9215S work](https://github.com/kuncy7/openwrt-nss-edma/pull/72); the QCA8337 tagger comes from [kuncy7's openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q).

## Building

You need a Linux build host with the same prerequisites as ImmortalWrt.

```sh
git clone https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2.git
cd yongwrt-xiaomi_ax3000v1v2
./scripts/feeds update -a
./scripts/feeds install -a
cp xiaomi_ax3000v1v2.diffconfig .config
make defconfig
make download -j8
make -j$(nproc) IGNORE_ERRORS=m
```

The images land in `bin/targets/qualcommax/ipq50xx/`, one set each for V1 and V2:

- `*-initramfs-uImage.itb`: boot from RAM
- `*-squashfs-factory-kernel.ubi` + `*-squashfs-factory-rootfs.ubi`: first install
- `*-squashfs-sysupgrade.bin`: upgrade from a running system

About `xiaomi_ax3000v1v2.diffconfig`:

- It sets `CONFIG_ALL_KMODS`, which builds every kernel module and takes a long time. Remove that line if you only want the firmware images.
- A few NSS modules fail to build, hence `IGNORE_ERRORS=m`.
- `CONFIG_KMODS_REPO` points at the author's kernel module feed. Only firmware with exactly the same kernel vermagic (`f0ff71b4…`) can install modules from it. Your own build will usually have a different vermagic: remove the line or point it at your own feed. The publishing script is [scripts/publish-kmods.sh](scripts/publish-kmods.sh).

Feed revisions used for the build:

| feed | commit |
| --- | --- |
| packages | `84bd86384928` |
| luci | `d6167ea0645c` |
| routing | `cc66db23430a` |
| telephony | `2618106d5846` |

## Defaults

- Web/SSH at `192.168.1.1`, user `root`, no password
- Hostname `Yongwrt`
- Wi-Fi has no password by default: set one after flashing

## License

GPL-2.0, like OpenWrt / ImmortalWrt. See [COPYING](COPYING).
