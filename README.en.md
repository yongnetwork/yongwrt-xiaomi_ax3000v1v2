![AX3000v1 for Xiaomi AX3000 V1 / V2](https://www.getpicion.com/wp-content/uploads/2026/12/image-9.png)

# AX3000v1 for Xiaomi AX3000 V1 / V2

[简体中文](README.md) | [繁體中文](README.zh-TW.md) | **English**

AX3000v1 firmware source for the Xiaomi AX3000 (RA80 / RA80V2, IPQ5018), based on the [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) openwrt-25.12 branch (upstream commit `3a0f609352e0`). The original ImmortalWrt readme is in [README-ImmortalWrt.md](README-ImmortalWrt.md).

This repository holds the firmware source only. It does not include U-Boot.

**Firmware downloads: <https://github.com/sharkcpt/yongwrt-xiaomi_ax3000v1v2/releases/latest>**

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
- **Default hostname**: AX3000v1.
- **Kernel module feed**: a new `CONFIG_KMODS_REPO` option points the image's kmods feed at a self-hosted repository, see below.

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

## Building

You need a Linux build host with the same prerequisites as ImmortalWrt.

```sh
git clone https://github.com/sharkcpt/yongwrt-xiaomi_ax3000v1v2.git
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
- Hostname `AX3000v1`
- Wi-Fi has no password by default: set one after flashing

## License

GPL-2.0, like OpenWrt / ImmortalWrt. See [COPYING](COPYING).
