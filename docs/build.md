# ビルド

現在のバージョン: **0.1.0**

## 必要な環境

- Windows 10 / 11 x64
- Visual Studio 2022 Build Tools（C++ x64 ツールチェーン、CMake、Ninja を含む）
- Git（サブモジュール取得用）
- PowerShell 5.1 以上
- Python 3（E2E テスト用。`.venv` に `tests\requirements.txt` をインストール）

libwebp は MSVC の組み込み SIMD でビルドするため、NASM や Perl は不要です。

## クイックスタート

```powershell
git clone <repository-url> plwebp
cd plwebp
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r tests\requirements.txt
.\build.ps1
```

`.\build.ps1` は次の順で処理します。

1. `tools\check-version.ps1` で `VERSION` / `README.md` / `docs\build.md` のバージョン一致を確認
2. `libwebp` サブモジュール（`v1.6.0` 以降の main 修正を含むコミット `f15e2860` 固定）が無ければ `git submodule update --init` で取得
3. libwebp（`webp`、`sharpyuv`、`libwebpmux`）を静的・`/MT` でビルドし、`build\webp-install` にインストール
4. `plwebp.exe` をビルド
5. `dist\` に exe・ini・ドキュメント・ライセンスをパッケージ
6. `.venv\Scripts\python.exe` があれば E2E テストを実行

オプション:

- `.\build.ps1 -Clean`：`build\` と `dist\` を削除してからビルド
- `.\build.ps1 -SkipTests`：テストを省略

> **注意**: `.venv\Scripts\python.exe` が無い場合、`build.ps1` はテストをスキップしたまま成功します。テストを実行したかどうかは出力（`5/5 Running tests`）で必ず確認してください。テストを個別に実行する場合は次を使います。

```powershell
.\.venv\Scripts\python.exe tests\make_testdata.py
.\.venv\Scripts\python.exe tests\run_tests.py
```

## build.ps1 の詳細

### libwebp のビルド

`build\libwebp` で CMake + Ninja + MSVC（Release、`/MT`）を構成します。

| 設定 | 値 |
|---|---|
| `CMAKE_BUILD_TYPE` | `Release` |
| `CMAKE_MSVC_RUNTIME_LIBRARY` | `MultiThreaded` |
| `BUILD_SHARED_LIBS` | `OFF` |
| `WEBP_BUILD_ANIM_UTILS` 〜 `WEBP_BUILD_FUZZTEST` | すべて `OFF`（CLI ツール、サンプル、テストはビルドしない） |
| `WEBP_BUILD_LIBWEBPMUX` | `ON` |
| `WEBP_USE_THREAD` | `ON` |
| `WEBP_ENABLE_SIMD` | `ON` |

`cmake --install --prefix build\webp-install` で `include\webp\*.h` と `lib\libwebp.lib` / `libwebpmux.lib` / `libsharpyuv.lib` を配置します。`plwebp.exe` はこれらを静的リンクします。

### パス除去

`plwebp\trim_paths.cmake` を `CMAKE_PROJECT_INCLUDE` で libwebp と plwebp の configure に注入し、MSVC の `/d1trimfile:<リポジトリルート>` でビルド環境の絶対パスをバイナリから除去します（`PLWEBP_TRIM_ROOT` は `build.ps1` が渡し、リポジトリにはハードコードしません）。`build.ps1` はパッケージ後に exe 内へリポジトリパスが残っていないか検査します。

### パッケージ（`dist\`）

```
dist\
  plwebp.exe
  plwebp.ini
  README.md
  LICENSE
  THIRD_PARTY_NOTICES.md
  docs\{usage,configuration,technical,build}.md
  licenses\
    LICENSE.plwebp          # 本プロジェクトの LICENSE のコピー
    LICENSE.pltools-common  # 共通コア（plcommon）の LICENSE
    LICENSE.libwebp         # libwebp/COPYING をそのまま
    PATENTS.libwebp         # libwebp/PATENTS をそのまま
```

ライセンス同梱は必須です。`build.ps1` は次を検証し、満たさなければビルドを失敗させます。

- `licenses\LICENSE.plwebp` / `LICENSE.pltools-common` / `LICENSE.libwebp` / `PATENTS.libwebp` が存在し空でないこと
- `LICENSE.libwebp` が `libwebp\COPYING`、`PATENTS.libwebp` が `libwebp\PATENTS` とバイト単位で一致すること
- `LICENSE.libwebp` に BSD の再配布文言が含まれること

libwebp のライセンスファイルは**改変せずそのまま**同梱します。`THIRD_PARTY_NOTICES.md` には libwebp のバージョン・コミット・ライセンス・PATENTS、テスト専用依存が配布外であること、MSVC ランタイムと Windows システム DLL の扱い、非公式ツールである旨と商標の免責を記載しています。

### バイナリ検証

パッケージ後に `dist\plwebp.exe --version` を実行し、出力が `plwebp <VERSION> ` で始まり、`libwebp 1.6.0` を含むことを確認します。期待と違えばビルドは失敗します。

## バージョン運用

- バージョンの正はリポジトリ直下の `VERSION` ファイルです。
- 次の 3 箇所を一致させます（`tools\check-version.ps1` が検査）。
  - `VERSION`
  - `README.md` の `**バージョン: X**`
  - `docs\build.md` の `現在のバージョン: **X**`
- 手動で複数箇所を書き換えず、通常は `tools\release.ps1` を使ってください。バージョン更新・タグ作成・push・リリースは明示的な指示があったときだけ行います。

## バージョン履歴

- `0.1.0` — 初期リリース。PhotoLab 9 中間ファイルの自動処理、TIFF / PNG / JPEG / BMP / GIF 入力、ロッシー WebP（既定 `quality=86`、`method=6`、`sharp_yuv=true`）、ロスレス VP8L、アルファチャンネル対応、ICC / EXIF / XMP 保持、進捗表示、複数入力の並列処理（`jobs` / `--jobs`）、libwebp v1.6.0 以降の main 修正（固定コミット `f15e2860`）を含む
- `0.1.1` — 共通コアの WIC デコーダー（`pl::DecodeImageWithWic()` の `kBgr8Alpha` モード）へ移行（機能追加なし）。BGR/BGRA 出力、全不透明アルファの除去、16,383 画素上限、WebP 入力拒否、16-bit / グレー入力の `note:` を維持し、plwebp 側の `win_decode.cc` を削除

## リリース手順（`tools\release.ps1`）

```powershell
# パッチ / マイナー / メジャーを上げる（クリーンな main で実行）
.\tools\release.ps1 -Bump patch

# 明示バージョン
.\tools\release.ps1 -Version 0.2.0

# ローカルでコミット・注釈付きタグ作成まで行い、push する場合
.\tools\release.ps1 -Bump minor -Push
```

`release.ps1` は次を行います。

1. 作業ツリーがクリーンで、現在のブランチが `main` であることを確認
2. `VERSION`・`README.md`・`docs\build.md` を新バージョンに更新
3. `tools\check-version.ps1` と `.\build.ps1`（ビルド＋全テスト）を実行
4. `Release v<version>` でコミットし、注釈付きタグ `v<version>` を作成
5. `-Push` 指定時のみ `main` とタグを `origin` へ push

ローカルのみで完結させたい場合は `-Push` を付けません。`origin` が未設定の間は push・GitHub リリースは行いません。

## CI / GitHub Actions

`.github\workflows\build.yml` は `main` への push、`v*` タグ、Pull Request、手動実行で動作します。

- `windows-latest` 上で Python 3.13 の venv を作成し、`tests\requirements.txt` をインストール
- `VERSION` とタグ名の一致を確認（タグビルド時）
- `.\build.ps1` を実行（サブモジュール取得・libwebp ビルド・テストを含む）
- `dist\*` を `plwebp-<version|dev>-windows-x64.zip` にまとめて成果物としてアップロード
- `v*` タグでは GitHub Release を作成（`gh release create`、プレリリース名は自動判定）

GitHub Release のノートを整えたい場合は公開後に `gh release edit vX --notes-file <file>` で差し替えられます。

## ライセンス遵守チェックリスト（リリース前）

- `LICENSE`、`THIRD_PARTY_NOTICES.md`、`licenses\LICENSE.plwebp`、`licenses\LICENSE.pltools-common`、`licenses\LICENSE.libwebp`、`licenses\PATENTS.libwebp` が配布 zip に含まれている
- `LICENSE.libwebp` / `PATENTS.libwebp` が libwebp サブモジュールの `COPYING` / `PATENTS` と完全一致している
- `THIRD_PARTY_NOTICES.md` の libwebp のバージョン・コミット表記がサブモジュールの固定値（v1.6.0 / `f15e2860`）と一致している
- 新しい依存ライブラリを追加した場合は、ライセンス確認・全文同梱・`THIRD_PARTY_NOTICES.md` 更新・ビルド時の同梱チェックまでを必須とする
- libwebp を改変していないこと（サブモジュールの固定タグ・コミットのまま）

## トラブルシューティング

| 症状 | 対処 |
|---|---|
| `libwebp submodule source not found at libwebp` | `git submodule update --init libwebp` を実行する |
| `Required static library not found: ...\libwebp.lib` | libwebp のビルドまたは install が失敗している。`build\libwebp-install.log` を確認し、`.\build.ps1 -Clean` で再試行する |
| `licenses\LICENSE.libwebp does not match libwebp\COPYING` | ライセンスファイルを改変したか、サブモジュールのチェックアウトがずれている。`git -C libwebp status` と `git -C libwebp rev-parse HEAD` を確認する |
| テストが実行されず成功した | `.venv\Scripts\python.exe` が無い。venv を作成し `pip install -r tests\requirements.txt` を実行してから `.\build.ps1` を再実行する |
| `Pillow in this environment does not support WebP` | Pillow の WebP 対応が無い。公式 wheel の Pillow 13 を入れ直す |
| バージョン不一致でビルドが失敗する | `tools\release.ps1` を使うか、`VERSION`・`README.md`・`docs\build.md` の 3 箇所を揃える |
