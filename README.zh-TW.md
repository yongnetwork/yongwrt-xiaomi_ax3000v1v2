![Yongwrt for Xiaomi AX3000 V1 / V2](https://www.getpicion.com/wp-content/uploads/2026/12/image-9.png)

# Yongwrt for Xiaomi AX3000 V1 / V2

[简体中文](README.md) | **繁體中文** | [English](README.en.md)

小米 AX3000(RA80 / RA80V2,IPQ5018)的 Yongwrt 韌體原始碼，基於 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) openwrt-25.12 分支(上游提交 `3a0f609352e0`)。原 ImmortalWrt 說明見 [README-ImmortalWrt.md](README-ImmortalWrt.md)。

本倉庫只有韌體原始碼，不含 U-Boot。

**韌體下載:<https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/releases/latest>**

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
- **預設主機名**:Yongwrt。
- **核心模組來源**:新增 `CONFIG_KMODS_REPO` 選項，映像裡的 kmods 來源指向自建倉庫，見下文。
- **群播隔離(V2)**:YT9215S 的 IGMP/MLD 封包不再繞過連接埠隔離。之前 LAN 裝置的群播報告會從 WAN 口送出去,WAN 側的群播查詢也會進到 LAN 口。一般的廣播、群播資料本來就是隔離的。
- **FullCone NAT**:防火牆重新載入時不再清掉其他模組(例如 NSS 的 ECM)註冊的連線追蹤通知。修補來自 fabio([#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1))。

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

## NSS 版(選用)

V1 和 V2 都另有一個 NSS 版：有線轉送和兩個頻段的無線都交給 IPQ5018 內建的 NSS 網路處理器，路由器 CPU 幾乎不用工作。V1 和 V2 的 NSS 版同樣**不能混刷**。

原始碼在 [`nss` 分支](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/tree/nss),基於 fabio 提交的 [#1](https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2/pull/1)。在它的基礎上：保留原本的無線預設值(國家碼 CN、5 GHz 80 MHz),拿掉 1200/1296 MHz 超頻,NSS 預留記憶體只在 NSS 版生效。V1 的 QCA8337 交換晶片改用 802.1Q 標籤模式(`qca-8021q`)把各連接埠交給 NSS,標籤驅動移植自 [kuncy7 的 openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q)。

| 項目 | 一般版 | NSS 版 |
| --- | --- | --- |
| 有線 NAT | 核心轉送 + 軟體 flow offload | NSS 12.5 + ECM 加速，含 PPPoE |
| 無線 | 核心轉送 | ath11k NSS 卸載(2.4 GHz 和 5 GHz) |
| 開機後可用記憶體(V2) | 約 45 MiB | 約 35 MiB |
| 韌體檔名 | `*-xiaomi_ax3000-v1-*`<br>`*-xiaomi_ax3000-v2-*` | `*-xiaomi_ax3000-v1-nss-*`<br>`*-xiaomi_ax3000-v2-nss-*` |

同一台 V2、同一支手機、同一位置實測(2026-12-24,區域網路內有線電腦和 5 GHz 手機互傳):

| | 一般版 | NSS 版 |
| --- | --- | --- |
| 有線 → 手機 | 226 Mbps | 247 Mbps |
| 手機 → 有線 | 301 Mbps | 329 Mbps |
| 路由器 CPU | 30–47% | 2–7% |

兩版的無線速度都被手機限制住(250–400 Mbps),NSS 版的好處主要是 CPU 佔用低。另外測過：連續運作 14 小時沒有重開、記憶體平穩;防火牆重新載入後 ECM 加速正常;WAN/LAN 隔離(廣播、群播、IGMP)用交換器連接埠計數核對;重開機 3 次;一般版和 NSS 版之間保留設定互刷。**沒測過 PPPoE 撥號**,也只在原廠 U-Boot 的 V2 上刷過。

V1 NSS 版實測(2026-12-24,中國移動 300M 寬頻，外網測速受寬頻上限):有線 4 執行緒下載 330.7 Mbps,路由器 CPU 約 6%(一般版 355.5 Mbps、CPU 約 34%);手機在 2–3 公尺處 5 GHz 355.61 / 45.15 Mbps,2.4 GHz 199.75 / 42.98 Mbps。另外測過：連續運作 11 小時以上沒有重開、記憶體平穩;WAN/LAN 隔離(廣播、群播、IGMP)用交換器連接埠計數核對;一般版保留設定升級到 NSS 版。V1 只在刷了自編 U-Boot 的機器上刷過。

注意:

- NSS 版關掉軟體 flow offload,改由 ECM 加速。從 NSS 版刷回一般版後 flow offload 仍是關的，需要的話在「網路 → 防火牆」裡重新打開。
- NSS 版適用一般的 LAN 橋接，不支援開了 VLAN 過濾的橋接，需要 VLAN 請用一般版。
- V1 的 WAN 和 LAN 共用一條到 CPU 的 1 Gbps 通道，千兆寬頻同時跑滿上下行時會受這條通道限制。
- NSS 版的核心設定和一般版不同,kmod 是獨立一套，同樣放在自建源裡，韌體已經設定好。

編譯 NSS 版:

```sh
git clone -b nss https://github.com/yongnetwork/yongwrt-xiaomi_ax3000v1v2.git
cd yongwrt-xiaomi_ax3000v1v2
bash scripts/build-ra80v2-nss.sh
```

腳本會改寫 `feeds.conf` 和 `.config`,套上 NSS 修補後編譯。NSS 元件來自 [qosmio 的 NSS 12.5 feed](https://github.com/qosmio/nss-packages/tree/0d970dbf0185e3f53709bd803e8a466598023c57),無線修補來自 [qosmio 的 ath11k NSS 實作](https://github.com/qosmio/openwrt-ipq/tree/92a2d104145c8d265851c4b388a41bd8e9c21cd9/package/kernel/mac80211/patches/nss),QCN6122 雙射頻修正參考 [ADCDS 的 IPQ5018 移植](https://github.com/ADCDS/openwrt-xiaomi-ax3000t-rd03v2/blob/492a85d13569cf73f049db4f0a1d00b3e946910b/docs/nss-wifi-validation.md),交換器 802.1Q 標籤模式參考 [ExtremeBoy 的 YT9215S 實作](https://github.com/kuncy7/openwrt-nss-edma/pull/72),QCA8337 的標籤驅動來自 [kuncy7 的 openwrt-nss-edma](https://github.com/kuncy7/openwrt-nss-edma/tree/c3po-tag-8021q)。

## 編譯

需要 Linux 編譯環境，相依套件和 ImmortalWrt 官方要求相同。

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
- 主機名 `Yongwrt`
- Wi-Fi 預設沒有密碼，刷完請先設定

## 授權

和 OpenWrt / ImmortalWrt 一樣，以 GPL-2.0 發布，見 [COPYING](COPYING)。
