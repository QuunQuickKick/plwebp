# 使い方

## なぜ `plwebp.exe` が必要か

DxO PhotoLab 9 は「アプリケーションへエクスポート」で外部 exe に画像を渡せますが、WebP を直接出力する機能はありません。PhotoLab は指定した exe に、レンダリング済みの TIFF / PNG などの一時ファイルのパスを引数として渡します。

`plwebp.exe` はその一時ファイルを WIC で読み込み、ICC プロファイル・EXIF・XMP を保持したまま WebP にエンコードし、PhotoLab の一時ファイルを片付けます。

## DxO PhotoLab 9 での設定手順

1. `plwebp-<version>-windows-x64.zip` を任意のフォルダ（例: `C:\Tools\webp\`）に展開する
2. PhotoLab で画像を選択し、**「画像」→「エクスポート」→「アプリケーション…」**（英語 UI: Image → Export to → Application…）を開く
3. **「参照 / Browse」** から `plwebp.exe` を選択する
4. 出力形式は **TIFF** または **PNG**、カラープロファイルを「埋め込む」、EXIF を「含める」に設定する
5. エクスポートを実行すると、元画像と同じフォルダに `元名_webp.webp` が作られ、中間の `元名_DxO.tif` は削除される

WebP は 8bit のみです。16bit TIFF でエクスポートしても 8bit に縮小されるため、画質を重視する場合は PhotoLab 側で 8bit 出力にするか、色の階調が重要な用途では他の形式と併用してください（16bit 入力では `note:` が表示されます）。

### 注意点

- **アルファチャンネルに対応**しています。透過 PNG / TIFF / GIF は RGBA のまま WebP に保存されます。全画素が不透明な場合はアルファを落として RGB で保存します。
- **WebP は 1 チャンネル 8bit まで**です。16bit・浮動小数点・10bit などの入力は WIC で 8bit に縮小されます。`lossless=true`（`--lossless`）でも 16bit 入力はビット完全一致になりません。8bit 入力のロスレスは可視画素が完全一致します（完全透明画素の下の RGB は `exact=true` のときだけ保持）。
- **最大寸法は 16383×16383 ピクセル**です（WebP / libwebp の仕様上限）。超える画像はエラーになり、出力ファイルは作られません。
- **グレースケール入力は RGB として保存**されます（WebP にグレースケール形式はないため、R=G=B の画素になります）。グレースケール用の GRAY ICC プロファイルは RGB データに適用できないため埋め込まず、`note:` を出して sRGB 扱いにします（RGB プロファイルはそのまま保持）。
- **EXIF の Orientation はタグとしてそのまま保持**し、画素は回転しません。WebP には AVIF の `irot`/`imir` のような独立した回転情報がなく、EXIF Orientation を無視するビューアも多いため、回転情報付きの入力では表示が意図と異なる場合があります。`--no-exif` を付けると Orientation も失われます。
- **IPTC（IIM）は保持しません**。JPEG の APP13 Photoshop IRB、TIFF タグ 34377・33723、PNG の `Raw profile type iptc` から検出した場合は `note:` を出してスキップします（XMP にミラーされた情報は XMP として保持されます）。
- ICC プロファイルを埋め込まない場合（`--no-icc` や元画像に ICC がない場合）は **sRGB** として扱われます（WebP の仕様）。
- ロッシー WebP（VP8）は常に **4:2:0** です。既定では色エッジの滲みを抑えるため `sharp_yuv=true` を有効にしています。さらに画質を優先する場合は `lossless=true` を検討してください。
- アニメーション WebP には対応しません（静止画 1 枚のみ）。GIF 入力は 1 フレーム目だけを使います。
- 入力としての WebP デコードは非対応です（WebP → WebP の再エンコードはできません）。
- PhotoLab のバージョンによって中間ファイルの接尾辞が異なる場合は、`plwebp.ini` の `temp_suffixes` に追加してください（既定: `_DxO`, `_openWith`）。

## WebP の表示・互換性について

- WebP は主要なブラウザ（Chrome / Edge / Firefox / Safari）と多くの画像アプリで表示できます。
- Windows のフォトアプリやエクスプローラーでサムネイル・メタデータを表示するには、WebP 対応コーデック（Microsoft Store の WebP Image Extensions など）が必要な場合があります。
- WebP の ICC プロファイル（ICCP）は主要ブラウザでは色変換に使われますが、ICC を解釈しないアプリでは sRGB として表示されます。
- 広色域・HDR の入力を 8bit WebP にすると階調が失われる場合があります。WebP には HDR 用の色タグ（CICP 相当）はありません。

## コマンドラインでの使い方

```powershell
plwebp.exe [OPTIONS] INPUT [INPUT...]
```

`INPUT` は TIFF（8/16bit など）、PNG（8/16bit）、JPEG、BMP、GIF に対応しています。複数指定でき、1 つが失敗しても残りを処理します。

### オプション一覧

| オプション | 説明 |
|---|---|
| `-q, --quality N` | 0〜100（既定 86、画質とサイズのバランス重視）。ロッシーでは画質（100 でも非可逆。画素ロスレスは `--lossless`）。`--lossless` 時は圧縮の手間（0 = 速い・大きい、100 = 遅い・高圧縮） |
| `--lossless` | ロスレス WebP（VP8L）でエンコード。INI の `lossless=false` を上書き |
| `--lossy` | ロッシー WebP（VP8、4:2:0）でエンコード。INI の `lossless=true` を上書き |
| `-m, --method N` | 速度と圧縮率のバランス 0〜6（大きいほど低速・高圧縮、既定 6 = 圧縮率優先） |
| `--preset NAME` | libwebp プリセット: `default`（既定）、`picture`、`photo`、`drawing`、`icon`、`text` |
| `--sharp-yuv` / `--no-sharp-yuv` | ロッシー時の RGB→YUV 変換を高精度・低速にするかを指定（既定 on。`--lossless` 時は無視） |
| `--exact` / `--no-exact` | 完全透明画素（alpha=0）の下の RGB を保持するか（既定 off）。ロスレスでは出力にも保持し、ロッシーでは透明領域の色クリーンアップを省略する（ロッシー自体は非可逆のまま） |
| `--alpha-quality N` | アルファの品質 0〜100（既定 100 = 可逆）。100 未満でロッシー時のアルファが非可逆になる（`--lossless` 時は無視） |
| `--single-thread` / `--multithread` | libwebp のマルチスレッドエンコードを無効化 / 有効化（既定 有効） |
| `--no-exif` / `--no-icc` / `--no-xmp` | EXIF / ICC / XMP を埋め込まない |
| `-o, --out DIR` | 出力先ディレクトリ（既定: 入力と同じフォルダ） |
| `--suffix STR` | 出力名に付ける接尾辞（既定 `_webp`）。空文字も指定可 |
| `--overwrite` / `--no-overwrite` | 既存出力を上書き（既定）するか、`-1`, `-2` … の別名を付けるか |
| `--delete-temp` / `--keep-temp` | PhotoLab の中間ファイルを削除する（既定）か残すか |
| `--temp-suffix STR` | 中間ファイルとみなす接尾辞を追加（複数指定可） |
| `--config PATH` | `plwebp.ini` の代わりに指定した設定ファイルを読む |
| `--quiet` / `--verbose` | 各ファイルの処理ログを抑える / 詳細を表示する（`note:` は `--quiet` でも表示される） |
| `--no-gui` | エラー時にメッセージボックスを出さない |
| `--no-progress` | 進捗表示を無効にする |
| `--jobs N` | 同時に処理する入力ファイル数（既定 `0` = 自動、`1` = 逐次） |
| `-h, --help` / `--version` | ヘルプ / バージョン表示 |

`-q` はロッシー/ロスレスの切り替えを行いません。INI で `lossless=true` のときにロッシーへ戻すには `--lossy` を、ロスレスに切り替えるには `--lossless` を指定します（`--lossless` と `--lossy` は後勝ち）。

### 終了コード

| コード | 意味 |
|---|---|
| `0` | すべて成功 |
| `1` | 1 つ以上のファイルの処理に失敗（引数エラーを除く） |
| `2` | 引数・設定エラー、入力ファイル未指定 |

### 実行例

```powershell
# 既定設定（lossy VP8、quality 86、method 6、preset default、sharp YUV）
plwebp.exe photo.tif

# 高画質・低速（quality 95、method 6、sharp YUV）
plwebp.exe -q 95 -m 6 --sharp-yuv photo.tif

# 8bit 入力を画素ロスレスで（VP8L）
plwebp.exe --lossless photo.png

# ロスレスで圧縮を最大限に（quality は圧縮の手間）
plwebp.exe --lossless -q 100 photo.png

# 透過 PNG をロスレスで。透明画素の下の RGB も保持
plwebp.exe --lossless --exact logo.png

# 透過 PNG をロッシーで。アルファは可逆のまま（alpha_quality=100）
plwebp.exe -q 85 logo.png

# アルファも含めて小さく（アルファが非可逆になる。ロッシー時のみ）
plwebp.exe --alpha-quality 50 -q 85 logo.png

# グラフィック・スクリーンショット向け（ロスレス＋遅いが高圧縮）
plwebp.exe --lossless -m 6 -q 90 screenshot.png

# PhotoLab の中間ファイルを処理（NZ6_1222_DxO.tif -> NZ6_1222_webp.webp、中間ファイルは削除）
plwebp.exe NZ6_1222_DxO.tif

# 出力先と接尾辞を指定、中間ファイルを残す
plwebp.exe -o D:\Export --suffix "" --keep-temp NZ6_1222_DxO.tif
```

## 出力名

- 既定では、PhotoLab の中間接尾辞（`_DxO` / `_openWith`）を除いた名前に `_webp` を付けた `<名前>_webp.webp` を出力します。
- `元名_DxO.tif` → `元名_webp.webp`
- `元名_openWith.tif` → `元名_webp.webp`
- `--suffix ""` を指定すると `元名.webp` になります。

## トラブルシューティング

| 症状 | 対処 |
|---|---|
| `invalid ...` の引数エラーで終了コード 2 | 値の範囲を確認（`quality` 0〜100、`method` 0〜6、`preset` は default/picture/photo/drawing/icon/text、`alpha_quality` 0〜100） |
| `image dimensions (...) exceed the WebP limit of 16383 pixels per side` | WebP の最大寸法を超えている。画像を縮小してからエクスポートする |
| `high-bit-depth input was reduced to 8 bits` の note が出る | 16bit 以上の入力が 8bit WebP に縮小された。正常動作。ビット完全一致が必要なら 8bit 入力にする（それでも WebP は 8bit まで） |
| `grayscale input is encoded as RGB` の note が出る | WebP にグレースケール形式がないため。画素は R=G=B で保存される |
| `ICC profile is not a valid RGB profile; ICC was skipped` の note が出る | GRAY / CMYK などの非 RGB ICC や壊れた ICC。WEBP は RGB データなのでプロファイルを埋め込まず sRGB 扱いになる |
| `EXIF metadata is malformed; EXIF was skipped` の note が出る | 元画像の EXIF が壊れている。画像本体は保存される |
| `XMP data is too large; XMP was skipped` の note が出る | XMP が 16 MiB を超えている。画像本体は保存される |
| 出力が既存ファイルと置き換わらず `-1` が付いた | 既存出力が他プロセスに開かれているか読み取り専用。既存ファイルを閉じてから再実行するか、`-1` 付きのファイルを使う |
| 途中の TIFF が残っている | エンコードに失敗したか `--keep-temp` / `delete_temp=false` が有効。ログ（`%LOCALAPPDATA%\plwebp\plwebp.log`）を確認 |
| ログを確認したい | `%LOCALAPPDATA%\plwebp\plwebp.log`（2MB を超えると `.old` にローテーション）。`log=false` で無効化 |
| エンコードが遅い（ロスレス） | `quality` を下げる（例: 40）、`method` を下げる（例: 2）、必要なら `--single-thread` ではなく既定のマルチスレッドのままにする |
| 出力ファイルの色がおかしい、回転して見える | 元画像の ICC と EXIF Orientation を確認。WebP の EXIF Orientation はビューアによって無視されることがある。必要なら回転済みの画像を入力する |
