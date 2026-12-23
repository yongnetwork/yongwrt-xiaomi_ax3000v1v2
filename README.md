# AX3000v1 — 小米 AX3000 (RA80V2) 高通 NSS 12.5 增强版固件源码

**简体中文** | [繁體中文](README.zh-TW.md) | [English](README.en.md)

基于 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) `openwrt-25.12`（Linux `6.12.103`、`backports-6.18.26`）与 [yongnetwork/yongwrt-xiaomi_ax3000v1v2](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2) 深度定制的小米 AX3000 V2（**RA80V2**，IPQ5018 + QCN6122 + YT9215S）固件源码。

本仓库仅包含固件源码与一键构建脚本，不含 U-Boot。

- **固件下载**：<https://github.com/sharkcpt/yongwrt-xiaomi_ax3000v1v2/releases/latest>
- **刷机教程**：<https://www.getpicion.com/archives/3856>

---

## 一、先分清 V1 和 V2（严禁混刷）

V1 与 V2 的交换芯片和射频校准数据完全不同，固件**不可混刷**。查看小米官方后台系统版本：**RA80** 为 V1，**RA80V2** 为 V2。本分支（`feat/ra80v2-nss`）重点针对 **RA80V2** 做了全栈 NSS 与性能优化。

| 项目 | V1 (RA80) | V2 (RA80V2，本分支主维护) |
| --- | --- | --- |
| SoC | Qualcomm IPQ5018（双核 Cortex-A53） | 同左（支持 1008 / 1200 / **1296 MHz** 3 档调频） |
| 内存 / 闪存 | 256 MiB / 128 MiB NAND | 同左（默认启用 `zram-swap`） |
| 交换芯片 | Qualcomm QCA8337 | Motorcomm YT9215S（双 CPU 通道 802.1Q） |
| 无线射频 | IPQ5018 2.4 GHz + QCN6122 5 GHz | 同左（双频 `ath11k` + **NSS 12.5 硬件卸载**） |
| 网口 | WAN + LAN1-3 全千兆 | 同左（无 USB 硬件，已精简全部 USB/存储冗余） |
| 指示灯 | 系统 / 网络（白、黄） | 系统 / 网络（白、橙） |
| 固件文件名 | `*-xiaomi_ax3000-v1-*` | `*-xiaomi_ax3000-v2-*` |

---

## 二、本分支核心增强特性（RA80V2 NSS 完整版）

### 1. 有线 + 双频无线全链路高通 NSS 12.5 硬件加速
- 集成 `qca-nss-drv` / `qca-nss-dp` / `qca-nss-ecm` / `qca-nss-drv-pppoe` 及低内存配置（`NSS_MEM_PROFILE_LOW`，适配 256 MiB RAM）。
- 2.4 GHz（IPQ5018）与 5 GHz（QCN6122）全部开启 `ath11k` NSS 硬件数据通路（`nss_offload=1 frame_mode=2`，`nss-radio-priority` 0/1），已修复无密钥客户端授权补丁（`999-999-ra80v2-nss-authorize-keyless-peers.patch`）。
- 实测 5 GHz 160 MHz 协商速率 **2401.9 Mbps**，有线 + 无线流量均稳定走 NSS 硬件加速（0 丢包）。

### 2. FullCone NAT 与高通 NSS 零冲突共存
- 通过 `020-dont-clobber-external-ct-notifier.patch` 修复 conntrack notifier 抢占冲突，实现 `kmod-nft-fullcone` 与 NSS ECM 硬件加速同时工作，满足一级主路由游戏/P2P 需求。
- 构建脚本与配置文件强制排除与 NSS 冲突的 `kmod-nf-flow` 与 `kmod-nft-offload`。

### 3. 高通 NSS 硬件 SQM/Qdisc + TCP BBRv1
- 集成 `kmod-qca-nss-drv-qdisc`、`kmod-qca-nss-drv-igs`、`iproute2` NSS `tc` 扩展（`nssfq_codel` / `nsstbl` / `nssprio` / `nssmirred`）、`sqm-scripts-nss`（`nss-zk.qos`）与 `luci-app-sqm` 中文界面，可在硬件加速不失效的前提下实现低延迟抗缓冲膨胀（Bufferbloat）。
- 启用 Linux 6.12 原生 **TCP BBRv1**（`kmod-tcp-bbr`），开机自动设置 `net.ipv4.tcp_congestion_control=bbr`。

### 4. AI 智能护航中心（三大原生 C 引擎 + 独立 LuCI 控制页）
位于后台 **网络 → AI 智能护航**，零 Python 依赖、极低内存占用（三个二进制合计仅 ~55 KB）、**各自独立开关与中文说明**，全程不打断 NSS 硬件加速：

| 引擎 | 核心算法 | 解决痛点 |
| --- | --- | --- |
| **`ml-qosd v2`** | JA3 TLS 指纹 + 滑动窗口动态重分类 | 解决加密代理 / 长连接中途变身大流量下载或游戏时的误判，自动动态升降级 DSCP 队列 |
| **`ping-guard`** | 1D 卡尔曼滤波 + Page CUSUM 延迟闭环护航 | 平时宽带全速放行（默认 70 MB/s），堵车跳 Ping 瞬间联动 NSS 硬件 SQM 压住后台下载，恢复后平滑回升 |
| **`wifi-ai-guard v2`** | IEEE 802.11 频谱重叠矩阵 + 4 时段上下文汤普森采样 | 解决晚高峰 Wi-Fi 扎堆干扰，免试错直选最净信道；**160 MHz + US 硬锁定 `{149–177}`**，绝不跳去 `36–48`、绝不降回 80 MHz、0 秒 DFS 等待 |

### 5. 硬件驱动修复、CPU 超频与极致精简
- **YT9215S 双通道组播隔离修复**（`yt921x_l2.c`）：在 `yt921x_8021q_setup()` 中清除 `VLAN_LEAKY` 与 `IGMP_BYPASS_ISO` 标志位，根治 Wi-Fi/LAN 组播报文泄漏到 `eth0` 触发 `dropped frame` 日志的问题。
- **CPU 3 档调频超频**（`ipq5018-ax3000-v2.dts`）：支持 `1008 / 1200 / 1296 MHz`（保留 100°C 温控降频保护），配套 `luci-app-cpufreq` 后台可视化调节。
- **US 合规非 DFS 免等待 Wi-Fi 默认配置**（`mac80211.uc`）：2.4 GHz 默认 `US / HE40 / noscan=1`，5 GHz 默认 `US / HE160 / acs_exclude_dfs=1`，开机自动选定 `149–177` 160 MHz 非 DFS 信道，约 11 秒出信号，0 秒雷达静默等待。(仅为测试-请根据当地法规合理使用)
- **无 USB 硬件精简**：针对 RA80V2 无 USB 接口的硬件特点，彻底移除 `automount`、`block-mount`、`e2fsprogs`、`losetup`、`kmod-usb*`、`kmod-scsi-core`、`kmod-fs-ext4/exfat/ntfs3/vfat` 等 28 个无用内核模块与用户态工具，升级包体积压缩至 **15.28 MiB**（全镜像仅 134 个统一 `vermagic` 模块，0 缺失符号）。

---

## 三、默认设置

- **管理地址**：`192.168.1.1`
- **用户名 / 密码**：`root` / 无密码（首次登录后请立即设置密码）
- **默认主机名**：`AX3000v1`
- **Wi-Fi 默认配置**：国家码 `US`，2.4 GHz `HE40` / 5 GHz `HE160`（非 DFS 自动信道），初始无密码，刷完请先设置无线密码(仅为测试-请根据当地法规合理使用)
- **AI 智能护航入口**：LuCI 后台 → **网络 → AI 智能护航**（默认开启监测，`wifi-ai-guard v2` 自动切信道默认关闭，可按需在页面一键开启）

---

## 四、一键编译 RA80V2 NSS 固件

需要 Linux 编译环境（依赖同 OpenWrt / ImmortalWrt 官方要求）：

```sh
git clone -b feat/ra80v2-nss https://github.com/sharkcpt/yongwrt-xiaomi_ax3000v1v2.git
cd yongwrt-xiaomi_ax3000v1v2
bash scripts/build-ra80v2-nss.sh
```

> 若只想生成并校验 `.config` 不立即编译，可运行 `bash scripts/build-ra80v2-nss.sh --configure-only`。脚本会自动拉取固定版本的 feeds（含 `nss_packages` 与 `sqm_scripts_nss`）、打入 NSS 补丁，并强制校验冲突模块与无用 USB 模块已被禁用。

编译产物位于 `bin/targets/qualcommax/ipq50xx/`：
- `*-initramfs-uImage.itb`：内存启动调试用
- `*-squashfs-factory-kernel.ubi` + `*-squashfs-factory-rootfs.ubi`：首次刷入用
- `*-squashfs-sysupgrade.bin`：已在 OpenWrt/ImmortalWrt 下升级用（约 `15.28 MiB`）

### 常规 V1 / V2 非 NSS 构建

如需编译上游通用 V1 / V2 常规版本：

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

---

## 五、刷机后快速自检命令

SSH 登录路由器（`ssh root@192.168.1.1`）后可执行以下命令确认各项加速与服务正常工作：

```sh
# 1. 验证双频 ath11k NSS 硬件卸载参数（预期输出 1 和 2）
cat /sys/module/ath11k/parameters/nss_offload
cat /sys/module/ath11k/parameters/frame_mode

# 2. 验证 NSS Wi-Fi / 有线 ECM 硬件加速计数器随流量增长
ls /sys/kernel/debug/qca-nss-drv/stats/ | grep wifili
find /sys/kernel/debug/ecm -name tcp_accelerated_count -exec head -v {} +

# 3. 验证 CPU 1296 MHz 调频档位与 BBRv1
cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_available_frequencies
sysctl net.ipv4.tcp_congestion_control

# 4. 验证 AI 智能护航三引擎运行状态
ubus call ai_guard status
```

---

## 六、致谢与参考

- 上游基础适配：[yongnetwork/yongwrt-xiaomi_ax3000v1v2](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2)
- NSS 12.5 与 SQM 组件：[qosmio/nss-packages](https://github.com/qosmio/nss-packages/tree/0d970dbf0185e3f53709bd803e8a466598023c57)、[qosmio/sqm-scripts-nss](https://github.com/qosmio/sqm-scripts-nss/tree/4b4ed8639229be5e70cf94b73cdf7dbc09e66d5d)、[qosmio/openwrt-ipq](https://github.com/qosmio/openwrt-ipq/tree/92a2d104145c8d265851c4b388a41bd8e9c21cd9/package/kernel/mac80211/patches/nss)
- QCN6122 双射频 NSS 移植参考：[ADCDS/openwrt-xiaomi-ax3000t-rd03v2](https://github.com/ADCDS/openwrt-xiaomi-ax3000t-rd03v2/blob/492a85d13569cf73f049db4f0a1d00b3e946910b/docs/nss-wifi-validation.md)
- Motorcomm YT9215S 802.1Q 标签模式参考：[ExtremeBoy / openwrt-nss-edma#72](https://github.com/kuncy7/openwrt-nss-edma/pull/72)

## 许可

遵循 OpenWrt / ImmortalWrt 相同的 **GPL-2.0-only** 开源协议，详见 [COPYING](COPYING)。
