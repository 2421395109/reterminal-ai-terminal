#!/usr/bin/env python3
"""图片 → 墨水屏壁纸转换器 (reTerminal E1001, 800×480 1-bit).

用法:
    python3 img2wallpaper.py <图片路径> [--name 壁纸名] [--no-dither] [--invert]

输出 (默认写到 server/wallpapers/):
    <name>.bin    GxEPD2 native 位图 (48000 bytes, 0x00=black 0xFF=white) — 固件直接显示
    <name>.png    同内容预览图 (方便在电脑上看效果)

转换流程:
    1. 居中裁剪到 800:480 比例 (保持内容中心, 不拉伸变形)
    2. LANCZOS 缩放到 800×480
    3. 转 1-bit: 默认 Floyd-Steinberg 抖动 (照片有灰度质感);
       --no-dither 用纯阈值 (线条/文字类图更干净)
       --invert 反色 (深色背景壁纸用)

壁纸顺序 = 文件名排序 (如 01_xxx.bin, 02_xxx.bin), 传图时名字带数字前缀即可控制顺序.
"""
import argparse
import os
import sys
from pathlib import Path

from PIL import Image, ImageOps

W, H = 800, 480
SERVER_DIR = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(SERVER_DIR, "wallpapers")


def convert_image(img: Image.Image, dither: bool = True, invert: bool = False) -> Image.Image:
    """任意尺寸图片 → 800×480 1-bit (0=black, 1=white, GxEPD2 native 同构)."""
    img = img.convert("RGB")
    # 居中裁剪到 800:480 比例
    iw, ih = img.size
    target = W / H
    ratio = iw / ih
    if ratio > target:          # 图太宽 → 裁左右
        nw = int(ih * target)
        x0 = (iw - nw) // 2
        img = img.crop((x0, 0, x0 + nw, ih))
    elif ratio < target:        # 图太高 → 裁上下
        nh = int(iw / target)
        y0 = (ih - nh) // 2
        img = img.crop((0, y0, iw, y0 + nh))
    img = img.resize((W, H), Image.LANCZOS)
    if invert:
        img = ImageOps.invert(img)
    mode = Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE
    return img.convert("1", dither=mode)


def main() -> int:
    ap = argparse.ArgumentParser(description="图片转墨水屏壁纸 (800×480 1-bit)")
    ap.add_argument("image", help="输入图片路径 (jpg/png/webp/bmp 等)")
    ap.add_argument("--name", default=None, help="壁纸名 (默认取输入文件名, 建议带数字前缀控制顺序)")
    ap.add_argument("--no-dither", action="store_true", help="纯阈值转1bit, 不用抖动 (文字/线条图)")
    ap.add_argument("--invert", action="store_true", help="反色输出 (深色背景壁纸)")
    ap.add_argument("--out", default=OUT_DIR, help=f"输出目录 (默认 {OUT_DIR})")
    args = ap.parse_args()

    src = Path(args.image)
    if not src.is_file():
        print(f"错误: 找不到图片 {src}", file=sys.stderr)
        return 1
    name = args.name or src.stem
    # 名字清洗: 只保留安全字符
    name = "".join(c for c in name if c.isalnum() or c in "-_").strip()
    if not name:
        name = "wallpaper"

    img = Image.open(src)
    bw = convert_image(img, dither=not args.no_dither, invert=args.invert)
    assert bw.size == (W, H)

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    bin_path = out / f"{name}.bin"
    png_path = out / f"{name}.png"
    with open(bin_path, "wb") as f:
        f.write(bw.tobytes())
    bw.convert("RGB").save(png_path)

    # 目录里现有壁纸统计
    bins = sorted(out.glob("*.bin"))
    idx = [p.stem for p in bins].index(name) if any(p.stem == name for p in bins) else -1
    print(f"✓ 已生成壁纸 [{idx + 1}/{len(bins)}]: {name}")
    print(f"  bin:  {bin_path} ({bin_path.stat().st_size} bytes)")
    print(f"  png:  {png_path}")
    print(f"  壁纸顺序按文件名排序: {', '.join(p.stem for p in bins[:8])}{'…' if len(bins) > 8 else ''}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
