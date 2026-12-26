# photoframe 目录与清单（v2）

设备和发布目录用同一套树：你只维护专辑文件夹里的原图；转换脚本按同名结构写出 bin；板子同步时整树拉取。

## 发布根目录

```text
photoframe/
  inbox/                      # 你只改这里：按专辑分子目录放原图
    illustration/
      00_bull.jpg
      …
    calligraphy/
      LTX_001.jpeg
      …
  published/                  # 脚本生成；板子只同步这一侧
    manifest.json
    illustration/
      <frame_id>.bin
    calligraphy/
      <frame_id>.bin
```

规则：

- `inbox/<专辑名>/` ↔ `published/<专辑名>/` **同名、同级**
- 专辑名 = ASCII `id`（`[a-zA-Z0-9_-]`，≤15），也是墨水屏菜单标题（首轮无中文字模）
- 每个 `.bin` 固定 **105984** 字节（768×552×2bpp）
- 不再使用扁平的共用 `published/frames/`（旧布局仅固件兼容回退）

## manifest.json

```json
{
  "version": 2,
  "updated_at": "2026-03-18T12:00:00+08:00",
  "albums": [
    {
      "id": "illustration",
      "title": "illustration",
      "frames": [
        { "id": "a1b2c3d4e5f6", "bytes": 105984 }
      ]
    },
    {
      "id": "calligraphy",
      "title": "calligraphy",
      "frames": [
        { "id": "f6e5d4c3b2a1", "bytes": 105984 }
      ]
    }
  ]
}
```

| 字段 | 说明 |
|------|------|
| `albums[].id` | 专辑文件夹名 |
| `albums[].title` | 菜单显示（首轮建议 ASCII） |
| `frames[].id` | `published/<id>/<frame_id>.bin` 的文件名（无后缀） |
| `frames[].bytes` | 必须为 `105984` |

帧文件路径：`published/<album_id>/<frame_id>.bin`

## 设备 TF（同步后）

```text
/sdcard/photoframe/manifest.json
/sdcard/photoframe/illustration/*.bin
/sdcard/photoframe/calligraphy/*.bin
```

无 `manifest.json` 时回退扫描旧 `/sdcard/epd/00.bin`…（合成专辑 `epd`）。

## 生成

```bash
# inbox 下每个子目录 = 一个专辑，写出同名 published/<专辑>/*.bin
python tools/publish_album.py \
  --inbox ./inbox \
  --out  ./published

# 板子拉取基地址：
#   http://<服务机局域网IP>:8080/photoframe/published
```

## 同步（产品路径）

板子连上 Wi-Fi 后，按 `published/` 树增量拉取（见 `SYNC.md`）。  
本地 U 盘模式仅作调试备用。
