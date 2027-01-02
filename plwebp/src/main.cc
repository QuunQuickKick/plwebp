// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
//
// plwebp: DxO PhotoLab friendly WebP (libwebp) front-end.
//
// PhotoLab's "Export to application" renders the selected images (typically
// 16-bit TIFF or PNG) and launches this executable with the temporary file
// paths. plwebp decodes them through Windows Imaging Component (TIFF, PNG,
// JPEG, ...), keeps the embedded ICC profile and EXIF/XMP metadata, and
// encodes the result with libwebp / libwebpmux (8-bit VP8 lossy or VP8L
// lossless, optional alpha).

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <exception>
#include <filesystem>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "common.h"
#include "encode.h"
#include "pl/exif.h"
#include "pl/atomic_write.h"
#include "pl/console.h"
#include "pl/job.h"
#include "pl/path.h"
#include "pl/progress_window.h"
#include "pl/wic.h"

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

#ifndef PLWEBP_VERSION
#define PLWEBP_VERSION "0.1.0"
#endif
#define PL_WIDEN_IMPL(x) L##x
#define PL_WIDEN(x) PL_WIDEN_IMPL(x)

namespace {

const wchar_t* kToolName = L"plwebp";
const wchar_t* kVersionW = PL_WIDEN(PLWEBP_VERSION);

using pl::AddSuffixUnique;
using pl::AnalyzeName;
using pl::ExeDir;
using pl::ExpandEnv;
using pl::FileExists;
using pl::HumanSize;
using pl::InsertCounter;
using pl::IsValidNameSuffix;
using pl::NameInfo;
using pl::NormalizeSuffixes;
using pl::Output;
using pl::ParseBool;
using pl::ParseIntRange;
using pl::PathsEquivalent;
using pl::ReadTextFile;
using pl::SplitSuffixList;
using pl::WriteFileAtomic;
using pl::WriteResult;

struct Config {
  pl::EncodeOptions enc;
  std::wstring outdir;  // empty = next to input
  std::wstring suffix = L"_webp";
  // Suffixes that identify PhotoLab intermediate files (matched
  // case-insensitively at the end of the file stem, before the extension).
  // Configurable via `temp_suffixes` in plwebp.ini for compatibility with
  // other PhotoLab versions.
  std::vector<std::wstring> temp_suffixes = {L"_openWith", L"_DxO"};
  bool overwrite = true;
  bool delete_temp = true;
  bool log = true;
  bool gui_errors = true;
  bool progress = true;
  bool quiet = false;
  bool verbose = false;
  // Number of input files processed concurrently. 0 = automatic, 1 = sequential.
  int jobs = 0;
};

constexpr size_t kMaxAutoJobs = 4;

size_t ResolveJobCount(int configured, size_t input_count,
                       int internal_threads) {
  if (input_count == 0) return 0;
  size_t jobs = 0;
  if (configured > 0) {
    jobs = (size_t)configured;
  } else {
    size_t cores = (size_t)std::thread::hardware_concurrency();
    if (cores == 0) cores = 1;
    const size_t per_job =
        (size_t)std::max(1, internal_threads);
    jobs = std::max<size_t>(1, cores / per_job);
    jobs = std::min(jobs, kMaxAutoJobs);
  }
  if (jobs > 256) jobs = 256;
  return std::min(jobs, input_count);
}

// ---------------------------------------------------------------------------
// Help / version
// ---------------------------------------------------------------------------

void PrintHelp(Output* out) {
  out->Raw(
      std::wstring(L"plwebp ") + kVersionW +
      L" - encode images to WebP with libwebp (DxO PhotoLab friendly)\r\n"
      L"\r\n"
      L"Usage: plwebp.exe [OPTIONS] INPUT [INPUT...]\r\n"
      L"\r\n"
      L"INPUT may be TIFF (8/16-bit), PNG (8/16-bit), JPEG, BMP or GIF.\r\n"
      L"PhotoLab's intermediate files (suffixes configured via 'temp_suffixes' in\r\n"
      L"plwebp.ini; default: '*_DxO.*' and '*_openWith.*') are detected\r\n"
      L"automatically: the suffix is stripped for the output name and the\r\n"
      L"intermediate file is deleted after a successful encode (configurable\r\n"
      L"with delete_temp / --keep-temp).\r\n"
      L"\r\n"
      L"Encoding options (override plwebp.ini next to the exe):\r\n"
      L"  -q, --quality N        Quality 0..100, higher = better (default 86).\r\n"
      L"                         Lossy is still lossy at 100; use --lossless for\r\n"
      L"                         pixel-lossless output. With --lossless, quality\r\n"
      L"                         is the compression effort (0 = fast, 100 = best).\r\n"
      L"      --lossless         Lossless (VP8L). 8-bit input is pixel-exact;\r\n"
      L"                         16-bit or higher input is reduced to 8-bit.\r\n"
      L"      --lossy            Lossy (VP8, 4:2:0) even if the ini sets\r\n"
      L"                         lossless=true\r\n"
      L"  -m, --method N         Speed/compression method 0..6, higher = slower\r\n"
      L"                         and smaller (default 6)\r\n"
      L"      --preset NAME      Encoder preset: default (default), picture, photo,\r\n"
      L"                         drawing, icon or text\r\n"
      L"      --sharp-yuv        Lossy only: sharper (and slower) RGB->YUV conversion\r\n"
      L"      --no-sharp-yuv     Disable sharp YUV conversion\r\n"
      L"      --exact            Preserve RGB values under alpha = 0. Lossless:\r\n"
      L"                         keep them in the output; lossy: skip the\r\n"
      L"                         transparent-area color cleanup\r\n"
      L"      --no-exact         Allow discarding/cleaning invisible RGB values for\r\n"
      L"                         better compression (default)\r\n"
      L"      --alpha-quality N  Alpha quality 0..100 (default 100 = lossless alpha).\r\n"
      L"                         Values below 100 make alpha lossy (lossy mode only).\r\n"
      L"      --single-thread    Disable libwebp multi-threaded encoding\r\n"
      L"      --multithread      Enable libwebp multi-threaded encoding (default)\r\n"
      L"      --no-exif          Do not copy EXIF metadata (WebP has no separate\r\n"
      L"                         orientation chunk, so orientation is not kept)\r\n"
      L"      --no-icc           Do not embed the ICC profile\r\n"
      L"      --no-xmp           Do not copy XMP metadata\r\n"
      L"\r\n"
      L"Output options:\r\n"
      L"  -o, --out DIR          Output directory (default: same folder as INPUT)\r\n"
      L"      --suffix STR       Suffix added to the base name (default: _webp)\r\n"
      L"      --overwrite        Overwrite existing output files (default)\r\n"
      L"      --no-overwrite     Choose a unique name instead of overwriting\r\n"
      L"      --delete-temp      Delete intermediate inputs (temp_suffixes) after success (default)\r\n"
      L"      --keep-temp        Keep the PhotoLab intermediate input files\r\n"
      L"      --temp-suffix STR  Also treat files ending in STR as intermediate (repeatable)\r\n"
      L"      --jobs N           Input files processed concurrently (0 = auto, default 0)\r\n"
      L"\r\n"
      L"Other options:\r\n"
      L"      --config PATH      Use a specific ini file instead of plwebp.ini\r\n"
      L"      --quiet            Suppress per-file progress output\r\n"
      L"      --verbose          Print extra details\r\n"
      L"      --no-gui           Never show a message box on errors\r\n"
      L"      --no-progress      Do not show the progress bar (shown for 2+ inputs in a console)\r\n"
      L"  -h, --help             Show this help\r\n"
      L"      --version          Show version information\r\n"
      L"\r\n"
      L"Examples:\r\n"
      L"  plwebp.exe NZ6_1222_DxO.tif                  -> NZ6_1222_webp.webp\r\n"
      L"  plwebp.exe IMG_0001_openWith.tif             -> IMG_0001_webp.webp\r\n"
      L"  plwebp.exe --lossless photo.tif              -> photo_webp.webp\r\n"
      L"  plwebp.exe -q 85 -m 6 --sharp-yuv photo.tif  -> photo_webp.webp\r\n"
      L"  plwebp.exe --lossless -q 100 --exact logo.png\r\n"
      L"  plwebp.exe -o D:\\Export *.tif                 -> D:\\Export\\<name>_webp.webp\r\n");
}

void PrintVersion(Output* out) {
  out->Raw(std::wstring(L"plwebp ") + kVersionW + L" (libwebp " +
           pl::Utf8ToWide(pl::LibwebpVersionString()) + L", libwebpmux " +
           pl::Utf8ToWide(pl::LibwebpMuxVersionString()) +
           L", Windows x64, WIC + libwebp)\r\n");
}

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

bool ParsePreset(const std::wstring& value, pl::WebpPreset* out) {
  std::wstring v = pl::ToLower(pl::Trim(value));
  if (v == L"default" || v == L"auto") {
    *out = pl::WebpPreset::kDefault;
  } else if (v == L"picture") {
    *out = pl::WebpPreset::kPicture;
  } else if (v == L"photo") {
    *out = pl::WebpPreset::kPhoto;
  } else if (v == L"drawing") {
    *out = pl::WebpPreset::kDrawing;
  } else if (v == L"icon") {
    *out = pl::WebpPreset::kIcon;
  } else if (v == L"text") {
    *out = pl::WebpPreset::kText;
  } else {
    return false;
  }
  return true;
}

const wchar_t* PresetName(pl::WebpPreset p) {
  switch (p) {
    case pl::WebpPreset::kPicture:
      return L"picture";
    case pl::WebpPreset::kPhoto:
      return L"photo";
    case pl::WebpPreset::kDrawing:
      return L"drawing";
    case pl::WebpPreset::kIcon:
      return L"icon";
    case pl::WebpPreset::kText:
      return L"text";
    case pl::WebpPreset::kDefault:
    default:
      return L"default";
  }
}

bool LoadIni(const std::wstring& path, Config* cfg,
             std::vector<std::wstring>* warnings) {
  bool ok = false;
  std::wstring text = ReadTextFile(path, &ok);
  if (!ok) return false;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t eol = text.find_first_of(L"\r\n", pos);
    std::wstring line =
        text.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
    if (eol == std::wstring::npos) {
      pos = text.size() + 1;
    } else {
      wchar_t eol_ch = text[eol];
      pos = eol + 1;
      if (eol_ch == L'\r' && pos < text.size() && text[pos] == L'\n') ++pos;
    }
    line = pl::Trim(line);
    if (line.empty() || line[0] == L'#' || line[0] == L';') continue;
    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos) {
      warnings->push_back(L"ignoring malformed config line: " + line);
      continue;
    }
    std::wstring key = pl::ToLower(pl::Trim(line.substr(0, eq)));
    std::wstring value = pl::Trim(line.substr(eq + 1));
    bool b = false;
    int iv = 0;
    if (key == L"quality") {
      if (ParseIntRange(value, 0, 100, &iv)) {
        cfg->enc.quality = iv;
      } else {
        warnings->push_back(L"invalid quality value (expected 0..100): " + value);
      }
    } else if (key == L"lossless") {
      if (pl::ParseBool(value, &b)) cfg->enc.lossless = b;
      else warnings->push_back(L"invalid boolean value for lossless: " + value);
    } else if (key == L"method") {
      if (ParseIntRange(value, 0, 6, &iv)) {
        cfg->enc.method = iv;
      } else {
        warnings->push_back(L"invalid method value (expected 0..6): " + value);
      }
    } else if (key == L"preset") {
      pl::WebpPreset p = pl::WebpPreset::kDefault;
      if (ParsePreset(value, &p)) {
        cfg->enc.preset = p;
      } else {
        warnings->push_back(
            L"invalid preset value (expected default, picture, photo, drawing, "
            L"icon or text): " + value);
      }
    } else if (key == L"sharp_yuv") {
      if (pl::ParseBool(value, &b)) cfg->enc.sharp_yuv = b;
      else warnings->push_back(L"invalid boolean value for sharp_yuv: " + value);
    } else if (key == L"exact") {
      if (pl::ParseBool(value, &b)) cfg->enc.exact = b;
      else warnings->push_back(L"invalid boolean value for exact: " + value);
    } else if (key == L"alpha_quality") {
      if (ParseIntRange(value, 0, 100, &iv)) {
        cfg->enc.alpha_quality = iv;
      } else {
        warnings->push_back(L"invalid alpha_quality value (expected 0..100): " +
                            value);
      }
    } else if (key == L"multithread") {
      if (pl::ParseBool(value, &b)) cfg->enc.multithread = b;
      else warnings->push_back(L"invalid boolean value for multithread: " + value);
    } else if (key == L"keep_exif") {
      if (pl::ParseBool(value, &b)) cfg->enc.keep_exif = b;
      else warnings->push_back(L"invalid boolean value for keep_exif: " + value);
    } else if (key == L"keep_icc") {
      if (pl::ParseBool(value, &b)) cfg->enc.keep_icc = b;
      else warnings->push_back(L"invalid boolean value for keep_icc: " + value);
    } else if (key == L"keep_xmp") {
      if (pl::ParseBool(value, &b)) cfg->enc.keep_xmp = b;
      else warnings->push_back(L"invalid boolean value for keep_xmp: " + value);
    } else if (key == L"overwrite") {
      if (pl::ParseBool(value, &b)) cfg->overwrite = b;
      else warnings->push_back(L"invalid boolean value for overwrite: " + value);
    } else if (key == L"delete_temp") {
      if (pl::ParseBool(value, &b)) cfg->delete_temp = b;
      else warnings->push_back(L"invalid boolean value for delete_temp: " + value);
    } else if (key == L"log") {
      if (pl::ParseBool(value, &b)) cfg->log = b;
      else warnings->push_back(L"invalid boolean value for log: " + value);
    } else if (key == L"gui_errors") {
      if (pl::ParseBool(value, &b)) cfg->gui_errors = b;
      else warnings->push_back(L"invalid boolean value for gui_errors: " + value);
    } else if (key == L"progress") {
      if (pl::ParseBool(value, &b)) cfg->progress = b;
      else warnings->push_back(L"invalid boolean value for progress: " + value);
    } else if (key == L"jobs") {
      if (ParseIntRange(value, 0, 256, &iv)) cfg->jobs = iv;
      else warnings->push_back(L"invalid jobs value: " + value);
    } else if (key == L"suffix") {
      if (IsValidNameSuffix(value)) {
        cfg->suffix = value;
      } else {
        warnings->push_back(
            L"invalid suffix value (path separators or invalid filename "
            L"characters are not allowed): " + value);
      }
    } else if (key == L"temp_suffixes" || key == L"intermediate_suffixes") {
      std::vector<std::wstring> parsed = SplitSuffixList(value);
      if (parsed.empty()) {
        warnings->push_back(
            L"temp_suffixes is empty; keeping the defaults (_openWith, _DxO)");
      } else {
        cfg->temp_suffixes = std::move(parsed);
        NormalizeSuffixes(&cfg->temp_suffixes);
      }
    } else if (key == L"outdir" || key == L"output_dir") {
      if (value.empty()) {
        cfg->outdir.clear();
      } else {
        fs::path p(ExpandEnv(value));
        if (p.is_relative()) p = fs::path(ExeDir()) / p;
        cfg->outdir = p.lexically_normal().wstring();
      }
    } else {
      warnings->push_back(L"unknown config key: " + key);
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// Processing
// ---------------------------------------------------------------------------

std::wstring ChooseOutputPath(const std::wstring& input, const Config& cfg) {
  return pl::ChooseOutputPath(input, cfg.outdir, cfg.suffix, L".webp",
                              L"_webp", cfg.temp_suffixes);
}

std::wstring DescribeQuality(const Config& cfg) {
  wchar_t buf[96];
  if (cfg.enc.lossless) {
    swprintf(buf, 96, L"lossless (quality %d = compression effort)",
             cfg.enc.quality);
  } else {
    swprintf(buf, 96, L"quality %d", cfg.enc.quality);
  }
  return buf;
}

bool ProcessFile(IWICImagingFactory* factory, const std::wstring& input,
                 const Config& cfg, Output* out,
                 pl::OutputReservations* reserved,
                 std::mutex* write_mutex, std::wstring* error) {
  auto t0 = std::chrono::steady_clock::now();
  if (!FileExists(input)) {
    *error = L"file not found";
    return false;
  }
  std::error_code ec;
  uint64_t input_size = fs::file_size(input, ec);
  if (ec) input_size = 0;

  fs::path in_path(input);
  NameInfo ni = AnalyzeName(in_path.stem().wstring(), cfg.temp_suffixes);
  const std::wstring base = ChooseOutputPath(input, cfg);
  std::wstring output = base;

  pl::DecodedImage img;
  std::wstring derr;
  std::vector<std::string> meta_warnings;
  pl::WicDecodeOptions decode_options;
  decode_options.mode = pl::WicDecodeMode::kBgr8Alpha;
  decode_options.max_dimension = pl::kMaxWebpDimension;
  decode_options.dimension_limit_name = L"WebP";
  if (!pl::DecodeImageWithWic(factory, input, decode_options, &img, &derr,
                              &meta_warnings)) {
    *error = L"cannot decode image: " + derr;
    return false;
  }
  if (!img.iptc.empty()) {
    meta_warnings.push_back(
        "IPTC metadata is not supported in WebP output; IPTC was skipped");
    img.iptc.clear();
  }
  if (img.source_16bit) {
    out->Info(L"note: " + in_path.filename().wstring() +
              L": high-bit-depth input was reduced to 8 bits per channel "
              L"(WebP stores at most 8 bits); output is not bit-exact");
  }
  if (img.was_gray) {
    out->Info(L"note: " + in_path.filename().wstring() +
              L": grayscale input is encoded as RGB (WebP has no grayscale "
              L"mode)");
  }
  pl::EncodeResult res;
  std::string eerr;
  if (!pl::EncodeWebp(img, cfg.enc, &res, &eerr, &meta_warnings)) {
    *error = L"libwebp encoding failed: " + pl::Utf8ToWide(eerr);
    return false;
  }
  for (const auto& w : meta_warnings) {
    out->Info(L"note: " + in_path.filename().wstring() + L": " +
              pl::Utf8ToWide(w));
  }
  const std::vector<uint8_t>& encoded = res.data;
  const uint32_t width = img.width;
  const uint32_t height = img.height;
  const std::wstring& format = img.format;
  const bool icc_out = res.icc_embedded;
  const bool exif_out = res.exif_embedded;
  const bool xmp_out = res.xmp_embedded;

  std::wstring werr;
  std::wstring busy_note;
  WriteResult wr = WriteResult::kError;
  bool written = false;
  if (cfg.overwrite) {
    bool use_base = false;
    {
      std::lock_guard<std::mutex> lock(*write_mutex);
      if (!reserved->Contains(base)) {
        output = base;
        reserved->Add(output);
        use_base = true;
      }
    }
    if (use_base) {
      wr = WriteFileAtomic(output, encoded, true, &werr);
      if (wr == WriteResult::kOk) {
        written = true;
      } else if (wr != WriteResult::kBusy) {
        *error = L"cannot write " + output + L": " + werr;
        return false;
      }
    }
  }
  if (!written) {
    const bool was_busy = (wr == WriteResult::kBusy);
    bool attempted = false;
    for (int n = 0; n < 10000; ++n) {
      {
        std::lock_guard<std::mutex> lock(*write_mutex);
        output = (n == 0) ? base : InsertCounter(base, n);
        if (reserved->Contains(output)) continue;
        reserved->Add(output);
      }
      attempted = true;
      wr = WriteFileAtomic(output, encoded, false, &werr);
      if (wr == WriteResult::kOk) {
        written = true;
        if (was_busy) {
          busy_note = L"note: " + fs::path(base).filename().wstring() +
                      L" could not be replaced (in use or read-only); saved as " +
                      fs::path(output).filename().wstring();
        }
        break;
      }
      if (wr != WriteResult::kExists) break;
    }
    if (!written) {
      if (!attempted || wr == WriteResult::kExists) {
        *error = L"cannot find a unique output file name for " + base;
      } else {
        *error = L"cannot write " + output + L": " + werr;
      }
      return false;
    }
  }
  if (!busy_note.empty()) out->Info(busy_note);
  bool temp_deleted = false;
  std::wstring cleanup_note;
  if (ni.is_temp && cfg.delete_temp && !PathsEquivalent(input, output)) {
    if (DeleteFileW(input.c_str())) {
      temp_deleted = true;
    } else {
      cleanup_note = L" (could not remove intermediate file: error " +
                     std::to_wstring(GetLastError()) + L")";
    }
  }
  auto t1 = std::chrono::steady_clock::now();
  double secs = std::chrono::duration<double>(t1 - t0).count();
  double num_pixels = (double)width * (double)height;
  double bpp = num_pixels > 0 ? (double)encoded.size() * 8.0 / num_pixels : 0.0;

  if (!cfg.quiet) {
    std::wstring msg = in_path.filename().wstring() + L" -> " +
                       fs::path(output).filename().wstring() + L" | " +
                       std::to_wstring(width) + L"x" +
                       std::to_wstring(height) + L" " + format + L" | ";
    msg += DescribeQuality(cfg);
    wchar_t ebuf[192];
    swprintf(ebuf, 192,
             L" | method %d | preset %ls | sharp_yuv %ls | exact %ls | "
             L"alpha_quality %d | alpha %ls",
             cfg.enc.method, PresetName(cfg.enc.preset),
             cfg.enc.sharp_yuv ? L"on" : L"off",
             cfg.enc.exact ? L"on" : L"off", cfg.enc.alpha_quality,
             res.has_alpha ? L"yes" : L"no");
    msg += ebuf;
    msg += L" | " + HumanSize(input_size) + L" -> " +
           HumanSize(encoded.size()) + L" (";
    wchar_t tail[128];
    swprintf(tail, 128, L"%.3f bpp) | ICC ", bpp);
    msg += tail;
    msg += icc_out ? L"yes" : L"no";
    msg += L" | EXIF ";
    msg += exif_out ? L"yes" : L"no";
    msg += L" | XMP ";
    msg += xmp_out ? L"yes" : L"no";
    swprintf(tail, 128, L" | %.2fs", secs);
    msg += tail;
    if (temp_deleted) msg += L" | temp removed";
    msg += cleanup_note;
    out->Info(msg);
  }
  return true;
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

struct CliOverrides {
  // Quality applies in both lossy (quality) and lossless (compression
  // effort) modes, so -q/--quality never changes the lossless flag.
  // --lossless / --lossy explicitly choose the mode.
  bool has_quality = false;
  int quality = 86;
  int lossless = -1;  // -1 = keep ini/default, 0 = lossy, 1 = lossless
  bool has_method = false;
  int method = 6;
  bool has_preset = false;
  pl::WebpPreset preset = pl::WebpPreset::kDefault;
  bool has_sharp_yuv = false;
  bool sharp_yuv = true;
  bool has_exact = false;
  bool exact = false;
  bool has_alpha_quality = false;
  int alpha_quality = 100;
  bool has_multithread = false;
  bool multithread = true;
  bool no_exif = false;
  bool no_icc = false;
  bool no_xmp = false;
  bool has_outdir = false;
  std::wstring outdir;
  bool has_suffix = false;
  std::wstring suffix;
  std::vector<std::wstring> extra_temp_suffixes;
  bool has_overwrite = false;
  bool overwrite = true;
  bool has_delete_temp = false;
  bool delete_temp = true;
  bool quiet = false;
  bool verbose = false;
  bool no_gui = false;
  bool no_progress = false;
  bool has_jobs = false;
  int jobs = 1;
};

int Run(int argc, wchar_t** argv) {
  std::vector<std::wstring> inputs;
  std::vector<std::wstring> arg_errors;
  std::vector<std::wstring> warnings;
  CliOverrides ov;
  bool help = false, version = false;
  bool end_of_options = false;
  std::wstring config_override;

  auto need_value = [&](int* i, const std::wstring& opt, std::wstring* value) -> bool {
    if (*i + 1 >= argc) {
      arg_errors.push_back(L"missing value for " + opt);
      return false;
    }
    *value = argv[++(*i)];
    return true;
  };

  for (int i = 1; i < argc; ++i) {
    std::wstring a = argv[i];
    if (end_of_options || a.empty() || a[0] != L'-' || a == L"-") {
      inputs.push_back(a);
      continue;
    }
    if (a == L"--") {
      end_of_options = true;
      continue;
    }
    if (a == L"-h" || a == L"--help") {
      help = true;
      continue;
    }
    if (a == L"--version") {
      version = true;
      continue;
    }
    std::wstring value;
    if (a == L"-q" || a == L"--quality") {
      if (need_value(&i, a, &value)) {
        int q = 0;
        if (ParseIntRange(value, 0, 100, &q)) {
          ov.has_quality = true;
          ov.quality = q;
        } else {
          arg_errors.push_back(L"invalid quality (expected 0..100): " + value);
        }
      }
    } else if (a == L"--lossless") {
      ov.lossless = 1;
    } else if (a == L"--lossy") {
      ov.lossless = 0;
    } else if (a == L"-m" || a == L"--method") {
      if (need_value(&i, a, &value)) {
        int m = 0;
        if (ParseIntRange(value, 0, 6, &m)) {
          ov.has_method = true;
          ov.method = m;
        } else {
          arg_errors.push_back(L"invalid method (expected 0..6): " + value);
        }
      }
    } else if (a == L"--preset") {
      if (need_value(&i, a, &value)) {
        pl::WebpPreset p = pl::WebpPreset::kDefault;
        if (ParsePreset(value, &p)) {
          ov.has_preset = true;
          ov.preset = p;
        } else {
          arg_errors.push_back(
              L"invalid preset (expected default, picture, photo, drawing, "
              L"icon or text): " + value);
        }
      }
    } else if (a == L"--sharp-yuv") {
      ov.has_sharp_yuv = true;
      ov.sharp_yuv = true;
    } else if (a == L"--no-sharp-yuv") {
      ov.has_sharp_yuv = true;
      ov.sharp_yuv = false;
    } else if (a == L"--exact") {
      ov.has_exact = true;
      ov.exact = true;
    } else if (a == L"--no-exact") {
      ov.has_exact = true;
      ov.exact = false;
    } else if (a == L"--alpha-quality") {
      if (need_value(&i, a, &value)) {
        int q = 0;
        if (ParseIntRange(value, 0, 100, &q)) {
          ov.has_alpha_quality = true;
          ov.alpha_quality = q;
        } else {
          arg_errors.push_back(
              L"invalid alpha quality (expected 0..100): " + value);
        }
      }
    } else if (a == L"--single-thread") {
      ov.has_multithread = true;
      ov.multithread = false;
    } else if (a == L"--multithread") {
      ov.has_multithread = true;
      ov.multithread = true;
    } else if (a == L"--no-exif") {
      ov.no_exif = true;
    } else if (a == L"--no-icc") {
      ov.no_icc = true;
    } else if (a == L"--no-xmp") {
      ov.no_xmp = true;
    } else if (a == L"-o" || a == L"--out") {
      if (need_value(&i, a, &value)) {
        std::wstring expanded = ExpandEnv(value);
        if (expanded.empty()) {
          arg_errors.push_back(L"empty output directory");
        } else {
          std::error_code ec;
          fs::path abs = fs::absolute(fs::path(expanded), ec);
          ov.has_outdir = true;
          ov.outdir = (ec ? fs::path(expanded) : abs).lexically_normal().wstring();
        }
      }
    } else if (a == L"--suffix") {
      if (need_value(&i, a, &value)) {
        if (!IsValidNameSuffix(value)) {
          arg_errors.push_back(
              L"invalid suffix (path separators or invalid filename "
              L"characters are not allowed): " + value);
        } else {
          ov.has_suffix = true;
          ov.suffix = value;
        }
      }
    } else if (a == L"--temp-suffix") {
      if (need_value(&i, a, &value)) {
        if (value.empty()) {
          arg_errors.push_back(L"empty value for --temp-suffix");
        } else {
          ov.extra_temp_suffixes.push_back(value);
        }
      }
    } else if (a == L"--overwrite") {
      ov.has_overwrite = true;
      ov.overwrite = true;
    } else if (a == L"--no-overwrite") {
      ov.has_overwrite = true;
      ov.overwrite = false;
    } else if (a == L"--delete-temp") {
      ov.has_delete_temp = true;
      ov.delete_temp = true;
    } else if (a == L"--keep-temp") {
      ov.has_delete_temp = true;
      ov.delete_temp = false;
    } else if (a == L"--config") {
      if (need_value(&i, a, &value)) config_override = value;
    } else if (a == L"--quiet") {
      ov.quiet = true;
    } else if (a == L"--verbose") {
      ov.verbose = true;
    } else if (a == L"--no-gui") {
      ov.no_gui = true;
    } else if (a == L"--no-progress") {
      ov.no_progress = true;
    } else if (a == L"--jobs") {
      if (need_value(&i, a, &value)) {
        int n = 0;
        if (ParseIntRange(value, 0, 256, &n)) {
          ov.has_jobs = true;
          ov.jobs = n;
        } else {
          arg_errors.push_back(L"invalid jobs value: " + value);
        }
      }
    } else {
      arg_errors.push_back(L"unknown option: " + a);
    }
  }

  Config cfg;
  std::wstring ini_path = config_override.empty()
                              ? (fs::path(ExeDir()) / L"plwebp.ini").wstring()
                              : config_override;
  bool ini_loaded = LoadIni(ini_path, &cfg, &warnings);
  if (!ini_loaded && !config_override.empty()) {
    arg_errors.push_back(L"cannot read config file: " + ini_path);
  }

  // Apply CLI overrides on top of the ini / defaults.
  if (ov.lossless >= 0) cfg.enc.lossless = (ov.lossless != 0);
  if (ov.has_quality) cfg.enc.quality = ov.quality;
  if (ov.has_method) cfg.enc.method = ov.method;
  if (ov.has_preset) cfg.enc.preset = ov.preset;
  if (ov.has_sharp_yuv) cfg.enc.sharp_yuv = ov.sharp_yuv;
  if (ov.has_exact) cfg.enc.exact = ov.exact;
  if (ov.has_alpha_quality) cfg.enc.alpha_quality = ov.alpha_quality;
  if (ov.has_multithread) cfg.enc.multithread = ov.multithread;
  if (ov.no_exif) cfg.enc.keep_exif = false;
  if (ov.no_icc) cfg.enc.keep_icc = false;
  if (ov.no_xmp) cfg.enc.keep_xmp = false;
  if (ov.has_outdir) cfg.outdir = ov.outdir;
  if (ov.has_suffix) cfg.suffix = ov.suffix;
  for (const auto& s : ov.extra_temp_suffixes) {
    AddSuffixUnique(&cfg.temp_suffixes, s);
  }
  NormalizeSuffixes(&cfg.temp_suffixes);
  if (ov.has_overwrite) cfg.overwrite = ov.overwrite;
  if (ov.has_delete_temp) cfg.delete_temp = ov.delete_temp;
  if (ov.quiet) cfg.quiet = true;
  if (ov.verbose) cfg.verbose = true;
  if (ov.no_gui) cfg.gui_errors = false;
  if (ov.no_progress) cfg.progress = false;
  if (ov.has_jobs) cfg.jobs = ov.jobs;

  Output out;
  out.Init(kToolName, cfg.log);

  if (help) {
    PrintHelp(&out);
    out.Close();
    return 0;
  }
  if (version) {
    PrintVersion(&out);
    out.Close();
    return 0;
  }
  for (const auto& w : warnings) out.Info(L"config: " + w);

  if (!arg_errors.empty()) {
    for (const auto& e : arg_errors) out.Error(e);
    out.Raw(L"Use 'plwebp.exe --help' for usage.\r\n");
    if (!out.has_console() && cfg.gui_errors) {
      std::wstring msg = arg_errors.front() +
                         L"\n\nUse 'plwebp.exe --help' for usage.";
      MessageBoxW(nullptr, msg.c_str(), kToolName,
                  MB_ICONERROR | MB_OK | MB_SETFOREGROUND);
    }
    out.Close();
    return 2;
  }
  if (inputs.empty()) {
    out.Raw(L"plwebp: no input files.\r\n");
    PrintHelp(&out);
    if (!out.has_console() && cfg.gui_errors) {
      MessageBoxW(nullptr,
                  L"No input files were given.\n\nAdd this executable in DxO PhotoLab via "
                  L"Image > Export to > Application, or run it from a terminal with "
                  L"image files as arguments.",
                  kToolName, MB_ICONINFORMATION | MB_OK | MB_SETFOREGROUND);
    }
    out.Close();
    return 2;
  }

  HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(hr)) {
    out.Error(L"COM initialization failed");
    if (!out.has_console() && cfg.gui_errors) {
      pl::ShowMessageBox(kToolName, L"COM initialization failed.", true);
    }
    out.Close();
    return 1;
  }
  ComPtr<IWICImagingFactory> factory;
  hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                        IID_PPV_ARGS(&factory));
  if (FAILED(hr)) {
    out.Error(L"Windows Imaging Component (WIC) is not available");
    if (!out.has_console() && cfg.gui_errors) {
      pl::ShowMessageBox(
          kToolName, L"Windows Imaging Component (WIC) is not available.",
          true);
    }
    CoUninitialize();
    out.Close();
    return 1;
  }

  const size_t effective_jobs = ResolveJobCount(
      cfg.jobs, inputs.size(), cfg.enc.multithread ? 2 : 1);
  if (!cfg.quiet) {
    std::wstring header = std::wstring(L"plwebp ") + kVersionW + L" | libwebp " +
                          pl::Utf8ToWide(pl::LibwebpVersionString()) +
                          L" (libwebpmux " +
                          pl::Utf8ToWide(pl::LibwebpMuxVersionString()) +
                          L") | " + DescribeQuality(cfg);
    wchar_t pbuf[256];
    swprintf(pbuf, 256,
             L" | method %d | preset %ls | sharp_yuv %ls | exact %ls | "
             L"alpha_quality %d | multithread %ls",
             cfg.enc.method, PresetName(cfg.enc.preset),
             cfg.enc.sharp_yuv ? L"on" : L"off",
             cfg.enc.exact ? L"on" : L"off", cfg.enc.alpha_quality,
             cfg.enc.multithread ? L"yes" : L"no");
    header += pbuf;
    if (effective_jobs > 1) {
      swprintf(pbuf, 48, L" | jobs %zu", effective_jobs);
      header += pbuf;
    }
    header += L" | exif ";
    header += cfg.enc.keep_exif ? L"on" : L"off";
    header += L" | icc ";
    header += cfg.enc.keep_icc ? L"on" : L"off";
    header += L" | xmp ";
    header += cfg.enc.keep_xmp ? L"on" : L"off";
    if (!cfg.outdir.empty()) header += L" | outdir " + cfg.outdir;
    if (cfg.verbose) {
      header += L" | temp suffixes ";
      for (size_t i = 0; i < cfg.temp_suffixes.size(); ++i) {
        if (i) header += L", ";
        header += cfg.temp_suffixes[i];
      }
    }
    out.Info(header);
  }

  // Progress display:
  //  - console available: one-line bar for 2 or more inputs (see Output)
  //  - no console and stdout/stderr not redirected to pipes/files (e.g.
  //    launched from PhotoLab): small topmost window, also for a single
  //    input (animated bar). Redirected runs (pipes, files, CI) never
  //    create the window.
  const bool show_console_progress =
      cfg.progress && !cfg.quiet && out.has_console() && inputs.size() >= 2;
  const bool show_window_progress = cfg.progress && !cfg.quiet &&
                                    !out.is_console_attached() &&
                                    !out.has_redirected_stdio();
  pl::ProgressWindow progress_window;
  if (show_window_progress) {
    progress_window.Start(std::wstring(kToolName) + L" " + kVersionW,
                          inputs.size());
  }
  if (show_console_progress) out.BeginProgress((int)inputs.size());
  pl::OutputReservations reserved(inputs);
  std::vector<std::wstring> failures;
  int ok_count = 0;
  std::mutex write_mutex;
  if (effective_jobs <= 1) {
    for (size_t idx = 0; idx < inputs.size(); ++idx) {
      if (show_console_progress) out.UpdateProgress((int)idx);
      const auto& input = inputs[idx];
      std::wstring err;
      bool ok = false;
      try {
        ok = ProcessFile(factory.Get(), input, cfg, &out, &reserved,
                         &write_mutex, &err);
      } catch (const std::exception& e) {
        err = L"unexpected error: " + pl::Utf8ToWide(e.what());
      } catch (...) {
        err = L"unexpected error";
      }
      if (ok) {
        ++ok_count;
      } else {
        std::wstring msg = input + L": " + err;
        failures.push_back(msg);
        out.Error(msg);
      }
      if (show_window_progress) progress_window.Update(idx + 1);
    }
  } else {
    std::atomic<size_t> next{0};
    std::atomic<int> ok_atomic{0};
    std::mutex failures_mutex;
    std::mutex progress_mutex;
    size_t progress_done = 0;
    auto report_done = [&]() {
      std::lock_guard<std::mutex> lock(progress_mutex);
      ++progress_done;
      if (show_console_progress) out.UpdateProgress((int)progress_done);
      if (show_window_progress) progress_window.Update(progress_done);
    };
    auto worker_fn = [&]() {
      const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      const bool co_ready = SUCCEEDED(co_hr);
      ComPtr<IWICImagingFactory> worker_factory;
      std::wstring setup_error;
      if (!co_ready) {
        setup_error = L"COM initialization failed";
      } else if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                         CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(&worker_factory)))) {
        setup_error = L"Windows Imaging Component (WIC) is not available";
      }
      for (;;) {
        const size_t idx = next.fetch_add(1);
        if (idx >= inputs.size()) break;
        const auto& input = inputs[idx];
        std::wstring err = setup_error;
        bool ok = false;
        if (setup_error.empty()) {
          try {
            ok = ProcessFile(worker_factory.Get(), input, cfg, &out,
                             &reserved, &write_mutex, &err);
          } catch (const std::exception& e) {
            err = L"unexpected error: " + pl::Utf8ToWide(e.what());
          } catch (...) {
            err = L"unexpected error";
          }
        }
        if (ok) {
          ok_atomic.fetch_add(1);
        } else {
          std::wstring msg = input + L": " + err;
          {
            std::lock_guard<std::mutex> lock(failures_mutex);
            failures.push_back(msg);
          }
          out.Error(msg);
        }
        report_done();
      }
      if (co_ready) CoUninitialize();
    };
    std::vector<std::thread> workers;
    try {
      workers.reserve(effective_jobs);
      for (size_t i = 0; i < effective_jobs; ++i) {
        workers.emplace_back(worker_fn);
      }
    } catch (...) {
      // Keep going with whatever workers started; if none did, use this
      // thread so every input is still processed.
    }
    if (workers.empty()) worker_fn();
    for (auto& worker : workers) worker.join();
    ok_count = ok_atomic.load();
  }
  if (show_console_progress) out.EndProgress();
  if (show_window_progress) progress_window.Close();

  factory.Reset();
  CoUninitialize();

  if (!failures.empty()) {
    if (!out.has_console() && cfg.gui_errors) {
      std::wstring msg = L"plwebp could not process " +
                         std::to_wstring(failures.size()) + L" file(s):\n\n";
      size_t shown = std::min<size_t>(failures.size(), 5);
      for (size_t i = 0; i < shown; ++i) msg += failures[i] + L"\n";
      if (failures.size() > shown) msg += L"...\n";
      MessageBoxW(nullptr, msg.c_str(), kToolName,
                  MB_ICONERROR | MB_OK | MB_SETFOREGROUND);
    }
    out.Close();
    return 1;
  }
  if (cfg.verbose && !cfg.quiet) {
    out.Info(L"done: " + std::to_wstring(ok_count) + L" file(s) encoded");
  }
  out.Close();
  return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  int rc = 1;
  if (argv) {
    try {
      rc = Run(argc, argv);
    } catch (...) {
      rc = 1;
    }
    LocalFree(argv);
  }
  return rc;
}
