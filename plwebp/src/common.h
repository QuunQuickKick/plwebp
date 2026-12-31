// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// Shared helpers for plwebp (PhotoLab + libwebp wrapper).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Generic helpers, file limits and wide/UTF-8 conversions come from the
// canonical pltools common core.
#include "pl/file_io.h"
#include "pl/text.h"

namespace pl {

// WebP stores at most 8 bits per channel and libwebp limits both dimensions
// to 16383 pixels (WEBP_MAX_DIMENSION).
constexpr uint32_t kMaxWebpDimension = 16383;

struct DecodedImage {
  uint32_t width = 0;
  uint32_t height = 0;
  // True when the source pixel format carries more than 8 bits per channel
  // (16-bit integer, half float, float, ...). WebP is 8-bit only, so such
  // input is reduced by WIC.
  bool source_16bit = false;
  // True when the source is a single-channel grayscale image. WebP has no
  // grayscale mode, so it is expanded to RGB.
  bool was_gray = false;
  // True when at least one pixel has alpha < 255. When false, pixels holds
  // tightly packed BGR (3 bytes per pixel); when true, tightly packed BGRA
  // (4 bytes per pixel, straight / non-premultiplied alpha).
  bool has_alpha = false;
  std::vector<uint8_t> pixels;
  std::vector<uint8_t> icc;   // raw ICC profile bytes (may be empty)
  std::vector<uint8_t> exif;  // APP1 payload including "Exif\0\0" (may be empty)
  std::vector<uint8_t> xmp;   // raw XMP packet bytes (may be empty)
  std::wstring format;        // human readable, e.g. "TIFF 16-bit RGB"
};

// libwebp preset (WEBP_PRESET_*).
enum class WebpPreset { kDefault, kPicture, kPhoto, kDrawing, kIcon, kText };

struct EncodeOptions {
  // Lossless (VP8L) instead of lossy (VP8). In lossless mode libwebp uses
  // `quality` as compression effort (0 = fastest, 100 = slowest/smallest).
  bool lossless = false;
  int quality = 86;          // 0..100
  int method = 6;            // 0..6, higher = slower/smaller
  WebpPreset preset = WebpPreset::kDefault;
  bool sharp_yuv = true;     // lossy only: sharper RGB->YUV conversion
  bool exact = false;        // lossless only: keep RGB under alpha == 0
  int alpha_quality = 100;   // 0..100 (100 = lossless alpha), lossy only
  bool multithread = true;   // libwebp thread_level (on/off only)
  bool keep_exif = true;
  bool keep_icc = true;
  bool keep_xmp = true;
};

}  // namespace pl
