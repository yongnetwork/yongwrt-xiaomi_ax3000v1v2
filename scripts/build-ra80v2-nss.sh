#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/.."

if (($# > 1)); then
	printf 'Usage: %s [--configure-only]\n' "$0" >&2
	exit 2
fi
case "${1-}" in
	''|--configure-only) ;;
	*) exit 2 ;;
esac

cat > feeds.conf <<'FEEDS'
src-git packages https://github.com/immortalwrt/packages.git^84bd86384928955b568988ca0e09e2c78c75173d
src-git luci https://github.com/immortalwrt/luci.git^d6167ea0645cbd1327708d85f94824f42d0eb872
src-git routing https://github.com/openwrt/routing.git^cc66db23430a923df3fe7941a097c5fd4040087b
src-git telephony https://github.com/openwrt/telephony.git^2618106d5846a4a542fdf5809f0d3ed228ce439b
src-git nss_packages https://github.com/qosmio/nss-packages.git^0d970dbf0185e3f53709bd803e8a466598023c57
FEEDS

# Install the NSS recipes first so metadata reflects the patched dependencies.
./scripts/feeds update nss_packages
feed=feeds/nss_packages
git -C "$feed" restore -- qca-nss-drv/Makefile qca-nss-ecm/Makefile qca-nss-clients/Makefile
git -C "$feed" apply "$PWD/nss/package-config.patch"
for package in qca-nss-drv qca-nss-ecm qca-nss-clients; do
	cp "nss/patches/$package/"*.patch "$feed/$package/patches/"
done
./scripts/feeds update -i nss_packages

./scripts/feeds update packages luci routing telephony
./scripts/feeds install -a -p nss_packages
./scripts/feeds install -a

chmod +x target/linux/qualcommax/ipq50xx/base-files/etc/init.d/ra80v2-nss \
	target/linux/qualcommax/ipq50xx/base-files/etc/uci-defaults/98-ra80v2-nss
cp xiaomi_ax3000v2-nss.diffconfig .config
make defconfig
for forbidden in PACKAGE_kmod-nf-flow PACKAGE_kmod-nft-offload; do
	if grep -Fxq "CONFIG_$forbidden=y" .config; then
		printf 'Conflicting non-NSS offload enabled: CONFIG_%s=y\n' "$forbidden" >&2
		exit 1
	fi
done
for option in TARGET_DEVICE_qualcommax_ipq50xx_DEVICE_xiaomi_ax3000-v1 \
		TARGET_DEVICE_qualcommax_ipq50xx_DEVICE_xiaomi_ax3000-v2 \
		PACKAGE_kmod-qca-nss-dp PACKAGE_kmod-qca-nss-drv \
		PACKAGE_kmod-qca-nss-ecm PACKAGE_kmod-qca-nss-drv-pppoe \
		PACKAGE_nss-firmware-ipq50xx NSS_FIRMWARE_VERSION_12_5 NSS_MEM_PROFILE_LOW \
		PACKAGE_kmod-ath11k PACKAGE_kmod-ath11k-ahb ATH11K_NSS_SUPPORT \
		NSS_DRV_WIFIOFFLOAD_ENABLE NSS_DRV_WIFI_EXT_VDEV_ENABLE; do
	grep -Fxq "CONFIG_$option=y" .config || {
		printf 'Required AX3000 NSS setting missing: CONFIG_%s=y\n' "$option" >&2
		exit 1
	}
done

# Per-device rootfs: each switch driver goes into its own device's image.
for option in PACKAGE_kmod-dsa-qca8k PACKAGE_kmod-dsa-yt921x; do
	grep -Eq "^CONFIG_$option=[ym]$" .config || {
		printf 'Required AX3000 switch driver missing: CONFIG_%s\n' "$option" >&2
		exit 1
	}
done

if [[ ${1-} != --configure-only ]]; then
	export DOWNLOAD_MIRROR="${DOWNLOAD_MIRROR:-https://sources.openwrt.org}"
	export CURL_OPTIONS="${CURL_OPTIONS:---max-time 60}"
	make download -j"${JOBS:-$(nproc)}"
	make -j"${JOBS:-$(nproc)}" IGNORE_ERRORS=m V=s
fi
