#!/usr/bin/env python3
# 模块：四色墨水屏脚本流水线 = 近纯色清理 → img2bwry 抖动
# 不再调用 VL Agent；语义换色取消。中间文件进临时目录，只保留 preview + frame。
"""
用法：
  python tools/bwry_pipeline.py assets/original/foo.png
  python tools/bwry_pipeline.py --all
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

# tools/ 上一级 = 工程根
ROOT = Path(__file__).resolve().parents[1]
TOOLS = Path(__file__).resolve().parent
ORIGINAL_DIR = ROOT / "assets" / "original"
CONVERTED_DIR = ROOT / "assets" / "converted"
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".webp", ".bmp"}


def run(cmd: list[str]) -> None:
    """打印并执行子进程；失败则退出。"""
    print("+", " ".join(cmd))
    subprocess.run(cmd, check=True, cwd=str(ROOT))


def process_one(
    image: Path,
    *,
    out_dir: Path,
    dither_python: Path,
    rotate: int,
    fit: str,
    mode: str,
) -> None:
    """单张：cleanup → dither；只落盘 preview + frame。"""
    if not image.is_file():
        raise SystemExit(f"找不到图片：{image}")

    out_dir.mkdir(parents=True, exist_ok=True)
    stem = image.stem
    preview = out_dir / f"{stem}_preview.png"
    frame = out_dir / f"{stem}_frame.bin"
    py = str(dither_python) if dither_python.is_file() else sys.executable

    with tempfile.TemporaryDirectory(prefix=f"bwry_{stem}_") as tmp:
        tmp_path = Path(tmp)
        cleaned = tmp_path / "cleaned.png"
        dither_staging = tmp_path / "bwry"

        # 1) 近纯色 / 纸色清理（脚本）
        run(
            [
                py,
                str(TOOLS / "bwry_cleanup.py"),
                str(image),
                "-o",
                str(cleaned),
            ]
        )

        # 2) img2bwry 抖动（保留作者中间色的近似）
        dither_staging.mkdir(parents=True, exist_ok=True)
        run(
            [
                py,
                str(TOOLS / "img2bwry.py"),
                str(cleaned),
                "-o",
                str(dither_staging),
                "--rotate",
                str(rotate),
                "--fit",
                fit,
                "--mode",
                mode,
            ]
        )
        prev_src = next(dither_staging.glob("*_preview.png"), None)
        frame_src = next(dither_staging.glob("*_frame.bin"), None)
        if prev_src is None or frame_src is None:
            raise SystemExit(f"img2bwry 未产出 preview/frame：{dither_staging}")
        preview.write_bytes(prev_src.read_bytes())
        frame.write_bytes(frame_src.read_bytes())

    print("--- pipeline done ---")
    print(f"preview: {preview}")
    print(f"frame:   {frame}")


def list_originals() -> list[Path]:
    """列出 assets/original 下全部图片。"""
    if not ORIGINAL_DIR.is_dir():
        raise SystemExit(f"缺少原图目录：{ORIGINAL_DIR}")
    files = [
        p
        for p in sorted(ORIGINAL_DIR.iterdir())
        if p.is_file() and p.suffix.lower() in IMAGE_SUFFIXES
    ]
    if not files:
        raise SystemExit(f"原图目录为空：{ORIGINAL_DIR}")
    return files


def main() -> None:
    ap = argparse.ArgumentParser(description="近纯色清理 → BWRY 抖动（无 Agent）")
    ap.add_argument("image", type=Path, nargs="?", default=None, help="单张原图")
    ap.add_argument("--all", action="store_true", help="处理 assets/original/ 全部")
    ap.add_argument("-o", "--out-dir", type=Path, default=None, help="默认 assets/converted/")
    ap.add_argument(
        "--dither-python",
        type=Path,
        default=Path("/tmp/epd-dither-venv/bin/python"),
        help="带 epaper-dithering 的 Python",
    )
    ap.add_argument("--rotate", type=int, default=270)
    ap.add_argument("--fit", choices=("cover", "contain"), default="cover")
    ap.add_argument("--mode", default="burkes")
    args = ap.parse_args()

    if args.all == bool(args.image):
        raise SystemExit("请指定一张 image，或使用 --all")

    out_dir = (args.out_dir or CONVERTED_DIR).resolve()
    images = list_originals() if args.all else [args.image.expanduser().resolve()]

    failed: list[tuple[Path, str]] = []
    for i, image in enumerate(images, 1):
        print(f"\n======== [{i}/{len(images)}] {image.name} ========")
        try:
            process_one(
                image,
                out_dir=out_dir,
                dither_python=args.dither_python,
                rotate=args.rotate,
                fit=args.fit,
                mode=args.mode,
            )
        except Exception as exc:  # noqa: BLE001
            print(f"失败：{image.name}: {exc}", file=sys.stderr)
            failed.append((image, str(exc)))

    print(f"\n完成：成功 {len(images) - len(failed)} / {len(images)}")
    if failed:
        for path, err in failed:
            print(f"  FAIL {path.name}: {err}", file=sys.stderr)
        raise SystemExit(1)


if __name__ == "__main__":
    main()
