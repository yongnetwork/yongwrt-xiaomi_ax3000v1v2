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
src-git sqm_scripts_nss https://github.com/qosmio/sqm-scripts-nss.git^4b4ed8639229be5e70cf94b73cdf7dbc09e66d5d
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

./scripts/feeds update packages luci routing telephony sqm_scripts_nss
./scripts/feeds install -a -p nss_packages
./scripts/feeds install -a -p sqm_scripts_nss
./scripts/feeds install -a

chmod +x target/linux/qualcommax/ipq50xx/base-files/etc/init.d/ra80v2-nss \
	target/linux/qualcommax/ipq50xx/base-files/etc/uci-defaults/98-ra80v2-nss
cp xiaomi_ax3000v2-nss.diffconfig .config
make defconfig
for forbidden in PACKAGE_kmod-nf-flow PACKAGE_kmod-nft-offload \
		PACKAGE_automount PACKAGE_e2fsprogs PACKAGE_losetup \
		PACKAGE_kmod-usb3 PACKAGE_kmod-usb-dwc3 PACKAGE_kmod-fs-ext4; do
	if grep -Fxq "CONFIG_$forbidden=y" .config; then
		printf 'Forbidden or unused package enabled: CONFIG_%s=y\n' "$forbidden" >&2
		exit 1
	fi
done
for option in TARGET_qualcommax_ipq50xx_DEVICE_xiaomi_ax3000-v2 \
		PACKAGE_kmod-dsa-yt921x PACKAGE_kmod-qca-nss-dp PACKAGE_kmod-qca-nss-drv \
		PACKAGE_kmod-qca-nss-ecm PACKAGE_kmod-qca-nss-drv-pppoe \
		PACKAGE_nss-firmware-ipq50xx NSS_FIRMWARE_VERSION_12_5 NSS_MEM_PROFILE_LOW \
		PACKAGE_kmod-ath11k PACKAGE_kmod-ath11k-ahb ATH11K_NSS_SUPPORT \
		NSS_DRV_WIFIOFFLOAD_ENABLE NSS_DRV_WIFI_EXT_VDEV_ENABLE \
		NSS_DRV_SHAPER_ENABLE NSS_DRV_IGS_ENABLE \
		PACKAGE_kmod-qca-nss-drv-qdisc PACKAGE_kmod-qca-nss-drv-igs \
		PACKAGE_sqm-scripts-nss PACKAGE_luci-app-sqm \
		PACKAGE_kmod-tcp-bbr \
		PACKAGE_ai-guard PACKAGE_luci-app-ai-guard; do
	grep -Fxq "CONFIG_$option=y" .config || {
		printf 'Required RA80V2 NSS setting missing: CONFIG_%s=y\n' "$option" >&2
		exit 1
	}
done

if [[ ${1-} != --configure-only ]]; then
	export DOWNLOAD_MIRROR="${DOWNLOAD_MIRROR:-https://sources.openwrt.org}"
	export CURL_OPTIONS="${CURL_OPTIONS:---max-time 60}"
	make download -j"${JOBS:-$(nproc)}"
	make -j"${JOBS:-$(nproc)}" V=s
fi
