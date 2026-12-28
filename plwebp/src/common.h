// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// Shared helpers for plwebp (PhotoLab + libwebp wrapper).
#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pl {

// Maximum ICC profile size accepted from source files (about 16 MiB, the
// same upper bound as the other pltools front-ends).
constexpr size_t kMaxIccBytes = 255u * (65533u - 12u - 2u);

// Maximum XMP packet size that is read from source files or embedded in the
// WebP file. Larger packets are skipped with a warning.
constexpr size_t kMaxXmpBytes = 16u << 20;  // 16 MiB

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
  int quality = 80;          // 0..100
  int method = 4;            // 0..6, higher = slower/smaller
  WebpPreset preset = WebpPreset::kDefault;
  bool sharp_yuv = false;    // lossy only: sharper RGB->YUV conversion
  bool exact = false;        // lossless only: keep RGB under alpha == 0
  int alpha_quality = 100;   // 0..100 (100 = lossless alpha), lossy only
  bool multithread = true;   // libwebp thread_level (on/off only)
  bool keep_exif = true;
  bool keep_icc = true;
  bool keep_xmp = true;
};

std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);
std::wstring Trim(const std::wstring& s);
std::wstring ToLower(const std::wstring& s);
bool StartsWithNoCase(const std::wstring& s, const std::wstring& prefix);
bool EndsWithNoCase(const std::wstring& s, const std::wstring& suffix);
bool ParseBool(const std::wstring& s, bool* out);
bool ReadWholeFile(const std::wstring& path, std::vector<uint8_t>* data,
                   size_t max_size);
// Reads at most `max_size` bytes from the beginning of the file. Useful for
// scanning JPEG/PNG headers without loading multi-hundred-megabyte files.
bool ReadFilePrefix(const std::wstring& path, size_t max_size,
                    std::vector<uint8_t>* data);
// Reads exactly `size` bytes at `offset` from the file. Returns false on any
// I/O error or if the file does not contain the full range.
bool ReadFileRange(const std::wstring& path, uint64_t offset, size_t size,
                   std::vector<uint8_t>* data);

}  // namespace pl
