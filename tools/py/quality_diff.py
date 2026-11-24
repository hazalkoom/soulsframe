#!/usr/bin/env python3
"""Compute SSIM and perceptual RGB error (FLIP substitute) between two PNG images.

Pure Python 3 stdlib (no Pillow/numpy required). Supports 8-bit RGB/RGBA PNGs and emits
an optional RGB diff heatmap PNG (`--heatmap`).

Usage:
  python3 tools/py/quality_diff.py reference.png candidate.png [--heatmap diff.png] [--json]
  python3 tools/py/quality_diff.py --self-test
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

PNG_SIG = b"\x89PNG\r\n\x1a\n"


def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png_rgb(path: Path) -> tuple[int, int, bytes]:
    """Decode an 8-bit RGB (color_type=2) or RGBA (color_type=6) PNG into packed RGB bytes."""
    data = path.read_bytes()
    if data[:8] != PNG_SIG:
        raise ValueError(f"Not a PNG file: {path}")

    pos = 8
    width = height = bit_depth = color_type = 0
    idat_chunks: list[bytes] = []

    while pos + 8 <= len(data):
        length, ctype = struct.unpack(">I4s", data[pos : pos + 8])
        payload = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(
                ">IIBBBBB", payload
            )
            if bit_depth != 8 or color_type not in (2, 6) or comp != 0 or filt != 0 or interlace != 0:
                raise ValueError("Unsupported PNG format (expected non-interlaced 8-bit RGB/RGBA)")
        elif ctype == b"IDAT":
            idat_chunks.append(payload)
        elif ctype == b"IEND":
            break

    bpp = 3 if color_type == 2 else 4
    stride = width * bpp
    raw = zlib.decompress(b"".join(idat_chunks))
    expected = height * (1 + stride)
    if len(raw) != expected:
        raise ValueError(f"Corrupt PNG pixel stream ({len(raw)} != {expected})")

    prev_row = bytearray(stride)
    rgb = bytearray(width * height * 3)
    in_off = 0
    out_off = 0

    for _ in range(height):
        ftype = raw[in_off]
        in_off += 1
        row = bytearray(raw[in_off : in_off + stride])
        in_off += stride

        if ftype == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                row[i] = (row[i] + prev_row[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((left + prev_row[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                left = row[i - bpp] if i >= bpp else 0
                up = prev_row[i]
                up_left = prev_row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + _paeth(left, up, up_left)) & 0xFF

        if bpp == 3:
            rgb[out_off : out_off + width * 3] = row
            out_off += width * 3
        else:
            for x in range(0, stride, 4):
                rgb[out_off] = row[x]
                rgb[out_off + 1] = row[x + 1]
                rgb[out_off + 2] = row[x + 2]
                out_off += 3
        prev_row = row

    return width, height, bytes(rgb)


def write_png_rgb(path: Path, width: int, height: int, rgb: bytes) -> None:
    """Write a packed 8-bit RGB buffer as a valid PNG."""
    stride = width * 3
    raw = bytearray(height * (1 + stride))
    for y in range(height):
        raw[y * (1 + stride)] = 0
        raw[y * (1 + stride) + 1 : (y + 1) * (1 + stride)] = rgb[y * stride : (y + 1) * stride]

    def chunk(ctype: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(ctype + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + ctype + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=6)
    path.write_bytes(PNG_SIG + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b""))


def compute_quality_metrics(
    width: int, height: int, ref_rgb: bytes, cand_rgb: bytes
) -> tuple[float, float, bytes]:
    """Compute 8x8 block luminance SSIM, normalized perceptual MAE, and an RGB heatmap buffer."""
    n_px = width * height
    ref_luma = [0.0] * n_px
    cand_luma = [0.0] * n_px
    heatmap = bytearray(n_px * 3)
    perceptual_sum = 0.0

    for i in range(n_px):
        off = i * 3
        r0, g0, b0 = ref_rgb[off], ref_rgb[off + 1], ref_rgb[off + 2]
        r1, g1, b1 = cand_rgb[off], cand_rgb[off + 1], cand_rgb[off + 2]
        ref_luma[i] = 0.299 * r0 + 0.587 * g0 + 0.114 * b0
        cand_luma[i] = 0.299 * r1 + 0.587 * g1 + 0.114 * b1
        dr = abs(r0 - r1)
        dg = abs(g0 - g1)
        db = abs(b0 - b1)
        perceptual_sum += (0.299 * dr + 0.587 * dg + 0.114 * db) / 255.0
        amp = min(255, int(max(dr, dg, db) * 4))
        heatmap[off] = amp
        heatmap[off + 1] = max(0, 255 - amp) if amp > 0 else 0
        heatmap[off + 2] = 0

    c1 = (0.01 * 255.0) ** 2
    c2 = (0.03 * 255.0) ** 2
    ssim_sum = 0.0
    blocks = 0
    step = 8

    for by in range(0, height, step):
        bh = min(step, height - by)
        for bx in range(0, width, step):
            bw = min(step, width - bx)
            count = bw * bh
            s0 = s1 = 0.0
            for y in range(by, by + bh):
                row_off = y * width + bx
                for x in range(bw):
                    s0 += ref_luma[row_off + x]
                    s1 += cand_luma[row_off + x]
            mu0 = s0 / count
            mu1 = s1 / count

            var0 = var1 = cov = 0.0
            for y in range(by, by + bh):
                row_off = y * width + bx
                for x in range(bw):
                    d0 = ref_luma[row_off + x] - mu0
                    d1 = cand_luma[row_off + x] - mu1
                    var0 += d0 * d0
                    var1 += d1 * d1
                    cov += d0 * d1
            var0 /= count
            var1 /= count
            cov /= count

            num = (2.0 * mu0 * mu1 + c1) * (2.0 * cov + c2)
            den = (mu0 * mu0 + mu1 * mu1 + c1) * (var0 + var1 + c2)
            ssim_sum += (num / den) if den > 0.0 else 1.0
            blocks += 1

    ssim = (ssim_sum / blocks) if blocks else 1.0
    p_mae = (perceptual_sum / n_px) if n_px else 0.0
    return ssim, p_mae, bytes(heatmap)


class _SelfTest(unittest.TestCase):
    def test_identical_and_perturbed_png_ssim(self) -> None:
        w, h = 16, 16
        ref = bytes([(x * 13 + y * 7) % 256 for y in range(h) for x in range(w) for _ in range(3)])
        cand = bytearray(ref)
        cand[0] = (cand[0] + 40) % 256

        with tempfile.TemporaryDirectory() as tmp:
            p_ref = Path(tmp) / "ref.png"
            p_cand = Path(tmp) / "cand.png"
            p_heat = Path(tmp) / "heat.png"
            write_png_rgb(p_ref, w, h, ref)
            write_png_rgb(p_cand, w, h, bytes(cand))

            rw, rh, r_rgb = read_png_rgb(p_ref)
            cw, ch, c_rgb = read_png_rgb(p_cand)
            self.assertEqual((rw, rh), (cw, ch))
            ssim_same, mae_same, _ = compute_quality_metrics(rw, rh, r_rgb, r_rgb)
            self.assertAlmostEqual(ssim_same, 1.0)
            self.assertAlmostEqual(mae_same, 0.0)

            ssim_diff, mae_diff, heat = compute_quality_metrics(rw, rh, r_rgb, c_rgb)
            self.assertLess(ssim_diff, 1.0)
            self.assertGreater(mae_diff, 0.0)
            write_png_rgb(p_heat, rw, rh, heat)
            self.assertTrue(p_heat.is_file())


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="SSIM & perceptual diff harness for PNG frames.")
    parser.add_argument("reference", nargs="?", help="Reference PNG path")
    parser.add_argument("candidate", nargs="?", help="Candidate PNG path")
    parser.add_argument("--heatmap", help="Optional output heatmap PNG path")
    parser.add_argument("--json", action="store_true", help="Emit JSON output")
    parser.add_argument("--self-test", action="store_true", help="Run built-in unit tests")
    args = parser.parse_args(argv)

    if args.self_test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(_SelfTest)
        res = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if res.wasSuccessful() else 1

    if not args.reference or not args.candidate:
        parser.error("reference and candidate PNGs are required unless --self-test is passed")

    ref_p = Path(args.reference)
    cand_p = Path(args.candidate)
    if not ref_p.is_file() or not cand_p.is_file():
        print("ERROR: Reference or candidate PNG not found", file=sys.stderr)
        return 2

    w0, h0, rgb0 = read_png_rgb(ref_p)
    w1, h1, rgb1 = read_png_rgb(cand_p)
    if (w0, h0) != (w1, h1):
        print(f"ERROR: Dimension mismatch ({w0}x{h0} vs {w1}x{h1})", file=sys.stderr)
        return 2

    ssim, p_mae, heat = compute_quality_metrics(w0, h0, rgb0, rgb1)
    if args.heatmap:
        write_png_rgb(Path(args.heatmap), w0, h0, heat)

    payload = {
        "width": w0,
        "height": h0,
        "ssim": ssim,
        "perceptual_mae": p_mae,
        "flip_substitute_note": "Perceptual luma-weighted RGB MAE used when NVIDIA FLIP is unavailable",
        "gate_ssim_0_99_pass": ssim >= 0.99,
    }
    if args.json:
        print(json.dumps(payload, indent=2))
    else:
        print(
            f"Quality Diff ({w0}x{h0}): SSIM={ssim:.5f} (gate>=0.99: "
            f"{'PASS' if ssim >= 0.99 else 'FAIL'}) | PerceptualMAE={p_mae:.5f}"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
