# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 QQK
"""End-to-end tests for plwebp.exe (run with the project venv).

    .venv\\Scripts\\python.exe tests\\run_tests.py
"""
from __future__ import annotations

import ctypes
import io
import os
import shutil
import struct
import subprocess
import sys
import zlib

from PIL import Image, ImageCms
from PIL import features as pil_features
import numpy as np
import tifffile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import webp_check as wc
import make_testdata

XMP = make_testdata.synthetic_xmp()

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, "tests", "data")
WORK = os.path.join(ROOT, "tests", "work")
EXE = os.path.join(ROOT, "build", "plwebp", "plwebp.exe")
INI = os.path.join(ROOT, "plwebp", "plwebp.ini")

passed = 0
failed = 0


def check(cond, msg):
    global passed, failed
    if cond:
        passed += 1
    else:
        failed += 1
        print("FAIL:", msg)


def check_tiff_metadata(ex, label):
    """Checks tags that the direct TIFF EXIF extraction must preserve."""
    check(ex.get(271) == "TestMake", f"{label}: Make missing")
    ifd = ex.get_ifd(0x8769)

    def tag(t, default=None):
        v = ex.get(t)
        return ifd.get(t, default) if v is None else v

    check(tag(18246) == 0, f"{label}: RatingPercent not preserved")
    check(tag(18249) == 4, f"{label}: Rating not preserved")
    check(tag(65000) == make_testdata.RICH_UNKNOWN_TAG,
          f"{label}: unknown IFD0 tag not preserved")
    check(ifd.get(42036) == "Test Lens 50mm f/1.8",
          f"{label}: LensModel not preserved")
    check(ifd.get(37510) == make_testdata.RICH_USER_COMMENT,
          f"{label}: UserComment not preserved")
    check(ifd.get(37500) == make_testdata.RICH_MAKER_NOTE,
          f"{label}: MakerNote not preserved byte-for-byte")
    gps = ex.get_ifd(0x8825)
    check(gps.get(18) == "WGS-84", f"{label}: GPSMapDatum not preserved")


def run(args, cwd=None):
    p = subprocess.run(
        [EXE, "--no-gui"] + args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        cwd=cwd or ROOT,
    )
    out = p.stdout.decode("utf-8", "replace")
    err = p.stderr.decode("utf-8", "replace")
    return p.returncode, out, err


def read_bytes(path):
    with open(path, "rb") as f:
        return f.read()


def write_bytes(path, data):
    with open(path, "wb") as f:
        f.write(data)


def work(name):
    return os.path.join(WORK, name)


def data(name):
    return os.path.join(DATA, name)


def decode_image(path):
    im = Image.open(path)
    im.load()
    return im


def rgb_array(im):
    return np.asarray(im.convert("RGB"), dtype=np.int16)


def rgba_array(im):
    return np.asarray(im.convert("RGBA"), dtype=np.int16)


def mean_abs_diff(a, b):
    return float(np.abs(a.astype(np.int32) - b.astype(np.int32)).mean())


def make_png_chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload +
            struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))


def insert_png_chunk_before(path, tag, payload, before=b"IDAT"):
    b = read_bytes(path)
    pos = 8
    out = [b[:8]]
    done = False
    while pos < len(b):
        size = struct.unpack(">I", b[pos:pos + 4])[0]
        ctype = b[pos + 4:pos + 8]
        chunk = b[pos:pos + 12 + size]
        if not done and ctype == before:
            out.append(make_png_chunk(tag, payload))
            done = True
        out.append(chunk)
        pos += 12 + size
    write_bytes(path, b"".join(out))


def tiff_icc(path):
    with tifffile.TiffFile(path) as t:
        for tag in t.pages[0].tags.values():
            if tag.name == "InterColorProfile":
                return tag.value
    return b""


def parse_ok(path, label):
    info = wc.parse_webp(path)
    if info["errors"]:
        check(False, f"{label}: WebP container errors: {info['errors']}")
    return info


def main():
    if not pil_features.check("webp"):
        print("FAIL: Pillow in this environment does not support WebP")
        sys.exit(1)
    required_data = [
        "photo_srgb_8.tif", "photo_srgb_8.png", "photo_srgb_16.png",
        "photo_srgb_16.tif", "photo_srgb_16_lzw.tif",
        "photo_srgb_16_deflate.tif", "photo_srgb_16_packbits.tif",
        "photo_srgb.jpg", "photo_srgb_8.bmp",
        "photo_srgb_8.gif", "photo_rgba_8.png", "photo_alpha_8.png",
        "photo_gray_alpha_8.png", "indexed_alpha_8.png",
        "gray_grayicc_8.png", "photo_bad_icc_8.png", "photo_orient6_8.png",
        "gray_8.png", "gray_16.tif", "photo_widegamut_16.tif",
    ]
    missing_data = [n for n in required_data if not os.path.isfile(data(n))]
    if missing_data:
        print("FAIL: missing tests/data files: " + ", ".join(missing_data))
        print("Run: .venv\\Scripts\\python.exe tests\\make_testdata.py")
        sys.exit(1)
    if os.path.isdir(WORK):
        shutil.rmtree(WORK)
    os.makedirs(WORK)
    outdir = work("out")
    os.makedirs(outdir)

    # --- License / attribution files ---------------------------------------
    for rel in ["LICENSE", "THIRD_PARTY_NOTICES.md",
                os.path.join("libwebp", "COPYING"),
                os.path.join("libwebp", "PATENTS")]:
        p = os.path.join(ROOT, rel)
        check(os.path.isfile(p) and os.path.getsize(p) > 0,
              f"required license file missing/empty: {rel}")
    notices = read_bytes(os.path.join(ROOT, "THIRD_PARTY_NOTICES.md")).decode("utf-8")
    check("libwebp" in notices and "v1.6.0" in notices and
          "BSD-3-Clause" in notices and "PATENTS" in notices and
          "not affiliated" in notices and "Microsoft" in notices,
          "THIRD_PARTY_NOTICES.md should describe libwebp, BSD-3-Clause, PATENTS, MSVC and the disclaimer")
    # The packaged license copies must exist in dist/ and match their sources
    # byte for byte (BSD-3-Clause requires shipping the notices verbatim).
    for src_rel, dst_name in [
        (os.path.join("libwebp", "COPYING"), "LICENSE.libwebp"),
        (os.path.join("libwebp", "PATENTS"), "PATENTS.libwebp"),
        ("LICENSE", "LICENSE.plwebp"),
        (os.path.join("common", "pltools-common", "LICENSE"), "LICENSE.pltools-common"),
    ]:
        src_p = os.path.join(ROOT, src_rel)
        dst_p = os.path.join(ROOT, "dist", "licenses", dst_name)
        check(os.path.isfile(dst_p) and
              read_bytes(src_p) == read_bytes(dst_p),
              f"dist/licenses/{dst_name} missing or differs from {src_rel}")
    for dist_name in ["LICENSE", "THIRD_PARTY_NOTICES.md", "plwebp.ini", "README.md"]:
        check(os.path.isfile(os.path.join(ROOT, "dist", dist_name)),
              f"dist/{dist_name} missing")

    # --- Version / help / argument errors ----------------------------------
    version = (read_bytes(os.path.join(ROOT, "VERSION")).decode().strip())
    rc, out, err = run(["--version"])
    check(rc == 0 and out.startswith(f"plwebp {version} "),
          f"--version: rc={rc} out={out!r}")
    check("libwebp 1.6.0" in out and "libwebpmux 1.6.0" in out,
          f"--version should list libwebp and libwebpmux: {out!r}")
    rc, out, err = run(["--help"])
    for opt in ["--quality", "--lossless", "--lossy", "--method", "--preset",
                "--sharp-yuv", "--no-sharp-yuv", "--exact", "--no-exact",
                "--alpha-quality", "--single-thread", "--multithread"]:
        check(opt in out, f"--help should mention {opt}")
    for opt in ["--effort", "--subsampling", "--depth", "--encoder", "--threads"]:
        check(opt not in out, f"--help should not mention removed option {opt}")
    rc, out, err = run([])
    check(rc == 2 and "no input files" in (out + err),
          f"no input: rc={rc} out={out!r} err={err!r}")
    rc, out, err = run(["--bogus"])
    check(rc == 2 and "unknown option" in err, f"unknown option: {rc} {err!r}")
    for bad_args, needle in [
        (["-q", "101"], "invalid quality"),
        (["-q", "-1"], "invalid quality"),
        (["-m", "7"], "invalid method"),
        (["-m", "-1"], "invalid method"),
        (["--preset", "nope"], "invalid preset"),
        (["--alpha-quality", "101"], "invalid alpha quality"),
        (["--alpha-quality", "-1"], "invalid alpha quality"),
        (["--suffix", "a/b"], "invalid suffix"),
    ]:
        rc, out, err = run(bad_args + ["dummy.png"])
        check(rc == 2 and needle in err,
              f"{bad_args}: rc={rc} err={err!r}")
    rc, out, err = run([work("does-not-exist.tif")])
    check(rc == 1 and "file not found" in err,
          f"missing input: rc={rc} err={err!r}")

    # --- Default 8-bit RGB TIFF (lossy VP8, 4:2:0, metadata) ----------------
    src8 = decode_image(data("photo_srgb_8.png"))
    src8_rgb = rgb_array(src8)
    src8_icc = src8.info.get("icc_profile", b"")
    src8_exif = src8.info.get("exif", b"")
    check(src8_exif[:6] == b"Exif\x00\x00" and len(src8_exif) > 6,
          "test source should carry an APP1-style EXIF payload")
    rc, out, err = run(["-o", outdir, data("photo_srgb_8.tif")])
    p = os.path.join(outdir, "photo_srgb_8_webp.webp")
    check(rc == 0 and os.path.exists(p), f"default: rc={rc} err={err!r}")
    check(f"plwebp {version} | libwebp 1.6.0 (libwebpmux 1.6.0) | quality 86 | "
          "method 6 | preset default | sharp_yuv on | exact off | "
          "alpha_quality 100 | multithread yes | exif on | icc on | xmp on" in out,
          f"default header: {out.splitlines()[0] if out else ''!r}")
    check("| quality 86 | method 6 | preset default | sharp_yuv on | "
          "exact off | alpha_quality 100 | alpha no |" in out,
          f"default per-file log: {out!r}")
    check("ICC yes | EXIF yes | XMP yes" in out, f"default metadata log: {out!r}")
    info = parse_ok(p, "default")
    check(info["chunk_ids"] == [b"VP8X", b"ICCP", b"VP8 ", b"EXIF", b"XMP "],
          f"default chunks: {info['chunk_ids']}")
    vp8x = info["vp8x"]
    check(vp8x is not None and vp8x["icc"] and vp8x["exif"] and vp8x["xmp"] and
          not vp8x["alpha"] and not vp8x["animation"],
          f"default VP8X flags: {vp8x}")
    check((info["width"], info["height"]) == (1800, 1200),
          f"default dimensions: {info['width']}x{info['height']}")
    check(info["iccp"] == src8_icc and len(src8_icc) > 0,
          "ICC profile should be embedded in ICCP unchanged")
    check(not info["exif"].startswith(b"Exif\x00\x00"),
          "EXIF chunk must not start with the JPEG APP1 'Exif\\0\\0' prefix")
    check(info["exif"][:4] in (b"II*\x00", b"MM\x00*"),
          f"EXIF chunk TIFF header: {info['exif'][:4]!r}")
    ex = Image.Exif()
    ex.load(b"Exif\x00\x00" + info["exif"])
    check_tiff_metadata(ex, "webp default")
    check(info["xmp"] == XMP, f"XMP chunk: {len(info['xmp'])} vs {len(XMP)}")
    dec = decode_image(p)
    check(dec.format == "WEBP" and dec.mode == "RGB" and dec.size == (1800, 1200),
          f"Pillow decode: {dec.format} {dec.mode} {dec.size}")
    check(dec.info.get("icc_profile") == src8_icc, "Pillow ICC mismatch")
    check(dec.info.get("xmp") == XMP, "Pillow XMP mismatch")
    check(len(dec.info.get("exif", b"")) > 0, "Pillow EXIF missing")
    diff = mean_abs_diff(rgb_array(dec), src8_rgb)
    check(diff < 6.0, f"default quality pixel diff too large: {diff}")
    check(os.path.getsize(p) < os.path.getsize(data("photo_srgb_8.tif")),
          "output should be smaller than the source TIFF")

    # --- Lossy quality / method / preset / sharp_yuv ------------------------
    rc, out, err = run(["-o", outdir, "-q", "100", "--suffix", "_q100",
                        data("photo_srgb_8.tif")])
    p_q100 = os.path.join(outdir, "photo_srgb_8_q100.webp")
    check(rc == 0 and "| quality 100 |" in out and "| lossless" not in out,
          f"quality 100: rc={rc} out={out!r}")
    info = parse_ok(p_q100, "q100")
    check(b"VP8 " in info["chunk_ids"] and b"VP8L" not in info["chunk_ids"],
          f"quality 100 without --lossless must stay lossy VP8: {info['chunk_ids']}")
    dec = decode_image(p_q100)
    check(not np.array_equal(rgb_array(dec), src8_rgb),
          "quality 100 without --lossless should not be pixel-exact")

    small_png = work("small_srgb.png")
    Image.fromarray(src8_rgb[:200, :320].astype(np.uint8), "RGB").save(small_png)
    rc, out, err = run(["-o", outdir, "-q", "10", "--suffix", "_q10", small_png])
    rc2, out2, err2 = run(["-o", outdir, "-q", "95", "--suffix", "_q95", small_png])
    check(rc == 0 and rc2 == 0 and
          os.path.getsize(os.path.join(outdir, "small_srgb_q10.webp")) <
          os.path.getsize(os.path.join(outdir, "small_srgb_q95.webp")),
          f"higher lossy quality should produce a larger file: {err!r} {err2!r}")

    rc1, _, _ = run(["-o", outdir, "-m", "0", "--suffix", "_m0", small_png])
    rc2, _, _ = run(["-o", outdir, "-m", "6", "--suffix", "_m6", small_png])
    check(rc1 == 0 and rc2 == 0 and
          os.path.getsize(os.path.join(outdir, "small_srgb_m6.webp")) <=
          os.path.getsize(os.path.join(outdir, "small_srgb_m0.webp")),
          "method 6 should not be larger than method 0")
    rc, out, err = run(["-o", outdir, "-m", "6", "--preset", "photo",
                        "--sharp-yuv", "--suffix", "_photo", small_png])
    check(rc == 0 and "| method 6 | preset photo | sharp_yuv on |" in out,
          f"method/preset/sharp_yuv log: rc={rc} out={out!r}")
    parse_ok(os.path.join(outdir, "small_srgb_photo.webp"), "photo preset")

    # --- Lossless (VP8L) ----------------------------------------------------
    rc, out, err = run(["-o", outdir, "--lossless", "--suffix", "_ll",
                        data("photo_srgb_8.png")])
    p_ll = os.path.join(outdir, "photo_srgb_8_ll.webp")
    check(rc == 0 and "lossless (quality 86 = compression effort) | "
          "method 6 | preset default" in out,
          f"lossless: rc={rc} out={out!r}")
    info = parse_ok(p_ll, "lossless")
    check(b"VP8L" in info["chunk_ids"] and b"VP8 " not in info["chunk_ids"],
          f"lossless chunks: {info['chunk_ids']}")
    check(info["iccp"] == src8_icc and info["exif"] == src8_exif[6:] and
          info["xmp"] == XMP, "lossless should keep ICC/EXIF/XMP")
    dec = decode_image(p_ll)
    check(np.array_equal(rgb_array(dec), src8_rgb),
          "lossless 8-bit RGB must decode bit-exact via Pillow")

    # In lossless mode quality is the compression effort: both settings must
    # stay lossless and decode identically to the source, while quality 100
    # (slowest effort) is smaller than quality 0 on the full test image.
    rc1, out1, err1 = run(["-o", outdir, "-q", "0", "--lossless",
                           "--suffix", "_llq0", data("photo_srgb_8.png")])
    rc2, out2, err2 = run(["-o", outdir, "-q", "100", "--lossless",
                           "--suffix", "_llq100", data("photo_srgb_8.png")])
    p_llq0 = os.path.join(outdir, "photo_srgb_8_llq0.webp")
    p_llq100 = os.path.join(outdir, "photo_srgb_8_llq100.webp")
    check(rc1 == 0 and rc2 == 0 and
          "lossless (quality 0 = compression effort)" in out1 and
          "lossless (quality 100 = compression effort)" in out2,
          f"lossless quality/effort log: {err1!r} {err2!r}")
    check(b"VP8L" in parse_ok(p_llq0, "llq0")["chunk_ids"] and
          b"VP8L" in parse_ok(p_llq100, "llq100")["chunk_ids"],
          "lossless quality settings must stay VP8L")
    check(np.array_equal(rgb_array(decode_image(p_llq0)), src8_rgb) and
          np.array_equal(rgb_array(decode_image(p_llq100)), src8_rgb),
          "lossless quality 0/100 must both be pixel-exact")
    check(os.path.getsize(p_llq100) <= os.path.getsize(p_llq0),
          f"lossless quality 100 (effort) should not be larger than quality 0: "
          f"{os.path.getsize(p_llq100)} vs {os.path.getsize(p_llq0)}")

    # Multithreaded lossless output is deterministic in libwebp 1.6.0.
    rc1, _, _ = run(["-o", outdir, "--lossless", "--suffix", "_mt", small_png])
    rc2, _, _ = run(["-o", outdir, "--lossless", "--single-thread",
                     "--suffix", "_st", small_png])
    check(rc1 == 0 and rc2 == 0 and
          read_bytes(os.path.join(outdir, "small_srgb_mt.webp")) ==
          read_bytes(os.path.join(outdir, "small_srgb_st.webp")),
          "lossless output should be identical with --single-thread")

    # 16-bit input is reduced to 8-bit and cannot be bit-exact.
    rc, out, err = run(["-o", outdir, "--lossless", "--suffix", "_ll16",
                        data("photo_srgb_16.tif")])
    p_ll16 = os.path.join(outdir, "photo_srgb_16_ll16.webp")
    check(rc == 0 and "high-bit-depth input was reduced to 8 bits" in out and
          "output is not bit-exact" in out and "lossless" in out,
          f"lossless 16-bit note: rc={rc} out={out!r}")
    info = parse_ok(p_ll16, "lossless16")
    check(b"VP8L" in info["chunk_ids"], f"lossless 16-bit chunks: {info['chunk_ids']}")
    check(info["iccp"] == src8_icc, "lossless 16-bit should keep RGB ICC")
    decode_image(p_ll16)

    # --- Alpha --------------------------------------------------------------
    alpha_src_im = decode_image(data("photo_alpha_8.png"))
    alpha_src = rgba_array(alpha_src_im)
    opaque = alpha_src[..., 3] == 255
    visible = alpha_src[..., 3] > 0

    # Lossless + exact: every channel including hidden RGB is preserved.
    rc, out, err = run(["-o", outdir, "--lossless", "--exact", "--suffix", "_llx",
                        data("photo_alpha_8.png")])
    p_llx = os.path.join(outdir, "photo_alpha_8_llx.webp")
    check(rc == 0 and "| exact on | alpha_quality 100 | alpha yes |" in out,
          f"lossless exact log: rc={rc} out={out!r}")
    info = parse_ok(p_llx, "alpha lossless exact")
    check(info["chunk_ids"] == [b"VP8L"] and info["vp8l_alpha"],
          f"lossless alpha should be a simple VP8L chunk with alpha: {info['chunk_ids']}")
    dec = decode_image(p_llx)
    check(dec.mode == "RGBA" and np.array_equal(rgba_array(dec), alpha_src),
          "lossless --exact RGBA must be pixel-exact (including hidden RGB)")

    # Lossless default (exact=false): alpha and visible pixels are preserved;
    # RGB under alpha == 0 may be discarded.
    rc, out, err = run(["-o", outdir, "--lossless", "--suffix", "_ll",
                        data("photo_alpha_8.png")])
    p_lla = os.path.join(outdir, "photo_alpha_8_ll.webp")
    check(rc == 0 and "| exact off | alpha_quality 100 | alpha yes |" in out,
          f"lossless alpha log: rc={rc} out={out!r}")
    parse_ok(p_lla, "alpha lossless")
    dec_lla = decode_image(p_lla)
    got_lla = rgba_array(dec_lla)
    check(np.array_equal(got_lla[..., 3], alpha_src[..., 3]),
          "lossless default alpha plane must be exact")
    check(np.array_equal(got_lla[visible, :3], alpha_src[visible, :3]),
          "lossless default visible RGB must be exact")
    check(dec_lla.mode == "RGBA", f"alpha lossless mode: {dec_lla.mode}")

    # Lossy + alpha: VP8X + ALPH + VP8; alpha is lossless at alpha_quality=100.
    rc, out, err = run(["-o", outdir, "-q", "80", "--suffix", "_lossy",
                        data("photo_alpha_8.png")])
    p_la = os.path.join(outdir, "photo_alpha_8_lossy.webp")
    check(rc == 0 and "| alpha_quality 100 | alpha yes |" in out,
          f"lossy alpha log: rc={rc} out={out!r}")
    info = parse_ok(p_la, "alpha lossy")
    check(info["chunk_ids"] == [b"VP8X", b"ALPH", b"VP8 "] and
          info["vp8x"]["alpha"] and info["vp8x"]["flags"] == 0x10,
          f"lossy alpha chunks/flags: {info['chunk_ids']} {info['vp8x']}")
    dec_la = decode_image(p_la)
    got_la = rgba_array(dec_la)
    check(dec_la.mode == "RGBA", f"lossy alpha mode: {dec_la.mode}")
    check(np.array_equal(got_la[..., 3], alpha_src[..., 3]),
          "lossy alpha with alpha_quality=100 must be lossless")
    check(mean_abs_diff(got_la[opaque, :3], alpha_src[opaque, :3]) < 8.0,
          "lossy alpha opaque RGB diff too large")

    # --exact in lossy mode skips libwebp's transparent-area color cleanup
    # (the alpha plane must still be lossless at alpha_quality=100).
    rc, out, err = run(["-o", outdir, "-q", "80", "--exact", "--suffix", "_lexact",
                        data("photo_alpha_8.png")])
    p_lex = os.path.join(outdir, "photo_alpha_8_lexact.webp")
    check(rc == 0 and "| exact on |" in out and "| alpha yes |" in out,
          f"lossy exact log: rc={rc} out={out!r} err={err!r}")
    info = parse_ok(p_lex, "lossy exact")
    check(info["chunk_ids"] == [b"VP8X", b"ALPH", b"VP8 "],
          f"lossy exact chunks: {info['chunk_ids']}")
    check(np.array_equal(rgba_array(decode_image(p_lex))[..., 3], alpha_src[..., 3]),
          "lossy --exact should keep the alpha plane lossless at alpha_quality=100")
    check(read_bytes(p_lex) != read_bytes(p_la),
          "lossy --exact should skip the transparent-area cleanup and change the output")

    # alpha_quality < 100 makes alpha lossy (lossy mode only).
    rc, out, err = run(["-o", outdir, "-q", "80", "--alpha-quality", "30",
                        "--suffix", "_aq30", data("photo_alpha_8.png")])
    p_aq = os.path.join(outdir, "photo_alpha_8_aq30.webp")
    check(rc == 0 and "| alpha_quality 30 | alpha yes |" in out,
          f"alpha-quality log: rc={rc} out={out!r}")
    parse_ok(p_aq, "alpha quality 30")
    got_aq = rgba_array(decode_image(p_aq))
    check(not np.array_equal(got_aq[..., 3], alpha_src[..., 3]),
          "alpha_quality 30 should make the alpha plane lossy")

    # Opaque RGBA input: alpha is dropped, simple VP8 chunk.
    rc, out, err = run(["-o", outdir, "--suffix", "_opaque",
                        data("photo_rgba_8.png")])
    p_op = os.path.join(outdir, "photo_rgba_8_opaque.webp")
    check(rc == 0 and "| alpha no |" in out, f"opaque RGBA log: {out!r}")
    info = parse_ok(p_op, "opaque RGBA")
    check(info["chunk_ids"] == [b"VP8 "] and info["vp8x"] is None,
          f"opaque RGBA should be a simple VP8 file: {info['chunk_ids']}")
    dec_op = decode_image(p_op)
    check(dec_op.mode == "RGB", f"opaque RGBA output should decode as RGB: {dec_op.mode}")
    check(mean_abs_diff(rgb_array(dec_op), src8_rgb) < 6.0,
          "opaque RGBA output pixels differ from the RGB source")

    # Grayscale + alpha PNG (converted through BGRA, lossless exact).
    ga_src = rgba_array(decode_image(data("photo_gray_alpha_8.png")))
    rc, out, err = run(["-o", outdir, "--lossless", "--exact", "--suffix", "_ga",
                        data("photo_gray_alpha_8.png")])
    p_ga = os.path.join(outdir, "photo_gray_alpha_8_ga.webp")
    check(rc == 0 and os.path.exists(p_ga) and "| alpha yes |" in out,
          f"gray+alpha: rc={rc} out={out!r} err={err!r}")
    parse_ok(p_ga, "gray+alpha")
    dec_ga = decode_image(p_ga)
    check(dec_ga.mode == "RGBA" and np.array_equal(rgba_array(dec_ga), ga_src),
          "gray+alpha lossless --exact should preserve all RGBA values")

    # Indexed (palette) PNG with a transparent entry: WIC reports indexed
    # formats without SupportsTransparency(), so the BGRA scan must catch it.
    idx_src = rgba_array(decode_image(data("indexed_alpha_8.png")))
    check((idx_src[..., 3] == 0).any() and (idx_src[..., 3] == 255).any(),
          "indexed palette test input should contain transparent and opaque pixels")
    rc, out, err = run(["-o", outdir, "--lossless", "--exact", "--suffix", "_idx",
                        data("indexed_alpha_8.png")])
    p_idx = os.path.join(outdir, "indexed_alpha_8_idx.webp")
    check(rc == 0 and os.path.exists(p_idx) and "| alpha yes |" in out,
          f"indexed alpha: rc={rc} out={out!r} err={err!r}")
    info = parse_ok(p_idx, "indexed alpha")
    check(info["chunk_ids"] == [b"VP8L"] and info["vp8l_alpha"],
          f"indexed alpha lossless output: {info['chunk_ids']}")
    dec_idx = decode_image(p_idx)
    check(dec_idx.mode == "RGBA" and np.array_equal(rgba_array(dec_idx), idx_src),
          "indexed transparent PNG should keep all RGBA values with --exact")

    # sharp_yuv / photo preset with alpha (lossy ARGB path).
    rc, out, err = run(["-o", outdir, "-q", "80", "--sharp-yuv", "--suffix", "_sharp",
                        data("photo_alpha_8.png")])
    p_sharp = os.path.join(outdir, "photo_alpha_8_sharp.webp")
    check(rc == 0 and "| sharp_yuv on |" in out and "| alpha yes |" in out,
          f"sharp_yuv alpha log: rc={rc} out={out!r}")
    info = parse_ok(p_sharp, "sharp_yuv alpha")
    check(info["chunk_ids"] == [b"VP8X", b"ALPH", b"VP8 "],
          f"sharp_yuv alpha chunks: {info['chunk_ids']}")
    check(np.array_equal(rgba_array(decode_image(p_sharp))[..., 3], alpha_src[..., 3]),
          "sharp_yuv lossy alpha should be lossless at alpha_quality=100")

    # Alpha plus full metadata (ICCP + EXIF + XMP) through libwebpmux:
    # verifies the extended container with ALPH/VP8L alpha and metadata.
    alpha_meta = work("alpha_meta.png")
    Image.fromarray(alpha_src.astype(np.uint8), "RGBA").save(
        alpha_meta, icc_profile=src8_icc, exif=src8_exif)
    make_testdata.inject_png_itxt(alpha_meta, "XML:com.adobe.xmp", XMP)
    for label, extra, want_ids in [
        ("_am_lossy", ["-q", "80"], [b"VP8X", b"ICCP", b"ALPH", b"VP8 ", b"EXIF", b"XMP "]),
        ("_am_llx", ["--lossless", "--exact"],
         [b"VP8X", b"ICCP", b"VP8L", b"EXIF", b"XMP "]),
    ]:
        rc, out, err = run(["-o", outdir, "--suffix", label] + extra + [alpha_meta])
        p_am = os.path.join(outdir, "alpha_meta" + label + ".webp")
        check(rc == 0 and "ICC yes | EXIF yes | XMP yes" in out and
              "| alpha yes |" in out,
              f"alpha+metadata {label}: rc={rc} out={out!r} err={err!r}")
        info = parse_ok(p_am, "alpha+metadata " + label)
        check(info["chunk_ids"] == want_ids and
              info["vp8x"]["flags"] == 0x3C,
              f"alpha+metadata {label} chunks/flags: {info['chunk_ids']} {info['vp8x']}")
        check(info["iccp"] == src8_icc and info["exif"] == src8_exif[6:] and
              info["xmp"] == XMP,
              f"alpha+metadata {label}: ICC/EXIF/XMP should be preserved")
        dec_am = decode_image(p_am)
        check(dec_am.mode == "RGBA" and
              np.array_equal(rgba_array(dec_am)[..., 3], alpha_src[..., 3]),
              f"alpha+metadata {label}: alpha must be preserved")
        if label == "_am_llx":
            check(np.array_equal(rgba_array(dec_am), alpha_src),
                  "alpha+metadata lossless --exact must be pixel-exact")

    # --- Grayscale / 16-bit / ICC compatibility -----------------------------
    gray8 = decode_image(data("gray_8.png"))
    gray8_rgb = np.asarray(gray8.convert("RGB"), dtype=np.int16)
    rc, out, err = run(["-o", outdir, "--suffix", "_g8", data("gray_8.png")])
    p_g8 = os.path.join(outdir, "gray_8_g8.webp")
    check(rc == 0 and "grayscale input is encoded as RGB" in out and
          "ICC no | EXIF no | XMP no" in out,
          f"gray 8: rc={rc} out={out!r}")
    info = parse_ok(p_g8, "gray8")
    check(info["chunk_ids"] == [b"VP8 "] and info["vp8x"] is None,
          f"gray 8 should be a simple VP8 file: {info['chunk_ids']}")
    dec_g8 = decode_image(p_g8)
    check(dec_g8.mode == "RGB", f"gray 8 output should decode as RGB: {dec_g8.mode}")
    check(mean_abs_diff(rgb_array(dec_g8), gray8_rgb) < 6.0,
          "gray 8 pixel diff too large")

    rc, out, err = run(["-o", outdir, "--lossless", "--suffix", "_g8ll",
                        data("gray_8.png")])
    p_g8ll = os.path.join(outdir, "gray_8_g8ll.webp")
    info = parse_ok(p_g8ll, "gray8 lossless")
    check(rc == 0 and b"VP8L" in info["chunk_ids"] and
          "grayscale input is encoded as RGB" in out,
          f"gray 8 lossless: rc={rc} chunks={info['chunk_ids']} out={out!r}")
    check(np.array_equal(rgb_array(decode_image(p_g8ll)), gray8_rgb),
          "gray 8 lossless should be bit-exact as neutral RGB")

    gray16 = Image.open(data("gray_16.tif"))
    gray16.load()
    rc, out, err = run(["-o", outdir, "--suffix", "_g16", data("gray_16.tif")])
    p_g16 = os.path.join(outdir, "gray_16_g16.webp")
    check(rc == 0 and "high-bit-depth input was reduced to 8 bits" in out and
          "grayscale input is encoded as RGB" in out,
          f"gray 16: rc={rc} out={out!r}")
    info = parse_ok(p_g16, "gray16")
    check(info["iccp"] == src8_icc, "RGB ICC should be kept for gray 16-bit (RGB output)")
    src_gray8 = (np.asarray(gray16, dtype=np.uint16) >> 8).astype(np.int16)
    diff = mean_abs_diff(np.asarray(decode_image(p_g16).convert("L"), dtype=np.int16),
                         src_gray8)
    check(diff < 6.0, f"gray 16 pixel diff too large: {diff}")

    # GRAY ICC on grayscale input: output is RGB, so the profile is skipped.
    rc, out, err = run(["-o", outdir, "--suffix", "_gicc",
                        data("gray_grayicc_8.png")])
    p_gicc = os.path.join(outdir, "gray_grayicc_8_gicc.webp")
    check(rc == 0 and
          "ICC profile is not a valid RGB profile; ICC was skipped" in out and
          "ICC no" in out, f"GRAY ICC: rc={rc} out={out!r}")
    info = parse_ok(p_gicc, "GRAY ICC")
    check(info["iccp"] is None and info["chunk_ids"] == [b"VP8 "],
          f"GRAY ICC must not be embedded: {info['chunk_ids']}")
    check(decode_image(p_gicc).mode == "RGB", "gray+ICC output should decode as RGB")

    # CMYK-ish ICC on RGB input: skipped with a note, plain VP8 output.
    rc, out, err = run(["-o", outdir, "--suffix", "_bicc",
                        data("photo_bad_icc_8.png")])
    p_bicc = os.path.join(outdir, "photo_bad_icc_8_bicc.webp")
    check(rc == 0 and
          "ICC profile is not a valid RGB profile; ICC was skipped" in out and
          "ICC no" in out, f"bad ICC: rc={rc} out={out!r}")
    info = parse_ok(p_bicc, "bad ICC")
    check(info["iccp"] is None, "non-RGB ICC must not be embedded")

    # Wide-gamut ICC is embedded unchanged.
    wide_icc = tiff_icc(data("photo_widegamut_16.tif"))
    rc, out, err = run(["-o", outdir, "--suffix", "_wide",
                        data("photo_widegamut_16.tif")])
    p_wide = os.path.join(outdir, "photo_widegamut_16_wide.webp")
    check(rc == 0 and len(wide_icc) > 0, f"wide-gamut: rc={rc} err={err!r}")
    info = parse_ok(p_wide, "wide gamut")
    check(info["iccp"] == wide_icc,
          "wide-gamut ICC should be embedded unchanged")
    dec_wide = decode_image(p_wide)
    desc = ImageCms.getProfileDescription(
        ImageCms.ImageCmsProfile(io.BytesIO(dec_wide.info["icc_profile"]))).strip()
    check("Test Wide Gamut RGB" in desc, f"wide-gamut description: {desc!r}")

    # --- Metadata controls --------------------------------------------------
    rc, out, err = run(["-o", outdir, "--no-icc", "--no-exif", "--no-xmp",
                        "--suffix", "_none", data("photo_srgb_8.png")])
    p_none = os.path.join(outdir, "photo_srgb_8_none.webp")
    check(rc == 0 and "ICC no | EXIF no | XMP no" in out,
          f"metadata off log: {out!r}")
    info = parse_ok(p_none, "metadata off")
    check(info["chunk_ids"] == [b"VP8 "] and info["vp8x"] is None,
          f"metadata off should be a simple VP8 file: {info['chunk_ids']}")
    dec_none = decode_image(p_none)
    check("icc_profile" not in dec_none.info and dec_none.info.get("xmp") is None and
          not dec_none.info.get("exif"), "Pillow should not see removed metadata")

    # PNG source: the EXIF chunk is exactly the PNG eXIf TIFF payload (the
    # JPEG APP1 prefix is stripped), while ICC and XMP are byte-identical.
    rc, out, err = run(["-o", outdir, "--suffix", "_pngmeta",
                        data("photo_srgb_8.png")])
    p_pngmeta = os.path.join(outdir, "photo_srgb_8_pngmeta.webp")
    check(rc == 0 and "ICC yes | EXIF yes | XMP yes" in out,
          f"PNG metadata: rc={rc} out={out!r}")
    info = parse_ok(p_pngmeta, "png metadata")
    check(info["exif"] == src8_exif[6:],
          "PNG EXIF chunk must be the raw TIFF payload without 'Exif\\0\\0'")
    check(info["iccp"] == src8_icc and info["xmp"] == XMP,
          "PNG ICC/XMP should be byte-identical")

    # Orientation 6 is kept as-is inside the raw TIFF EXIF chunk; pixels are
    # not rotated. WebP has no separate orientation chunk, so --no-exif drops
    # the orientation information too.
    orient_src_im = decode_image(data("photo_orient6_8.png"))
    rc, out, err = run(["-o", outdir, "--suffix", "_o6",
                        data("photo_orient6_8.png")])
    p_o6 = os.path.join(outdir, "photo_orient6_8_o6.webp")
    check(rc == 0 and "EXIF yes" in out, f"orient o6: rc={rc} out={out!r}")
    info = parse_ok(p_o6, "orient6")
    check(info["exif"] == orient_src_im.info["exif"][6:],
          "EXIF chunk should equal the source TIFF without the APP1 prefix")
    dec_o6 = decode_image(p_o6)
    check(dec_o6.getexif().get(274) == 6,
          f"Orientation tag should stay 6: {dec_o6.getexif().get(274)}")
    check(dec_o6.size == orient_src_im.size,
          "orientation must not change stored pixel dimensions")

    rc, out, err = run(["-o", outdir, "--no-exif", "--suffix", "_o6noexif",
                        data("photo_orient6_8.png")])
    p_o6n = os.path.join(outdir, "photo_orient6_8_o6noexif.webp")
    check(rc == 0 and "EXIF no" in out, f"orient o6 noexif: rc={rc} out={out!r}")
    info = parse_ok(p_o6n, "orient6 noexif")
    check(info["exif"] is None and info["vp8x"] is not None and
          not info["vp8x"]["exif"], "EXIF must be absent and its flag clear")
    check(info["iccp"] == orient_src_im.info["icc_profile"] and
          b"ICCP" in info["chunk_ids"],
          "other metadata (ICC) should survive --no-exif")
    dec_o6n = decode_image(p_o6n)
    check(not dec_o6n.getexif(), "orientation is lost with --no-exif")
    check(np.array_equal(rgb_array(dec_o6), rgb_array(dec_o6n)),
          "pixels should be identical with and without EXIF")

    # Malformed EXIF payload in PNG is skipped, image still encodes.
    bad_png = work("bad_exif.png")
    Image.fromarray(src8_rgb[:96, :96].astype(np.uint8), "RGB").save(bad_png)
    insert_png_chunk_before(bad_png, b"eXIf", b"NOT_A_TIFF_HEADER")
    rc, out, err = run(["-o", outdir, "--suffix", "_badexif", bad_png])
    p_bad = os.path.join(outdir, "bad_exif_badexif.webp")
    check(rc == 0 and os.path.exists(p_bad) and "EXIF no" in out and
          "EXIF metadata is malformed; EXIF was skipped" in out,
          f"malformed EXIF: rc={rc} out={out!r} err={err!r}")
    info = parse_ok(p_bad, "malformed EXIF")
    check(info["exif"] is None, "malformed EXIF should not produce an EXIF chunk")

    # Oversized XMP (> 16 MiB) is skipped with a note.
    big_xmp = make_testdata.synthetic_xmp() + b" " * (17 << 20)
    big_tif = work("big_xmp.tif")
    tiny = np.zeros((32, 32, 3), dtype=np.uint8)
    tiny[..., 0] = 200
    tifffile.imwrite(big_tif, tiny, photometric="rgb",
                     extratags=[(700, "B", len(big_xmp), big_xmp, True)])
    rc, out, err = run(["-o", outdir, "--suffix", "_bigxmp", big_tif])
    p_big = os.path.join(outdir, "big_xmp_bigxmp.webp")
    check(rc == 0 and "XMP data is too large; XMP was skipped" in out and
          "XMP no" in out,
          f"oversized XMP: rc={rc} out={out!r} err={err!r}")
    info = parse_ok(p_big, "oversized XMP")
    check(info["xmp"] is None and b"XMP " not in info["chunk_ids"],
          f"oversized XMP should not be embedded: {info['chunk_ids']}")
    if info["vp8x"] is not None:
        check(not info["vp8x"]["xmp"], "VP8X XMP flag must be clear")

    # --- Dimensions: WebP limit is 16383 pixels per side --------------------
    dim_dir = work("dims")
    os.makedirs(dim_dir)
    wide_ok = os.path.join(dim_dir, "wide_16383.png")
    Image.fromarray(np.zeros((1, 16383, 3), dtype=np.uint8), "RGB").save(wide_ok)
    rc, out, err = run(["--quiet", "--lossless", "-o", dim_dir, wide_ok])
    p_w = os.path.join(dim_dir, "wide_16383_webp.webp")
    check(rc == 0 and os.path.exists(p_w), f"16383x1: rc={rc} err={err!r}")
    info = parse_ok(p_w, "16383x1")
    check((info["width"], info["height"]) == (16383, 1),
          f"16383x1 output dimensions: {info['width']}x{info['height']}")
    rc, out, err = run(["-o", dim_dir, wide_ok])  # lossy too
    check(rc == 0 and os.path.exists(p_w), f"16383x1 lossy: rc={rc} err={err!r}")

    wide_bad = os.path.join(dim_dir, "wide_16384.png")
    Image.fromarray(np.zeros((1, 16384, 3), dtype=np.uint8), "RGB").save(wide_bad)
    rc, out, err = run(["-o", dim_dir, wide_bad])
    p_badw = os.path.join(dim_dir, "wide_16384_webp.webp")
    check(rc == 1 and "exceed the WebP limit of 16383 pixels per side" in err and
          not os.path.exists(p_badw) and "JPEG limit" not in (out + err),
          f"16384x1 should fail cleanly: rc={rc} err={err!r}")

    # --- Input formats ------------------------------------------------------
    for src_name, suffix in [
        ("photo_srgb_8.png", "_png8"),
        ("photo_srgb_16.png", "_png16"),
        ("photo_srgb.jpg", "_jpg"),
        ("photo_srgb_16_lzw.tif", "_lzw"),
        ("photo_srgb_16_deflate.tif", "_deflate"),
        ("photo_srgb_16_packbits.tif", "_packbits"),
        ("photo_srgb_8.bmp", "_bmp"),
        ("photo_srgb_8.gif", "_gif"),
    ]:
        rc, out, err = run(["-o", outdir, "--suffix", suffix,
                            data(src_name)])
        stem = os.path.splitext(src_name)[0]
        ep = os.path.join(outdir, stem + suffix + ".webp")
        check(rc == 0 and os.path.exists(ep),
              f"{src_name}: rc={rc} err={err!r}")
        if os.path.exists(ep):
            info = parse_ok(ep, src_name)
            dec = decode_image(ep)
            check(dec.size[0] > 0 and info["width"] == dec.size[0],
                  f"{src_name}: decoded size mismatch")

    # WebP input is explicitly unsupported even if WIC has a WebP codec.
    webp_in = work("tiny_input.webp")
    Image.fromarray(src8_rgb[:32, :32].astype(np.uint8), "RGB").save(
        webp_in, format="WEBP", lossless=True)
    rc, out, err = run(["-o", outdir, webp_in])
    check(rc == 1 and "WebP input is not supported" in err and
          not os.path.exists(os.path.join(outdir, "tiny_input_webp.webp")),
          f"WebP input: rc={rc} err={err!r}")

    not_image = work("not_an_image.bin")
    write_bytes(not_image, b"this is not an image file at all")
    rc, out, err = run(["-o", outdir, not_image])
    check(rc == 1 and "cannot decode image" in err,
          f"invalid input: rc={rc} err={err!r}")

    # --- Output naming, temp files, overwrite --------------------------------
    naming = work("naming")
    os.makedirs(naming)
    dxo = os.path.join(naming, "NZ6_0001_DxO.tif")
    shutil.copyfile(data("photo_srgb_16_lzw.tif"), dxo)
    rc, out, err = run([dxo])
    check(rc == 0 and os.path.exists(os.path.join(naming, "NZ6_0001_webp.webp")),
          f"DxO naming: rc={rc} err={err!r} files={os.listdir(naming)}")
    check(not os.path.exists(dxo) and "temp removed" in out,
          f"DxO temp cleanup: out={out!r}")
    openwith = os.path.join(naming, "IMG_0001_openWith.tif")
    shutil.copyfile(data("photo_srgb_16_lzw.tif"), openwith)
    rc, out, err = run(["--keep-temp", openwith])
    check(rc == 0 and os.path.exists(openwith) and
          os.path.exists(os.path.join(naming, "IMG_0001_webp.webp")),
          f"openWith keep-temp: rc={rc} files={os.listdir(naming)}")
    rc, out, err = run(["--suffix", "", "-o", outdir, "--delete-temp",
                        data("photo_srgb_8.png")])
    check(rc == 0 and os.path.exists(os.path.join(outdir, "photo_srgb_8.webp")),
          f"empty suffix: rc={rc} err={err!r}")
    custom = os.path.join(naming, "custom_me.tif")
    shutil.copyfile(data("photo_srgb_16_lzw.tif"), custom)
    rc, out, err = run(["--temp-suffix", "_me", custom])
    check(rc == 0 and os.path.exists(os.path.join(naming, "custom_webp.webp")) and
          not os.path.exists(custom) and "temp removed" in out,
          f"custom temp suffix: rc={rc} files={os.listdir(naming)} out={out!r}")

    # Unicode paths, spaces and an uppercase extension.
    uni_dir = work("日本語 フォルダ")
    os.makedirs(uni_dir)
    uni_in = os.path.join(uni_dir, "写真 テスト_DxO.TIF")
    shutil.copyfile(data("photo_srgb_16_lzw.tif"), uni_in)
    rc, out, err = run(["--suffix", "", uni_in])
    uni_out = os.path.join(uni_dir, "写真 テスト.webp")
    check(rc == 0 and os.path.exists(uni_out) and not os.path.exists(uni_in),
          f"unicode path: rc={rc} err={err!r}")
    check(decode_image(uni_out).size == (1800, 1200),
          "unicode path output should decode")

    # Tiny and odd dimensions.
    odd_dir = work("odd")
    os.makedirs(odd_dir)
    for w_, h_ in [(1, 1), (17, 13)]:
        arr = (np.arange(w_ * h_ * 3, dtype=np.uint32).reshape(h_, w_, 3) *
               37 % 256).astype(np.uint8)
        opng = os.path.join(odd_dir, f"odd_{w_}x{h_}.png")
        Image.fromarray(arr, "RGB").save(opng)
        rc, out, err = run(["--quiet", "-o", odd_dir, opng])
        odd_out = os.path.join(odd_dir, f"odd_{w_}x{h_}_webp.webp")
        check(rc == 0 and os.path.exists(odd_out),
              f"odd size {w_}x{h_}: rc={rc} err={err!r}")
        if os.path.exists(odd_out):
            info = parse_ok(odd_out, f"odd {w_}x{h_}")
            check((info["width"], info["height"]) == (w_, h_),
                  f"odd size {w_}x{h_} output dims: {info['width']}x{info['height']}")

    # no-overwrite picks -1, -2, ...
    now = work("nooverwrite")
    os.makedirs(now)
    for _ in range(3):
        rc, out, err = run(["-o", now, "--no-overwrite", data("photo_srgb_8.png")])
        check(rc == 0, f"no-overwrite run: rc={rc} err={err!r}")
    names = sorted(os.listdir(now))
    check(names == ["photo_srgb_8_webp-1.webp", "photo_srgb_8_webp-2.webp",
                    "photo_srgb_8_webp.webp"], f"no-overwrite names: {names}")

    # Default overwrite replaces the output.
    ow = work("overwrite")
    os.makedirs(ow)
    rc1, _, err1 = run(["-o", ow, data("photo_srgb_8.png")])
    rc2, _, err2 = run(["-o", ow, data("photo_srgb_8.png")])
    check(rc1 == 0 and rc2 == 0 and os.listdir(ow) == ["photo_srgb_8_webp.webp"],
          f"overwrite: rc={rc1},{rc2} files={os.listdir(ow)} {err1} {err2}")

    # Locked existing output -> fallback to -1.webp, original untouched.
    lock_dir = work("locked")
    os.makedirs(lock_dir)
    rc, _, err = run(["-o", lock_dir, "--suffix", "_lk", data("photo_srgb_8.png")])
    locked_out = os.path.join(lock_dir, "photo_srgb_8_lk.webp")
    check(rc == 0 and os.path.exists(locked_out), f"locked setup: rc={rc} {err!r}")
    original = read_bytes(locked_out)
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateFileW.restype = ctypes.c_void_p
    handle = kernel32.CreateFileW(locked_out, 0x80000000, 0x1, None, 3, 0, None)
    check(handle not in (None, ctypes.c_void_p(-1).value), "could not lock output")
    try:
        rc, out, err = run(["-o", lock_dir, "--suffix", "_lk",
                            data("photo_srgb_8.png")])
        check(rc == 0 and os.path.exists(os.path.join(lock_dir, "photo_srgb_8_lk-1.webp")),
              f"locked overwrite: rc={rc} files={os.listdir(lock_dir)} err={err!r}")
        check("could not be replaced" in out, f"locked note missing: {out!r}")
        check(read_bytes(locked_out) == original, "locked original must be untouched")
        rc, out, err = run(["-o", lock_dir, "--suffix", "_lk",
                            data("photo_srgb_8.png")])
        check(rc == 0 and os.path.exists(os.path.join(lock_dir, "photo_srgb_8_lk-2.webp")),
              f"second locked overwrite: rc={rc} files={os.listdir(lock_dir)}")
    finally:
        kernel32.CloseHandle(ctypes.c_void_p(handle))

    # Read-only existing output -> fallback.
    ro_dir = work("readonly")
    os.makedirs(ro_dir)
    rc, _, err = run(["-o", ro_dir, "--suffix", "_ro", data("photo_srgb_8.png")])
    ro_out = os.path.join(ro_dir, "photo_srgb_8_ro.webp")
    check(rc == 0 and os.path.exists(ro_out), f"readonly setup: rc={rc} {err!r}")
    os.chmod(ro_out, 0o444)
    try:
        rc, out, err = run(["-o", ro_dir, "--suffix", "_ro", data("photo_srgb_8.png")])
        check(rc == 0 and os.path.exists(os.path.join(ro_dir, "photo_srgb_8_ro-1.webp")),
              f"readonly overwrite: rc={rc} files={os.listdir(ro_dir)} err={err!r}")
    finally:
        os.chmod(ro_out, 0o666)

    # --- INI configuration --------------------------------------------------
    cfg_path = work("test.ini")
    with open(cfg_path, "w", encoding="utf-8") as f:
        f.write(
            "# test config\n"
            "quality=55\n"
            "lossless=false\n"
            "method=2\n"
            "preset=photo\n"
            "sharp_yuv=true\n"
            "exact=true\n"
            "alpha_quality=77\n"
            "multithread=false\n"
            "keep_exif=false\n"
            "keep_icc=false\n"
            "keep_xmp=false\n"
            "suffix=_cfg\n"
            "overwrite=false\n"
        )
    cfg_out = work("cfgout")
    os.makedirs(cfg_out)
    rc, out, err = run(["--config", cfg_path, "-o", cfg_out,
                        data("photo_srgb_8.png")])
    p_cfg = os.path.join(cfg_out, "photo_srgb_8_cfg.webp")
    check(rc == 0 and os.path.exists(p_cfg), f"ini: rc={rc} err={err!r}")
    check("quality 55 | method 2 | preset photo | sharp_yuv on | exact on | "
          "alpha_quality 77 |" in out and "multithread no" in out,
          f"ini options not applied: {out!r}")
    check("exif off | icc off | xmp off" in out, f"ini metadata flags: {out!r}")
    info = parse_ok(p_cfg, "ini")
    check(info["chunk_ids"] == [b"VP8 "] and info["vp8x"] is None,
          f"ini config should drop all metadata: {info['chunk_ids']}")

    # CLI overrides ini (including --no-* for true booleans).
    rc, out, err = run(["--config", cfg_path, "-o", cfg_out, "-q", "70",
                        "-m", "5", "--preset", "drawing", "--no-sharp-yuv",
                        "--no-exact", "--alpha-quality", "50", "--multithread",
                        "--lossless", data("photo_srgb_8.png")])
    check(rc == 0 and
          "lossless (quality 70 = compression effort) | method 5 | "
          "preset drawing | sharp_yuv off | exact off | alpha_quality 50 |" in out
          and "multithread yes" in out,
          f"CLI should override ini: rc={rc} out={out!r}")

    # --lossy overrides lossless=true from an ini file.
    cfg_ll = work("lossless.ini")
    with open(cfg_ll, "w", encoding="utf-8") as f:
        f.write("lossless=true\nsuffix=_llini\nquality=60\n")
    rc, out, err = run(["--config", cfg_ll, "-o", cfg_out, "--lossy", small_png])
    check(rc == 0 and "| quality 60 |" in out and "| lossless" not in out and
          b"VP8 " in parse_ok(os.path.join(cfg_out, "small_srgb_llini.webp"),
                              "--lossy ini")["chunk_ids"],
          f"--lossy should override ini lossless=true: rc={rc} out={out!r}")
    rc, out, err = run(["--config", cfg_ll, "-o", cfg_out, small_png])
    check(rc == 0 and "lossless (quality 60 = compression effort)" in out,
          f"ini lossless quality: rc={rc} out={out!r}")
    rc, out, err = run(["--config", cfg_ll, "-o", cfg_out, "-q", "90", small_png])
    check(rc == 0 and "lossless (quality 90 = compression effort)" in out,
          f"-q with ini lossless=true should change the effort: rc={rc} out={out!r}")

    bad_cfg = work("bad.ini")
    with open(bad_cfg, "w", encoding="utf-8") as f:
        f.write("method=9\npreset=nope\nalpha_quality=-1\nsharp_yuv=maybe\n"
                "unknown_key=1\nbroken line\n")
    rc, out, err = run(["--config", bad_cfg, "-o", cfg_out,
                        data("photo_srgb_8.png")])
    check(rc == 0 and "config: invalid method value (expected 0..6): 9" in out and
          "config: invalid preset value" in out and
          "config: invalid alpha_quality value (expected 0..100): -1" in out and
          "config: invalid boolean value for sharp_yuv: maybe" in out and
          "config: unknown config key: unknown_key" in out and
          "config: ignoring malformed config line" in out,
          f"invalid ini values: rc={rc} out={out!r}")
    rc, out, err = run(["--config", work("missing.ini"), data("photo_srgb_8.png")])
    check(rc == 2 and "cannot read config file" in err,
          f"missing config: rc={rc} err={err!r}")
    check(os.path.exists(INI), "plwebp.ini missing from repository")
    ini_text = read_bytes(INI).decode("utf-8")
    for needle in ["quality=86", "lossless=false", "method=6",
                   "preset=default", "sharp_yuv=true", "exact=false",
                   "alpha_quality=100", "multithread=true", "suffix=_webp"]:
        check(needle in ini_text, f"plwebp.ini should contain {needle}")

    # --- Multiple inputs, quiet, verbose ------------------------------------
    multi = work("multi")
    os.makedirs(multi)
    rc, out, err = run(["--quiet", "-o", multi, data("photo_srgb_8.png"),
                        small_png])
    check(rc == 0 and out == "" and
          sorted(os.listdir(multi)) == ["photo_srgb_8_webp.webp",
                                        "small_srgb_webp.webp"],
          f"quiet multi: rc={rc} out={out!r} files={os.listdir(multi)}")
    # Multiple inputs processed in parallel.
    par_seq = work("multi_par_seq")
    par = work("multi_parallel")
    os.makedirs(par_seq)
    os.makedirs(par)
    rc, _, err = run(["--quiet", "--jobs", "1", "-o", par_seq,
                      data("photo_srgb_8.png"), small_png])
    check(rc == 0, f"parallel baseline exit {rc} {err}")
    rc, out, err = run(["--quiet", "--jobs", "4", "-o", par,
                        data("photo_srgb_8.png"), small_png])
    check(rc == 0 and out == "" and
          sorted(os.listdir(par)) == ["photo_srgb_8_webp.webp",
                                      "small_srgb_webp.webp"],
          f"parallel multi: rc={rc} out={out!r} files={os.listdir(par)}")
    for name in ("photo_srgb_8_webp.webp", "small_srgb_webp.webp"):
        check(read_bytes(os.path.join(par, name)) ==
              read_bytes(os.path.join(par_seq, name)),
              f"parallel output differs from sequential: {name}")

    # Parallel jobs must still allocate unique names for colliding outputs.
    dupdir = work("multi_parallel_dup")
    os.makedirs(dupdir)
    dup_png = os.path.join(dupdir, "same_stem.png")
    dup_tif = os.path.join(dupdir, "same_stem.tif")
    shutil.copyfile(data("photo_srgb_8.png"), dup_png)
    shutil.copyfile(data("photo_srgb_8.tif"), dup_tif)
    dupe_out = work("multi_parallel_dup_out")
    os.makedirs(dupe_out)
    rc, out, err = run(["--quiet", "--jobs", "4", "-o", dupe_out,
                        "--suffix", "", dup_png, dup_tif])
    check(rc == 0 and sorted(os.listdir(dupe_out)) == [
        "same_stem-1.webp", "same_stem.webp"
    ], f"parallel duplicate-name: rc={rc} err={err!r} files={os.listdir(dupe_out)}")

    rc, out, err = run(["-o", multi, "--verbose", data("photo_srgb_8.png"),
                        work("missing-one.tif")])
    check(rc == 1 and "file not found" in err and
          "photo_srgb_8.png -> photo_srgb_8_webp.webp" in out,
          f"multi with failure: rc={rc} out={out!r} err={err!r}")
    rc, out, err = run(["-o", multi, "--verbose", "--suffix", "_v",
                        data("photo_srgb_8.png")])
    check(rc == 0 and "done: 1 file(s) encoded" in out,
          f"verbose done line: rc={rc} out={out!r}")
    rc, out, err = run(["-o", multi, "--no-progress", "--quiet",
                        data("photo_srgb_8.png")])
    check(rc == 0, f"--no-progress: rc={rc} err={err!r}")

    print(f"\n{passed} passed, {failed} failed")
    if failed:
        sys.exit(1)


if __name__ == "__main__":
    main()
