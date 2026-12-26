#!/usr/bin/env python3
# 模块：抖动前的「近纯色」清理（无大模型）
# 只把已经接近屏色的像素钉成纯黑/白/黄/红，其余原样留给 img2bwry 抖动。
"""
用法：
  python tools/bwry_cleanup.py in.png -o out.png
"""
from __future__ import annotations

import argparse
import colorsys
from pathlib import Path

from PIL import Image

# 与 img2bwry 预览色一致，钉死后抖动不会再掺点
PURE = {
    "black": (0, 0, 0),
    "white": (255, 255, 255),
    "yellow": (240, 200, 0),
    "red": (200, 30, 30),
}


def dist2(a: tuple[int, int, int], b: tuple[int, int, int]) -> int:
    """RGB 欧氏距离平方（免开方）。"""
    return (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2


def classify_snap(
    r: int,
    g: int,
    b: int,
    *,
    white_v: float,
    white_s: float,
    black_v: float,
    chroma_min: float,
    rgb_max_dist2: int,
) -> tuple[int, int, int] | None:
    """若应钉成纯色则返回目标 RGB，否则 None（交给后续抖动）。"""
    hv, s, v = colorsys.rgb_to_hsv(r / 255.0, g / 255.0, b / 255.0)
    h_deg = hv * 360.0
    rgb = (r, g, b)

    # 1) 纸色 / 近白：高明度低饱和 → 纯白（优先，避免暖白被钉成黄）
    if v >= white_v and s <= white_s:
        return PURE["white"]

    # 2) 墨色 / 近黑：低明度 → 纯黑（书法笔触、线稿）
    if v <= black_v:
        return PURE["black"]

    # 3) 高饱和近红 / 近黄：色相落在桶内且离屏色够近
    if s >= chroma_min and v >= 0.18:
        # 红：跨 0°（约 340–25°）
        if h_deg >= 340.0 or h_deg <= 25.0:
            if dist2(rgb, PURE["red"]) <= rgb_max_dist2:
                return PURE["red"]
        # 黄：约 40–75°
        if 40.0 <= h_deg <= 75.0:
            if dist2(rgb, PURE["yellow"]) <= rgb_max_dist2:
                return PURE["yellow"]

    # 4) 兜底：与任一屏色 RGB 极近（扁平色块、压缩后的「差一点」）
    best_name = None
    best_d = rgb_max_dist2 + 1
    for name, pur in PURE.items():
        d = dist2(rgb, pur)
        if d < best_d:
            best_d = d
            best_name = name
    if best_name is not None and best_d <= rgb_max_dist2:
        # 白/黑已在上面用 HSV 处理；这里主要收紧红黄与极近灰
        return PURE[best_name]

    return None


def cleanup_image(
    im: Image.Image,
    *,
    white_v: float = 0.90,
    white_s: float = 0.12,
    black_v: float = 0.14,
    chroma_min: float = 0.35,
    rgb_max_dist: float = 55.0,
) -> Image.Image:
    """逐像素近纯色钉死；返回 RGB。"""
    src = im.convert("RGB")
    px = src.load()
    w, h = src.size
    out = Image.new("RGB", (w, h))
    dest = out.load()
    # 距离阈值平方
    lim2 = int(rgb_max_dist * rgb_max_dist)
    snapped = 0

    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            hit = classify_snap(
                r,
                g,
                b,
                white_v=white_v,
                white_s=white_s,
                black_v=black_v,
                chroma_min=chroma_min,
                rgb_max_dist2=lim2,
            )
            if hit is None:
                dest[x, y] = (r, g, b)
            else:
                dest[x, y] = hit
                snapped += 1

    total = w * h or 1
    print(f"cleanup: snapped {snapped}/{total} ({100 * snapped / total:.1f}%)")
    return out


def main() -> None:
    ap = argparse.ArgumentParser(description="近纯色清理 → 纯黑/白/黄/红（抖动前）")
    ap.add_argument("image", type=Path)
    ap.add_argument("-o", "--out", type=Path, required=True)
    ap.add_argument("--white-v", type=float, default=0.90, help="近白明度下界")
    ap.add_argument("--white-s", type=float, default=0.12, help="近白饱和上界")
    ap.add_argument("--black-v", type=float, default=0.14, help="近黑明度上界")
    ap.add_argument("--chroma-min", type=float, default=0.35, help="钉红/黄最低饱和")
    ap.add_argument(
        "--rgb-max-dist",
        type=float,
        default=55.0,
        help="与屏色 RGB 欧氏距离上限（越大钉得越狠）",
    )
    args = ap.parse_args()

    cleaned = cleanup_image(
        Image.open(args.image),
        white_v=args.white_v,
        white_s=args.white_s,
        black_v=args.black_v,
        chroma_min=args.chroma_min,
        rgb_max_dist=args.rgb_max_dist,
    )
    args.out.parent.mkdir(parents=True, exist_ok=True)
    cleaned.save(args.out)
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
