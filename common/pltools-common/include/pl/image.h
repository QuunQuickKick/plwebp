// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// Decoded image pixels and metadata shared by image decoders and encoders.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace pl {

// Tightly packed decoded pixels with raw metadata buffers.
//
// `pixels` stores rows without padding, using native-endian samples for
// 16-bit data. The channel order and sample depth follow the decoder options
// that produced the image:
//   channels == 1: grayscale
//   channels == 3: RGB or BGR
//   channels == 4: RGBA or BGRA (only when has_alpha is true)
// `is_16bit` describes the pixel buffer. `source_16bit` and `was_gray`
// describe the original image even when the buffer was reduced or expanded.
// `has_alpha` is true exactly when the buffer keeps an alpha channel
// (channels == 4).
struct DecodedImage {
  uint32_t width = 0;
  uint32_t height = 0;
  bool is_16bit = false;
  int channels = 3;  // 1 = grayscale, 3 = RGB/BGR, 4 = RGBA/BGRA
  bool has_alpha = false;
  bool source_16bit = false;
  bool was_gray = false;
  std::vector<uint8_t> pixels;
  std::vector<uint8_t> icc;  // raw ICC profile bytes (may be empty)
  // EXIF payload (APP1 payload starting with "Exif\0\0", may be empty).
  std::vector<uint8_t> exif;
  std::vector<uint8_t> xmp;  // raw XMP packet bytes (may be empty)
  // Raw Extended XMP APP1 payloads from a JPEG input in offset order
  // (namespace + GUID + length + offset + chunk, may be empty).
  std::vector<std::vector<uint8_t>> xmp_extended;
  std::vector<uint8_t> iptc;  // raw IPTC-NAA (IIM) dataset (may be empty)
  std::wstring format;  // human readable, e.g. "TIFF 16-bit RGB"
};

}  // namespace pl
