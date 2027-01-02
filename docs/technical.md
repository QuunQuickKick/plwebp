# 技術メモ

## `plwebp.exe` の処理フロー

1. **起動・設定**
   - GUI サブシステムの exe（`wWinMain`）。PhotoLab から起動してもコンソールウィンドウを出さない。ターミナルから起動された場合は親のコンソールへ進捗を書き出し、リダイレクト時は進捗を表示しない。コンソールがなく、標準出力・標準エラーがパイプやファイルへリダイレクトされていない場合だけ進捗ウィンドウを表示する。
   - `CommandLineToArgvW` で引数を取得（PhotoLab は `"パス"` 形式で渡す）。
   - exe と同じフォルダの `plwebp.ini` を読み込み、CLI 引数で上書きする。
   - ログは `%LOCALAPPDATA%\plwebp\plwebp.log` に追記（2MB で `.old` にローテーション）。コンソールがない状態でエラーになった場合はメッセージボックスを表示。
   - **進捗表示**（`Output` クラスと `progress_window.cc`）: 兄弟ツールと同じ仕組み。`progress=true` かつ `--quiet` でないとき、コンソールありなら 2 ファイル以上で 1 行バー、コンソールなし＆リダイレクトなしなら 1 ファイルでも進捗ウィンドウを表示。`--no-progress` / `progress=false` で無効化。
   - `--version` は `plwebp <version> (libwebp <enc>, libwebpmux <mux>, Windows x64, WIC + libwebp)` を表示する。
   - CLI の `-q/--quality` はロッシー／ロスレスを切り替えない。モードは `--lossless` / `--lossy` で指定し、INI の `lossless` を上書きする（両方指定時は後勝ち）。品質は両モードで有効（ロスレスでは圧縮の手間）。

2. **デコード（共通コアの `pl::DecodeImageWithWic()`）**
   - ファイル先頭のマジックバイトで形式（TIFF / PNG / JPEG / BMP / GIF）を判定する。デコード本体は `common/pltools-common` の `src/wic_decode.cc` にあり、plwebp は `WicDecodeOptions` で `mode=kBgr8Alpha`、`max_dimension=kMaxWebpDimension`（16383）、`dimension_limit_name=L"WebP"` を指定して呼び出す。`RIFF....WEBP` は共通コアが「WebP input is not supported」と明示的にエラーにし、WIC コーデックの有無で動作が変わらないようにする。RAW / DNG や AVIF 入力も非対応。
   - WIC で 1 フレーム目を開き、`GetSize` の直後（画素変換・確保の前）に **16383×16383 上限**を判定する。超える場合は寸法を含む WebP 用のエラーメッセージで失敗する。
   - ネイティブのピクセル形式を `IWICComponentInfo` → `IWICPixelFormatInfo2` で調べ、ビット深度（16bit 以上か）、グレースケールか、インデックスカラーか、`SupportsTransparency()` を取得する。インデックス形式は `SupportsTransparency()` が FALSE でもパレットに透過があるため、透過候補として扱う。
   - 変換先は 2 通り:
     - 透過の可能性がある場合（`SupportsTransparency()` が TRUE、またはインデックス形式）: `32bppBGRA`（ストレートアルファ）へ変換。全画素のアルファが 255 なら BGR へ詰め替えてアルファを破棄し、255 未満の画素があれば `BGRA` のまま保持する。
     - それ以外: `24bppBGR` へ直接変換。
   - 変換は `WICBitmapDitherTypeNone`。16bit 以上の入力は WIC が 8bit へ縮小するため、`source_16bit` を立てて `note:` を出す（ビット完全一致にはならない）。WIC は回転しないため、画素と EXIF Orientation は整合したまま保持される。
   - 出力は密に詰めた BGR（3 バイト/画素）または BGRA（4 バイト/画素、非乗算アルファ）。`has_alpha` は 255 未満のアルファが存在するときだけ true。
   - 画素バッファは 2GiB 上限、CopyPixels の 32bit サイズ上限を超えないことを確認する。16383×16383 の BGRA は約 1.07GiB で上限内。
   - ICC は `GetColorContexts`（PNG の iCCP、TIFF のタグ 34675 へのフォールバックあり）。EXIF は JPEG の APP1、PNG の `eXIf`、TIFF はクラシック TIFF の IFD を直接解析して APP1 を構築する（IFD0 の未知タグ・Rating、ExifIFD / GPS / Interop の全タグ、MakerNote のバイト列を保持。画像構造タグと IFD1 サムネイルは除外）。BigTIFF や解析失敗時は WIC のメタデータから再構築し `note:` を出す。XMP は JPEG の APP1、PNG の iTXt（非圧縮・zlib 圧縮）、TIFF の WIC タグ 700 → クラシック TIFF 直接解析から取得。BMP / GIF は EXIF / XMP なし。IPTC（JPEG APP13 / TIFF タグ 33723・34377 / PNG の `Raw profile type iptc`）は WebP の標準メタデータとして保持できないため、検出時は `main.cc` が `note:` を出してスキップする（XMP にミラーされた情報は XMP として保持）。取得部分は共通コアの `exif.cc` / `tiff_exif.cc` / `iptc.cc`。

3. **出力名の決定**
   - `temp_suffixes`（既定 `_DxO` / `_openWith`）に一致する接尾辞を除去し、`元名 + suffix（既定 _webp） + .webp` を生成する。
   - 出力先は入力と同じフォルダ、または `outdir`。入力と同一ファイルになる場合は `_webp` を付けて回避する。

4. **エンコード（`encode.cc`、libwebp 1.6.0 / libwebpmux 1.6.0 公開 C API）**
   - **寸法・画素バッファ検証**: 1〜16383 の範囲、`pixels` のサイズが `幅 × 高さ × (3 or 4)` と一致することを再確認する。
   - **メタデータの事前判定**:
     - ICC: `IsIccCompatible()` がサイズ 128B〜`kMaxIccBytes`（約 16MiB）、オフセット 16 の色空間が `'RGB '`、オフセット 36 が `'acsp'` を確認。GRAY / CMYK や不正なプロファイルは `note:` を出してスキップ。**WebP は常に RGB サンプル**なので RGB プロファイルのみ受け入れる。
     - EXIF: `img.exif` は `"Exif\0\0" + TIFF`。先頭 6 バイトを外し、残りが TIFF ヘッダ（`II*\0` / `MM\0*`、8 バイト以上）なら生の TIFF を EXIF チャンクへ格納する。壊れていれば `note:` を出してスキップ。WebP コンテナ仕様と ExifTool の解釈に合わせ、`Exif\0\0` は付けない。
     - XMP: 16 MiB 以下なら生パケットをそのまま `XMP ` チャンク（4 文字目は空白）へ格納。超過は `note:` を出してスキップ。
   - **エンコーダ設定**: `WebPConfigPreset(&config, preset, quality)` の後に、`lossless`、`method`、`thread_level`（`multithread`）、`exact` を設定。ロスレス時は `use_sharp_yuv = 0`、ロッシー時は `alpha_quality`、`use_sharp_yuv` を設定。最後に `WebPValidateConfig()` で検証する。`exact` は libwebp の両モードで有効（ロスレスは透明画素の下の RGB を保持、ロッシーは透明領域の色クリーンアップを省略）。`alpha_quality` はロスレスでは無視、`sharp_yuv` はロスレスでは無視。
   - **ピクチャ**: `WebPPictureInit` → `width/height` 設定。`use_argb = (lossless || sharp_yuv || config.preprocessing > 0)`。libwebp はロスレス、`sharp_yuv`、プリセット `photo` が有効にする前処理ダイザリング（`preprocessing`）のとき ARGB 経路でないと設定が効かない（`cwebp` と同じ判断）。通常ロッシーは YUV(A) へ直接取り込むことでメモリを節約する。入力は `WebPPictureImportBGRA`（アルファあり、ストライド `幅×4`）または `WebPPictureImportBGR`（`幅×3`）。`use_argb=0` でも `ImportBGRA` はアルファプレーンを保持する。
   - **出力**: `WebPMemoryWriter` を `WebPEncode` に渡す。失敗時は `pic.error_code` を自前の対応表（`WebPEncodingError` は公開文字列化関数がない）で英語文言にし、`error code N: ...` として返す。`WebPPictureFree` はエンコード直後に呼び、メモリを解放してからコンテナを組み立てる。
   - **コンテナ組み立て**:
     - メタデータが 1 つもない場合: libwebp の出力をそのまま採用する。アルファなしのロッシーは単一 `VP8 ` チャンク、アルファなしのロスレスは単一 `VP8L` チャンクの単純形式になる。ロスレス＋アルファも libwebp は単純形式の `VP8L`（VP8L 内の alpha_is_used ビット）を出力する。
     - メタデータがある場合: `WebPMuxCreate(&bitstream, copy_data=0)` → `WebPMuxSetChunk("ICCP")` / `"EXIF"` / `"XMP "` → `WebPMuxAssemble()`。チャンク順（VP8X → ICCP → 画像 → EXIF → XMP）と VP8X のフラグは libwebpmux が設定する。`copy_data=0` のため、元バッファ（エンコード結果・ICC・EXIF TIFF・XMP）は Assemble 完了まで生存させ、RAII で解放する。
     - mux が `WEBP_MUX_INVALID_ARGUMENT` / `BAD_DATA` / `NOT_ENOUGH_DATA` を返した場合（メタデータ起因の失敗）は、`note:` を出してメタデータなしの生ビットストリームへフォールバックする。`MEMORY_ERROR` や `WebPMuxCreate` 失敗はエラー。
   - **エラー文言**: `WebPEncodingError`（VP8_ENC_*）と `WebPMuxError`（WEBP_MUX_*）をそれぞれ英語の対応表で文字列化し、失敗段階（`WebPMuxSetChunk("EXIF")` など）とコードをメッセージに含める。
   - **ログに出す値**: `EncodeResult` に実際に埋め込まれた ICC/EXIF/XMP の有無、アルファの有無、ロスレスか、モード（`VP8 lossy` / `VP8L lossless`）、preset 名を返す。

5. **書き込みと後片付け（`ProcessFile`）**
   - 出力先フォルダが無ければ作成。GUID ベースのランダムな一時名を `CREATE_NEW` で作成し、書き込み・`FlushFileBuffers` 後に `MoveFileExW` で本番ファイルへ移動（原子的置き換え）。
   - 同じ実行に含まれる他の入力や、それ以前に生成した出力とは衝突させず、`overwrite=true` でも `-1`, `-2` … の別名へ退避する。
   - `MoveFileExW` がアクセス拒否／共有違反／ロック違反で失敗した場合は 60ms 間隔で最大 4 回試行。
   - `overwrite=false` または上書きできない場合（ロック／読み取り専用）は `-1`, `-2` … の別名で保存し `note:` を出す。既存ファイルは変更しない。
   - 入力が中間ファイル（`temp_suffixes` 一致）で `delete_temp=true` かつ入出力が同一ファイルでない場合に限り、書き込み成功後に元ファイルを削除。
   - 1 ファイルごとに「入力 → 出力、解像度、元形式、quality または lossless、method、preset、sharp_yuv、exact、alpha_quality、アルファ有無、サイズ、bpp、ICC/EXIF/XMP の有無（実際に埋め込まれたか）、処理時間、temp removed」を出力する。
   - 入力が 16bit 以上なら `note: ... high-bit-depth input was reduced to 8 bits per channel ...`、グレースケールなら `note: ... grayscale input is encoded as RGB ...` を出す。
   - `jobs`（既定 0 = 自動、1 = 逐次、`--jobs N` で上書き）が 2 以上の場合、入力をワーカーへ配分して並列処理する。自動時は論理 CPU 数を 1 ファイルあたりのワーカー数で割り、上限 4 と入力件数で制限する。各ワーカーは COM と WIC ファクトリを個別に初期化する。出力名の決定と `OutputReservations` への予約は 1 つのミューテックスで直列化し、実際のファイル書き込みは並列に実行する。同一出力名の衝突や上書き回避は従来どおり保つ。進捗は完了件数で更新する。

6. **エラー時の動作**
   - 複数ファイルは 1 つ失敗しても残りを続行し、1 つでも失敗があれば終了コード 1（引数エラーは 2、成功は 0）。
   - ファイル処理ごと・`wWinMain` 全体で例外を捕捉し、異常終了しない。

## 安全性・堅牢性の設計

| 項目 | 内容 |
|---|---|
| 入出力の同一判定 | `GetFullPathNameW` による正規化比較に加え、既存ファイルは `GetFileInformationByHandle` のボリュームシリアル＋ファイル ID で比較 |
| 上書き | `--no-overwrite` は置換なし移動＋連番リトライ。`overwrite=true` でも既存出力がロック／読み取り専用で置換できない場合は `-1`, `-2` … の別名で保存する。同じ実行に含まれる他の入力や、それ以前に生成した出力とは衝突させず、常に `-1`, `-2` … へ退避する |
| 一時ファイル | GUID ベースのランダム名を `CREATE_NEW` で作成（予測可能な名前・既存ファイルの切り詰めを回避） |
| パス検証 | `suffix` にパス区切りや不正なファイル名文字を許可しない |
| 寸法上限 | WebP の上限 16383×16383 を、デコードの画素変換・確保前に判定。WIC の 65535 上限とは別に専用エラー文言を返す |
| 画素バッファ上限 | 2GiB（`幅×高さ×4` 等）。CopyPixels の 32bit サイズ上限も確認。合計メモリは入力画素＋（ARGB 経路時）ARGB＋エンコード出力＋mux 出力で最大 4GiB 程度になり得る |
| メタデータ形式 | EXIF は生 TIFF のみ受け入れ `Exif\0\0` を除去。XMP は `"XMP "` チャンク。空チャンクは設定しない。ICC は RGB プロファイルのみ |
| メタデータ読み込み | PNG iTXt は境界チェック付きで解析。TIFF タグ 700 は WIC の複数型とクラシック TIFF 直接解析（LE/BE、シーク読み出し）の両経路。WIC の PROPVARIANT は null・巨大配列をガード。壊れた EXIF/XMP は警告して続行 |
| Alpha 判定 | ネイティブ形式の `SupportsTransparency()` とインデックス形式判定で透過の可能性を判断し、32bppBGRA のストレートアルファを走査。全画素不透明なら BGR に詰め替えてアルファを落とす |
| Orientation 読み取り | 共通の `ExifOrientation()` は IFD0 タグ 274 を境界チェック付きで走査（LE/BE 対応、不正値は 1）。plwebp は画素を回転せず、EXIF をそのまま保持する（`keep_exif=false` で Orientation も消える） |
| RAII | `WebPMemoryWriter` / `WebPMux` / `WebPData` を解放するガードを用意。`WebPPictureFree` はエンコード直後と失敗経路で確実に呼ぶ |
| 例外安全 | `std::bad_alloc` やファイルシステム例外を捕捉してエラー報告 |
| libwebp エラー | `WebPEncodingError` / `WebPMuxError` を自前の対応表で文字列化し、失敗段階とコードを含める。プログレスフックや標準出力ログは使わない（GUI ツールのため） |

## 依存関係・リンク構成

| コンポーネント | バージョン（固定） | ライセンス | `plwebp.exe` |
|---|---|---|---|
| libwebp（`webp`、`sharpyuv`） | v1.6.0 + main 修正（`f15e2860397ed71c3c7970ffe658cd491f0f5a97`、2026-12-30） | BSD-3-Clause ＋ WebM Project Additional IP Rights Grant (Patents) | ✓（`libwebp.lib`、`libsharpyuv.lib`） |
| libwebpmux | 同上 | 同上 | ✓（`libwebpmux.lib`） |
| Windows システム DLL（WIC、ole32、propsys、shell32、user32、gdi32） | OS 提供 | — | リンクのみ（再配布しない） |
| MSVC C/C++ ランタイム | VS 2022 | Microsoft Visual Studio ライセンス | 静的リンク（`/MT`） |
| テスト用: Pillow / numpy / tifffile / imagecodecs | requirements.txt | 各ライセンス | –（配布物に含めない） |

- `libwebp` は `webp`、`sharpyuv`、`libwebpmux` のすべてを未改変のサブモジュールから静的ビルドし、`plwebp.exe` に静的リンクする（x64、`/MT`）。追加のランタイム DLL は不要。
- libwebp のライセンス全文は `libwebp/COPYING`（BSD-3-Clause）と `libwebp/PATENTS`（追加特許許諾）。配布 zip には `licenses\LICENSE.libwebp` / `licenses\PATENTS.libwebp` として**改変せず**同梱する。libwebp 自身のライセンス・著作権表示を置き換えたり、Google 名を推奨・宣伝に使ったりしてはならない。
- `PATENTS` は WebM 実装に対する追加の特許許諾で、特許訴訟を提起した場合に終了する条項を含む。著作権ライセンス（COPYING）とは別物だが、両方を同梱する。
- コンパイル対象の libwebp ソースはすべて同じ BSD ヘッダ（COPYING 参照）を持つ。CLI ツール（cwebp 等）、`imageio/`、`examples/`、`extras/`、`tests/` はビルドも配布もしていない（`tests/fuzzer/` には Apache-2.0 などの別ライセンスがあるがテスト専用で無関係）。
- ライセンス詳細と帰属表示は `THIRD_PARTY_NOTICES.md` を参照。plwebp の非公式・商標に関する免責もそこに記載する。

## ビルドの仕組み

- サブモジュール: `libwebp`（v1.6.0 以降の main 修正を含むコミット `f15e2860` 固定）。`build.ps1` は不足時だけ `git submodule update --init --depth 1` で取得する（浅い取得に失敗したら通常取得にフォールバック）。チェックアウト中の HEAD が固定コミットと異なる場合は、バージョン・ライセンス表記の不整合を防ぐためビルドを失敗させる。
- libwebp は CMake + Ninja + MSVC で Release ビルドし、`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`（`/MT`）を統一する。libwebp の `cmake_minimum_required` は 3.16 なので CMP0091 は NEW 扱いで、この指定が有効になる。
- libwebp の CMake オプション:
  - `BUILD_SHARED_LIBS=OFF`
  - `WEBP_BUILD_ANIM_UTILS=OFF`、`WEBP_BUILD_CWEBP=OFF`、`WEBP_BUILD_DWEBP=OFF`、`WEBP_BUILD_GIF2WEBP=OFF`、`WEBP_BUILD_IMG2WEBP=OFF`、`WEBP_BUILD_VWEBP=OFF`、`WEBP_BUILD_WEBPINFO=OFF`、`WEBP_BUILD_WEBPMUX=OFF`、`WEBP_BUILD_EXTRAS=OFF`、`WEBP_BUILD_WEBP_JS=OFF`、`WEBP_BUILD_FUZZTEST=OFF`
  - `WEBP_BUILD_LIBWEBPMUX=ON`、`WEBP_USE_THREAD=ON`、`WEBP_ENABLE_SIMD=ON`
  - ビルド後 `cmake --install --prefix build\webp-install` で `include\webp\*.h` と `lib\libwebp.lib` / `libwebpmux.lib` / `libsharpyuv.lib` を配置する。
- `plwebp` は `WEBP_INSTALL_DIR` を受け取り、`src\` と上記ヘッダを include、3 つの静的ライブラリと Windows システムライブラリをリンクする。
- `plwebp\trim_paths.cmake` を `CMAKE_PROJECT_INCLUDE` で libwebp と plwebp の configure に注入し、MSVC の `/d1trimfile:<リポジトリルート>` でビルド環境の絶対パスをバイナリから除去する（`PLWEBP_TRIM_ROOT` は build.ps1 が渡し、リポジトリにはハードコードしない）。build.ps1 はパッケージ後にバイナリへパスが残っていないか検査する。
- アセンブリは MSVC の組み込み SIMD のみで、NASM や Perl は不要（plavif よりビルド依存が少ない）。
- `build.ps1` は `dist\` に `plwebp.exe`、`plwebp.ini`、`README.md`、`LICENSE`、`THIRD_PARTY_NOTICES.md`、`docs\`、`licenses\` を配置する。`licenses\` には `LICENSE.plwebp`、`LICENSE.pltools-common`、`LICENSE.libwebp`（libwebp の `COPYING` と同一）、`PATENTS.libwebp`（libwebp の `PATENTS` と同一）を入れ、ハッシュ一致と BSD 文言の存在を確認する。ライセンスファイルが欠けていればビルドは失敗する。
- パッケージ後に `plwebp.exe --version` が `plwebp <VERSION>` と `libwebp 1.6.0` を報告することを検証する。バージョンは `VERSION`、`README.md` の `**バージョン: X**`、`docs/build.md` の `現在のバージョン: **X**` の 3 箇所で一致させる（`tools\check-version.ps1`）。

## テスト

- `tests\run_tests.py` は E2E テスト（Pillow 13 の WebP デコード、numpy での画素比較、`tests\webp_check.py` の RIFF/WebP パーサでのコンテナ検証）。Pillow に WebP サポートがない環境では黙ってスキップせず失敗する。テストデータは `photo_alpha_8.png` または `indexed_alpha_8.png` が無い場合に `build.ps1` が再生成し、`run_tests.py` は必要なデータが欠けていれば生成コマンドを案内して失敗する。
- `tests\webp_check.py` は RIFF/WEBP ヘッダとチャンクを解析し、以下を検証する:
  - RIFF サイズとファイルサイズの一致、チャンクの境界、奇数長チャンクの 0 パディング
  - `VP8X`（10 バイト、予約ビット 0、キャンバス寸法）とフラグ（ICC / Alpha / EXIF / XMP / Animation）が実チャンクと一致すること
  - チャンク順（VP8X が先頭、ICCP が画像より前、EXIF/XMP が画像より後、EXIF が XMP より前）、重複チャンクなし
  - 画像ビットストリームが VP8 / VP8L のどちらか一方だけであること、VP8 のキーフレームヘッダと寸法、VP8L の署名・寸法・`alpha_is_used` ビット
  - 単純形式では `VP8L` のアルファは許可、`ALPH` やメタデータ付きは `VP8X` 必須
- `tests\make_testdata.py` は合成画像・合成 ICC・EXIF（GPS を含む）・XMP・8/16bit の TIFF/PNG/JPEG/BMP/GIF に加え、WebP 用に次を生成する:
  - 半透明・完全透明帯・不透明領域と、alpha=0 の下に異なる RGB を持つ RGBA PNG（`photo_alpha_8.png`）
  - グレースケール＋アルファ PNG（`photo_gray_alpha_8.png`）
  - データ色空間だけ `GRAY` / `CMYK` に書き換えた ICC 付き PNG（`gray_grayicc_8.png` / `photo_bad_icc_8.png`）
- 主な検証内容:
  - `--version` / `--help`、引数エラー、終了コード
  - 既定ロッシーのヘッダ・ログ・チャンク構成（VP8X → ICCP → VP8 → EXIF → XMP）、VP8X フラグ、ICC 一致、EXIF が生 TIFF（`Exif\0\0` なし）、XMP 一致、Pillow デコード、画素差
  - `quality=100` がロスレスのまま（VP8）であること、`quality` / `method` のサイズ傾向、`preset` / `sharp_yuv` のログへの反映
  - ロスレス（VP8L）の 8bit 完全一致、`quality` が圧縮の手間として働くこと（0 と 100 で両方完全一致・サイズ傾向）、`--single-thread` と既定でバイト一致
  - 16bit 入力の `note:` と 8bit 縮小、ロスレスでも非ビット完全一致
  - アルファ: `--lossless --exact` で RGBA 完全一致（透明画素の下の RGB を含む）、`exact=false` で可視 RGB とアルファが一致、ロッシーの `VP8X + ALPH + VP8 ` 構成と `alpha_quality=100` の可逆アルファ、ロッシーの `--exact` が透明領域クリーンアップを省略して出力が変わること、`alpha_quality=30` の非可逆アルファ、不透明 RGBA のアルファ破棄と単純 VP8 形式、透過パレット PNG（インデックス形式）のアルファ保持、グレー＋アルファ、`--sharp-yuv` とアルファの併用、アルファ＋ICCP/EXIF/XMP の拡張コンテナ（ロッシー・ロスレス）
  - グレースケールの RGB 展開とロスレス完全一致、GRAY / CMYK ICC のスキップ、広色域 RGB ICC の保持
  - メタデータ: PNG の EXIF が eXIf の生 TIFF と一致、Orientation 6 の保持（画素は回転しない）、`--no-exif` で Orientation も消えること、`--no-icc/--no-exif/--no-xmp` で単純 VP8 になること、壊れた EXIF のスキップ、16 MiB 超 XMP のスキップ
  - 16383×1 の成功と 16384×1 の拒否（専用エラー文言、`JPEG limit` が出ないこと）
  - 入力形式（PNG 8/16、JPEG、各種 TIFF、BMP、GIF）、WebP 入力の明示拒否、不正入力
  - 命名・中間ファイル削除・上書き・ロック／読み取り専用時の別名保存・Unicode パス・1×1 / 17×13
  - INI の各設定、CLI による上書き（`--no-sharp-yuv` / `--no-exact` / `--lossy` を含む）、`-q` と `--lossless` の独立、不正値の `config:` 警告、`plwebp.ini` の既定値
  - 複数入力・`--quiet`・`--verbose`・`--no-progress`
  - ライセンス同梱物（`dist\licenses\` の各ファイルが原本とバイト一致すること、`THIRD_PARTY_NOTICES.md` の記載）
