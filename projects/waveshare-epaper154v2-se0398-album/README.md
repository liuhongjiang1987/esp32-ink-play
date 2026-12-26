# waveshare-epaper154v2-se0398-album

彩色墨水屏相册。驱动板是微雪 **ESP32-S3-ePaper-1.54 V2**，屏幕是华为拆机 **SE0398NZ07-FNG-A0**（3.98 寸，四色）。

日常用法：把原图按专辑放进文件夹，转成屏幕用的 `.bin`，再放到 TF 卡，或让板子通过 Wi-Fi 拉取。

## 文档

| 文档 | 写什么 |
| --- | --- |
| [docs/硬件.md](docs/硬件.md) | 板子、屏幕、TF 卡、按键和供电 |
| [docs/使用.md](docs/使用.md) | 转图、拷卡、按键和同步 |
| [tools/nas/MANIFEST.md](tools/nas/MANIFEST.md) | 相册目录和 `manifest.json` 格式 |
| [tools/nas/SYNC.md](tools/nas/SYNC.md) | Wi-Fi 同步流程 |
| [usb-tf-disk/README.md](usb-tf-disk/README.md) | 调试时把 TF 卡挂成 U 盘 |

## 硬件

- 驱动板：微雪 ESP32-S3-ePaper-1.54 V2，8 MB Flash，8 MB PSRAM
- 屏幕：SE0398，可视区 768×552，四色：黑、白、黄、红
- 存储：板载 TF 卡，FAT32
- 按键：BOOT
- 供电：USB 或板上电池。固件会读电池电压，过低时显示保底图

引脚见 `main/board_config.h` 和 [docs/硬件.md](docs/硬件.md)。

## 配置

相册固件需要 Wi-Fi 时才填写：

```bash
cp main/wifi_local.h.example main/wifi_local.h
```

- `PF_WIFI_SSID` / `PF_WIFI_PASSWORD`
- `PF_NAS_BASE_URL`：已发布相册的 HTTP 根地址

只把图片拷到 TF 卡时，也可以先填一份占位配置，保证工程能编译。

## 编译烧录

```bash
SRC="$PWD"
rsync -a --exclude build "$SRC/" /tmp/waveshare-epaper154v2-se0398-album/
source ~/.espressif/tools/activate_idf_v6.1.sh
cd /tmp/waveshare-epaper154v2-se0398-album
cp main/wifi_local.h.example main/wifi_local.h
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

## 怎么用

| 手势 | 行为 |
| --- | --- |
| BOOT 短按 | 当前专辑下一张 |
| BOOT 双击 | 当前专辑上一张 |
| BOOT 长按 | 下一专辑，从该专辑第 1 张开始 |

深睡约 30 分钟后自动下一张。每翻 3 张会全白清屏一次。

更完整的准备步骤见 [docs/使用.md](docs/使用.md)。
