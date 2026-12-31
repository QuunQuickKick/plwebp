# 設定ファイル（`plwebp.ini`）

`plwebp.exe` と同じフォルダにある `plwebp.ini` を起動時に読み込みます。`--config PATH` で別のファイルを指定できます。コマンドライン引数は ini の設定より優先されます（`--lossless` と `--lossy` は後から指定した方が優先）。

書式は `キー=値` の 1 行形式です。`#` または `;` で始まる行はコメント、前後の空白は無視されます。

## 設定項目

### エンコード

| キー | 既定値 | 説明 |
|---|---|---|
| `quality` | `90` | 0〜100。ロッシーでは画質（大きいほど高画質）。既定の 90 は JPEG 品質90相当を目安にした値。`lossless=true` では圧縮の手間（0 = 速いが大きい、100 = 遅いが高圧縮）。100 でもロッシーは非可逆なので、画素ロスレスには `lossless=true` が必要 |
| `lossless` | `false` | `true` でロスレス（VP8L）。8bit 入力は可視画素が完全一致。16bit 以上の入力は 8bit に縮小されるため完全一致にはならない |
| `method` | `4` | 0〜6。速度と圧縮率のバランス（大きいほど低速・高圧縮）。libwebp の `method` をそのまま指定 |
| `preset` | `default` | libwebp プリセット: `default`、`picture`、`photo`、`drawing`、`icon`、`text`。`photo` は屋外写真向け、`picture` は屋内・ポートレート向け、`drawing` は線画向け、`icon` は小さいカラフルな画像向け、`text` は文字画像向け |
| `sharp_yuv` | `true` | `true` でロッシー時の RGB→YUV 変換を高精度・低速にする（色エッジの滲み軽減）。既定で有効。`lossless=true` では無視 |
| `exact` | `false` | `true` で完全透明画素（alpha=0）の下の RGB を保持する。ロスレスでは出力にもそのまま保持し、既定は圧縮優先で破棄。ロッシーでは libwebp による透明領域の色クリーンアップ（透明ブロックの平坦化）を省略する |
| `alpha_quality` | `100` | 0〜100。アルファの品質（100 = 可逆）。100 未満でロッシー時のアルファが非可逆になる。`lossless=true` では無視（VP8L のアルファは常に可逆） |
| `multithread` | `true` | libwebp のマルチスレッドエンコード（`thread_level` の ON/OFF のみ。スレッド数は指定できない）。libwebp 1.6.0 ではロスレス出力は単一スレッドと同一になる |

`-q/--quality` はロッシー/ロスレスを切り替えません。CLI でモードを変える場合は `--lossless` または `--lossy` を使います。

### メタデータ

| キー | 既定値 | 説明 |
|---|---|---|
| `keep_exif` | `true` | EXIF を保持。TIFF はクラシック TIFF の IFD を直接解析し、IFD0 の未知タグ・Rating、ExifIFD / GPS / Interop の全タグ、MakerNote のバイト列を保持する（画像構造タグと IFD1 サムネイルは除く）。BigTIFF・解析失敗時は WIC 再構築にフォールバックして `note:` を出し、上限超過時は MakerNote など大きなタグから省略して `note:` を出す。WebP の EXIF チャンクには `Exif\0\0` を除いた生の TIFF 構造で格納する。壊れた EXIF は警告を出してスキップ。WebP には独立した回転チャンクがないため、`keep_exif=false` では Orientation も失われる |
| `keep_icc` | `true` | ICC プロファイルをそのまま ICCP チャンクへ埋め込む。サイズ（128B〜約 16MiB）、`acsp` 署名、色空間 `RGB ` を検証し、GRAY / CMYK などや不正なプロファイルはスキップして `note:` を出す。ICC を埋め込まない場合は sRGB 扱い |
| `keep_xmp` | `true` | XMP を `XMP ` チャンクへ保持（16 MiB 以下）。PNG は iTXt / tEXt / zTXt の `XML:com.adobe.xmp`（非圧縮・zlib 圧縮）、JPEG は標準 XMP APP1 のみ。Extended XMP は非対応。BMP / GIF は EXIF / XMP を持たない |

### 出力

| キー | 既定値 | 説明 |
|---|---|---|
| `outdir` | 空 | 出力先フォルダ。空 = 入力と同じフォルダ。`%USERPROFILE%` などの環境変数を展開。相対パスは exe のフォルダ基準 |
| `suffix` | `_webp` | 出力名の元名に付ける接尾辞。パス区切り文字やファイル名に使えない文字は不可。空も指定可 |
| `temp_suffixes` | `_DxO, _openWith` | PhotoLab の中間ファイルとみなす接尾辞（カンマ・セミコロン・空白区切り、大文字小文字を区別しない、長いものから一致）。一致したファイルは出力名から接尾辞を除き、成功後に削除する |
| `overwrite` | `true` | 既存出力を上書きする。`false` は `-1`, `-2` … の別名を付ける。`true` でも既存出力がロック／読み取り専用なら別名保存し `note:` を出す。同じ実行内の別入力や生成済み出力とは衝突させず、常に別名へ退避する |
| `delete_temp` | `true` | 中間ファイルをエンコード成功後に削除する |

### 診断

| キー | 既定値 | 説明 |
|---|---|---|
| `log` | `true` | `%LOCALAPPDATA%\plwebp\plwebp.log` に追記（2MB で `.old` にローテーション） |
| `gui_errors` | `true` | コンソールなしで起動された場合（PhotoLab からなど）にエラーをメッセージボックスで表示 |
| `progress` | `true` | 進捗表示。コンソールでは 2 ファイル以上で 1 行バー、コンソールなし＆リダイレクトなしなら小さな進捗ウィンドウ（1 ファイルでも表示）。`--no-progress` / `--quiet` でも無効 |
| `jobs` | `0` | 同時に処理する入力ファイル数。`0` は自動（既定。論理 CPU 数を 1 ファイルあたりのワーカー数で割り、上限 4 と入力件数で制限）、`1` は逐次実行、2 以上は明示指定。`multithread=true` の自動計算では 1 ファイルあたり 2 スレッドとして数える。CLI の `--jobs N` で上書きできる |

不明なキーや不正な値は `config: ...` という警告を出し、その項目だけ無視して続行します。

## おすすめ設定

### 汎用（既定）

```ini
quality=90
lossless=false
method=4
preset=default
sharp_yuv=true
```

写真では 8bit・4:2:0 の VP8 になり、Web 配信や閲覧用途でサイズと画質のバランスが取れます。`sharp_yuv=true` で固定 4:2:0 の色エッジの滲みを抑えます。

### 画質重視（時間をかけてよい場合）

```ini
quality=95
lossless=false
method=6
sharp_yuv=true
```

色エッジの滲みを抑えつつ、JPEG より小さいファイルを狙う設定です。`method=6` はエンコードを遅くします。

### 8bit 素材の画素ロスレス（アーカイブ・グラフィック向け）

```ini
lossless=true
quality=80
method=5
exact=true
```

VP8L で可視画素が完全一致します（`exact=true` なら完全透明画素の下の RGB も保持）。16bit 以上の入力は 8bit に縮小されるため完全一致にはなりません（`note:` が出ます）。

### 透過ロゴ・スクリーンショット向け

```ini
lossless=true
quality=80
method=6
exact=true
```

ロッシーより大きくなりますが、輪郭の滲みやアルファの劣化がなく、テキストや UI のスクリーンショットに適します。

## 圧縮サイズの目安

- ロッシー WebP（VP8）は写真では JPEG より小さくなりやすく、8bit・4:2:0 で広い互換性があります。
- ロスレス WebP（VP8L）は可逆圧縮なので、写真では PNG より小さくなる程度で、元 TIFF よりは大幅に小さくなります。グラフィックやスクリーンショットでは特に効果的です。
- 具体的なサイズは画像の内容・解像度・`quality`・`method`・`preset` に大きく依存します。まずは既定値で試し、必要なら `quality` と `method` を調整してください。

## 制限事項

- **WebP は 8bit のみ**です。16bit 以上の入力は 8bit に縮小されます（完全ロスレスは不可）。
- **最大寸法は 16383×16383 ピクセル**です。超える画像はエラーになります。
- **グレースケールは RGB として保存**されます（WebP にグレースケール形式はない）。GRAY ICC は埋め込まず `note:` を出します。
- **WebP 入力のデコードは非対応**です。入力は TIFF / PNG / JPEG / BMP / GIF（WIC が読める形式）。
- **アニメーション WebP は非対応**（静止画 1 枚のみ）。GIF 入力は 1 フレーム目のみ使用。
- **EXIF Orientation は保持のみ**で画素は回転しません。多くのビューアは WebP の EXIF Orientation を表示に反映しないため、向きは入力側で整えてください。`keep_exif=false` では Orientation も失われます。
- ロッシー WebP は常に 4:2:0 で、4:4:4 のロッシーは選べません。色エッジを厳密に保つにはロスレスを使ってください。
- 広色域 ICC はそのまま埋め込みますが、8bit 化によるバンディングと、ICC 非対応ビューアでは sRGB として表示される制限があります。HDR / PQ 向けのトーンマッピングや CICP 相当のタグはありません。
- 画像サイズは WIC の上限およびキャンバス上限 16383×16383、画素バッファ 2GiB の上限に従います。
