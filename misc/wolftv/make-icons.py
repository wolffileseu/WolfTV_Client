#!/usr/bin/env python3
"""Generate the WolfTV window and executable icons from wolftv/branding/icon.png.

Writes (both committed, re-run after changing icon.png):

  src/sdl/sdl_wtvicon.h   64x64 RGBA SDL window icon (CLIENT_WINDOW_ICON)
  misc/wolftv.ico         Windows executable icon, 16/32/48/256 px (PNG entries)

Standard library only:  python3 -I misc/wolftv/make-icons.py
"""

import os
import struct
import sys
import zlib

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def load_png_rgba(path):
    """Decode an 8-bit RGB/RGBA non-interlaced PNG into (w, h, rows of RGBA bytes)."""
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit("%s: not a PNG" % path)
    pos, idat = 8, b""
    while pos < len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            w, h, depth, colortype, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
            if depth != 8 or colortype not in (2, 6) or interlace:
                sys.exit("%s: need 8-bit RGB/RGBA, non-interlaced" % path)
        elif ctype == b"IDAT":
            idat += chunk
    bpp = 4 if colortype == 6 else 3
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev, o = [], bytearray(stride), 0
    for _ in range(h):
        ftype = raw[o]
        line = bytearray(raw[o + 1:o + 1 + stride])
        o += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if ftype == 1:
                line[x] = (line[x] + a) & 255
            elif ftype == 2:
                line[x] = (line[x] + b) & 255
            elif ftype == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif ftype == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        if bpp == 3:
            line = bytearray(b"".join(bytes(line[i:i + 3]) + b"\xff" for i in range(0, stride, 3)))
        rows.append(bytes(line))
    return w, h, rows


def downscale(w, h, rows, size):
    """Box filter to size x size, alpha-weighted so transparent pixels do not darken edges."""
    out = []
    for oy in range(size):
        y0, y1 = oy * h // size, (oy + 1) * h // size
        line = bytearray()
        for ox in range(size):
            x0, x1 = ox * w // size, (ox + 1) * w // size
            r = g = b = a = n = 0
            for y in range(y0, y1):
                row = rows[y]
                for x in range(x0, x1):
                    pa = row[x * 4 + 3]
                    r += row[x * 4] * pa
                    g += row[x * 4 + 1] * pa
                    b += row[x * 4 + 2] * pa
                    a += pa
                    n += 1
            if a:
                line += bytes((r // a, g // a, b // a, (a + n // 2) // n))
            else:
                line += b"\0\0\0\0"
        out.append(bytes(line))
    return out


def png_bytes(size, rows):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    raw = b"".join(b"\0" + r for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def write_ico(path, images):
    """images: list of (size, png bytes); ICO with PNG-compressed entries (Windows Vista+)."""
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries, blobs = b"", b""
    for size, png in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset)
        blobs += png
        offset += len(png)
    open(path, "wb").write(header + entries + blobs)


def write_sdl_header(path, size, rows):
    pixels = b"".join(rows)
    lines = []
    for i in range(0, len(pixels), 16):
        lines.append("\t\"" + "".join("\\%03o" % c for c in pixels[i:i + 16]) + "\"")
    with open(path, "w", newline="\n") as f:
        f.write("""/*
 * Wolfenstein: Enemy Territory GPL Source Code
 * Copyright (C) 1999-2010 id Software LLC, a ZeniMax Media company.
 *
 * ET: Legacy
 * Copyright (C) 2012-2024 ET:Legacy team <mail@etlegacy.com>
 *
 * This file is part of ET: Legacy - http://www.etlegacy.com
 *
 * ET: Legacy is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * ET: Legacy is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with ET: Legacy. If not, see <http://www.gnu.org/licenses/>.
 *
 * In addition, Wolfenstein: Enemy Territory GPL Source Code is also
 * subject to certain additional terms. You should have received a copy
 * of these additional terms immediately following the terms and conditions
 * of the GNU General Public License which accompanied the source code.
 * If not, please request a copy in writing from id Software at the address below.
 *
 * id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
 */
/**
 * @file sdl_wtvicon.h
 * @brief Wolffiles TV - SDL window icon, generated by misc/wolftv/make-icons.py
 *        from wolftv/branding/icon.png (do not edit). Same layout as sdl_icon.h.
 */

#ifndef INCLUDE_SDL_WTVICON_H
#define INCLUDE_SDL_WTVICON_H

static const struct
{
	unsigned int width;
	unsigned int height;
	unsigned int bytes_per_pixel;     // 2:RGB16, 3:RGB, 4:RGBA
	unsigned char pixel_data[%d * %d * 4 + 1];
} CLIENT_WINDOW_ICON =
{
	%d, %d, 4,
%s
};

#endif // #ifndef INCLUDE_SDL_WTVICON_H
""" % (size, size, size, size, "\n".join(lines)))


def main():
    w, h, rows = load_png_rgba(os.path.join(ROOT, "wolftv", "branding", "icon.png"))
    if w != h:
        sys.exit("icon.png must be square (is %dx%d)" % (w, h))

    write_sdl_header(os.path.join(ROOT, "src", "sdl", "sdl_wtvicon.h"), 64, downscale(w, h, rows, 64))
    write_ico(os.path.join(ROOT, "misc", "wolftv.ico"),
              [(s, png_bytes(s, downscale(w, h, rows, s))) for s in (16, 32, 48, 256)])
    print("written: src/sdl/sdl_wtvicon.h, misc/wolftv.ico")


if __name__ == "__main__":
    main()
