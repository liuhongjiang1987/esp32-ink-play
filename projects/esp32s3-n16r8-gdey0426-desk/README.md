# esp32s3-n16r8-gdey0426-desk

桌面墨水屏。驱动板是 ESP32-S3-N16R8，屏幕是佳显 GDEY0426T82（4.26 寸，800×480，横屏）。公开版带番茄钟和天气。闲置后进入锁屏，画完后主控深睡。

## 文档

| 文档 | 写什么 |
| --- | --- |
| [docs/硬件.md](docs/硬件.md) | 板子、屏幕、编码器和接线 |
| [docs/目录.md](docs/目录.md) | 工程目录 |
| [docs/架构.md](docs/架构.md) | 壳、菜单、编码器、任务 |
| [docs/屏幕驱动.md](docs/屏幕驱动.md) | 面板、引脚、全刷、底图、窗口局刷 |
| [docs/应用/番茄钟.md](docs/应用/番茄钟.md) | 三档、计时、这块应用怎么刷 |
| [docs/应用/天气.md](docs/应用/天气.md) | 天气画面、数据来源、书法 |
| [scripts/weather/README.md](scripts/weather/README.md) | 天气 JSON 服务怎么启动 |

## 硬件

详见 [docs/硬件.md](docs/硬件.md)。要点：

- 主控：ESP32-S3-N16R8，16 MB Flash，8 MB PSRAM
- 屏幕：GDEY0426T82 / SSD1677
- 输入：EC11，CLK=GPIO4，DT=GPIO5，SW=GPIO6
- 屏幕 SPI：BUSY=9，CS=10，MOSI=11，SCK=12，DC=13，RST=14

## 配置

```bash
cp main/wifi_local.h.example main/wifi_local.h
```

填写：

- `DESK_WIFI_SSID` / `DESK_WIFI_PASSWORD`
- `DESK_WEATHER_URL`，例如 `http://192.168.1.10:8088/weather.json`

没有天气服务时，天气页会继续用固件里的样例。

## 编译烧录

```bash
SRC="$PWD"
rsync -a --exclude build "$SRC/" /tmp/esp32s3-n16r8-gdey0426-desk/
source ~/.espressif/tools/activate_idf_v6.1.sh
cd /tmp/esp32s3-n16r8-gdey0426-desk
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

`idf.py flash` 会同时写入应用和兰亭序字库分区。

## 怎么用

| 动作 | 菜单 | 番茄钟 | 天气 |
| --- | --- | --- | --- |
| 转动 | 换格子 | 没开始时换档 | 无 |
| 单击 | 进入应用 | 开始计时；到点后回到这一档起点 | 无 |
| 双击 | 无 | 停止计时 | 无 |
| 长按 | 无 | 回菜单 | 回菜单 |

菜单里能进入的只有「番茄」和「天气」。大约 1 分钟没人操作，会进入锁屏并深睡。转动或按下编码器可醒来回到菜单。

天气服务的启动方法见 [scripts/weather/README.md](scripts/weather/README.md)。
