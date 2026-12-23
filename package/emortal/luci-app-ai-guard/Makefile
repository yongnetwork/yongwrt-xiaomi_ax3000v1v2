# SPDX-License-Identifier: GPL-2.0-only
#
# Copyright (C) 2026 RA80V2-NSS AI-Guard Suite

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-ai-guard
PKG_VERSION:=2.0
PKG_RELEASE:=1
PKG_ARCH:=all

include $(INCLUDE_DIR)/package.mk

define Package/luci-app-ai-guard
  SECTION:=luci
  CATEGORY:=LuCI
  SUBMENU:=3. Applications
  TITLE:=LuCI Support for RA80V2 AI Guard (ml-qosd v2 / ping-guard / wifi-ai-guard v2)
  DEPENDS:=+luci-base +ai-guard
  PKGARCH:=all
endef

define Build/Compile
endef

define Package/luci-app-ai-guard/install
	$(INSTALL_DIR) $(1)/www/luci-static/resources/view/ai_guard
	$(INSTALL_DATA) ./htdocs/luci-static/resources/view/ai_guard/overview.js \
		$(1)/www/luci-static/resources/view/ai_guard/overview.js

	$(INSTALL_DIR) $(1)/usr/share/luci/menu.d
	$(INSTALL_DATA) ./root/usr/share/luci/menu.d/luci-app-ai-guard.json \
		$(1)/usr/share/luci/menu.d/luci-app-ai-guard.json

	$(INSTALL_DIR) $(1)/usr/share/rpcd/acl.d
	$(INSTALL_DATA) ./root/usr/share/rpcd/acl.d/luci-app-ai-guard.json \
		$(1)/usr/share/rpcd/acl.d/luci-app-ai-guard.json
endef

$(eval $(call BuildPackage,luci-app-ai-guard))
