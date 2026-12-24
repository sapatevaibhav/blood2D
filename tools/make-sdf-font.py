#!/usr/bin/env python3
"""Generate an 8-bit Signed Distance Field (SDF) ASCII font atlas PNG for Blood2D.

Usage:
    python3 tools/make-sdf-font.py /path/to/font.ttf out_sdf.png [--cell-w 32] [--cell-h 40] [--spread 6]

Files named `*_sdf.png` or `*.sdf.png` are automatically uploaded with LINEAR filtering
by Blood2D's Android host and rendered with `fwidth()` anti-aliasing via `CMD_SDF`.
"""
import argparse
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import distance_transform_edt


def build_sdf_atlas(font_path: str, out_path: str, cell_w: int, cell_h: int, font_px: int, spread: float, supersample: int):
    cols, rows = 16, 6  # Printable ASCII 32..127
    hi_w, hi_h = cell_w * supersample, cell_h * supersample
    hi_spread = spread * supersample
    font = ImageFont.truetype(font_path, font_px * supersample)

    atlas = np.zeros((rows * cell_h, cols * cell_w, 4), dtype=np.uint8)
    atlas[..., 0] = 255
    atlas[..., 1] = 255
    atlas[..., 2] = 255

    for code in range(32, 128):
        if code == 32 or code == 127:
            continue
        idx = code - 32
        col, row = idx % cols, idx // cols

        tile = Image.new("L", (hi_w, hi_h), 0)
        td = ImageDraw.Draw(tile)
        td.text((hi_w / 2.0, hi_h / 2.0), chr(code), fill=255, font=font, anchor="mm")
        mask = np.asarray(tile) >= 128
        if not np.any(mask):
            continue

        dist_out = distance_transform_edt(~mask)
        dist_in = distance_transform_edt(mask)
        sdf = dist_in - dist_out  # >0 inside glyph, <0 outside glyph
        norm = np.clip(0.5 + sdf / (2.0 * hi_spread), 0.0, 1.0)
        sdf_hi = Image.fromarray((norm * 255.0).astype(np.uint8), mode="L")
        sdf_lo = sdf_hi.resize((cell_w, cell_h), Image.Resampling.BILINEAR)

        y0, x0 = row * cell_h, col * cell_w
        atlas[y0:y0 + cell_h, x0:x0 + cell_w, 3] = np.asarray(sdf_lo)

    out_img = Image.fromarray(atlas, mode="RGBA")
    out_img.save(out_path)
    print(f"Wrote {out_path} ({out_img.width}x{out_img.height}, cells={cell_w}x{cell_h}, spread={spread})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("font_path")
    ap.add_argument("out_path")
    ap.add_argument("--cell-w", type=int, default=32)
    ap.add_argument("--cell-h", type=int, default=40)
    ap.add_argument("--font-px", type=int, default=26)
    ap.add_argument("--spread", type=float, default=5.0)
    ap.add_argument("--supersample", type=int, default=4)
    args = ap.parse_args()
    build_sdf_atlas(args.font_path, args.out_path, args.cell_w, args.cell_h, args.font_px, args.spread, args.supersample)


if __name__ == "__main__":
    main()
