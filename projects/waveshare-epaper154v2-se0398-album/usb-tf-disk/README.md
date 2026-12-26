# usb-tf-disk

把板载 TF 卡通过 Type-C 挂成电脑 U 盘，不需要读卡器。

日常相册请烧上级目录的相册固件。本工程只用于拷图。

本板进入下载模式：按住 BOOT，重新上电或插拔 USB，再松开 BOOT。

## 用法

1. 按住 BOOT 上电，烧录本工程
2. 电脑出现可移动磁盘后，把转换好的 `published/` 整份拷成卡上的 `photoframe/`
3. 确认卡上有 `photoframe/manifest.json` 和各专辑目录
4. 安全推出磁盘
5. 再烧回上级相册固件。不要执行 `erase-flash`，以免清掉 NVS

```bash
source ~/.espressif/tools/activate_idf_v6.1.sh
rsync -a --exclude build ./ /tmp/usb-tf-disk/
cd /tmp/usb-tf-disk
idf.py set-target esp32s3
idf.py -p /dev/cu.usbmodemXXXX flash
```

## 注意

- 这个模式下没有串口监视器
- 电脑和固件不能同时写卡；拷完务必先推出再烧回相册固件
- 卡须为 FAT 或 FAT32
