#!/usr/bin/env python3
# 模块：任意 RGB 图 → SE0398 A0 四色 2bpp
"""
使用 OpenDisplay epaper-dithering（OKLab + 可选 Burkes/Atkinson 等）。
本屏色码：0=黑 1=白 2=黄 3=红（与 ideal_bwry.json 条目顺序一致）。
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

from PIL import Image
from epaper_dithering import DitherOptions, Palette, dither_image

# 预览色（与色码下标一致）
PALETTE_RGB = [
    (0, 0, 0),
    (255, 255, 255),
    (240, 200, 0),
    (200, 30, 30),
]

DEFAULT_PALETTE = Path(__file__).resolve().parent / "palettes" / "ideal_bwry.json"


def fit_canvas(src: Image.Image, width: int, height: int, rotate: int, mode: str) -> Image.Image:
    im = src.convert("RGB")
    if rotate:
        im = im.rotate(-rotate, expand=True)
    if mode == "contain":
        im.thumbnail((width, height), Image.Resampling.LANCZOS)
        canvas = Image.new("RGB", (width, height), PALETTE_RGB[1])
        canvas.paste(im, ((width - im.width) // 2, (height - im.height) // 2))
        return canvas
    sw, sh = im.size
    scale = max(width / sw, height / sh)
    nw, nh = max(1, int(round(sw * scale))), max(1, int(round(sh * scale)))
    im = im.resize((nw, nh), Image.Resampling.LANCZOS)
    left = (nw - width) // 2
    top = (nh - height) // 2
    return im.crop((left, top, left + width, top + height))


def pack_2bpp(indexed: Image.Image) -> bytes:
    w, h = indexed.size
    if w % 4 != 0:
        raise ValueError(f"width {w} must be multiple of 4")
    raw = indexed.tobytes()
    out = bytearray(w * h // 4)
    for y in range(h):
        row = raw[y * w : (y + 1) * w]
        for x in range(0, w, 4):
            out[y * (w // 4) + x // 4] = (
                ((row[x] & 3) << 6)
                | ((row[x + 1] & 3) << 4)
                | ((row[x + 2] & 3) << 2)
                | (row[x + 3] & 3)
            )
    return bytes(out)


def apply_preview_palette(indexed: Image.Image) -> Image.Image:
    """把索引图挂上本工程预览 RGB，便于肉眼核对。"""
    out = indexed.copy()
    pal: list[int] = []
    for c in PALETTE_RGB:
        pal.extend(c)
    pal.extend([0] * (768 - len(pal)))
    out.putpalette(pal)
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description="RGB → BWRY 2bpp via epaper-dithering")
    ap.add_argument("input", type=Path)
    ap.add_argument("-o", "--outdir", type=Path, required=True)
    ap.add_argument("--width", type=int, default=768)
    ap.add_argument("--height", type=int, default=552)
    ap.add_argument("--rotate", type=int, default=0)
    ap.add_argument("--fit", choices=("cover", "contain"), default="cover")
    ap.add_argument(
        "--palette",
        type=Path,
        default=DEFAULT_PALETTE,
        help="epaper-palette JSON（条目顺序须为 黑白黄红）",
    )
    ap.add_argument(
        "--mode",
        default="burkes",
        help="dither 算法：burkes|floyd_steinberg|atkinson|stucki|…",
    )
    ap.add_argument("--no-serpentine", action="store_true")
    args = ap.parse_args()

    args.outdir.mkdir(parents=True, exist_ok=True)
    canvas = fit_canvas(
        Image.open(args.input), args.width, args.height, args.rotate, args.fit
    )
    palette = Palette.load(str(args.palette))
    opts = DitherOptions(
        mode=args.mode,
        serpentine=not args.no_serpentine,
        snap=True,
        anchor=True,
    )
    indexed = dither_image(canvas, palette, opts)
    if indexed.size != (args.width, args.height):
        raise RuntimeError(f"unexpected size {indexed.size}")

    packed = pack_2bpp(indexed)
    stem = args.input.stem
    preview = apply_preview_palette(indexed).convert("RGB")
    preview_path = args.outdir / f"{stem}_preview.png"
    preview.save(preview_path)
    (args.outdir / f"{stem}.bin").write_bytes(
        b"BWRY" + struct.pack("<HH", args.width, args.height) + packed
    )
    frame_path = args.outdir / f"{stem}_frame.bin"
    frame_path.write_bytes(packed)

    counts = [0, 0, 0, 0]
    for byte in packed:
        for s in (6, 4, 2, 0):
            counts[(byte >> s) & 3] += 1
    total = sum(counts) or 1
    print(f"engine:  epaper-dithering mode={args.mode}")
    print(f"preview: {preview_path}")
    print(f"frame:   {frame_path}")
    print(
        "mix:     "
        + ", ".join(f"{n}={100 * counts[i] / total:.1f}%" for i, n in enumerate("黑白黄红"))
    )


if __name__ == "__main__":
    main()
