![AX3000v1 for Xiaomi AX3000 V1 / V2](https://www.getpicion.com/wp-content/uploads/2026/12/image-9.png)

# AX3000v1 for Xiaomi AX3000 V1 / V2

[简体中文](README.md) | **繁體中文** | [English](README.en.md)

小米 AX3000(RA80 / RA80V2,IPQ5018)的 AX3000v1 韌體原始碼，基於 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) openwrt-25.12 分支(上游提交 `3a0f609352e0`)。原 ImmortalWrt 說明見 [README-ImmortalWrt.md](README-ImmortalWrt.md)。

本倉庫只有韌體原始碼，不含 U-Boot。

**韌體下載:<https://github.com/sharkcpt/yongwrt-xiaomi_ax3000v1v2/releases/latest>**

**刷機教學:<https://www.getpicion.com/archives/3856>**

## 先分清 V1 和 V2

V1 和 V2 的交換晶片不同，韌體**不能混刷**。看原廠後台系統版本：型號 **RA80** 是 V1,**RA80V2** 是 V2。

| 項目 | V1(RA80) | V2(RA80V2) |
| --- | --- | --- |
| SoC | Qualcomm IPQ5018,2 核 Cortex-A53 | 同左 |
| 記憶體 / 快閃記憶體 | 256 MiB / 128 MiB NAND | 同左 |
| 交換晶片 | Qualcomm QCA8337 | Motorcomm YT9215S |
| 無線 | IPQ5018 2.4 GHz + QCN6122 5 GHz(ath11k) | 同左 |
| 網路埠 | WAN + LAN1-3,全 Gigabit | 同左 |
| 燈號 | 系統 / 網路，各有白、黃兩色 | 系統 / 網路，各有白、橙兩色 |
| 韌體檔名 | `*-xiaomi_ax3000-v1-*` | `*-xiaomi_ax3000-v2-*` |

## 改動

- **裝置支援**:`ipq5018-ax3000.dtsi` 加 `ipq5018-ax3000-v1.dts` / `-v2.dts`,UBI 配置，首次刷入的映像分成 `factory-kernel.ubi` 和 `factory-rootfs.ubi`。
- **V2 交換晶片**:新增 Motorcomm YT921x DSA 驅動。WAN 單獨走第二條 CPU 通道，不和 LAN 搶頻寬。
- **交換晶片重置**:裝置樹改用 MDIO 匯流排認得的 `reset-delay-us` / `reset-post-delay-us`,開機時真正重置一次(拉低 10 ms,放開後等 50 ms)。
- **網路埠和 MAC**:WAN 使用 ART 裡獨立的 MAC 位址，不再和 LAN 共用。V1 的 ART 只有兩個 MAC,所以只取 ART 偏移 0 和 6。
- **無線**:新增 `ipq-wifi-xiaomi_ax3000-v1` / `-v2` 板級資料，分別取自兩版各自的原廠檔案(兩版功率放大器校準不同，不能互換)。
- **256 MiB 記憶體**:ath11k 資料通道的環形緩衝區改小;預設開啟 zram 交換。
- **V1**:修好序列埠腳位和按鍵，加上第四顆燈;兩版的 WAN 燈都跟隨 WAN 埠狀態。
- **NAND**:OOB 較小的快閃記憶體退回 4-bit ECC(部分新批次 V2 使用的 W25N01GW)。
- **U-Boot 環境變數**:`fw_printenv` / `fw_setenv` 自動識別環境變數大小。
- **預設主機名**:AX3000v1。
- **核心模組來源**:新增 `CONFIG_KMODS_REPO` 選項，映像裡的 kmods 來源指向自建倉庫，見下文。

原始碼樹裡還有同一作者其他 qualcommax 機型(AX1800、AX6000、紅米 AX5400、移動 MR3000D-CI 等)的改動。它們和 AX3000 共用核心補丁，所以一起保留。

## 實測

V1、V2 都已刷入快閃記憶體實測(V2 2026-12-07,V1 2026-12-15),同一條寬頻(約 400/45 Mbps):

| 測速(下載 / 上傳，Mbps) | V1 | V2 |
| --- | --- | --- |
| 有線 | 386.10 / 47.71 | 406.18 / 45.33 |
| 5 GHz | 202.81 / 45.00(2 公尺處 297.66 / 44.80) | 350.59 / 45.18 |
| 2.4 GHz | 85.58 / 45.19(2 公尺處 132.34 / 42.60) | 105.45 / 38.80 |

兩台不是同一天、同一位置測的，無線數據只能大致比較。

驗收項目兩台都通過：拔電冷開機 3 次，每次 WAN 都是 1 Gbps;長按重置鍵 10 秒恢復原廠設定;保留設定 `sysupgrade`。

## 編譯

需要 Linux 編譯環境，相依套件和 ImmortalWrt 官方要求相同。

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

產物在 `bin/targets/qualcommax/ipq50xx/`,V1 和 V2 各一套:

- `*-initramfs-uImage.itb`:記憶體開機用
- `*-squashfs-factory-kernel.ubi` + `*-squashfs-factory-rootfs.ubi`:首次刷入用
- `*-squashfs-sysupgrade.bin`:在系統內升級用

關於 `xiaomi_ax3000v1v2.diffconfig`:

- 它開了 `CONFIG_ALL_KMODS`,會把全部核心模組都編出來，耗時很長。只想要韌體映像的話，刪掉這一行。
- 有幾個 NSS 相關模組編譯不過，所以要加 `IGNORE_ERRORS=m` 跳過。
- `CONFIG_KMODS_REPO` 指向作者發布的核心模組來源。只有核心 vermagic 完全一致的韌體(`f0ff71b4…`)才能安裝那裡的模組。自己編的韌體 vermagic 通常不同，請刪掉這一行，或改成你自己的來源。發布腳本是 [scripts/publish-kmods.sh](scripts/publish-kmods.sh)。

當時編譯用的 feeds 版本:

| feed | 提交 |
| --- | --- |
| packages | `84bd86384928` |
| luci | `d6167ea0645c` |
| routing | `cc66db23430a` |
| telephony | `2618106d5846` |

## 預設設定

- 管理位址 `192.168.1.1`,使用者 `root`,無密碼
- 主機名 `AX3000v1`
- Wi-Fi 預設沒有密碼，刷完請先設定

## 授權

和 OpenWrt / ImmortalWrt 一樣，以 GPL-2.0 發布，見 [COPYING](COPYING)。
