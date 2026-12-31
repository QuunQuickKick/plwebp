# Third-party notices

`plwebp.exe` built by this project is statically linked against the open-source
components listed below. Their license texts are bundled with the binary
distribution (`plwebp-<version>-windows-x64.zip`, in `licenses/`) and are also
present in the corresponding source directories / submodules.

The plwebp-specific code in this repository is licensed under the BSD-3-Clause
license, Copyright (c) 2026 QQK; see `LICENSE`. Generic helpers come from the
separate **pltools common core** project
(https://github.com/QuunQuickKick/plcommon), also BSD-3-Clause, Copyright (c)
2026 QQK, vendored at a fixed commit under `common/pltools-common/` (see
`common/pltools-common.pin.json`). Its license text is bundled as
`licenses/LICENSE.pltools-common`. The components below remain under their own
licenses; all of them are permissive and compatible with BSD-3-Clause.

plwebp is an unofficial tool. It is not affiliated with, sponsored by, or
endorsed by Google LLC, the WebM Project, DxO Labs, or any other project or
company mentioned here. WebP, Google and libwebp are trademarks of Google LLC.
DxO and PhotoLab are trademarks of DxO Labs. All other names are the property
of their respective owners.

## Components linked into the binaries

| Component | Revision | License | Copyright / project |
|---|---|---|---|
| **libwebp** (`webp`, `sharpyuv`) | `f15e2860397ed71c3c7970ffe658cd491f0f5a97` (v1.6.0 + post-release fixes, 2026-12-30; upstream version string 1.6.0) | BSD-3-Clause **and** the WebM Project Additional IP Rights Grant (Patents) | Copyright (c) 2010, Google Inc. All rights reserved. https://chromium.googlesource.com/webm/libwebp |
| **libwebpmux** | same libwebp v1.6.0 source tree (`f15e2860`) | BSD-3-Clause **and** the WebM Project Additional IP Rights Grant (Patents) | Copyright (c) 2010, Google Inc. and contributors |

Notes:

- **libwebp** is included as a pinned git submodule (`libwebp`, commit
  `f15e2860397ed71c3c7970ffe658cd491f0f5a97`; v1.6.0 plus post-release fixes
  from main) and is built unmodified as static libraries (`libwebp.lib`,
  `libwebpmux.lib`, `libsharpyuv.lib`) with the MSVC `/MT` runtime.
  `sharpyuv` (RGB-to-YUV conversion) and `libwebpmux` (RIFF/WebP container and
  metadata chunks) are part of the same libwebp source tree and use the same
  license.
- The license text for the libwebp components is `libwebp/COPYING`
  (BSD-3-Clause), bundled as `licenses/LICENSE.libwebp`. It is copied verbatim
  from the pinned submodule and must not be modified.
- **WebM Project Additional IP Rights Grant (Patents)** is a separate patent
  license from Google covering implementations of the WebM codecs. It is not
  a copyright license and does not replace `COPYING`. It contains a
  termination clause: if you institute patent litigation alleging that the
  WebM implementations infringe a patent, the patent rights granted to you
  terminate. The verbatim text (`libwebp/PATENTS`) is bundled as
  `licenses/PATENTS.libwebp`.
- libwebp's `AUTHORS` file lists contributors; it is informational and not
  required by the license, so it is not duplicated in `licenses/`.
- All libwebp source files compiled into the libraries carry the same
  BSD-style license header referring to `COPYING`.
- The following parts of libwebp are **not built and not distributed**:
  the command line tools (`cwebp`, `dwebp`, `webpinfo`, `webpmux`, `gif2webp`,
  `img2webp`, `vwebp`), `imageio/`, `examples/`, `extras/`, and `tests/`.
  The fuzzers under `tests/fuzzer/` use other licenses (for example
  Apache-2.0); they are test-only and are not linked into `plwebp.exe` or
  included in the distribution zip.
- `plwebp.exe` additionally uses Windows Imaging Component (WIC) and other
  Windows system DLLs provided by the operating system; those are not
  redistributed with this project.
- The executables are built with MSVC and statically link the Microsoft C/C++
  runtime; redistribution of that runtime is covered by the Microsoft Visual
  Studio license terms and requires no separate open-source notice.

## Test-only dependencies (not distributed)

`tests/requirements.txt` is used only to run the Python end-to-end tests and
is not part of the binary distribution:

- Pillow (MIT-CMU License)
- numpy (BSD-3-Clause)
- tifffile (BSD-3-Clause)
- imagecodecs (BSD-3-Clause)

Each package remains under its own license; see the package metadata for the
full texts.
