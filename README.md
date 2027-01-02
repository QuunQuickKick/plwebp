# plwebp

[libwebp](https://chromium.googlesource.com/webm/libwebp/) を Windows x64 向けにビルドし、DxO PhotoLab 9 の「アプリケーションへエクスポート」から使えるようにした非公式ツールです。TIFF / PNG / JPEG / BMP / GIF を Windows 標準の WIC で読み、ICC プロファイル・EXIF・XMP を保持したまま WebP（`.webp`）にエンコードします。

> **非公式プロジェクトについて**
> 本プロジェクトは DxO Labs、Google LLC、WebM Project、libwebp の各プロジェクトとは無関係の非公式ツールであり、提携・承認・スポンサー関係はありません。
> DxO および PhotoLab は DxO Labs の商標です。WebP、Google、libwebp は Google LLC の商標です。その他の名称は各所有者の商標です。

**バージョン: 0.1.1** ｜ Windows 10・11 x64 ｜ ライセンス: BSD-3-Clause

## 特徴

- PhotoLab 9 の中間ファイル（`元名_DxO.tif`、`元名_openWith.tif`）を自動検出し、`元名_webp.webp` を生成して中間 TIFF を削除
- 既定は **ロッシー WebP（VP8、4:2:0、8bit）**、`quality=86`、`method=6`、`preset=default`、`sharp_yuv=true`（色エッジの滲み軽減）
- **ロスレス WebP（VP8L）**：`--lossless` / `lossless=true`。8bit 入力は画素完全一致。16bit 入力は 8bit に縮小されるため完全一致にはならない
- **アルファチャンネル対応**：透過 PNG / TIFF / GIF を RGBA のまま WebP に保存。ロッシー時は `ALPH` チャンク、ロスレス時は VP8L 内に格納。全画素不透明ならアルファを落として RGB で保存
- **EXIF・ICC・XMP を保持**：EXIF は `Exif\0\0` を除いた生の TIFF 構造で EXIF チャンクへ、ICC は ICCP へそのまま、XMP は `XMP ` チャンクへ格納。`--no-exif` / `--no-icc` / `--no-xmp` で個別に無効化可能。IPTC（IIM）は WebP の標準メタデータとして保持できないため、検出時に `note:` を出してスキップします
- **グレースケール入力**は R=G=B の RGB として保存（WebP にグレースケール形式はない）。GRAY ICC は WebP の RGB サンプルに適用できないためスキップして `note:` を表示
- 16bit / 浮動小数点 / 広色域入力は 8bit に縮小（WebP は 8bit のみ）。16bit 以上の入力では `note:` を表示
- 最大寸法は **16383×16383**（WebP / libwebp の上限）。超える入力はエラー
- 進捗表示：ターミナルでは複数ファイル処理時に簡単な進捗バー、PhotoLab から起動された場合（コンソールなし）は小さな進捗ウィンドウを表示（`--no-progress` / `progress=false` で無効）
- 静的リンクの x64 バイナリ。C++ ランタイム不要。`plwebp-<version>-windows-x64.zip` の 1 配布で完結（`licenses\` にライセンス全文を同梱）

## ダウンロード

GitHub の Releases から **`plwebp-<version>-windows-x64.zip`** をダウンロードできます。
展開し、`plwebp.exe` と `plwebp.ini` を同じフォルダに置いたまま使います。

## クイックスタート（PhotoLab 9）

1. zip を任意のフォルダ（例: `C:\Tools\webp\`）に展開する
2. PhotoLab 9 で画像を選択し、**「画像」→「エクスポート」→「アプリケーション…」**（英語 UI: Image → Export to → Application…）を開く
3. **「参照 / Browse」** で `plwebp.exe` を選択する
4. 形式を **TIFF**、ビット深度を **16 ビット**、カラープロファイルを埋め込み、EXIF を含める設定にしてエクスポートする
5. 元画像と同じフォルダに **`元名_webp.webp`** が生成され、中間の `元名_DxO.tif` は自動削除されます

詳しい手順・注意点は [docs/usage.md](docs/usage.md) を参照してください。

## コマンドライン例

```powershell
# 既定設定でエンコード（photo.tif -> photo_webp.webp、lossy VP8、quality 86、method 6、sharp YUV）
.\dist\plwebp.exe photo.tif

# 高画質・低速（quality 95、method 6、sharp YUV）
.\dist\plwebp.exe -q 95 -m 6 --sharp-yuv photo.tif

# 8bit 入力を画素ロスレスで（VP8L）
.\dist\plwebp.exe --lossless photo.png

# ロスレスで圧縮を最大限に（quality は圧縮の手間。0 = 速い、100 = 遅いが高圧縮）
.\dist\plwebp.exe --lossless -q 100 photo.png

# 透過 PNG をロスレスで。--exact は完全透明画素の下の RGB も保持
.\dist\plwebp.exe --lossless --exact logo.png

# 出力先と接尾辞を指定
.\dist\plwebp.exe -o D:\Export --suffix "" -q 85 photo.tif

# PhotoLab の中間ファイル（NZ6_1222_DxO.tif -> NZ6_1222_webp.webp、中間ファイルは削除）
.\dist\plwebp.exe NZ6_1222_DxO.tif
```

オプション一覧・終了コード・トラブルシューティングは [docs/usage.md](docs/usage.md)、設定ファイルは [docs/configuration.md](docs/configuration.md) を参照してください。

## ドキュメント

| ドキュメント | 内容 |
|---|---|
| [docs/usage.md](docs/usage.md) | PhotoLab 9 との連携手順、CLI リファレンス、トラブルシューティング |
| [docs/configuration.md](docs/configuration.md) | `plwebp.ini` の設定一覧、おすすめ設定、制限事項 |
| [docs/build.md](docs/build.md) | ビルド手順、CI/CD、タグリリース運用、バージョン運用 |
| [docs/technical.md](docs/technical.md) | 処理フロー、安全性設計、libwebp API の使い方、依存関係・ライセンス |
| [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) | 依存ライブラリのライセンスと帰属表示 |
| [LICENSE](LICENSE) | 本プロジェクトのライセンス（BSD-3-Clause） |

## ビルド

```powershell
git clone <repository-url> plwebp
cd plwebp
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tests\requirements.txt
.\build.ps1
```

- 必要なもの: Windows 10/11 x64、Visual Studio 2022 Build Tools（C++ x64、CMake、Ninja）、Git、PowerShell 5.1+、テスト用に Python 3
- `libwebp` はサブモジュールとして commit 固定で参照します（現在は v1.6.0 以降の main 修正を含む `f15e2860`、2026-12-30。上流バージョン表記は 1.6.0）。リポジトリにソースは含めません
- クリーンビルドは `-Clean`、テスト省略は `-SkipTests`。バージョンは `VERSION` ファイルで管理し、更新は `tools\release.ps1` で行います（[docs/build.md](docs/build.md) 参照）

## ライセンスと帰属表示

- 本プロジェクトのコード（pljxl / pljpegli / plavif と共通のコードを含む）は **BSD-3-Clause**（Copyright (c) 2026 QQK）です。[LICENSE](LICENSE) を参照してください。
- 共通コア（`common\pltools-common\`、[plcommon](https://github.com/QuunQuickKick/plcommon) の固定コミット取り込み）は BSD-3-Clause（Copyright (c) 2026 QQK）です。ライセンス全文は `dist\licenses\LICENSE.pltools-common` に同梱しています。
- 同梱する **libwebp v1.6.0**（`webp`、`sharpyuv`、`libwebpmux`。固定コミット `f15e2860` で v1.6.0 以降の修正を含む）は **BSD-3-Clause**（Copyright (c) 2010, Google Inc.）および **WebM Project Additional IP Rights Grant (Patents)** の下で含まれます。libwebp プロジェクトとその貢献者に深く感謝します。
- ライセンス全文は配布 zip の `licenses\LICENSE.libwebp`（libwebp の `COPYING`）と `licenses\PATENTS.libwebp`（libwebp の `PATENTS`）に改変せず同梱しています。帰属表示の詳細は [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照してください。
- テスト専用の依存（Pillow / numpy / tifffile / imagecodecs）は配布物に含まれません。
