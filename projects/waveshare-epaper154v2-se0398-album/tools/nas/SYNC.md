# 相册同步

目标：你在 `inbox/<专辑>/` 放入原图，脚本写出 `published/<专辑>/`，墨水屏冷启动或定时自动拉齐。

## 职责划分

| 侧 | 做什么 |
| --- | --- |
| 你 | 建专辑文件夹、放原图 |
| 转换脚本 | `publish_album.py` 增量转换 |
| 板子 | 连 Wi-Fi，拉 `manifest.json`，只下载缺失的 `.bin` |

## 目录与 URL

本机或 NAS 上准备一份这样的树：

```text
photoframe/
  inbox/<专辑>/原图
  published/manifest.json
  published/<专辑>/*.bin
```

再用任意 HTTP 服务把 `published/` 提供出来。板子要填的地址类似：

```text
http://192.168.1.10:8080/photoframe/published
```

这个地址写进 `main/wifi_local.h` 的 `PF_NAS_BASE_URL`。

## 板子行为

1. 冷启动：连 Wi-Fi，拉清单，缺帧才下载，写入 TF 卡
2. 定时唤醒：距上次成功同步不少于约 6 小时才再同步
3. 失败：沿用卡上旧图；同步结束后断开 Wi-Fi
4. 清单更新不重置翻页进度；新图按清单追加

配置方法：复制 `main/wifi_local.h.example` 为 `wifi_local.h`。这个文件不要提交。

## 不做的事

- 不把原图直接发给板子，板子只同步已经转好的 `.bin`
- 不做板子回传到服务器
