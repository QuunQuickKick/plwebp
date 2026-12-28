// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// WebP encoding for plwebp (libwebp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common.h"

namespace pl {

// Result of a successful WebP encode. The data and the reported metadata /
// codec choices reflect what was actually written to the file.
struct EncodeResult {
  std::vector<uint8_t> data;
  bool icc_embedded = false;
  bool exif_embedded = false;
  bool xmp_embedded = false;
  bool has_alpha = false;
  bool lossless = false;
  std::string mode;       // "VP8L lossless" or "VP8 lossy"
  std::string preset;     // "default", "picture", "photo", ...
};

// Encodes `img` as a WebP still image using libwebp and attaches the ICC,
// EXIF and XMP metadata with libwebpmux. Returns false and fills `err` on
// failure. Non-fatal issues (skipped oversized XMP, non-RGB ICC, malformed
// EXIF, metadata rejected by the muxer, ...) are appended to `warnings` when
// non-null.
bool EncodeWebp(const DecodedImage& img, const EncodeOptions& opt,
                EncodeResult* result, std::string* err,
                std::vector<std::string>* warnings = nullptr);

// True if the ICC profile can be embedded in a WebP file. WebP always stores
// RGB samples, so only RGB profiles (not GRAY/CMYK/...) are accepted.
bool IsIccCompatible(const std::vector<uint8_t>& icc);

// Human-readable libwebp / libwebpmux versions, e.g. "1.6.0".
std::string LibwebpVersionString();
std::string LibwebpMuxVersionString();

}  // namespace pl
