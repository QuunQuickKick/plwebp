# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 QQK
"""Minimal RIFF/WebP container parser used by the plwebp tests.

It is intentionally independent of Pillow/libwebp so the container layout,
chunk order, VP8X flags and metadata payloads can be verified directly.
"""
from __future__ import annotations

import struct

FOURCC_VP8X = b"VP8X"
FOURCC_ICCP = b"ICCP"
FOURCC_ANIM = b"ANIM"
FOURCC_ANMF = b"ANMF"
FOURCC_ALPH = b"ALPH"
FOURCC_VP8 = b"VP8 "
FOURCC_VP8L = b"VP8L"
FOURCC_EXIF = b"EXIF"
FOURCC_XMP = b"XMP "

FLAG_ICC = 0x20
FLAG_ALPHA = 0x10
FLAG_EXIF = 0x08
FLAG_XMP = 0x04
FLAG_ANIMATION = 0x02


def parse_webp_bytes(data: bytes) -> dict:
    info = {
        "errors": [],
        "chunks": [],
        "chunk_ids": [],
        "riff_size": None,
        "file_size": len(data),
        "vp8x": None,
        "iccp": None,
        "exif": None,
        "xmp": None,
        "alph": None,
        "vp8": None,
        "vp8l": None,
        "vp8l_alpha": False,
        "has_anim": False,
        "width": None,
        "height": None,
    }
    errors = info["errors"]

    if len(data) < 12:
        errors.append("file is shorter than the 12-byte RIFF header")
        return info
    if data[0:4] != b"RIFF":
        errors.append(f"bad RIFF signature: {data[0:4]!r}")
        return info
    if data[8:12] != b"WEBP":
        errors.append(f"bad WEBP signature: {data[8:12]!r}")
        return info
    riff_size = struct.unpack("<I", data[4:8])[0]
    info["riff_size"] = riff_size
    if riff_size + 8 != len(data):
        errors.append(
            f"RIFF size {riff_size} + 8 does not match file size {len(data)}")

    pos = 12
    while pos < len(data):
        if pos + 8 > len(data):
            errors.append(f"truncated chunk header at offset {pos}")
            break
        fourcc = data[pos:pos + 4]
        size = struct.unpack("<I", data[pos + 4:pos + 8])[0]
        payload_start = pos + 8
        payload_end = payload_start + size
        if payload_end > len(data):
            errors.append(
                f"chunk {fourcc!r} at {pos} overruns the file "
                f"(size {size})")
            break
        payload = data[payload_start:payload_end]
        pad = 0
        if size & 1:
            if payload_end >= len(data):
                errors.append(f"missing pad byte after chunk {fourcc!r}")
            else:
                pad = data[payload_end]
                if pad != 0:
                    errors.append(f"non-zero pad byte after chunk {fourcc!r}")
            next_pos = payload_end + 1
        else:
            next_pos = payload_end
        chunk = {
            "fourcc": fourcc,
            "size": size,
            "offset": pos,
            "payload_offset": payload_start,
            "payload": payload,
        }
        info["chunks"].append(chunk)
        info["chunk_ids"].append(fourcc)
        if fourcc == FOURCC_VP8X:
            if size != 10:
                errors.append(f"VP8X chunk size is {size}, expected 10")
            else:
                flags = payload[0]
                reserved = payload[1] | payload[2] | payload[3] | (flags & 0xC1)
                if reserved != 0:
                    errors.append(
                        f"VP8X reserved bits are not zero (flags=0x{flags:02x})")
                w = payload[4] | (payload[5] << 8) | (payload[6] << 16)
                h = payload[7] | (payload[8] << 8) | (payload[9] << 16)
                info["vp8x"] = {
                    "flags": flags,
                    "icc": bool(flags & FLAG_ICC),
                    "alpha": bool(flags & FLAG_ALPHA),
                    "exif": bool(flags & FLAG_EXIF),
                    "xmp": bool(flags & FLAG_XMP),
                    "animation": bool(flags & FLAG_ANIMATION),
                    "width": w + 1,
                    "height": h + 1,
                }
        elif fourcc == FOURCC_ICCP:
            info["iccp"] = payload
        elif fourcc == FOURCC_EXIF:
            info["exif"] = payload
        elif fourcc == FOURCC_XMP:
            info["xmp"] = payload
        elif fourcc == FOURCC_ALPH:
            info["alph"] = payload
        elif fourcc == FOURCC_ANIM:
            info["has_anim"] = True
        elif fourcc == FOURCC_ANMF:
            info["has_anim"] = True
        elif fourcc == FOURCC_VP8:
            info["vp8"] = payload
            if len(payload) >= 10 and payload[3:6] == b"\x9d\x01\x2a":
                vw = struct.unpack("<H", payload[6:8])[0] & 0x3FFF
                vh = struct.unpack("<H", payload[8:10])[0] & 0x3FFF
                info["width"], info["height"] = vw, vh
            else:
                errors.append("VP8 chunk does not start with a key frame header")
        elif fourcc == FOURCC_VP8L:
            info["vp8l"] = payload
            if len(payload) >= 5 and payload[0] == 0x2F:
                bits = struct.unpack("<I", payload[1:5])[0]
                info["width"] = (bits & 0x3FFF) + 1
                info["height"] = ((bits >> 14) & 0x3FFF) + 1
                info["vp8l_alpha"] = bool((bits >> 28) & 1)
                version = (bits >> 29) & 0x7
                if version != 0:
                    errors.append(f"VP8L version is {version}, expected 0")
            else:
                errors.append("VP8L chunk does not start with signature 0x2f")
        pos = next_pos

    # Structural checks for still images.
    if info["vp8"] is not None and info["vp8l"] is not None:
        errors.append("file contains both VP8 and VP8L chunks")
    if info["vp8"] is None and info["vp8l"] is None:
        errors.append("file contains no VP8/VP8L image bitstream")
    if info["alph"] is not None and info["vp8"] is None:
        errors.append("ALPH chunk without a VP8 bitstream")
    if info["alph"] is not None and info["vp8l"] is not None:
        errors.append("ALPH chunk must not be used with VP8L")

    has_alpha_pixels = (info["alph"] is not None) or info["vp8l_alpha"]
    if info["vp8x"] is None:
        # Simple format: a single image chunk. VP8L may carry alpha on its
        # own (alpha_is_used bit); VP8 requires ALPH and therefore VP8X.
        if info["alph"] is not None:
            errors.append("ALPH chunk requires an extended (VP8X) format")
        if info["iccp"] is not None or info["exif"] is not None or \
                info["xmp"] is not None or info["has_anim"]:
            errors.append("metadata/animation chunks require a VP8X chunk")
    else:
        vp8x = info["vp8x"]
        if info["chunks"][0]["fourcc"] != FOURCC_VP8X:
            errors.append("VP8X must be the first chunk")
        if vp8x["icc"] != (info["iccp"] is not None):
            errors.append("VP8X ICC flag does not match the ICCP chunk")
        if vp8x["exif"] != (info["exif"] is not None):
            errors.append("VP8X EXIF flag does not match the EXIF chunk")
        if vp8x["xmp"] != (info["xmp"] is not None):
            errors.append("VP8X XMP flag does not match the XMP chunk")
        if vp8x["alpha"] != has_alpha_pixels:
            errors.append("VP8X alpha flag does not match the alpha data")
        if vp8x["animation"] != info["has_anim"]:
            errors.append("VP8X animation flag does not match the ANIM chunk")
        if info["width"] is not None and \
                (vp8x["width"], vp8x["height"]) != (info["width"], info["height"]):
            errors.append("VP8X canvas size does not match the bitstream size")

    # Chunk order: ICCP before image data, EXIF/XMP after image data.
    ids = info["chunk_ids"]
    image_index = None
    for i, cid in enumerate(ids):
        if cid in (FOURCC_VP8, FOURCC_VP8L, FOURCC_ANMF):
            image_index = i
            break
    if image_index is not None:
        for cid in ids:
            if cid == FOURCC_ICCP and ids.index(cid) > image_index:
                errors.append("ICCP chunk appears after the image data")
            if cid in (FOURCC_EXIF, FOURCC_XMP) and ids.index(cid) < image_index:
                errors.append(f"{cid!r} chunk appears before the image data")
    if FOURCC_EXIF in ids and FOURCC_XMP in ids and \
            ids.index(FOURCC_EXIF) > ids.index(FOURCC_XMP):
        errors.append("EXIF chunk should appear before the XMP chunk")
    if ids.count(FOURCC_XMP) > 1:
        errors.append("more than one XMP chunk")
    if ids.count(FOURCC_EXIF) > 1:
        errors.append("more than one EXIF chunk")
    if ids.count(FOURCC_ICCP) > 1:
        errors.append("more than one ICCP chunk")

    return info


def parse_webp(path: str) -> dict:
    with open(path, "rb") as f:
        return parse_webp_bytes(f.read())


def assert_ok(info: dict) -> None:
    if info["errors"]:
        raise AssertionError("; ".join(info["errors"]))
