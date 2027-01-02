// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
#include "pl/wic.h"

#include <propvarutil.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstring>
#include <new>
#include <utility>
#include <vector>

#include "pl/exif.h"
#include "pl/file_io.h"
#include "pl/image.h"
#include "pl/iptc.h"

using Microsoft::WRL::ComPtr;

namespace pl {
namespace {

enum class Container { kUnknown, kJpeg, kPng, kTiff, kBmp, kGif, kWebp };

Container DetectContainer(const std::wstring& path) {
  std::vector<uint8_t> head;
  if (!ReadFilePrefix(path, 16, &head)) return Container::kUnknown;
  const uint8_t* b = head.data();
  const size_t got = head.size();
  if (got >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF)
    return Container::kJpeg;
  static const uint8_t kPng[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (got >= 8 && std::memcmp(b, kPng, 8) == 0) return Container::kPng;
  if (got >= 4 && ((b[0] == 'I' && b[1] == 'I' && b[2] == 42 && b[3] == 0) ||
                   (b[0] == 'M' && b[1] == 'M' && b[2] == 0 && b[3] == 42)))
    return Container::kTiff;
  if (got >= 2 && b[0] == 'B' && b[1] == 'M') return Container::kBmp;
  if (got >= 6 &&
      (std::memcmp(b, "GIF87a", 6) == 0 || std::memcmp(b, "GIF89a", 6) == 0))
    return Container::kGif;
  if (got >= 12 && std::memcmp(b, "RIFF", 4) == 0 &&
      std::memcmp(b + 8, "WEBP", 4) == 0)
    return Container::kWebp;
  return Container::kUnknown;
}

const wchar_t* ContainerName(Container c) {
  switch (c) {
    case Container::kJpeg:
      return L"JPEG";
    case Container::kPng:
      return L"PNG";
    case Container::kTiff:
      return L"TIFF";
    case Container::kBmp:
      return L"BMP";
    case Container::kGif:
      return L"GIF";
    case Container::kWebp:
      return L"WebP";
    default:
      return L"image";
  }
}

bool IsIndexedFormat(const WICPixelFormatGUID& g) {
  return g == GUID_WICPixelFormat1bppIndexed ||
         g == GUID_WICPixelFormat2bppIndexed ||
         g == GUID_WICPixelFormat4bppIndexed ||
         g == GUID_WICPixelFormat8bppIndexed;
}

// Fallback for when IWICPixelFormatInfo2 is not available for a native
// format: treat known alpha-capable formats as potentially transparent
// instead of silently dropping their alpha channel.
bool IsAlphaFormat(const WICPixelFormatGUID& g) {
  return g == GUID_WICPixelFormat8bppAlpha ||
         g == GUID_WICPixelFormat16bppBGRA5551 ||
         g == GUID_WICPixelFormat32bppBGRA ||
         g == GUID_WICPixelFormat32bppPBGRA ||
         g == GUID_WICPixelFormat32bppRGBA ||
         g == GUID_WICPixelFormat32bppPRGBA ||
         g == GUID_WICPixelFormat32bppRGBA1010102 ||
         g == GUID_WICPixelFormat32bppRGBA1010102XR ||
         g == GUID_WICPixelFormat32bppR10G10B10A2 ||
         g == GUID_WICPixelFormat32bppR10G10B10A2HDR10 ||
         g == GUID_WICPixelFormat64bppRGBA ||
         g == GUID_WICPixelFormat64bppBGRA ||
         g == GUID_WICPixelFormat64bppPRGBA ||
         g == GUID_WICPixelFormat64bppPBGRA ||
         g == GUID_WICPixelFormat64bppRGBAFixedPoint ||
         g == GUID_WICPixelFormat64bppBGRAFixedPoint ||
         g == GUID_WICPixelFormat64bppRGBAHalf ||
         g == GUID_WICPixelFormat64bppPRGBAHalf ||
         g == GUID_WICPixelFormat128bppRGBAFloat ||
         g == GUID_WICPixelFormat128bppPRGBAFloat ||
         g == GUID_WICPixelFormat128bppRGBAFixedPoint ||
         g == GUID_WICPixelFormat40bppCMYKAlpha ||
         g == GUID_WICPixelFormat80bppCMYKAlpha;
}

struct NativeFormatInfo {
  bool deep = false;
  bool gray = false;
  bool indexed = false;
  bool supports_transparency = false;
};

// Queries the native pixel format for bit depth, grayscale and alpha
// capabilities. Indexed formats report SupportsTransparency() == FALSE even
// when the palette has transparent entries, so they are treated as
// potentially transparent and inspected after conversion.
NativeFormatInfo QueryNativeFormat(IWICImagingFactory* factory,
                                   const WICPixelFormatGUID& g) {
  NativeFormatInfo info;
  info.gray = pl::IsWicGrayPixelFormat(g);
  info.deep = pl::IsWicDeepPixelFormat(g);
  info.indexed = IsIndexedFormat(g);
  info.supports_transparency = IsAlphaFormat(g);
  ComPtr<IWICComponentInfo> component;
  if (SUCCEEDED(factory->CreateComponentInfo(g, &component)) && component) {
    ComPtr<IWICPixelFormatInfo2> pf;
    if (SUCCEEDED(component.As(&pf)) && pf) {
      WICPixelFormatNumericRepresentation numeric =
          WICPixelFormatNumericRepresentationUnspecified;
      if (SUCCEEDED(pf->GetNumericRepresentation(&numeric)) &&
          numeric == WICPixelFormatNumericRepresentationIndexed) {
        info.indexed = true;
      }
      BOOL transparent = FALSE;
      if (SUCCEEDED(pf->SupportsTransparency(&transparent))) {
        // A successful query is authoritative (it also reports FALSE for
        // opaque formats that are not in the fallback list).
        info.supports_transparency = (transparent != FALSE);
      }
    }
  }
  return info;
}

std::wstring FormatHr(const wchar_t* what, HRESULT hr) {
  wchar_t buf[128];
  swprintf(buf, 128, L"%ls failed (HRESULT 0x%08lX)", what,
           (unsigned long)hr);
  return buf;
}

bool ExtractIcc(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame,
                std::vector<uint8_t>* icc) {
  UINT count = 0;
  if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || count == 0 ||
      count > 64)
    return false;
  std::vector<ComPtr<IWICColorContext>> ctx(count);
  std::vector<IWICColorContext*> raw(count, nullptr);
  for (UINT i = 0; i < count; ++i) {
    if (FAILED(factory->CreateColorContext(&ctx[i]))) return false;
    raw[i] = ctx[i].Get();
  }
  UINT got = 0;
  if (FAILED(frame->GetColorContexts(count, raw.data(), &got)) || got > count)
    return false;
  for (UINT i = 0; i < got; ++i) {
    WICColorContextType type = WICColorContextUninitialized;
    if (FAILED(ctx[i]->GetType(&type)) || type != WICColorContextProfile)
      continue;
    UINT cb = 0;
    if (FAILED(ctx[i]->GetProfileBytes(0, nullptr, &cb)) || cb < 128 ||
        cb > kMaxIccBytes)
      continue;
    std::vector<uint8_t> bytes(cb);
    UINT written = 0;
    if (SUCCEEDED(ctx[i]->GetProfileBytes(cb, bytes.data(), &written)) &&
        written >= 128 && written <= cb) {
      bytes.resize(written);
      // Basic ICC header sanity check: profile signature at offset 36.
      if (memcmp(bytes.data() + 36, "acsp", 4) != 0) continue;
      *icc = std::move(bytes);
      return true;
    }
  }
  return false;
}

bool PropToBlob(const PROPVARIANT& v, std::vector<uint8_t>* out) {
  if (v.vt == VT_BLOB) {
    if (!v.blob.pBlobData || v.blob.cbSize == 0 ||
        v.blob.cbSize > kMaxIccBytes)
      return false;
    out->assign(v.blob.pBlobData, v.blob.pBlobData + v.blob.cbSize);
    return true;
  }
  if (v.vt == (VT_VECTOR | VT_UI1)) {
    if (!v.caub.pElems || v.caub.cElems == 0 || v.caub.cElems > kMaxIccBytes)
      return false;
    out->assign(v.caub.pElems, v.caub.pElems + v.caub.cElems);
    return true;
  }
  return false;
}

bool ReadBlobMetadata(IWICMetadataQueryReader* reader, LPCWSTR name,
                      std::vector<uint8_t>* out) {
  if (!reader) return false;
  PROPVARIANT v;
  PropVariantInit(&v);
  bool ok = false;
  if (SUCCEEDED(reader->GetMetadataByName(name, &v))) ok = PropToBlob(v, out);
  PropVariantClear(&v);
  return ok;
}

}  // namespace

bool DecodeImageWithWic(IWICImagingFactory* factory, const std::wstring& path,
                        const WicDecodeOptions& options, DecodedImage* out,
                        std::wstring* err, std::vector<std::string>* warnings) {
  *out = DecodedImage();
  const Container container = DetectContainer(path);
  if (container == Container::kWebp) {
    *err = L"WebP input is not supported (supported: TIFF, PNG, JPEG, BMP, "
           L"GIF)";
    return false;
  }
  if (container == Container::kUnknown) {
    *err = L"unsupported or unrecognized file format (supported: TIFF, PNG, "
           L"JPEG, BMP, GIF)";
    return false;
  }

  ComPtr<IWICBitmapDecoder> decoder;
  // OnDemand lets us decode the pixels even when a file carries malformed
  // metadata (EXIF/ICC); metadata is then read best-effort below.
  HRESULT hr = factory->CreateDecoderFromFilename(
      path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
      &decoder);
  if (FAILED(hr)) {
    *err = FormatHr(L"WIC decoder creation", hr);
    return false;
  }
  ComPtr<IWICBitmapFrameDecode> frame;
  hr = decoder->GetFrame(0, &frame);
  if (FAILED(hr)) {
    *err = FormatHr(L"WIC GetFrame", hr);
    return false;
  }
  UINT w = 0, h = 0;
  hr = frame->GetSize(&w, &h);
  if (FAILED(hr) || w == 0 || h == 0) {
    *err = L"image has invalid dimensions";
    return false;
  }
  // Reject oversized images before any pixel conversion or allocation.
  if (w > options.max_dimension || h > options.max_dimension) {
    wchar_t buf[192];
    if (options.dimension_limit_name &&
        options.dimension_limit_name[0] != L'\0') {
      swprintf(buf, 192,
               L"image dimensions (%ux%u) exceed the %ls limit of %u pixels "
               L"per side",
               w, h, options.dimension_limit_name,
               (unsigned)options.max_dimension);
    } else {
      swprintf(buf, 192,
               L"image dimensions (%ux%u) exceed the limit of %u pixels per "
               L"side",
               w, h, (unsigned)options.max_dimension);
    }
    *err = buf;
    return false;
  }
  WICPixelFormatGUID native = {};
  hr = frame->GetPixelFormat(&native);
  if (FAILED(hr)) {
    *err = FormatHr(L"WIC GetPixelFormat", hr);
    return false;
  }

  const bool bgr_alpha_mode = options.mode == WicDecodeMode::kBgr8Alpha;
  const bool gray_hint =
      (container == Container::kPng || container == Container::kTiff) &&
      pl::ProbeWicGrayscaleHint(path) == pl::WicGrayscaleHint::kGray;

  NativeFormatInfo finfo;
  if (bgr_alpha_mode) {
    // The alpha path needs the pixel format capabilities; the RGB mode keeps
    // the lighter classification-only path.
    finfo = QueryNativeFormat(factory, native);
  } else {
    finfo.gray = pl::IsWicGrayPixelFormat(native);
    finfo.deep = pl::IsWicDeepPixelFormat(native);
  }
  if (gray_hint) finfo.gray = true;
  const bool source_gray = finfo.gray;
  const bool source_deep = finfo.deep;

  bool alpha_path = false;
  WICPixelFormatGUID target;
  int channels = 3;
  uint32_t bytes_per_sample = 1;
  bool deep = false;
  bool gray = false;
  uint32_t bytes_per_pixel = 0;
  if (bgr_alpha_mode) {
    // Indexed formats may carry transparency through the palette even though
    // SupportsTransparency() reports FALSE, so decode them to BGRA and inspect
    // the alpha values.
    alpha_path = finfo.supports_transparency || finfo.indexed;
    target = alpha_path ? GUID_WICPixelFormat32bppBGRA
                        : GUID_WICPixelFormat24bppBGR;
    bytes_per_pixel = alpha_path ? 4u : 3u;
  } else {
    deep = source_deep;
    gray = source_gray;
    if (gray) {
      target =
          deep ? GUID_WICPixelFormat16bppGray : GUID_WICPixelFormat8bppGray;
    } else {
      target = deep ? GUID_WICPixelFormat48bppRGB : GUID_WICPixelFormat24bppRGB;
    }
    channels = gray ? 1 : 3;
    bytes_per_sample = deep ? 2 : 1;
    bytes_per_pixel = (uint32_t)channels * bytes_per_sample;
  }

  const bool direct_copy = IsEqualGUID(native, target) != 0;
  ComPtr<IWICFormatConverter> converter;
  if (!direct_copy) {
    hr = factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) {
      *err = FormatHr(L"WIC format converter", hr);
      return false;
    }
    hr = converter->Initialize(frame.Get(), target, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
      *err = FormatHr(L"pixel format conversion", hr);
      return false;
    }
  }

  const uint64_t stride64 = (uint64_t)w * bytes_per_pixel;
  const uint64_t total64 = stride64 * h;
  // Keep the buffer well inside the 32-bit CopyPixels size parameter and
  // avoid trying to allocate multi-gigabyte pixel buffers.
  constexpr uint64_t kMaxDecodedBytes = 2ull << 30;
  if (total64 == 0 || total64 > kMaxDecodedBytes ||
      total64 > (uint64_t)0xFFFFFFFFull || stride64 > (uint64_t)0xFFFFFFFFull) {
    *err = L"image is too large to decode";
    return false;
  }
  const UINT stride = (UINT)stride64;
  try {
    out->pixels.resize((size_t)total64);
  } catch (const std::bad_alloc&) {
    *err = L"not enough memory to decode the image";
    return false;
  }
  hr = direct_copy
           ? frame->CopyPixels(nullptr, stride, (UINT)total64,
                               out->pixels.data())
           : converter->CopyPixels(nullptr, stride, (UINT)total64,
                                   out->pixels.data());
  if (FAILED(hr)) {
    out->pixels.clear();
    *err = FormatHr(L"pixel decoding", hr);
    return false;
  }

  bool has_alpha = false;
  if (bgr_alpha_mode) {
    if (alpha_path) {
      const size_t count = (size_t)w * (size_t)h;
      for (size_t i = 0; i < count; ++i) {
        if (out->pixels[i * 4 + 3] != 255) {
          has_alpha = true;
          break;
        }
      }
      if (!has_alpha) {
        // Drop a fully opaque alpha channel (in place; the destination never
        // overtakes the source).
        for (size_t i = 0; i < count; ++i) {
          const size_t src = i * 4;
          const size_t dst = i * 3;
          out->pixels[dst] = out->pixels[src];
          out->pixels[dst + 1] = out->pixels[src + 1];
          out->pixels[dst + 2] = out->pixels[src + 2];
        }
        out->pixels.resize(count * 3);
        channels = 3;
      } else {
        channels = 4;
      }
    } else {
      channels = 3;
    }
    deep = false;
  }

  out->width = w;
  out->height = h;
  out->is_16bit = deep;
  out->channels = channels;
  out->has_alpha = has_alpha;
  out->source_16bit = source_deep;
  out->was_gray = source_gray;

  wchar_t fmt[64];
  swprintf(fmt, 64, L"%ls %ls-bit %ls", ContainerName(container),
           source_deep ? L"16" : L"8", source_gray ? L"gray" : L"RGB");
  out->format = fmt;

  // ICC profile.
  ExtractIcc(factory, frame.Get(), &out->icc);
  if (out->icc.empty()) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader) {
      if (container == Container::kPng) {
        ReadBlobMetadata(reader.Get(), L"/iCCP/ProfileData", &out->icc);
      } else if (container == Container::kTiff) {
        ReadBlobMetadata(reader.Get(), L"/ifd/{ushort=34675}", &out->icc);
      }
    }
  }

  // EXIF (stored as a complete APP1 payload starting with "Exif\0\0") and XMP
  // (raw XMP packet bytes). BMP and GIF carry no EXIF/XMP metadata.
  if (container == Container::kJpeg) {
    if (options.collect_extended_xmp) {
      ExtractMetadataFromJpegFile(path, &out->exif, &out->xmp, warnings,
                                  &out->xmp_extended);
    } else {
      ExtractMetadataFromJpegFile(path, &out->exif, &out->xmp, warnings);
    }
    ExtractIptcFromJpegFile(path, &out->iptc, warnings);
  } else if (container == Container::kPng) {
    ExtractMetadataFromPngFile(path, &out->exif, &out->xmp, warnings);
    ExtractIptcFromPngFile(path, &out->iptc, warnings);
  } else if (container == Container::kTiff) {
    ComPtr<IWICMetadataQueryReader> reader;
    bool reader_ok = false;
    if (SUCCEEDED(frame->GetMetadataQueryReader(&reader)) && reader) {
      reader_ok = true;
    }
    const TiffExifStatus exif_st = ExtractExifFromTiffFile(
        path, options.max_exif_bytes, &out->exif, warnings);
    if ((exif_st == TiffExifStatus::kUnsupported ||
         exif_st == TiffExifStatus::kMalformed) &&
        reader_ok) {
      if (BuildExifFromWic(reader.Get(), &out->exif) && warnings) {
        warnings->push_back(
            "TIFF EXIF was rebuilt from WIC metadata; some tags may be "
            "missing");
      }
    }
    XmpStatus st = XmpStatus::kNone;
    if (reader_ok) {
      st = ExtractXmpFromTiffWic(reader.Get(), &out->xmp);
    }
    if (st == XmpStatus::kNone) {
      // WIC did not expose the XMP tag (or metadata could not be read at
      // all): fall back to reading tag 700 directly from classic TIFF.
      st = ExtractXmpFromTiffFile(path, &out->xmp);
    }
    if (st == XmpStatus::kTooLarge && warnings) {
      warnings->push_back("XMP data is too large; XMP was skipped");
    }
    ExtractIptcFromTiffFile(path, &out->iptc, warnings);
  }
  return true;
}

}  // namespace pl
