DEVICE_VARS += BOOT_SCRIPT

define Build/mstc-header
	$(eval version=$(word 1,$(1)))
	$(eval hdrlen=$(if $(word 2,$(1)),$(word 2,$(1)),0x400))
	gzip -c $@ | tail -c8 > $@.crclen
	( \
		printf "CMOC"; \
		tail -c+5 $@.crclen; head -c4 $@.crclen; \
		printf '$(call toupper,$(LINUX_KARCH)) $(VERSION_DIST) Linux-$(LINUX_VERSION)' | \
			dd bs=64 count=1 conv=sync 2>/dev/null; \
		printf "$(version)" | \
			dd bs=64 count=1 conv=sync 2>/dev/null; \
		dd if=/dev/zero bs=$$(($(hdrlen) - 0x8c)) count=1 2>/dev/null; \
		cat $@; \
	) > $@.new
	mv $@.new $@
	rm -f $@.crclen
endef

define Device/cmcc_mr3000d-ci-common
	$(call Device/FitImageLzma)
	$(call Device/UbiFit)
	DEVICE_VENDOR := CMCC
	DEVICE_MODEL := MR3000D-CI
	DEVICE_DTS_CONFIG := config@mp03.3-m1
	SOC := ipq5018
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 128m
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-cmcc_mr3000d-ci
endef

define Device/cmcc_mr3000d-ci
	$(call Device/cmcc_mr3000d-ci-common)
	DEVICE_DTS := ipq5018-mr3000d-ci
	IMAGE_SIZE := 59392k
endef
TARGET_DEVICES += cmcc_mr3000d-ci

# Needs the rewritten partition table (flashed from the replacement U-Boot's
# web page) that merges rootfs and rootfs_1 into one 116 MiB rootfs.
define Device/cmcc_mr3000d-ci-ubootmod
	$(call Device/cmcc_mr3000d-ci-common)
	DEVICE_VARIANT := (U-Boot mod)
	DEVICE_DTS := ipq5018-mr3000d-ci-ubootmod
	IMAGE_SIZE := 118784k
endef
TARGET_DEVICES += cmcc_mr3000d-ci-ubootmod

define Device/cmcc_pz-l8
	$(call Device/FitImageLzma)
	$(call Device/UbiFit)
	DEVICE_VENDOR := CMCC
	DEVICE_MODEL := PZ-L8
	DEVICE_DTS_CONFIG := config@mp03.3
	SOC := ipq5018
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	IMAGE_SIZE := 59392k
	NAND_SIZE := 128m
endef
TARGET_DEVICES += cmcc_pz-l8

define Device/elecom_wrc-x3000gs2
	$(call Device/FitImageLzma)
	DEVICE_VENDOR := ELECOM
	DEVICE_MODEL := WRC-X3000GS2
	DEVICE_DTS_CONFIG := config@mp03.3
	SOC := ipq5018
	KERNEL_IN_UBI := 1
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	IMAGE_SIZE := 52480k
	NAND_SIZE := 128m
	IMAGES += factory.bin
	IMAGE/factory.bin := append-ubi | qsdk-ipq-factory-nand | \
		mstc-header 4.04(XZF.0)b90 | elecom-product-header WRC-X3000GS2
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-elecom_wrc-x3000gs2
endef
TARGET_DEVICES += elecom_wrc-x3000gs2

define Device/glinet_gl-b3000
	$(call Device/FitImage)
	DEVICE_VENDOR := GL.iNet
	DEVICE_MODEL := GL-B3000
	SOC := ipq5018
	KERNEL_IN_UBI := 1
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 128m
	DEVICE_DTS_CONFIG := config@mp03.5-c1
	SUPPORTED_DEVICES += b3000
	BOOT_SCRIPT:= glinet_gl-b3000.bootscript
	IMAGES := factory.img sysupgrade.bin
	IMAGE/factory.img := append-ubi | gl-qsdk-factory | append-metadata
	DEVICE_PACKAGES := \
		ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-glinet_gl-b3000 \
		dumpimage
endef
TARGET_DEVICES += glinet_gl-b3000

define Device/iodata_wn-dax3000gr
	$(call Device/FitImageLzma)
	DEVICE_VENDOR := I-O DATA
	DEVICE_MODEL := WN-DAX3000GR
	DEVICE_DTS_CONFIG := config@mp03.3
	SOC := ipq5018
	KERNEL_IN_UBI := 1
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	IMAGE_SIZE := 52480k
	NAND_SIZE := 128m
	IMAGES += factory.bin
	IMAGE/factory.bin := append-ubi | qsdk-ipq-factory-nand | \
		mstc-header 4.04(XZH.1)b90 0x480
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-iodata_wn-dax3000gr
endef
TARGET_DEVICES += iodata_wn-dax3000gr

define Device/linksys_ipq50xx_mx_base
	$(call Device/FitImageLzma)
	DEVICE_VENDOR := Linksys
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	KERNEL_SIZE := 8192k
	IMAGE_SIZE := 83968k
	NAND_SIZE := 256m
	SOC := ipq5018
	IMAGES += factory.bin
	IMAGE/factory.bin := append-kernel | pad-to $$$$(KERNEL_SIZE) | append-ubi | linksys-image type=$$$$(DEVICE_MODEL)
endef

define Device/linksys_mr5500
	$(call Device/linksys_ipq50xx_mx_base)
	DEVICE_MODEL := MR5500
	DEVICE_DTS_CONFIG := config@mp03.1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		ipq-wifi-linksys_mr5500 \
		kmod-usb-ledtrig-usbport
endef
TARGET_DEVICES += linksys_mr5500

define Device/linksys_mx2000
	$(call Device/linksys_ipq50xx_mx_base)
	DEVICE_MODEL := MX2000
	DEVICE_DTS_CONFIG := config@mp03.5-c1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-linksys_mx2000
endef
TARGET_DEVICES += linksys_mx2000

define Device/linksys_mx5500
	$(call Device/linksys_ipq50xx_mx_base)
	DEVICE_MODEL := MX5500
	DEVICE_DTS_CONFIG := config@mp03.1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		ipq-wifi-linksys_mx5500
endef
TARGET_DEVICES += linksys_mx5500

define Device/linksys_mx6200
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Linksys
	DEVICE_MODEL := MX6200
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	DEVICE_DTS_CONFIG := config@mp03.5-c1
	KERNEL_SIZE := 8192k
	IMAGE_SIZE := 51200k
	NAND_SIZE := 256m
	SOC := ipq5018
	IMAGE/factory.ubi := append-ubi | linksys-image type=$$$$(DEVICE_MODEL)
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-linksys_mx6200
endef
TARGET_DEVICES += linksys_mx6200

define Device/linksys_spnmx56
	$(call Device/linksys_ipq50xx_mx_base)
	DEVICE_MODEL := SPNMX56
	DEVICE_DTS_CONFIG := config@mp03.1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		ipq-wifi-linksys_spnmx56
endef
TARGET_DEVICES += linksys_spnmx56

define Device/xiaomi_ax6000-common
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Xiaomi
	DEVICE_MODEL := AX6000
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	DEVICE_DTS_CONFIG := config@mp03.1
	SOC := ipq5018
	NAND_SIZE := 128m
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		kmod-ath10k-ct-smallbuffers \
		ath10k-firmware-qca9887-ct \
		ipq-wifi-xiaomi_ax6000 \
		kmod-mtd-rw
endef

define Device/xiaomi_ax6000
	$(call Device/xiaomi_ax6000-common)
	DEVICE_DTS := ipq5018-ax6000
	KERNEL_SIZE := 36864k
ifneq ($(CONFIG_TARGET_ROOTFS_INITRAMFS),)
	ARTIFACTS := initramfs-factory.ubi
	ARTIFACT/initramfs-factory.ubi := append-image-stage initramfs-uImage.itb | ubinize-kernel
endif
endef
TARGET_DEVICES += xiaomi_ax6000

# Goes with the rewritten partition table: one 117.5 MiB UBI from the end of
# crash_syslog to the end of the flash, holding kernel, rootfs and
# rootfs_data. Only for boards running the replacement U-Boot, whose web
# failsafe takes the sysupgrade image directly; there is no factory image to
# hand to Xiaomi's bootloader, because that bootloader is gone by then.
define Device/xiaomi_ax6000-ubootmod
	$(call Device/xiaomi_ax6000-common)
	DEVICE_VARIANT := (U-Boot mod)
	DEVICE_DTS := ipq5018-ax6000-ubootmod
endef
TARGET_DEVICES += xiaomi_ax6000-ubootmod

define Device/xiaomi_redmi-ax5400-common
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Xiaomi
	DEVICE_MODEL := Redmi AX5400
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	DEVICE_DTS_CONFIG := config@mp03.1
	SOC := ipq5018
	NAND_SIZE := 128m
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		ipq-wifi-xiaomi_redmi-ax5400 \
		kmod-qca-nss-dp \
		kmod-dsa-qca8k \
		kmod-mtd-rw
endef

define Device/xiaomi_redmi-ax5400
	$(call Device/xiaomi_redmi-ax5400-common)
	DEVICE_DTS := ipq5018-redmi-ax5400
	KERNEL_SIZE := 36864k
ifneq ($(CONFIG_TARGET_ROOTFS_INITRAMFS),)
	ARTIFACTS := initramfs-factory.ubi
	ARTIFACT/initramfs-factory.ubi := append-image-stage initramfs-uImage.itb | ubinize-kernel
endif
endef
TARGET_DEVICES += xiaomi_redmi-ax5400

# Goes with the rewritten partition table that comes with the replacement
# U-Boot: one 117.5 MiB UBI from the end of crash_syslog to the end of the
# flash, holding kernel, rootfs and rootfs_data.
define Device/xiaomi_redmi-ax5400-ubootmod
	$(call Device/xiaomi_redmi-ax5400-common)
	DEVICE_VARIANT := (U-Boot mod)
	DEVICE_DTS := ipq5018-redmi-ax5400-ubootmod
endef
TARGET_DEVICES += xiaomi_redmi-ax5400-ubootmod

define Device/xiaomi_ax3000-v1
	$(call Device/FitImageLzma)
	$(call Device/UbiFit)
	SOC := ipq5018
	DEVICE_VENDOR := Xiaomi
	DEVICE_MODEL := AX3000
	DEVICE_VARIANT := v1
	DEVICE_DTS := ipq5018-ax3000-v1
	DEVICE_DTS_CONFIG := config@mp02.1
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 128m
	KERNEL_IN_UBI :=
	IMAGES := factory-kernel.ubi factory-rootfs.ubi sysupgrade.bin
	IMAGE/factory-kernel.ubi := append-kernel | ubinize-kernel
	IMAGE/factory-rootfs.ubi := append-ubi
	IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
	DEVICE_PACKAGES := \
		ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-xiaomi_ax3000-v1 \
		kmod-ath11k-ahb \
		kmod-qca-nss-dp \
		kmod-dsa-qca8k \
		kmod-mtd-rw
endef
TARGET_DEVICES += xiaomi_ax3000-v1

define Device/xiaomi_ax3000-v2
	$(call Device/FitImageLzma)
	$(call Device/UbiFit)
	SOC := ipq5018
	DEVICE_VENDOR := Xiaomi
	DEVICE_MODEL := AX3000
	DEVICE_VARIANT := v2
	DEVICE_DTS := ipq5018-ax3000-v2
	DEVICE_DTS_CONFIG := config@mp03.3
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 128m
	KERNEL_IN_UBI :=
	IMAGES := factory-kernel.ubi factory-rootfs.ubi sysupgrade.bin
	IMAGE/factory-kernel.ubi := append-kernel | ubinize-kernel
	IMAGE/factory-rootfs.ubi := append-ubi
	IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
	DEVICE_PACKAGES := \
		ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-xiaomi_ax3000-v2 \
		kmod-ath11k-ahb \
		kmod-qca-nss-dp \
		kmod-dsa-yt921x \
		kmod-mtd-rw \
		-kmod-usb3 \
		-kmod-usb-dwc3 \
		-kmod-usb-dwc3-qcom \
		-automount \
		-losetup
endef
TARGET_DEVICES += xiaomi_ax3000-v2

# Same split layout as the AX3000 v2, whose stock table is identical: the
# kernel UBI fills the stock 30 MiB "rootfs" window and rootfs + rootfs_data
# take a second UBI over rootfs_1 and overlay. The ADCDS OpenWrt port this is
# based on puts a 36 MiB kernel UBI there instead, hence the compat version.
define Device/xiaomi_mi-router-ax3000t-v2
	$(call Device/FitImage)
	$(call Device/UbiFit)
	SOC := ipq5018
	DEVICE_VENDOR := Xiaomi
	DEVICE_MODEL := Mi Router AX3000T
	DEVICE_VARIANT := v2 (RD03v2)
	DEVICE_DTS_CONFIG := config@mp03.3
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 128m
	KERNEL_IN_UBI :=
	DEVICE_COMPAT_VERSION := 2.0
	DEVICE_COMPAT_MESSAGE := Partition layout differs from the RD03v2 OpenWrt port. \
		Flash through the U-Boot web failsafe or from a RAM-booted initramfs.
	IMAGES := factory-kernel.ubi factory-rootfs.ubi sysupgrade.bin
	IMAGE/factory-kernel.ubi := append-kernel | ubinize-kernel
	IMAGE/factory-rootfs.ubi := append-ubi
	IMAGE/sysupgrade.bin := sysupgrade-tar | append-metadata
ifneq ($(CONFIG_TARGET_ROOTFS_INITRAMFS),)
	ARTIFACTS := initramfs-factory.ubi
	ARTIFACT/initramfs-factory.ubi := append-image-stage initramfs-uImage.itb | ubinize-kernel
endif
	DEVICE_PACKAGES := \
		ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-xiaomi_mi-router-ax3000t-v2 \
		kmod-ath11k-ahb \
		kmod-qca-nss-dp \
		kmod-mtd-rw \
		i2c-tools
endef
TARGET_DEVICES += xiaomi_mi-router-ax3000t-v2

define Device/yuncore_ax830
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Yuncore
	DEVICE_MODEL := AX830
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	SOC := ipq5018
	DEVICE_DTS_CONFIG := config@mp03.5-c1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-yuncore_ax830
endef
TARGET_DEVICES += yuncore_ax830

define Device/yuncore_ax850
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Yuncore
	DEVICE_MODEL := AX850
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	SOC := ipq5018
	DEVICE_DTS_CONFIG := config@mp03.1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018 \
		kmod-ath11k-pci \
		ath11k-firmware-qcn9074 \
		ipq-wifi-yuncore_ax850
endef
TARGET_DEVICES += yuncore_ax850

define Device/zyxel_scr50axe
	$(call Device/FitImage)
	$(call Device/UbiFit)
	DEVICE_VENDOR := Zyxel
	DEVICE_MODEL := SCR50AXE
	SOC := ipq5018
	BLOCKSIZE := 128k
	PAGESIZE := 2048
	NAND_SIZE := 256m
	DEVICE_DTS_CONFIG := config@mp03.5-c1
	DEVICE_PACKAGES := ath11k-firmware-ipq5018-qcn6122 \
		ipq-wifi-zyxel_scr50axe
endef
TARGET_DEVICES += zyxel_scr50axe
