#!/usr/bin/env python3
"""Offline asset packer for Blood2D.

Reads a game's `assets/` directory and writes a deterministic runtime bundle:
  - `manifest.json` (atlas pages, per-frame UV/trim/rotation metadata, font metrics, audio)
  - `atlas_<n>.png` RGBA8 atlas pages (NEAREST pages and separate LINEAR SDF pages)
  - `fonts/<path>.font.json` proportional font metric exports
  - audio files copied under their original relative paths

No third-party Python packages are required for PNG or Aseprite assets (pure stdlib).
Pillow is used only as an optional decoder for JPEG/WebP/GIF/BMP/HEIF inputs.

Usage:
    python3 tools/pack-assets.py --assets examples/gem-catcher/assets \
        --config examples/gem-catcher/info.json --out build/assets/gem_catcher
"""
import argparse
import json
import pathlib
import shutil
import struct
import sys
import zlib

MAX_ASSETS = 64
MAX_FRAMES = 256
MAX_FONTS = 4
MAX_GPU_SLOTS = 31  # slot 0 is the built-in white texture
MAX_AUDIO = 16
FONT_GLYPHS = 96

IMAGE_EXTENSIONS = (".aseprite", ".ase", ".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".heif", ".heic")
AUDIO_EXTENSIONS = (".wav", ".ogg", ".mp3")
SKIP_DIRS = {"images", "webkit"}
DEFAULT_SFX_SLOTS = {
    "sfx/tap.wav": 0,
    "sfx/bounce.wav": 1,
    "sfx/score.wav": 2,
    "sfx/hit.wav": 3,
    "sfx/jump.wav": 4,
}
DEFAULT_CONFIG = {
    "max_atlas_size": 2048,
    "power_of_two": True,
    "trim": True,
    "rotate": True,
    "padding": 1,
    "extrude": True,
    "compression": "none",
    "stream_pages": [],
    "fonts": {},
    "audio_slots": {},
}


def fail(msg):
    print(f"ERROR: {msg}", file=sys.stderr)
    raise SystemExit(1)


# ---------------------------------------------------------------------------
# PNG codec (stdlib only, 8-bit non-interlaced)
# ---------------------------------------------------------------------------
PNG_SIG = b"\x89PNG\r\n\x1a\n"


def _paeth(a, b, c):
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def decode_png(data, label):
    if data[:8] != PNG_SIG:
        fail(f"{label}: not a PNG file")
    pos = 8
    width = height = bit_depth = color_type = interlace = 0
    palette = None
    trns = None
    idat = bytearray()
    while pos + 8 <= len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", body[:13])
        elif ctype == b"PLTE":
            palette = body
        elif ctype == b"tRNS":
            trns = body
        elif ctype == b"IDAT":
            idat.extend(body)
        elif ctype == b"IEND":
            break
    if width <= 0 or height <= 0:
        fail(f"{label}: invalid PNG dimensions")
    if bit_depth != 8:
        fail(f"{label}: unsupported PNG bit depth {bit_depth} (expected 8-bit)")
    if interlace != 0:
        fail(f"{label}: interlaced PNG not supported; export non-interlaced PNG")
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(color_type)
    if channels is None:
        fail(f"{label}: unsupported PNG color type {color_type}")
    try:
        raw = zlib.decompress(bytes(idat))
    except zlib.error as exc:
        fail(f"{label}: corrupt PNG data ({exc})")
    stride = width * channels
    expected = (stride + 1) * height
    if len(raw) < expected:
        fail(f"{label}: truncated PNG pixel data")
    rows = []
    prev = bytearray(stride)
    p = 0
    for _ in range(height):
        ftype = raw[p]
        p += 1
        row = bytearray(raw[p:p + stride])
        p += stride
        if ftype == 1:
            for i in range(channels, stride):
                row[i] = (row[i] + row[i - channels]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                row[i] = (row[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                a = row[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                row[i] = (row[i] + _paeth(a, b, c)) & 0xFF
        elif ftype != 0:
            fail(f"{label}: unsupported PNG filter {ftype}")
        rows.append(row)
        prev = row

    out = bytearray(width * height * 4)
    o = 0
    if color_type == 6:
        for row in rows:
            out[o:o + stride] = row
            o += stride
        return width, height, bytes(out)
    tr_r = tr_g = tr_b = -1
    if color_type == 2 and trns and len(trns) >= 6:
        tr_r = struct.unpack(">H", trns[0:2])[0]
        tr_g = struct.unpack(">H", trns[2:4])[0]
        tr_b = struct.unpack(">H", trns[4:6])[0]
    key = struct.unpack(">H", trns[0:2])[0] if color_type == 0 and trns and len(trns) >= 2 else -1
    for row in rows:
        if color_type == 2:
            for x in range(width):
                r, g, b = row[x * 3], row[x * 3 + 1], row[x * 3 + 2]
                a = 0 if (r == tr_r and g == tr_g and b == tr_b) else 255
                out[o:o + 4] = bytes((r, g, b, a))
                o += 4
        elif color_type == 0:
            for x in range(width):
                g = row[x]
                a = 0 if g == key else 255
                out[o:o + 4] = bytes((g, g, g, a))
                o += 4
        elif color_type == 4:
            for x in range(width):
                g, a = row[x * 2], row[x * 2 + 1]
                out[o:o + 4] = bytes((g, g, g, a))
                o += 4
        elif color_type == 3:
            if palette is None:
                fail(f"{label}: indexed PNG missing PLTE chunk")
            for x in range(width):
                idx = row[x]
                pi = idx * 3
                if pi + 2 >= len(palette):
                    fail(f"{label}: PNG palette index out of range")
                a = trns[idx] if trns and idx < len(trns) else 255
                out[o:o + 4] = bytes((palette[pi], palette[pi + 1], palette[pi + 2], a))
                o += 4
    return width, height, bytes(out)


def _png_chunk(ctype, data):
    return struct.pack(">I", len(data)) + ctype + data + struct.pack(">I", zlib.crc32(ctype + data) & 0xFFFFFFFF)


def encode_png(width, height, rgba):
    stride = width * 4
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw.extend(rgba[y * stride:(y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (
        PNG_SIG
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + _png_chunk(b"IEND", b"")
    )


# ---------------------------------------------------------------------------
# Aseprite decoder (mirrors blood2d/assets/aseprite.blood)
# ---------------------------------------------------------------------------
class AseError(Exception):
    pass


def _u16(b, at):
    return b[at] | (b[at + 1] << 8)


def _i16(b, at):
    v = _u16(b, at)
    return v - 0x10000 if v & 0x8000 else v


def _u32(b, at):
    return b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (b[at + 3] << 24)


def _ase_string(b, at):
    if at + 2 > len(b):
        raise AseError("truncated string")
    n = _u16(b, at)
    start = at + 2
    if start + n > len(b):
        raise AseError("truncated string")
    return b[start:start + n].decode("utf-8", errors="replace"), start + n


def _composite(dst, idx, sr, sg, sb, sa, layer_opacity):
    eff_a = (sa * layer_opacity) // 255
    if eff_a == 0:
        return
    da = dst[idx + 3]
    if eff_a == 255 or da == 0:
        dst[idx] = sr
        dst[idx + 1] = sg
        dst[idx + 2] = sb
        dst[idx + 3] = eff_a
        return
    inv = 255 - eff_a
    out_a = eff_a + (da * inv) // 255
    if out_a == 0:
        return
    dst[idx] = (sr * eff_a + dst[idx] * da * inv // 255) // out_a
    dst[idx + 1] = (sg * eff_a + dst[idx + 1] * da * inv // 255) // out_a
    dst[idx + 2] = (sb * eff_a + dst[idx + 2] * da * inv // 255) // out_a
    dst[idx + 3] = out_a


def _blit_cel(dst, canvas_w, canvas_h, cel_x, cel_y, cel_w, cel_h, pixels, depth, transparent, palette, opacity):
    bpp = depth // 8
    for py in range(cel_h):
        dy = cel_y + py
        if dy < 0 or dy >= canvas_h:
            continue
        for px in range(cel_w):
            dx = cel_x + px
            if dx < 0 or dx >= canvas_w:
                continue
            src = (py * cel_w + px) * bpp
            if src + bpp > len(pixels):
                return
            dst_i = (dy * canvas_w + dx) * 4
            if depth == 32:
                _composite(dst, dst_i, pixels[src], pixels[src + 1], pixels[src + 2], pixels[src + 3], opacity)
            elif depth == 16:
                g, a = pixels[src], pixels[src + 1]
                _composite(dst, dst_i, g, g, g, a, opacity)
            elif depth == 8:
                pi = pixels[src]
                if pi == transparent:
                    continue
                p = pi * 4
                if p + 3 < len(palette):
                    _composite(dst, dst_i, palette[p], palette[p + 1], palette[p + 2], palette[p + 3], opacity)


def decode_aseprite(data, label):
    if len(data) < 128:
        fail(f"{label}: truncated Aseprite file")
    if _u16(data, 4) != 0xA5E0:
        fail(f"{label}: bad Aseprite magic")
    frame_count = _u16(data, 6)
    width = _u16(data, 8)
    height = _u16(data, 10)
    depth = _u16(data, 12)
    if depth not in (8, 16, 32):
        fail(f"{label}: unsupported Aseprite color depth {depth}")
    transparent = data[28]
    palette = bytearray(1024)
    layers = []
    tags = []
    frames = []
    pos = 128
    for _ in range(frame_count):
        if pos + 16 > len(data):
            fail(f"{label}: truncated Aseprite frame header")
        frame_size = _u32(data, pos)
        if frame_size < 16 or pos + frame_size > len(data):
            fail(f"{label}: truncated Aseprite frame")
        if _u16(data, pos + 4) != 0xF1FA:
            fail(f"{label}: bad Aseprite frame magic")
        old_chunks = _u16(data, pos + 6)
        duration_ms = _u16(data, pos + 8)
        new_chunks = _u32(data, pos + 12)
        chunk_count = new_chunks if new_chunks != 0 else old_chunks
        rgba = bytearray(width * height * 4)
        started_with_layers = len(layers)
        chunk_pos = pos + 16
        frame_end = pos + frame_size
        for _ in range(chunk_count):
            if chunk_pos + 6 > frame_end:
                fail(f"{label}: truncated Aseprite chunk")
            chunk_size = _u32(data, chunk_pos)
            if chunk_size < 6 or chunk_pos + chunk_size > frame_end:
                fail(f"{label}: invalid Aseprite chunk size")
            chunk_type = _u16(data, chunk_pos + 4)
            d = chunk_pos + 6
            d_end = chunk_pos + chunk_size
            try:
                if chunk_type == 0x2004:
                    flags = _u16(data, d)
                    kind = _u16(data, d + 2)
                    opacity = data[d + 12]
                    name, _ = _ase_string(data, d + 16)
                    layers.append((name, bool(flags & 1), opacity, kind))
                elif chunk_type == 0x2019:
                    first = _u32(data, d + 4)
                    last = _u32(data, d + 8)
                    p = d + 20
                    for entry in range(first, last + 1):
                        if p + 6 > d_end:
                            raise AseError("truncated palette")
                        eflags = _u16(data, p)
                        r, g, b, a = data[p + 2], data[p + 3], data[p + 4], data[p + 5]
                        p += 6
                        if eflags & 1:
                            _, p = _ase_string(data, p)
                        pi = entry * 4
                        if pi + 3 < len(palette):
                            palette[pi:pi + 4] = bytes((r, g, b, a))
                elif chunk_type == 0x2018:
                    tag_count = _u16(data, d)
                    p = d + 10
                    for _ in range(tag_count):
                        if p + 17 > d_end:
                            raise AseError("truncated tag")
                        from_frame = _u16(data, p)
                        to_frame = _u16(data, p + 2)
                        direction = data[p + 4]
                        name, next_p = _ase_string(data, p + 17)
                        tags.append((name, from_frame, to_frame, direction))
                        p = next_p
                elif chunk_type == 0x2005:
                    layer_idx = _u16(data, d)
                    cel_x = _i16(data, d + 2)
                    cel_y = _i16(data, d + 4)
                    cel_opacity = data[d + 6]
                    cel_type = _u16(data, d + 7)
                    visible = True
                    layer_opacity = 255
                    if layer_idx < len(layers):
                        visible = layers[layer_idx][1] and layers[layer_idx][3] == 0
                        layer_opacity = layers[layer_idx][2]
                    eff = (cel_opacity * layer_opacity) // 255
                    if visible and cel_type in (0, 2):
                        if d + 20 > d_end:
                            raise AseError("truncated cel")
                        cel_w = _u16(data, d + 16)
                        cel_h = _u16(data, d + 18)
                        payload = data[d + 20:d_end]
                        if cel_type == 2:
                            payload = zlib.decompress(payload)
                        _blit_cel(rgba, width, height, cel_x, cel_y, cel_w, cel_h, payload, depth, transparent, palette, eff)
            except (AseError, zlib.error) as exc:
                fail(f"{label}: failed to parse Aseprite chunk 0x{chunk_type:04x}: {exc}")
            chunk_pos += chunk_size
        _ = started_with_layers
        frames.append((duration_ms, bytes(rgba)))
        pos += frame_size
    if not frames:
        fail(f"{label}: Aseprite file has no frames")
    return {
        "width": width,
        "height": height,
        "frames": [f[1] for f in frames],
        "duration_ms": frames[0][0],
        "loop_mode": tags[0][3] if tags else 0,
        "tags": [
            {"name": name, "from": f0, "to": f1, "direction": direction}
            for name, f0, f1, direction in tags
        ],
        "layers": [
            {"name": name, "visible": visible, "opacity": opacity, "kind": kind}
            for name, visible, opacity, kind in layers
        ],
    }


def decode_image_file(path, rel_label):
    data = path.read_bytes()
    if path.suffix.lower() in (".ase", ".aseprite"):
        ase = decode_aseprite(data, rel_label)
        return (
            ase["width"],
            ase["height"],
            ase["frames"],
            ase["duration_ms"],
            ase["loop_mode"],
            "aseprite",
            ase["tags"],
            ase["layers"],
        )
    if data[:8] == PNG_SIG:
        w, h, rgba = decode_png(data, rel_label)
        return w, h, [rgba], 0, 0, "image", [], []
    try:
        from PIL import Image  # type: ignore
    except Exception:
        fail(f"{rel_label}: decoding non-PNG images requires Pillow (pip install Pillow), or use PNG")
    try:
        im = Image.open(path).convert("RGBA")
        w, h = im.size
        return w, h, [im.tobytes()], 0, 0, "image", [], []
    except Exception as exc:
        fail(f"{rel_label}: failed to decode image ({exc})")


# ---------------------------------------------------------------------------
# Image manipulation / packing
# ---------------------------------------------------------------------------
def trim_bounds(rgba, w, h):
    min_x, min_y = w, h
    max_x, max_y = -1, -1
    stride = w * 4
    for y in range(h):
        row = y * stride
        for x in range(w):
            if rgba[row + x * 4 + 3] != 0:
                if x < min_x:
                    min_x = x
                if x > max_x:
                    max_x = x
                if y < min_y:
                    min_y = y
                if y > max_y:
                    max_y = y
    if max_x < min_x or max_y < min_y:
        return 0, 0, min(1, w), min(1, h)
    return min_x, min_y, max_x - min_x + 1, max_y - min_y + 1


def crop_rgba(rgba, w, x, y, cw, ch):
    out = bytearray(cw * ch * 4)
    row_bytes = cw * 4
    for row in range(ch):
        si = ((y + row) * w + x) * 4
        out[row * row_bytes:(row + 1) * row_bytes] = rgba[si:si + row_bytes]
    return bytes(out)


def rotate_cw_rgba(rgba, w, h):
    # Source (x, y) -> rotated (h - 1 - y, x); output dimensions h x w.
    out = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            si = (y * w + x) * 4
            rx = h - 1 - y
            ry = x
            di = (ry * h + rx) * 4
            out[di:di + 4] = rgba[si:si + 4]
    return bytes(out)


def blit_with_extrude(dst, atlas_w, atlas_h, dx, dy, src, sw, sh, extrude):
    row_bytes = sw * 4
    for y in range(sh):
        si = y * row_bytes
        di = ((dy + y) * atlas_w + dx) * 4
        dst[di:di + row_bytes] = src[si:si + row_bytes]
    if not extrude:
        return
    if dy > 0:
        di = ((dy - 1) * atlas_w + dx) * 4
        dst[di:di + row_bytes] = src[0:row_bytes]
    if dy + sh < atlas_h:
        di = ((dy + sh) * atlas_w + dx) * 4
        src_last = (sh - 1) * row_bytes
        dst[di:di + row_bytes] = src[src_last:src_last + row_bytes]
    for y in range(sh):
        si = y * row_bytes
        if dx > 0:
            di = ((dy + y) * atlas_w + dx - 1) * 4
            dst[di:di + 4] = src[si:si + 4]
        if dx + sw < atlas_w:
            di = ((dy + y) * atlas_w + dx + sw) * 4
            si2 = y * row_bytes + (sw - 1) * 4
            dst[di:di + 4] = src[si2:si2 + 4]


def next_pow2(v):
    p = 1
    while p < v:
        p <<= 1
    return p


class Page:
    def __init__(self, padding, max_size):
        self.padding = padding
        self.max_size = max_size
        self.cursor_x = padding
        self.cursor_y = padding
        self.row_h = 0
        self.max_x = padding
        self.max_y = padding
        self.placements = []

    def _simulate(self, w, h):
        if w <= 0 or h <= 0:
            return None
        if w + self.padding * 2 > self.max_size or h + self.padding * 2 > self.max_size:
            return None
        x = self.cursor_x
        y = self.cursor_y
        row_h = self.row_h
        if x + w + self.padding > self.max_size:
            x = self.padding
            y += row_h + self.padding
            row_h = 0
        if y + h + self.padding > self.max_size:
            return None
        new_max_x = max(self.max_x, x + w + self.padding)
        new_max_y = max(self.max_y, y + h + self.padding)
        return (x, y, max(row_h, h), new_max_x, new_max_y)

    def place(self, item, allow_rotate):
        candidates = []
        tw, th = item["trim_w"], item["trim_h"]
        orientations = [(False, tw, th)]
        if allow_rotate and tw != th:
            orientations.append((True, th, tw))
        for rotated, w, h in orientations:
            sim = self._simulate(w, h)
            if sim is None:
                continue
            x, y, row_h, new_max_x, new_max_y = sim
            key = (new_max_y, new_max_x, 1 if rotated else 0, y, x)
            candidates.append((key, rotated, x, y, w, h, row_h, new_max_x, new_max_y))
        if not candidates:
            return False
        candidates.sort(key=lambda c: c[0])
        _, rotated, x, y, w, h, row_h, new_max_x, new_max_y = candidates[0]
        self.cursor_x = x + w + self.padding
        self.cursor_y = y
        self.row_h = row_h
        self.max_x = new_max_x
        self.max_y = new_max_y
        self.placements.append({
            "item": item,
            "x": x,
            "y": y,
            "store_w": w,
            "store_h": h,
            "rotated": rotated,
        })
        return True

    def final_dims(self, power_of_two):
        w = max(1, self.max_x)
        h = max(1, self.max_y)
        if power_of_two:
            w = next_pow2(w)
            h = next_pow2(h)
        if w > self.max_size:
            w = self.max_size
        if h > self.max_size:
            h = self.max_size
        return w, h


def build_pages(items, cfg, filter_name):
    max_size = cfg["max_atlas_size"]
    padding = cfg["padding"]
    rotate = cfg["rotate"]
    power_of_two = cfg["power_of_two"]
    pages = []
    current = None
    for item in items:
        allow_rotate = rotate and not item["is_font"]
        if current is not None and current.place(item, allow_rotate):
            continue
        if current is not None and current.placements:
            pages.append(current)
        current = Page(padding, max_size)
        if not current.place(item, allow_rotate):
            w, h = item["trim_w"], item["trim_h"]
            fail(
                f"{item['path']} (frame {item['frame_index']}): trimmed sprite {w}x{h} "
                f"does not fit in assets.max_atlas_size={max_size} with padding={padding} "
                f"({filter_name} page). Increase assets.max_atlas_size, lower padding, or shrink the asset."
            )
    if current is not None and current.placements:
        pages.append(current)
    result = []
    for page in pages:
        w, h = page.final_dims(power_of_two)
        result.append((page, w, h))
    return result


def compute_font_metrics(path, width, height, rgba, cfg_fonts, label):
    base = pathlib.PurePosixPath(path).name.lower()
    is_sdf = base.endswith("_sdf.png") or base.endswith(".sdf.png")
    fcfg = dict(cfg_fonts.get(path, {}))
    cols = int(fcfg.get("cols", 16))
    rows = int(fcfg.get("rows", 6))
    first_char = int(fcfg.get("first_char", 32))
    char_count = int(fcfg.get("char_count", min(cols * rows, FONT_GLYPHS)))
    line_gap = float(fcfg.get("line_gap", 2.0))
    if "is_sdf" in fcfg:
        is_sdf = bool(fcfg["is_sdf"])
    if cols <= 0 or rows <= 0:
        fail(f"{label}: font cols/rows must be > 0")
    if first_char < 0 or first_char > 255:
        fail(f"{label}: font first_char must be in 0..255 (got {first_char})")
    if char_count <= 0 or char_count > FONT_GLYPHS:
        fail(f"{label}: font char_count must be in 1..{FONT_GLYPHS} (got {char_count})")
    if width % cols != 0 or height % rows != 0:
        fail(f"{label}: font atlas {width}x{height} is not divisible by grid {cols}x{rows}")
    cell_w = width // cols
    cell_h = height // rows
    threshold = 128 if is_sdf else 1
    margin = 2 if is_sdf else 1
    spacing = max(1, round(cell_w * (0.10 if is_sdf else 0.14)))
    advances_px = []
    advances_units = []
    offsets_px = []
    offsets_units = []
    for idx in range(FONT_GLYPHS):
        if idx >= char_count:
            advances_px.append(0.0)
            advances_units.append(0)
            offsets_px.append(0.0)
            offsets_units.append(0)
            continue
        code = first_char + idx
        col = idx % cols
        row = idx // cols
        x0 = col * cell_w
        y0 = row * cell_h
        min_x, max_x = cell_w, -1
        for y in range(y0, y0 + cell_h):
            row_off = y * width * 4
            for x in range(x0, x0 + cell_w):
                if rgba[row_off + x * 4 + 3] >= threshold:
                    lx = x - x0
                    if lx < min_x:
                        min_x = lx
                    if lx > max_x:
                        max_x = lx
        if code == 32 or max_x < min_x:
            adv_px = cell_w * (0.35 if code == 32 else 0.5)
            off_px = 0.0
        else:
            ink_w = max_x - min_x + 1
            adv_px = ink_w + spacing
            adv_px = max(adv_px, cell_w * 0.22)
            adv_px = min(adv_px, cell_w * 1.25)
            # Shift the glyph cell so the inked pixels start at `cursor + margin`.
            off_px = margin - min_x
        adv_px = round(adv_px, 2)
        off_px = round(off_px, 2)
        advances_px.append(adv_px)
        offsets_px.append(off_px)
        advances_units.append(max(1, min(65535, int(round(adv_px / cell_w * 4096.0)))))
        offsets_units.append(max(-32768, min(32767, int(round(off_px / cell_w * 4096.0)))))
    return {
        "path": path,
        "is_sdf": is_sdf,
        "cols": cols,
        "rows": rows,
        "first_char": first_char,
        "char_count": char_count,
        "cell_w": float(cell_w),
        "cell_h": float(cell_h),
        "line_gap": line_gap,
        "advances_units": advances_units,
        "offsets_units": offsets_units,
        "advances_px": advances_px,
        "offsets_px": offsets_px,
    }


def collect_files(assets_dir, extensions):
    found = []
    for p in sorted(assets_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(assets_dir).as_posix()
        parts = rel.split("/")
        if parts[0] in SKIP_DIRS:
            continue
        if p.suffix.lower() in extensions:
            found.append((rel, p))
    return found


def load_asset_config(config_path):
    cfg = dict(DEFAULT_CONFIG)
    cfg["fonts"] = {}
    cfg["audio_slots"] = {}
    if config_path is None or not config_path.exists():
        return cfg
    try:
        data = json.loads(config_path.read_text())
    except json.JSONDecodeError as exc:
        fail(f"{config_path}: invalid JSON ({exc})")
    if not isinstance(data, dict):
        fail(f"{config_path}: info.json must be a JSON object")
    raw = data.get("assets")
    if raw is None:
        return cfg
    if not isinstance(raw, dict):
        fail(f"{config_path}: 'assets' must be a JSON object")
    for key in ("max_atlas_size", "power_of_two", "trim", "rotate", "padding", "extrude", "compression", "stream_pages"):
        if key in raw:
            cfg[key] = raw[key]
    try:
        cfg["max_atlas_size"] = int(cfg["max_atlas_size"])
        cfg["padding"] = int(cfg["padding"])
        cfg["power_of_two"] = bool(cfg["power_of_two"])
        cfg["trim"] = bool(cfg["trim"])
        cfg["rotate"] = bool(cfg["rotate"])
        cfg["extrude"] = bool(cfg["extrude"])
        cfg["compression"] = str(cfg["compression"]).lower()
    except (TypeError, ValueError) as exc:
        fail(f"{config_path}: invalid assets config ({exc})")
    if cfg["compression"] not in ("none", "astc", "etc2"):
        fail(f"{config_path}: assets.compression must be none, astc, or etc2 (got {cfg['compression']})")
    if not isinstance(cfg["stream_pages"], list):
        fail(f"{config_path}: assets.stream_pages must be a list of page indices")
    if not (64 <= cfg["max_atlas_size"] <= 4096):
        fail(f"{config_path}: assets.max_atlas_size must be in 64..4096 (got {cfg['max_atlas_size']})")
    if cfg["power_of_two"] and (cfg["max_atlas_size"] & (cfg["max_atlas_size"] - 1)) != 0:
        fail(
            f"{config_path}: assets.max_atlas_size={cfg['max_atlas_size']} must be a power of two "
            f"when power_of_two=true"
        )
    if cfg["padding"] < 1:
        fail(f"{config_path}: assets.padding must be >= 1 (got {cfg['padding']})")
    if not isinstance(raw.get("fonts", {}), dict):
        fail(f"{config_path}: assets.fonts must be an object")
    if not isinstance(raw.get("audio_slots", {}), dict):
        fail(f"{config_path}: assets.audio_slots must be an object")
    cfg["fonts"] = raw.get("fonts", {})
    cfg["audio_slots"] = raw.get("audio_slots", {})
    return cfg


def clean_previous_outputs(out_dir):
    if not out_dir.exists():
        return
    old_manifest = out_dir / "manifest.json"
    if old_manifest.is_file():
        try:
            old = json.loads(old_manifest.read_text())
            for entry in old.get("audio", []):
                rel = entry.get("path", "") if isinstance(entry, dict) else ""
                if not rel:
                    continue
                target = (out_dir / rel).resolve()
                try:
                    target.relative_to(out_dir.resolve())
                except ValueError:
                    continue
                if target.is_file():
                    target.unlink()
        except (json.JSONDecodeError, OSError, ValueError):
            pass
    for page in out_dir.glob("atlas_*.png"):
        page.unlink()
    fonts_dir = out_dir / "fonts"
    if fonts_dir.is_dir():
        shutil.rmtree(fonts_dir)
    if old_manifest.is_file():
        old_manifest.unlink()


def allocate_audio_slots(audio_items, cfg):
    used = {}
    slots = {}
    for rel, _path in audio_items:
        override = cfg["audio_slots"].get(rel)
        if override is not None:
            slot = int(override)
        elif rel in DEFAULT_SFX_SLOTS:
            slot = DEFAULT_SFX_SLOTS[rel]
        else:
            continue
        if slot < 0 or slot >= MAX_AUDIO:
            fail(f"{rel}: audio slot {slot} out of range 0..{MAX_AUDIO - 1}")
        if slot in used:
            fail(f"{rel}: duplicate audio slot {slot} (already used by {used[slot]})")
        used[slot] = rel
        slots[rel] = slot
    for rel, _path in audio_items:
        if rel in slots:
            continue
        free = next((s for s in range(MAX_AUDIO) if s not in used), None)
        if free is None:
            fail(
                f"Audio limit exceeded: {len(audio_items)} audio files, but AAudio supports {MAX_AUDIO} clips total. "
                f"Remove unused audio or split the game."
            )
        used[free] = rel
        slots[rel] = free
    return slots


def pack(assets_dir, out_dir, config_path, allow_missing=False):
    cfg = load_asset_config(config_path)
    assets_missing = not assets_dir.is_dir()
    if assets_missing and not allow_missing:
        fail(f"assets directory not found: {assets_dir}")
    image_files = [] if assets_missing else collect_files(assets_dir, IMAGE_EXTENSIONS)
    audio_files = [] if assets_missing else collect_files(assets_dir, AUDIO_EXTENSIONS)
    if len(image_files) > MAX_ASSETS:
        fail(
            f"Asset limit exceeded: found {len(image_files)} image/sprite assets, "
            f"but Blood2D's AssetTable supports {MAX_ASSETS}. Remove unused files or split the game."
        )
    if len(audio_files) > MAX_AUDIO:
        fail(
            f"Audio limit exceeded: found {len(audio_files)} audio files, "
            f"but AAudio supports {MAX_AUDIO} clips. Remove unused files or split the game."
        )

    image_rel_set = {rel for rel, _ in image_files}
    audio_rel_set = {rel for rel, _ in audio_files}
    for rel in sorted(cfg["fonts"]):
        if rel not in image_rel_set:
            fail(
                f"assets.fonts in info.json references missing image asset '{rel}'. "
                f"Available image assets: {', '.join(sorted(image_rel_set)) or '(none)'}"
            )
    for rel in sorted(cfg["audio_slots"]):
        if rel not in audio_rel_set:
            fail(
                f"assets.audio_slots in info.json references missing audio asset '{rel}'. "
                f"Available audio assets: {', '.join(sorted(audio_rel_set)) or '(none)'}"
            )

    assets = []
    all_items = []
    total_frames = 0
    font_data = []
    for rel, path in image_files:
        try:
            width, height, frame_list, duration_ms, loop_mode, kind, ase_tags, ase_layers = decode_image_file(path, rel)
        except OSError as exc:
            fail(f"{rel}: failed to read asset ({exc})")
        base = pathlib.PurePosixPath(rel).name.lower()
        explicit_font = rel in cfg["fonts"]
        is_font = explicit_font or base.startswith("font_") or base.endswith("_sdf.png") or base.endswith(".sdf.png")
        linear = base.endswith("_sdf.png") or base.endswith(".sdf.png")
        if explicit_font and "is_sdf" in cfg["fonts"][rel]:
            linear = bool(cfg["fonts"][rel]["is_sdf"])
        frame_count = len(frame_list)
        total_frames += frame_count
        if total_frames > MAX_FRAMES:
            fail(
                f"Frame limit exceeded: assets require at least {total_frames} frames total, "
                f"but AssetTable supports {MAX_FRAMES}. Reduce animation frames or split assets."
            )
        entry = {
            "path": rel,
            "kind": kind,
            "slot": 0,
            "page": 0,
            "filter": "linear" if linear else "nearest",
            "width": width,
            "height": height,
            "frame_count": frame_count,
            "frame_duration_ms": duration_ms,
            "loop_mode": loop_mode,
            "frames": [],
        }
        if ase_tags:
            entry["tags"] = ase_tags
        if ase_layers:
            entry["layers"] = ase_layers
        if is_font:
            font_data.append((rel, width, height, frame_list[0]))
        for fi, frame_rgba in enumerate(frame_list):
            if cfg["trim"] and not is_font:
                tx, ty, tw, th = trim_bounds(frame_rgba, width, height)
            else:
                tx, ty, tw, th = 0, 0, width, height
            item = {
                "path": rel,
                "frame_index": fi,
                "filter": entry["filter"],
                "trim_x": tx,
                "trim_y": ty,
                "trim_w": tw,
                "trim_h": th,
                "rgba": crop_rgba(frame_rgba, width, tx, ty, tw, th),
                "is_font": is_font,
            }
            all_items.append(item)
        assets.append(entry)

    if len(font_data) > MAX_FONTS:
        fail(
            f"Font limit exceeded: found {len(font_data)} font assets "
            f"({', '.join(f[0] for f in font_data)}), but Blood2D stores metrics for {MAX_FONTS} fonts."
        )

    page_records = []
    for filter_name in ("nearest", "linear"):
        group = [it for it in all_items if it["filter"] == filter_name]
        group.sort(key=lambda it: (-max(it["trim_w"], it["trim_h"]), -it["trim_h"], -it["trim_w"], it["path"], it["frame_index"]))
        if group:
            for page, pw, ph in build_pages(group, cfg, filter_name):
                page_records.append((filter_name, page, pw, ph))

    if len(page_records) > MAX_GPU_SLOTS:
        fail(
            f"Atlas page limit exceeded: packing requires {len(page_records)} pages, "
            f"but Blood2D supports {MAX_GPU_SLOTS} texture slots (1..{MAX_GPU_SLOTS}). "
            f"Increase assets.max_atlas_size or reduce assets."
        )

    clean_previous_outputs(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    asset_by_path = {a["path"]: a for a in assets}
    frames_by_path = {a["path"]: [] for a in assets}
    pages_manifest = []
    for page_index, (filter_name, page, pw, ph) in enumerate(page_records):
        slot = 1 + page_index
        atlas = bytearray(pw * ph * 4)
        for pl in page.placements:
            item = pl["item"]
            src = item["rgba"]
            if pl["rotated"]:
                src = rotate_cw_rgba(src, item["trim_w"], item["trim_h"])
                sw, sh = item["trim_h"], item["trim_w"]
            else:
                sw, sh = item["trim_w"], item["trim_h"]
            blit_with_extrude(atlas, pw, ph, pl["x"], pl["y"], src, sw, sh, cfg["extrude"])
            frame = {
                "u0": round(pl["x"] / float(pw), 7),
                "v0": round(pl["y"] / float(ph), 7),
                "u1": round((pl["x"] + sw) / float(pw), 7),
                "v1": round((pl["y"] + sh) / float(ph), 7),
                "x": item["trim_x"],
                "y": item["trim_y"],
                "w": item["trim_w"],
                "h": item["trim_h"],
                "flags": 1 if pl["rotated"] else 0,
            }
            asset = asset_by_path[item["path"]]
            asset["slot"] = slot
            asset["page"] = page_index
            frames_by_path[item["path"]].append((item["frame_index"], frame))
        filename = f"atlas_{page_index}.png"
        png_path = out_dir / filename
        png_path.write_bytes(encode_png(pw, ph, bytes(atlas)))
        page_entry = {
            "index": page_index,
            "slot": slot,
            "file": filename,
            "format": "rgba8",
            "width": pw,
            "height": ph,
            "filter": filter_name,
            "preload": page_index not in cfg["stream_pages"],
            "bytes": png_path.stat().st_size,
            "placements": len(page.placements),
        }
        comp = cfg["compression"]
        if comp in ("astc", "etc2") and filter_name == "nearest":
            enc = shutil.which("astcenc") if comp == "astc" else (shutil.which("etc2comp") or shutil.which("etcpak"))
            if enc:
                import subprocess
                ktx_name = f"atlas_{page_index}.ktx"
                ktx_path = out_dir / ktx_name
                cmd = (
                    [enc, "-cl", str(png_path), str(ktx_path), "4x4", "-medium"]
                    if comp == "astc"
                    else ([enc, str(png_path), "-format", "RGBA8", "-output", str(ktx_path)] if "etc2comp" in enc else [enc, str(png_path), str(ktx_path), "-etc2"])
                )
                rc = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
                if rc == 0 and ktx_path.exists() and ktx_path.stat().st_size > 68:
                    page_entry["file"] = ktx_name
                    page_entry["format"] = "astc_4x4" if comp == "astc" else "etc2_rgba8"
                    page_entry["fallback"] = filename
                    page_entry["bytes"] = ktx_path.stat().st_size
                else:
                    print(f"WARN: {comp} encoder failed for {filename}; keeping PNG", file=sys.stderr)
            else:
                print(f"WARN: compression='{comp}' requested but no encoder found on PATH; keeping PNG fallback", file=sys.stderr)
        pages_manifest.append(page_entry)

    for asset in assets:
        ordered = [frame for _, frame in sorted(frames_by_path[asset["path"]], key=lambda pair: pair[0])]
        if len(ordered) != asset["frame_count"]:
            fail(f"Internal packer error: frame count mismatch for {asset['path']}")
        asset["frames"] = ordered
        if ordered:
            asset["u0"] = ordered[0]["u0"]
            asset["v0"] = ordered[0]["v0"]
            asset["u1"] = ordered[0]["u1"]
            asset["v1"] = ordered[0]["v1"]
        else:
            asset["u0"], asset["v0"], asset["u1"], asset["v1"] = 0.0, 0.0, 1.0, 1.0

    fonts_manifest = []
    fonts_dir = out_dir / "fonts"
    for rel, width, height, rgba in font_data:
        metrics = compute_font_metrics(rel, width, height, rgba, cfg["fonts"], rel)
        metrics_file = rel.replace("/", "__") + ".font.json"
        fonts_dir.mkdir(parents=True, exist_ok=True)
        (fonts_dir / metrics_file).write_text(json.dumps(metrics, indent=2, sort_keys=True) + "\n")
        entry = dict(metrics)
        entry["slot"] = asset_by_path[rel]["slot"]
        entry["metrics_file"] = f"fonts/{metrics_file}"
        fonts_manifest.append(entry)

    audio_slots = allocate_audio_slots(audio_files, cfg)
    audio_manifest = []
    for rel, path in audio_files:
        kind = "music" if rel.startswith("music/") else "sfx"
        dst = out_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, dst)
        audio_manifest.append({
            "name": pathlib.PurePosixPath(rel).stem,
            "path": rel,
            "kind": kind,
            "slot": audio_slots[rel],
            "loop": kind == "music",
            "bytes": dst.stat().st_size,
        })
    audio_manifest.sort(key=lambda a: (a["slot"], a["path"]))
    assets.sort(key=lambda a: a["path"])
    fonts_manifest.sort(key=lambda f: f["path"])

    manifest = {
        "version": 1,
        "generator": "blood2d-pack-assets",
        "config": {
            "max_atlas_size": cfg["max_atlas_size"],
            "power_of_two": cfg["power_of_two"],
            "trim": cfg["trim"],
            "rotate": cfg["rotate"],
            "padding": cfg["padding"],
            "extrude": cfg["extrude"],
        },
        "stats": {
            "pages": len(pages_manifest),
            "assets": len(assets),
            "frames": total_frames,
            "fonts": len(fonts_manifest),
            "audio": len(audio_manifest),
        },
        "pages": pages_manifest,
        "assets": assets,
        "fonts": fonts_manifest,
        "audio": audio_manifest,
    }
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    return manifest


def main():
    ap = argparse.ArgumentParser(description="Blood2D offline asset packer")
    ap.add_argument("--assets", required=True, help="game assets directory")
    ap.add_argument("--out", required=True, help="output staging directory")
    ap.add_argument("--config", default=None, help="info.json path (optional)")
    ap.add_argument("--allow-missing", action="store_true", help="treat a missing assets directory as empty")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()
    assets_dir = pathlib.Path(args.assets).resolve()
    out_dir = pathlib.Path(args.out).resolve()
    config_path = pathlib.Path(args.config).resolve() if args.config else None
    manifest = pack(assets_dir, out_dir, config_path, allow_missing=args.allow_missing)
    if not args.quiet:
        s = manifest["stats"]
        print(
            f"OK: packed {s['assets']} assets ({s['frames']} frames), {s['pages']} page(s), "
            f"{s['fonts']} font(s), {s['audio']} audio -> {out_dir / 'manifest.json'}"
        )
        for p in manifest["pages"]:
            print(
                f"    page {p['index']} slot={p['slot']} {p['file']} "
                f"{p['width']}x{p['height']} filter={p['filter']} sprites={p['placements']}"
            )


if __name__ == "__main__":
    main()
