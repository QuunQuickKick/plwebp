// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 QQK
#include "encode.h"

#include <webp/encode.h>
#include <webp/mux.h>

#include <cstdio>
#include <cstring>

namespace pl {
namespace {

const char* EncodingErrorName(int code) {
  switch (code) {
    case VP8_ENC_OK:
      return "OK";
    case VP8_ENC_ERROR_OUT_OF_MEMORY:
      return "out of memory";
    case VP8_ENC_ERROR_BITSTREAM_OUT_OF_MEMORY:
      return "out of memory while flushing bits";
    case VP8_ENC_ERROR_NULL_PARAMETER:
      return "null parameter";
    case VP8_ENC_ERROR_INVALID_CONFIGURATION:
      return "invalid configuration";
    case VP8_ENC_ERROR_BAD_DIMENSION:
      return "bad dimensions";
    case VP8_ENC_ERROR_PARTITION0_OVERFLOW:
      return "partition 0 overflow";
    case VP8_ENC_ERROR_PARTITION_OVERFLOW:
      return "partition overflow";
    case VP8_ENC_ERROR_BAD_WRITE:
      return "bad write";
    case VP8_ENC_ERROR_FILE_TOO_BIG:
      return "file too big";
    case VP8_ENC_ERROR_USER_ABORT:
      return "user abort";
    default:
      return "unknown error";
  }
}

const char* MuxErrorName(WebPMuxError e) {
  switch (e) {
    case WEBP_MUX_OK:
      return "WEBP_MUX_OK";
    case WEBP_MUX_NOT_FOUND:
      return "WEBP_MUX_NOT_FOUND";
    case WEBP_MUX_INVALID_ARGUMENT:
      return "WEBP_MUX_INVALID_ARGUMENT";
    case WEBP_MUX_BAD_DATA:
      return "WEBP_MUX_BAD_DATA";
    case WEBP_MUX_MEMORY_ERROR:
      return "WEBP_MUX_MEMORY_ERROR";
    case WEBP_MUX_NOT_ENOUGH_DATA:
      return "WEBP_MUX_NOT_ENOUGH_DATA";
    default:
      return "WEBP_MUX_ERROR";
  }
}

WebPPreset ToWebPPreset(WebpPreset p) {
  switch (p) {
    case WebpPreset::kPicture:
      return WEBP_PRESET_PICTURE;
    case WebpPreset::kPhoto:
      return WEBP_PRESET_PHOTO;
    case WebpPreset::kDrawing:
      return WEBP_PRESET_DRAWING;
    case WebpPreset::kIcon:
      return WEBP_PRESET_ICON;
    case WebpPreset::kText:
      return WEBP_PRESET_TEXT;
    case WebpPreset::kDefault:
    default:
      return WEBP_PRESET_DEFAULT;
  }
}

const char* PresetName(WebpPreset p) {
  switch (p) {
    case WebpPreset::kPicture:
      return "picture";
    case WebpPreset::kPhoto:
      return "photo";
    case WebpPreset::kDrawing:
      return "drawing";
    case WebpPreset::kIcon:
      return "icon";
    case WebpPreset::kText:
      return "text";
    case WebpPreset::kDefault:
    default:
      return "default";
  }
}

std::string VersionString(int packed) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%d.%d.%d", (packed >> 16) & 0xff,
           (packed >> 8) & 0xff, packed & 0xff);
  return buf;
}

bool HasTiffHeader(const uint8_t* p, size_t n) {
  if (n < 8) return false;
  const bool little = p[0] == 'I' && p[1] == 'I' && p[2] == 42 && p[3] == 0;
  const bool big = p[0] == 'M' && p[1] == 'M' && p[2] == 0 && p[3] == 42;
  return little || big;
}

// True for mux errors that can be caused by the optional metadata chunks
// (rather than by out-of-memory or a broken image bitstream).
bool IsMetadataMuxError(WebPMuxError e) {
  return e == WEBP_MUX_INVALID_ARGUMENT || e == WEBP_MUX_BAD_DATA ||
         e == WEBP_MUX_NOT_ENOUGH_DATA;
}

struct MemoryWriterHolder {
  WebPMemoryWriter writer;
  MemoryWriterHolder() { WebPMemoryWriterInit(&writer); }
  ~MemoryWriterHolder() { WebPMemoryWriterClear(&writer); }
  MemoryWriterHolder(const MemoryWriterHolder&) = delete;
  MemoryWriterHolder& operator=(const MemoryWriterHolder&) = delete;
};

struct MuxHolder {
  WebPMux* mux = nullptr;
  explicit MuxHolder(WebPMux* m) : mux(m) {}
  ~MuxHolder() {
    if (mux) WebPMuxDelete(mux);
  }
  MuxHolder(const MuxHolder&) = delete;
  MuxHolder& operator=(const MuxHolder&) = delete;
};

struct MuxInputs {
  WebPData image = {nullptr, 0};
  WebPData icc = {nullptr, 0};
  WebPData exif = {nullptr, 0};
  WebPData xmp = {nullptr, 0};
  bool with_icc = false;
  bool with_exif = false;
  bool with_xmp = false;
};

// Wraps the encoded still bitstream in a RIFF container and sets the optional
// metadata chunks. On error, fills `stage`, `mux_error` and `err`.
bool AssembleWithMetadata(const MuxInputs& in, std::vector<uint8_t>* out,
                          std::string* stage, WebPMuxError* mux_error,
                          std::string* err) {
  WebPMux* mux = WebPMuxCreate(&in.image, 0);
  if (!mux) {
    *stage = "WebPMuxCreate";
    // Not a WebPMuxError value: treated as a non-metadata failure by
    // IsMetadataMuxError() (the encoded bitstream itself is broken).
    *mux_error = static_cast<WebPMuxError>(100);
    *err = "WebPMuxCreate failed (invalid encoded bitstream or out of memory)";
    return false;
  }
  MuxHolder mux_holder(mux);

  auto set_chunk = [&](const char* fourcc, const WebPData& data) -> bool {
    *stage = std::string("WebPMuxSetChunk(\"") + fourcc + "\")";
    const WebPMuxError e = WebPMuxSetChunk(mux, fourcc, &data, 0);
    if (e != WEBP_MUX_OK) {
      *mux_error = e;
      *err = *stage + " failed (" + MuxErrorName(e) + ")";
      return false;
    }
    return true;
  };
  if (in.with_icc && !set_chunk("ICCP", in.icc)) return false;
  if (in.with_exif && !set_chunk("EXIF", in.exif)) return false;
  if (in.with_xmp && !set_chunk("XMP ", in.xmp)) return false;

  WebPData assembled = {nullptr, 0};
  *stage = "WebPMuxAssemble";
  const WebPMuxError e = WebPMuxAssemble(mux, &assembled);
  if (e != WEBP_MUX_OK) {
    *mux_error = e;
    *err = *stage + " failed (" + MuxErrorName(e) + ")";
    WebPDataClear(&assembled);
    return false;
  }
  if (!assembled.bytes || assembled.size == 0) {
    *mux_error = WEBP_MUX_BAD_DATA;
    *err = "WebPMuxAssemble returned empty data";
    WebPDataClear(&assembled);
    return false;
  }
  out->assign(assembled.bytes, assembled.bytes + assembled.size);
  WebPDataClear(&assembled);
  return true;
}

}  // namespace

bool IsIccCompatible(const std::vector<uint8_t>& icc) {
  if (icc.size() < 128 || icc.size() > kMaxIccBytes) return false;
  // Offset 16: data colour space ('RGB '); offset 36: profile signature.
  if (memcmp(icc.data() + 16, "RGB ", 4) != 0) return false;
  if (memcmp(icc.data() + 36, "acsp", 4) != 0) return false;
  return true;
}

std::string LibwebpVersionString() {
  return VersionString(WebPGetEncoderVersion());
}

std::string LibwebpMuxVersionString() {
  return VersionString(WebPGetMuxVersion());
}

bool EncodeWebp(const DecodedImage& img, const EncodeOptions& opt,
                EncodeResult* result, std::string* err,
                std::vector<std::string>* warnings) {
  *result = EncodeResult();
  if (img.width == 0 || img.height == 0 ||
      img.width > kMaxWebpDimension || img.height > kMaxWebpDimension) {
    *err = "image dimensions exceed the WebP limit (16383 pixels per side)";
    return false;
  }
  const size_t bytes_per_pixel = img.has_alpha ? 4 : 3;
  const uint64_t expected =
      (uint64_t)img.width * (uint64_t)img.height * bytes_per_pixel;
  if ((uint64_t)img.pixels.size() != expected) {
    *err = "internal error: unexpected pixel buffer size";
    return false;
  }

  // Decide which metadata chunks to embed. All problems with optional
  // metadata are reported as warnings; the image itself is still encoded.
  bool use_icc = false;
  bool use_exif = false;
  bool use_xmp = false;
  std::vector<uint8_t> exif_tiff;
  if (opt.keep_icc && !img.icc.empty()) {
    if (IsIccCompatible(img.icc)) {
      use_icc = true;
    } else if (warnings) {
      warnings->push_back(
          "ICC profile is not a valid RGB profile; ICC was skipped");
    }
  }
  if (opt.keep_exif && !img.exif.empty()) {
    const uint8_t* p = img.exif.data();
    size_t n = img.exif.size();
    // img.exif is a JPEG APP1 payload ("Exif\0\0" + TIFF). The WebP EXIF
    // chunk holds the raw TIFF structure without the APP1 prefix.
    if (n >= 6 && memcmp(p, "Exif\0\0", 6) == 0) {
      p += 6;
      n -= 6;
    }
    if (HasTiffHeader(p, n)) {
      exif_tiff.assign(p, p + n);
      use_exif = true;
    } else if (warnings) {
      warnings->push_back("EXIF metadata is malformed; EXIF was skipped");
    }
  }
  if (opt.keep_xmp && !img.xmp.empty()) {
    if (img.xmp.size() <= kMaxXmpBytes) {
      use_xmp = true;
    } else if (warnings) {
      warnings->push_back("XMP data is too large; XMP was skipped");
    }
  }

  // Encoder configuration.
  WebPConfig config;
  if (!WebPConfigPreset(&config, ToWebPPreset(opt.preset),
                        (float)opt.quality)) {
    *err = "WebPConfigPreset failed (libwebp version mismatch?)";
    return false;
  }
  config.lossless = opt.lossless ? 1 : 0;
  config.method = opt.method;
  config.thread_level = opt.multithread ? 1 : 0;
  // libwebp honors `exact` in both modes: lossless keeps RGB under alpha == 0,
  // while lossy skips the transparent-area color cleanup (flattening of fully
  // transparent blocks) that is otherwise done for better compression.
  config.exact = opt.exact ? 1 : 0;
  if (opt.lossless) {
    // In lossless mode `quality` is the compression effort. The alpha plane
    // is stored inside VP8L, so alpha_quality and sharp_yuv do not apply.
    config.use_sharp_yuv = 0;
  } else {
    config.alpha_quality = opt.alpha_quality;
    config.use_sharp_yuv = opt.sharp_yuv ? 1 : 0;
  }
  if (!WebPValidateConfig(&config)) {
    *err = "invalid libwebp configuration";
    return false;
  }

  // Picture. libwebp only honors sharp_yuv, preprocessing dithering (enabled
  // by the photo preset) and lossless encoding when the input goes through
  // ARGB (cwebp makes the same choice). Plain lossy encoding imports straight
  // into YUV(A) planes to save memory.
  WebPPicture pic;
  if (!WebPPictureInit(&pic)) {
    *err = "WebPPictureInit failed (libwebp version mismatch?)";
    return false;
  }
  pic.width = (int)img.width;
  pic.height = (int)img.height;
  const bool use_argb =
      opt.lossless || opt.sharp_yuv || config.preprocessing > 0;
  pic.use_argb = use_argb ? 1 : 0;
  int ok = 0;
  if (img.has_alpha) {
    ok = WebPPictureImportBGRA(&pic, img.pixels.data(),
                               (int)(img.width * 4));
  } else {
    ok = WebPPictureImportBGR(&pic, img.pixels.data(), (int)(img.width * 3));
  }
  if (!ok) {
    const int code = pic.error_code;
    WebPPictureFree(&pic);
    *err = std::string("WebPPictureImport failed (error code ") +
           std::to_string(code) + ": " + EncodingErrorName(code) + ")";
    return false;
  }

  MemoryWriterHolder writer;
  pic.writer = WebPMemoryWrite;
  pic.custom_ptr = &writer.writer;
  ok = WebPEncode(&config, &pic);
  if (!ok) {
    const int code = pic.error_code;
    WebPPictureFree(&pic);
    *err = std::string("WebPEncode failed (error code ") +
           std::to_string(code) + ": " + EncodingErrorName(code) + ")";
    return false;
  }
  // The encoded bytes are owned by the memory writer; the picture itself is
  // no longer needed and can be released before the container is assembled.
  WebPPictureFree(&pic);
  if (!writer.writer.mem || writer.writer.size == 0) {
    *err = "WebPEncode produced no output";
    return false;
  }

  bool icc_out = false;
  bool exif_out = false;
  bool xmp_out = false;
  const bool want_metadata = use_icc || use_exif || use_xmp;
  if (!want_metadata) {
    // No metadata: keep libwebp's output as-is. Without alpha this is the
    // compact simple format (a single VP8 or VP8L chunk).
    result->data.assign(writer.writer.mem,
                        writer.writer.mem + writer.writer.size);
  } else {
    MuxInputs in;
    in.image.bytes = writer.writer.mem;
    in.image.size = writer.writer.size;
    in.with_icc = use_icc;
    in.with_exif = use_exif;
    in.with_xmp = use_xmp;
    if (use_icc) {
      in.icc.bytes = img.icc.data();
      in.icc.size = img.icc.size();
    }
    if (use_exif) {
      in.exif.bytes = exif_tiff.data();
      in.exif.size = exif_tiff.size();
    }
    if (use_xmp) {
      in.xmp.bytes = img.xmp.data();
      in.xmp.size = img.xmp.size();
    }
    std::string stage;
    WebPMuxError mux_error = WEBP_MUX_OK;
    if (AssembleWithMetadata(in, &result->data, &stage, &mux_error, err)) {
      icc_out = use_icc;
      exif_out = use_exif;
      xmp_out = use_xmp;
    } else if (IsMetadataMuxError(mux_error)) {
      // Metadata is optional. If the muxer rejects it, keep the image and
      // write the plain WebP bitstream instead of failing the export.
      if (warnings) {
        warnings->push_back(
            "metadata could not be embedded in the WebP container; the "
            "image was written without metadata");
      }
      result->data.assign(writer.writer.mem,
                          writer.writer.mem + writer.writer.size);
      if (err) err->clear();
    } else {
      return false;
    }
  }

  result->icc_embedded = icc_out;
  result->exif_embedded = exif_out;
  result->xmp_embedded = xmp_out;
  result->has_alpha = img.has_alpha;
  result->lossless = opt.lossless;
  result->mode = opt.lossless ? "VP8L lossless" : "VP8 lossy";
  result->preset = PresetName(opt.preset);
  return true;
}

}  // namespace pl
