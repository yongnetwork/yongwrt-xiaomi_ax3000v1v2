![Yongwrt for Xiaomi AX3000 V1 / V2](https://www.getpicion.com/wp-content/uploads/2026/12/image-9.png)

# Yongwrt for Xiaomi AX3000 V1 / V2

**简体中文** | [繁體中文](README.zh-TW.md) | [English](README.en.md)

小米 AX3000(RA80 / RA80V2,IPQ5018)的 Yongwrt 固件源码，基于 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) openwrt-25.12 分支(上游提交 `3a0f609352e0`)。原 ImmortalWrt 说明见 [README-ImmortalWrt.md](README-ImmortalWrt.md)。

本仓库只有固件源码，不含 U-Boot。

**固件下载:<https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/releases/latest>**

**刷机教程:<https://www.getpicion.com/archives/3856>**

## 先分清 V1 和 V2

V1 和 V2 的交换芯片不同，固件**不能混刷**。看官方后台系统版本：型号 **RA80** 是 V1,**RA80V2** 是 V2。

| 项目 | V1(RA80) | V2(RA80V2) |
| --- | --- | --- |
| SoC | Qualcomm IPQ5018,2 核 Cortex-A53 | 同左 |
| 内存 / 闪存 | 256 MiB / 128 MiB NAND | 同左 |
| 交换芯片 | Qualcomm QCA8337 | Motorcomm YT9215S |
| 无线 | IPQ5018 2.4 GHz + QCN6122 5 GHz(ath11k) | 同左 |
| 网口 | WAN + LAN1-3,全千兆 | 同左 |
| 灯 | 系统 / 网络，各有白、黄两色 | 系统 / 网络，各有白、橙两色 |
| 固件文件名 | `*-xiaomi_ax3000-v1-*` | `*-xiaomi_ax3000-v2-*` |

## 改动

- **设备支持**:`ipq5018-ax3000.dtsi` 加 `ipq5018-ax3000-v1.dts` / `-v2.dts`,UBI 布局，首次刷入的镜像分成 `factory-kernel.ubi` 和 `factory-rootfs.ubi`。
- **V2 交换芯片**:新增 Motorcomm YT921x DSA 驱动。WAN 单独走第二条 CPU 通道，不和 LAN 抢带宽。
- **交换芯片复位**:设备树里改用 MDIO 总线认的 `reset-delay-us` / `reset-post-delay-us`,开机时真正复位一次(拉低 10 ms,释放后等 50 ms)。
- **网口和 MAC**:WAN 用 ART 里单独的 MAC 地址，不再和 LAN 共用。V1 的 ART 只有两个 MAC,所以只取 ART 偏移 0 和 6。
- **无线**:新增 `ipq-wifi-xiaomi_ax3000-v1` / `-v2` 板级数据，分别取自两版各自的原厂文件(两版功放校准不同，不能互换)。
- **256 MiB 内存**:ath11k 数据通路的环形缓冲区改小;默认开启 zram 交换。
- **V1**:修好串口引脚和按键，加上第四个灯;两版的 WAN 灯都跟随 WAN 网口状态。
- **NAND**:OOB 小的闪存回退到 4-bit ECC(部分新批次 V2 用的 W25N01GW)。
- **U-Boot 环境变量**:`fw_printenv` / `fw_setenv` 自动识别环境变量大小。
- **默认主机名**:Yongwrt。
- **内核模块源**:新增 `CONFIG_KMODS_REPO` 选项，镜像里的 kmods 源指向自建仓库，见下文。
- **组播隔离(V2)**:YT9215S 的 IGMP/MLD 报文不再绕过端口隔离。之前 LAN 设备的组播报告会从 WAN 口发出去,WAN 侧的组播查询也会进到 LAN 口。普通的广播、组播数据本来就是隔离的。
- **FullCone NAT**:防火墙重载时不再清掉其他模块(例如 NSS 的 ECM)注册的连接跟踪通知。补丁来自 fabio([#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1))。

源码树里还有同一作者其他 qualcommax 机型(AX1800、AX6000、红米 AX5400、移动 MR3000D-CI 等)的改动。它们和 AX3000 共用内核补丁，所以一起保留。

## 实测

V1、V2 都已刷入闪存实测(V2 2026-12-07,V1 2026-12-15),同一条宽带(约 400/45 Mbps):

| 测速(下载 / 上传，Mbps) | V1 | V2 |
| --- | --- | --- |
| 有线 | 386.10 / 47.71 | 406.18 / 45.33 |
| 5 GHz | 202.81 / 45.00(2 米处 297.66 / 44.80) | 350.59 / 45.18 |
| 2.4 GHz | 85.58 / 45.19(2 米处 132.34 / 42.60) | 105.45 / 38.80 |

两台不是同一天、同一位置测的，无线数据只能大致对比。

验收项目两台都通过：拔电冷启动 3 次，每次 WAN 都是 1 Gbps;长按复位键 10 秒恢复出厂;保留配置 `sysupgrade`。

## NSS 版(可选)

V1 和 V2 都另有一个 NSS 版：有线转发和两个频段的无线都交给 IPQ5018 自带的 NSS 网络处理器，路由器 CPU 几乎不用干活。V1 和 V2 的 NSS 版同样**不能混刷**。

源码在 [`nss` 分支](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/tree/nss),基于 fabio 提交的 [#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1)。在它的基础上：保留原来的无线默认设置(国家码 CN、5 GHz 80 MHz),去掉 1200/1296 MHz 超频,NSS 预留内存只在 NSS 版生效。V1 的 QCA8337 交换芯片改用 802.1Q 标签模式(`qca-8021q`)把各网口交给 NSS,标签驱动移植自 [kuncy7 的 openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q)。

| 项目 | 普通版 | NSS 版 |
| --- | --- | --- |
| 有线 NAT | 内核转发 + 软件 flow offload | NSS 12.5 + ECM 加速，含 PPPoE |
| 无线 | 内核转发 | ath11k NSS 卸载(2.4 GHz 和 5 GHz) |
| 开机后可用内存(V2) | 约 45 MiB | 约 35 MiB |
| 固件文件名 | `*-xiaomi_ax3000-v1-*`<br>`*-xiaomi_ax3000-v2-*` | `*-xiaomi_ax3000-v1-nss-*`<br>`*-xiaomi_ax3000-v2-nss-*` |

同一台 V2、同一部手机、同一位置实测(2026-12-24,局域网内有线电脑和 5 GHz 手机互传):

| | 普通版 | NSS 版 |
| --- | --- | --- |
| 有线 → 手机 | 226 Mbps | 247 Mbps |
| 手机 → 有线 | 301 Mbps | 329 Mbps |
| 路由器 CPU | 30–47% | 2–7% |

两版的无线速度都被手机限住(250–400 Mbps),NSS 版的好处主要是 CPU 占用低。还测过：连续运行 14 小时无重启、内存平稳;防火墙重载后 ECM 加速正常;WAN/LAN 隔离(广播、组播、IGMP)用交换机端口计数核对;重启 3 次;普通版和 NSS 版之间保留配置互刷。**没测过 PPPoE 拨号**,也只在原厂 U-Boot 的 V2 上刷过。

V1 NSS 版实测(2026-12-24,中国移动 300M 宽带，外网测速受宽带上限):有线 4 线程下载 330.7 Mbps,路由器 CPU 约 6%(普通版 355.5 Mbps、CPU 约 34%);手机在 2–3 米处 5 GHz 355.61 / 45.15 Mbps,2.4 GHz 199.75 / 42.98 Mbps。还测过：连续运行 11 小时以上无重启、内存平稳;WAN/LAN 隔离(广播、组播、IGMP)用交换机端口计数核对;普通版保留配置升级到 NSS 版。V1 只在刷了自编 U-Boot 的机器上刷过。

注意:

- NSS 版关掉软件 flow offload,改由 ECM 加速。从 NSS 版刷回普通版后 flow offload 仍是关的，需要的话在「网络 → 防火墙」里重新打开。
- NSS 版面向普通的 LAN 网桥，不支持开了 VLAN 过滤的网桥，需要 VLAN 请用普通版。
- V1 的 WAN 和 LAN 共用一条到 CPU 的 1 Gbps 通道，千兆宽带同时跑满上下行时会受这条通道限制。
- NSS 版的内核配置和普通版不同，kmod 是单独一套，同样放在自建源里，固件已经配好。

编译 NSS 版:

```sh
git clone -b nss https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2.git
cd yongwrt-xiaomi_ax3000v1v2
bash scripts/build-ra80v2-nss.sh
```

脚本会改写 `feeds.conf` 和 `.config`,打上 NSS 补丁后编译。NSS 组件来自 [qosmio 的 NSS 12.5 feed](https://github.com/qosmio/nss-packages/tree/0d970dbf0185e3f53709bd803e8a466598023c57),无线补丁来自 [qosmio 的 ath11k NSS 实现](https://github.com/qosmio/openwrt-ipq/tree/92a2d104145c8d265851c4b388a41bd8e9c21cd9/package/kernel/mac80211/patches/nss),QCN6122 双射频修复参考 [ADCDS 的 IPQ5018 移植](https://github.com/ADCDS/openwrt-xiaomi-ax3000t-rd03v2/blob/492a85d13569cf73f049db4f0a1d00b3e946910b/docs/nss-wifi-validation.md),交换芯片 802.1Q 标签模式参考 [ExtremeBoy 的 YT9215S 实现](https://github.com/kuncy7/openwrt-nss-edma/pull/72),QCA8337 的标签驱动来自 [kuncy7 的 openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q)。

## 编译

需要 Linux 编译环境，依赖和 ImmortalWrt 官方要求相同。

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

产物在 `bin/targets/qualcommax/ipq50xx/`,V1 和 V2 各一套:

- `*-initramfs-uImage.itb`:内存启动用
- `*-squashfs-factory-kernel.ubi` + `*-squashfs-factory-rootfs.ubi`:首次刷入用
- `*-squashfs-sysupgrade.bin`:在系统里升级用

关于 `xiaomi_ax3000v1v2.diffconfig`:

- 它开了 `CONFIG_ALL_KMODS`,会把全部内核模块都编出来，耗时很长。只想要固件镜像的话，删掉这一行。
- 有几个 NSS 相关的模块编译不过，所以要加 `IGNORE_ERRORS=m` 跳过。
- `CONFIG_KMODS_REPO` 指向作者发布的内核模块源。只有内核 vermagic 完全一致的固件(`f0ff71b4…`)才能装那里的模块。自己编的固件 vermagic 一般不同，请删掉这一行，或者改成你自己的源。发布脚本是 [scripts/publish-kmods.sh](scripts/publish-kmods.sh)。

当时编译用的 feeds 版本:

| feed | 提交 |
| --- | --- |
| packages | `84bd86384928` |
| luci | `d6167ea0645c` |
| routing | `cc66db23430a` |
| telephony | `2618106d5846` |

## 编译 NSS 固件

在 Linux 源码目录运行：

```sh
bash scripts/build-ra80v2-nss.sh
```

此入口同时选择 V1(RA80)和 V2(RA80V2)以及适合 256 MiB RAM 的 NSS 配置，生成含有线 NAT、PPPoE 和双频 ath11k NSS 加速的镜像。2.4 GHz IPQ5018 和 5 GHz QCN6122 都使用 NSS 12.5 的无线数据通路。V2 的 YT9215S 的 WAN 和 LAN 仍走各自的 CPU 通道;V1 的 QCA8337 用 `qca-8021q` 标签，所有网口走 SGMII 一条通道。镜像需要的软件包编译失败会停止构建;其余可选 kmod 编译失败只跳过该 kmod。

无线 NSS 配置固定使用 backports 6.18.26 和适配补丁，内核为 Linux 6.12.103。设备树保留两款机型各自的射频校准和 QCN6122 复位配置。此配置面向普通 AP，使用独立端口和普通网桥。需要 VLAN 过滤网桥时请使用常规构建。

产物在 `bin/targets/qualcommax/ipq50xx/`。先用对应型号的 `initramfs-uImage.itb` 做内存启动。分别连接 2.4 GHz 和 5 GHz，从有线端到无线客户端双向传送持续流量，并检查：

```sh
cat /sys/module/ath11k/parameters/nss_offload
cat /sys/module/ath11k/parameters/frame_mode
ls /sys/kernel/debug/qca-nss-drv/stats/ | grep wifili
find /sys/kernel/debug/ecm -name tcp_accelerated_count
```

预期参数分别为 `1` 和 `2`。实测时观察 `wifili` 统计和 ECM 加速连接计数随流量增长。只有模块加载、两路无线实际通信和硬件计数均通过，才确认该台路由器上的无线卸载可用。

NSS 组件来自 [qosmio 的 NSS 12.5 feed](https://github.com/qosmio/nss-packages/tree/0d970dbf0185e3f53709bd803e8a466598023c57)。无线补丁来自 [qosmio 的 ath11k NSS 实现](https://github.com/qosmio/openwrt-ipq/tree/92a2d104145c8d265851c4b388a41bd8e9c21cd9/package/kernel/mac80211/patches/nss)，QCN6122 双射频及固件恢复修复参考 [ADCDS 的 IPQ5018 无线 NSS 移植](https://github.com/ADCDS/openwrt-xiaomi-ax3000t-rd03v2/blob/492a85d13569cf73f049db4f0a1d00b3e946910b/docs/nss-wifi-validation.md)。Motorcomm 标签模式参考 [ExtremeBoy 的 YT9215S 实现](https://github.com/kuncy7/openwrt-nss-edma/pull/72),QCA8337 的 `qca-8021q` 标签驱动来自 [kuncy7 的 openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q)。

## 默认设置

- 管理地址 `192.168.1.1`,用户 `root`,无密码
- 主机名 `Yongwrt`
- Wi-Fi 默认没有密码，刷完请先设置

## 许可

和 OpenWrt / ImmortalWrt 一样，以 GPL-2.0 发布，见 [COPYING](COPYING)。
