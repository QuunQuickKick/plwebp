// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// Shared WIC pixel-format classification, source-header hints, and the WIC
// based image decoder used by the pltools front-ends.
#pragma once

#include <windows.h>
#include <wincodec.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pl/exif.h"
#include "pl/image.h"

namespace pl {

// True for WIC pixel formats that carry a single grayscale channel.
bool IsWicGrayPixelFormat(const WICPixelFormatGUID& format);

// True for WIC pixel formats with more than 8 bits per channel. The list is a
// superset of the formats returned by the Windows TIFF/PNG/JPEG decoders and
// includes BGR/BGRA and packed 10-bit variants so a new decoder output does not
// silently fall back to 8-bit RGB.
bool IsWicDeepPixelFormat(const WICPixelFormatGUID& format);

enum class WicGrayscaleHint {
  kUnknown,
  kGray,
  kColor,
};

// Reads only the container header (PNG IHDR or classic TIFF IFD0) and reports
// whether the source stores grayscale samples. This preserves grayscale
// classification even when WIC exposes gray+alpha input as RGBA.
WicGrayscaleHint ProbeWicGrayscaleHint(const std::wstring& path);

// Output pixel layout for DecodeImageWithWic().
enum class WicDecodeMode {
  // Preserve grayscale and samples wider than 8 bits. Color images become
  // RGB; alpha is discarded (for encoders that do not store alpha).
  kRgb,
  // Produce 8-bit BGR for opaque images, or 8-bit BGRA when any pixel has an
  // alpha value below 255 (straight / non-premultiplied alpha). Grayscale is
  // expanded to color, the source depth is reduced to 8 bits, and a fully
  // opaque alpha channel is dropped. The source image properties are still
  // reported through source_16bit and was_gray.
  kBgr8Alpha,
};

struct WicDecodeOptions {
  WicDecodeMode mode = WicDecodeMode::kRgb;
  // Keep Extended XMP APP1 payloads from JPEG inputs in xmp_extended. When
  // false, the metadata extractor reports them as unsupported through warnings.
  bool collect_extended_xmp = false;
  // Budget for EXIF rebuilt from a TIFF input (see ExtractExifFromTiffFile).
  size_t max_exif_bytes = kMaxExifBytes;
  // Reject larger dimensions before allocating or converting pixels.
  uint32_t max_dimension = 65535;
  // Optional name used in the dimension limit error message, for example
  // L"WebP". nullptr uses a generic message. The string is not copied.
  const wchar_t* dimension_limit_name = nullptr;
};

// Decodes the first frame of `path` with WIC into tightly packed pixels and
// extracts the ICC profile plus EXIF/XMP/IPTC metadata.
//
// `factory` must have been created by the caller (COM is not initialized
// here). Non-fatal metadata issues (skipped oversized or unsupported
// metadata, Extended XMP ignored, ...) are appended to `warnings` when
// non-null. On failure returns false and fills `err`.
bool DecodeImageWithWic(IWICImagingFactory* factory, const std::wstring& path,
                        const WicDecodeOptions& options, DecodedImage* out,
                        std::wstring* err,
                        std::vector<std::string>* warnings = nullptr);

}  // namespace pl
