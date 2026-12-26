# esp32-ink-play

两套已经能日常使用的 ESP32-S3 墨水屏项目。目录名按「驱动板 + 屏幕 + 用途」来起，方便对上硬件。

| 目录 | 中文名 | 驱动板 | 屏幕 |
| --- | --- | --- | --- |
| [projects/esp32s3-n16r8-gdey0426-desk](projects/esp32s3-n16r8-gdey0426-desk) | 桌面墨水屏 | ESP32-S3-N16R8 | 佳显 GDEY0426T82，4.26 寸，800×480 黑白 |
| [projects/waveshare-epaper154v2-se0398-album](projects/waveshare-epaper154v2-se0398-album) | 彩色相框相册 | 微雪 ESP32-S3-ePaper-1.54 V2 | 华为拆机 SE0398，3.98 寸四色 |

桌面屏公开版只带番茄钟和天气。彩色相册按专辑翻页，照片放在 TF 卡上。

## 你需要准备什么

- ESP-IDF **v6.1**
- 对应的驱动板和屏幕
- 桌面屏还需要一颗 EC11 旋转编码器
- 彩色相册还需要一张 FAT32 的 TF 卡

Wi-Fi 名称、密码和服务地址不在仓库里。每个项目都有 `wifi_local.h.example`，复制成 `wifi_local.h` 再填写。

## 配置和服务

板子固件可以先烧。没有天气服务时，桌面屏天气页会先显示固件里的样例。彩色相册可以先把转换好的图片拷到 TF 卡。

如果要看实时天气，或让相册自动同步，再运行仓库里的脚本：

- 桌面天气：[scripts/weather](projects/esp32s3-n16r8-gdey0426-desk/scripts/weather)
- 相册转图和同步说明：[tools](projects/waveshare-epaper154v2-se0398-album/tools)

这些脚本可以跑在普通电脑或 NAS 上。把服务地址填进各自的 `wifi_local.h` 即可。

## 编译

路径含中文时，先同步到 `/tmp` 再编译。

```bash
source ~/.espressif/tools/activate_idf_v6.1.sh
```

具体步骤见各项目 README。

## 说明

- 字模来自 OPPOSans、方正小标宋的子集，完整字体文件不在仓库里。这些点阵仅用于本项目画面显示。
- 兰亭序单字来自古典书法，用来做天气页的装饰字。
- 本仓库不包含个人相册原图、运行缓存，以及任何真实的 Wi-Fi 或服务器地址。
