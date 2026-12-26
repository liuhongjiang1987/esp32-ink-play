#!/usr/bin/env python3
# 模块：按专辑文件夹发布 photoframe/published（与 inbox 同结构，增量转换）
"""
用法：
  # inbox/<album_id>/* → published/<album_id>/<hash>.bin + manifest.json
  # 仅对新图/改动图做抖动；inbox 删除则删对应 bin
  python tools/publish_album.py --inbox /path/to/inbox --out /path/to/published

  # 强制全量重转
  python tools/publish_album.py --inbox … --out … --force

  python tools/publish_album.py --from-converted --album illustration --out assets/published --merge
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = Path(__file__).resolve().parent
FRAME_BYTES = 768 * 552 // 4  # 105984
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".webp", ".bmp", ".gif"}
# 原图 → 帧 对照表（增量依据）；板子不同步此文件
SOURCE_INDEX_NAME = ".source_index.json"


def sha12(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()[:12]


def file_sha12(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()[:12]


def run_pipeline(image: Path, staging: Path) -> Path:
    """调用 bwry_pipeline，返回生成的 *_frame.bin。"""
    staging.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [sys.executable, str(TOOLS / "bwry_pipeline.py"), str(image), "--out-dir", str(staging)],
        check=True,
        cwd=str(ROOT),
    )
    bins = list(staging.glob("*_frame.bin"))
    if not bins:
        raise SystemExit(f"未生成 frame：{image}")
    return bins[0]


def album_id_ok(s: str) -> bool:
    if not s or len(s) > 15:
        return False
    return all(c.isalnum() or c in "_-" for c in s)


def load_manifest(out: Path) -> dict:
    path = out / "manifest.json"
    if not path.is_file():
        return {"version": 2, "albums": []}
    return json.loads(path.read_text(encoding="utf-8"))


def write_manifest(out: Path, albums: list[dict]) -> None:
    doc = {
        "version": 2,
        "updated_at": datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds"),
        "albums": albums,
    }
    out.mkdir(parents=True, exist_ok=True)
    path = out / "manifest.json"
    path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {path}")


def load_source_index(out: Path) -> dict:
    path = out / SOURCE_INDEX_NAME
    if not path.is_file():
        return {"version": 1, "entries": {}}
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError:
        return {"version": 1, "entries": {}}
    if not isinstance(doc.get("entries"), dict):
        doc["entries"] = {}
    return doc


def write_source_index(out: Path, doc: dict) -> None:
    path = out / SOURCE_INDEX_NAME
    path.write_text(json.dumps(doc, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {path}")


def album_dir(out: Path, album_id: str) -> Path:
    d = out / album_id
    d.mkdir(parents=True, exist_ok=True)
    return d


def publish_bin(album_frames_dir: Path, src_bin: Path, frame_id: str | None = None) -> str:
    """写入专辑目录。frame_id 缺省则用抖动结果内容 hash；inbox 增量时用原图 hash。"""
    data = src_bin.read_bytes()
    if len(data) != FRAME_BYTES:
        raise SystemExit(f"帧长度 {len(data)} != {FRAME_BYTES}: {src_bin}")
    fid = frame_id or sha12(data)
    dst = album_frames_dir / f"{fid}.bin"
    if not dst.exists():
        shutil.copy2(src_bin, dst)
        print(f"  + {album_frames_dir.name}/{dst.name} <- {src_bin.name}")
    else:
        dst.write_bytes(data)
        print(f"  * {album_frames_dir.name}/{dst.name} <- {src_bin.name} (overwrite)")
    return fid


def upsert_album(albums: list[dict], album: dict) -> list[dict]:
    """同 id 则替换，否则追加。"""
    out: list[dict] = []
    replaced = False
    for a in albums:
        if a.get("id") == album["id"]:
            out.append(album)
            replaced = True
        else:
            out.append(a)
    if not replaced:
        out.append(album)
    return out


def source_key(album_id: str, image_name: str) -> str:
    return f"{album_id}/{image_name}"


def natural_sort_key(path: Path):
    """LTX_2 排在 LTX_10 前；保证书法等有序专辑按文件名自然序。"""
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r"(\d+)", path.name)]


def from_converted(album: str, out: Path, merge: bool) -> None:
    if not album_id_ok(album):
        raise SystemExit(f"非法 album id: {album}")
    conv = ROOT / "assets" / "converted"
    bins = sorted(conv.glob("*_frame.bin"))
    if not bins:
        raise SystemExit(f"无 converted 帧：{conv}")
    dest = album_dir(out, album)
    frames = []
    for b in bins:
        fid = publish_bin(dest, b)
        frames.append({"id": fid, "bytes": FRAME_BYTES})
    album_doc = {"id": album, "title": album, "frames": frames}
    if merge:
        man = load_manifest(out)
        albums = upsert_album(man.get("albums") or [], album_doc)
    else:
        albums = [album_doc]
    write_manifest(out, albums)


def from_inbox(inbox: Path, out: Path, force: bool = False) -> None:
    """增量：原图内容未变且 bin 在 → 跳过抖动；inbox 已删 → 删 bin。"""
    if not inbox.is_dir():
        raise SystemExit(f"inbox 不存在：{inbox}")

    index = load_source_index(out)
    entries: dict = index.setdefault("entries", {})
    albums: list[dict] = []
    kept_keys: set[str] = set()
    # album_id → 仍在使用的 frame_id
    used_frames: dict[str, set[str]] = {}

    subdirs = [p for p in sorted(inbox.iterdir()) if p.is_dir()]
    if not subdirs:
        subdirs = [inbox]
        ids = ["default"]
    else:
        ids = [p.name for p in subdirs]

    stats = {"skip": 0, "new": 0, "update": 0, "delete": 0}

    for album_path, aid in zip(subdirs, ids):
        if not album_id_ok(aid):
            print(f"跳过非法专辑名：{aid}")
            continue
        images = sorted(
            (
                p
                for p in album_path.iterdir()
                if p.is_file() and p.suffix.lower() in IMAGE_SUFFIXES
            ),
            key=natural_sort_key,
        )
        dest = album_dir(out, aid)
        used_frames.setdefault(aid, set())
        frames = []

        for img in images:
            key = source_key(aid, img.name)
            kept_keys.add(key)
            # 帧文件名 = 原图内容 hash → 无索引也能判断「已转过」
            src_hash = file_sha12(img)
            fid = src_hash
            dst_bin = dest / f"{fid}.bin"
            bin_ok = dst_bin.is_file() and dst_bin.stat().st_size == FRAME_BYTES
            prev = entries.get(key) or {}
            old_fid = prev.get("frame_id")

            if not force and bin_ok:
                stats["skip"] += 1
                print(f"  ~ skip {key} → {fid}.bin")
            else:
                with tempfile.TemporaryDirectory(prefix="pub_") as tmp:
                    frame = run_pipeline(img, Path(tmp))
                    publish_bin(dest, frame, frame_id=fid)
                if old_fid and old_fid != fid:
                    stats["update"] += 1
                    old_path = dest / f"{old_fid}.bin"
                    if old_path.is_file() and old_fid != fid:
                        # 原图改内容后 hash 变了，删旧 bin
                        old_path.unlink()
                        print(f"  - delete stale {aid}/{old_fid}.bin")
                else:
                    stats["new"] += 1

            entries[key] = {
                "source_sha12": src_hash,
                "frame_id": fid,
                "source_name": img.name,
                "album": aid,
            }
            used_frames[aid].add(fid)
            frames.append(
                {
                    "id": fid,
                    "bytes": FRAME_BYTES,
                    "source": img.name,
                }
            )

        albums.append({"id": aid, "title": aid, "frames": frames})
        print(f"album {aid}: {len(frames)} frames → {dest}")

    # inbox 已删的原图：去掉索引，并删不再被引用的 bin
    for key in list(entries.keys()):
        if key in kept_keys:
            continue
        stale = entries.pop(key)
        stats["delete"] += 1
        print(f"  - drop source {key}")
        aid = stale.get("album") or (key.split("/", 1)[0] if "/" in key else "")
        fid = stale.get("frame_id")
        if aid and fid:
            still = any(
                e.get("album") == aid and e.get("frame_id") == fid for e in entries.values()
            )
            if not still:
                bin_path = out / aid / f"{fid}.bin"
                if bin_path.is_file():
                    bin_path.unlink()
                    print(f"  - delete {aid}/{fid}.bin")

    # 专辑目录里多余的 .bin（无索引引用）也清掉
    for aid, fids in used_frames.items():
        dest = out / aid
        if not dest.is_dir():
            continue
        for bin_path in dest.glob("*.bin"):
            if bin_path.stem not in fids:
                bin_path.unlink()
                stats["delete"] += 1
                print(f"  - orphan {aid}/{bin_path.name}")

    # 更新后的 used 集合（含未改条目）
    for e in entries.values():
        aid = e.get("album")
        fid = e.get("frame_id")
        if aid and fid:
            used_frames.setdefault(aid, set()).add(fid)

    write_manifest(out, albums)
    write_source_index(out, index)
    print(
        f"done: skip={stats['skip']} new/update={stats['new'] + stats['update']} "
        f"removed_sources={stats['delete']}"
    )


def migrate_flat_frames(out: Path) -> None:
    """把旧版 published/frames/*.bin 按 manifest 拆到各专辑目录。"""
    man = load_manifest(out)
    flat = out / "frames"
    if not man.get("albums"):
        raise SystemExit("无 manifest，无法迁移")
    for a in man["albums"]:
        aid = a["id"]
        if not album_id_ok(aid):
            continue
        dest = album_dir(out, aid)
        for fr in a.get("frames") or []:
            fid = fr["id"]
            src = flat / f"{fid}.bin"
            if not src.is_file():
                src = dest / f"{fid}.bin"
            if not src.is_file():
                print(f"  ! 缺 {fid}.bin")
                continue
            dst = dest / f"{fid}.bin"
            if src.resolve() != dst.resolve():
                shutil.copy2(src, dst)
                print(f"  → {aid}/{dst.name}")
    man["version"] = 2
    write_manifest(out, man["albums"])
    if flat.is_dir():
        shutil.rmtree(flat)
        print(f"removed {flat}")


def main() -> None:
    ap = argparse.ArgumentParser(description="发布 photoframe published（按专辑分目录，增量）")
    ap.add_argument("--out", type=Path, required=True, help="published 输出目录")
    ap.add_argument("--inbox", type=Path, help="inbox 根目录（子目录=专辑）")
    ap.add_argument("--from-converted", action="store_true", help="使用 assets/converted")
    ap.add_argument("--album", default="illustration", help="--from-converted 时的专辑 id")
    ap.add_argument("--merge", action="store_true", help="合并进已有 manifest，不覆盖其它专辑")
    ap.add_argument("--force", action="store_true", help="忽略缓存，强制全部重新抖动")
    ap.add_argument(
        "--migrate-flat",
        action="store_true",
        help="把旧 frames/ 扁平布局拆到各专辑目录",
    )
    args = ap.parse_args()

    if args.migrate_flat:
        migrate_flat_frames(args.out)
    elif args.from_converted:
        from_converted(args.album, args.out, args.merge)
    elif args.inbox:
        from_inbox(args.inbox, args.out, force=args.force)
    else:
        ap.error("请指定 --inbox、--from-converted 或 --migrate-flat")


if __name__ == "__main__":
    main()
