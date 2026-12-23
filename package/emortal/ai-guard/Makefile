# SPDX-License-Identifier: GPL-2.0-only
#
# Copyright (C) 2026 RA80V2-NSS AI-Guard Suite

include $(TOPDIR)/rules.mk

PKG_NAME:=ai-guard
PKG_VERSION:=2.0
PKG_RELEASE:=1

include $(INCLUDE_DIR)/package.mk

define Package/ai-guard
  SECTION:=net
  CATEGORY:=Network
  TITLE:=RA80V2 AI Traffic, Latency & Wi-Fi Guard Suite
  DEPENDS:=+iw +tc-tiny +nftables-json +rpcd-mod-ucode
endef

define Package/ai-guard/description
  Lightweight C daemon suite for Qualcomm NSS routers:
  - ml-qosd v2: JA3 TLS fingerprinting + sliding-window dynamic flow reclassification
  - ping-guard: 1D Kalman filter + CUSUM closed-loop latency guard for NSS SQM
  - wifi-ai-guard v2: Spectral overlap matrix + contextual Thompson sampling
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -Wall -Wextra -Werror \
		$(PKG_BUILD_DIR)/ml_qosd.c $(PKG_BUILD_DIR)/md5.c \
		-o $(PKG_BUILD_DIR)/ml-qosd -lm
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -Wall -Wextra -Werror \
		$(PKG_BUILD_DIR)/ping_guard.c \
		-o $(PKG_BUILD_DIR)/ping-guard -lm
	$(TARGET_CC) $(TARGET_CFLAGS) -O2 -Wall -Wextra -Werror \
		$(PKG_BUILD_DIR)/wifi_ai_guard.c \
		-o $(PKG_BUILD_DIR)/wifi-ai-guard -lm
endef

define Package/ai-guard/conffiles
/etc/config/ai_guard
/etc/ai-guard/ja3_rules.conf
endef

define Package/ai-guard/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/ml-qosd $(1)/usr/sbin/ml-qosd
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/ping-guard $(1)/usr/sbin/ping-guard
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/wifi-ai-guard $(1)/usr/sbin/wifi-ai-guard

	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/ai_guard.config $(1)/etc/config/ai_guard

	$(INSTALL_DIR) $(1)/etc/ai-guard
	$(INSTALL_CONF) ./files/ja3_rules.conf $(1)/etc/ai-guard/ja3_rules.conf

	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/ai-guard.init $(1)/etc/init.d/ai-guard

	$(INSTALL_DIR) $(1)/usr/share/rpcd/ucode
	$(INSTALL_DATA) ./files/ai_guard.uc $(1)/usr/share/rpcd/ucode/ai_guard
endef

$(eval $(call BuildPackage,ai-guard))
