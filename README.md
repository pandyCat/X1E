# X1E

X1Eは、シャープ X1シリーズの個人開発の非公式エミュレータです。他のX1エミュレータからforkせず、ゼロから実装を開始するプロジェクトとして立ち上げています。**ゲームパッド付きのAndroid、特にAyn Thorなど2画面の機種で遊びやすくするのに主眼を置いています**。Windows版とAndroid版でC++のエミュレーションコアを共有しています。両プラットフォームでX1Ck（CZ-804C）とX1 turbo model 30（CZ-852C）を切り替えて使えます。

- AYN Thorでは、内蔵下画面にメディア情報とタッチキーを表示します。クイックキーのSpaceの下にEscがあり、QWERTYの最下段でSpace・Return・Backspaceを入力できます。Retroid Pocket 5では本体の一画面で動作します。
- Android版は、起動画面でGitHub Releasesの更新を確認し、アプリから新版をダウンロードして上書きインストールできます。

<p>
  <img src="docs/images/x1e_on_vert.png" width="360" alt="シャープX1を思わせる赤い筐体のAYANEO POCKET VERTでX1Eを動かしている写真"><br>
  <em>X1E on AYANEO POCKET VERT</em>
</p>

利用には対応するROMと、起動するディスクまたはテープのイメージが必要です。
Android版では、起動時やフォルダを選んだ直後に「指定フォルダ内をチェック中…」と表示されます。検索が終わると、ROMセットと起動メディアを選べるようになります。

**Windows版・Android版では、X1CkとX1 turbo model 30の両方が第1水準漢字ROMに対応しています。** Windows版では `--kanji-dir` で漢字ROM4本のフォルダを指定し、Android版では4本をIPL ROMと文字ROMと同じフォルダに置いて、**（漢字ROM）** が付いたROMセットを選びます。**X1 turbo model 30は、Windows版で第2水準漢字ROMの追加にも対応しています。**

## ライセンス

- X1E 本体と VS Code 開発拡張のソースコードは、同梱のサンプルプログラムのソースを含めて **MIT** です。[LICENSE](LICENSE)
- `web/demo/firmware/` の互換ファームウェアは **0BSD** です。[互換ファームウェアの LICENSE](web/demo/firmware/LICENSE.txt)
- 『女船長は酔わない』の配布 D88、原画・スクリーンショットなどのゲーム画像は **MIT の対象外**です。プロジェクトの写真・動画・アイコンなどの非コード資産も、MIT の対象外です。

## VS Code 開発拡張（Windows x64）

X1E Development では、X1Ck と X1 turbo model 30 向けの Z80 ソースをアセンブルし、D88・2D の生成、X1E での起動、ソース行デバッグができます。

- [Visual Studio Marketplace で X1E Development を入手](https://marketplace.visualstudio.com/items?itemName=pandycat.x1e-devenv)
- [デバッグ対応の Windows x64 版 X1E をダウンロード](https://github.com/pandyCat/X1E/releases/download/x1e-devenv-win64-v0.0.7/X1E-Windows-x64-devenv-0.0.7.zip)

ZIP を展開し、VS Code の設定 `x1e.executable` に `x1pocket.exe` のパスを指定します。SjASMPlus と使用する機種の ROM の設定、サンプルの起動手順は Marketplace の拡張ページにあります。

サンプルの起動とデバッグは、[拡張の導入手順](tools/vscode-x1e/README.md#windows-x64-で導入)も参照してください。

## X1Eを使って新作X1Ck向けゲームを作ってみました

[女船長は酔わない](games/isana-x1/README.md)は、女船長イサナと乾杯札で競うX1Ck用の一人用ゲームです。配布ページからD88を入手でき、画面写真と遊び方も確認できます。

- **漢字ROMなし（通常版）**は、X1CkのIPL ROMと通常の文字ROMで起動できます。[通常版D88](games/isana-x1/Isana-X1.d88)
- **漢字ROMあり（漢字ROM版）**は、第1水準漢字ROMで対戦画面と決着画面の日本語を描画します。[漢字ROM版のリリース](https://github.com/pandyCat/X1E/releases/tag/isana-x1-kanji-v1.0.0) · [漢字ROM版の起動手順](games/isana-x1/README.md#漢字rom版)

### X1Eデモ

[X1Eデモをブラウザで開く](https://pandycat.github.io/X1E/)と、自作タイトル『女船長は酔わない』を遊びながら、ブラウザ上でX1Eコアの動作を試せます。互換IPLと自作フォントを使用しており、実機BIOSは含まれていません。

デモは [`web/demo/`](web/demo/) で管理します。汎用Web版は独立した入口とビルドターゲットで開発し、エミュレーションコアを共有します。

ローカルでビルドするには、Emscripten SDKを有効にしたシェルでCMake、Ninja、Python、SjASMPlusを使います。SjASMPlusをPATHに追加するか、CMakeの設定時に `-DX1_WEB_SJASMPLUS=<sjasmplusのパス>` を指定してください。

```powershell
emcmake cmake -S . -B build/wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build/wasm --target x1e_web_demo
python -m http.server 8765 --bind 127.0.0.1 --directory build/wasm/web/site
```

[ローカルのデモ](http://127.0.0.1:8765/)でも通常版 `Isana-X1.d88` が自動起動します。矢印キーの左右と **Z**（A）、**X**（B）、または画面上のボタンで操作します。音声は最初の操作で有効になります。

互換IPLはX1CkでのIsana通常版の起動を対象とし、8×8の文字フォントはゲームの英数字と記号を収録しています。[内蔵ファームウェアのライセンス](web/demo/firmware/LICENSE.txt)

### 汎用ブラウザ版

[汎用ブラウザ版を開く](https://pandycat.github.io/X1E/browser/)と、X1Ck（CZ-804C）またはX1 turbo model 30（CZ-852C）を選び、手元のメディアを2枠まで指定して **IPLから起動** できます。初期値はX1Ckで、機種の選択は次の起動時に適用します。単体の2D D88とべた形式の `.2d` は、メディア1がFD0、メディア2がFD1です。X1CkではシャープX1のTAPEヘッダーを持つ `.tap` をどちらか1枠に指定でき、CMTに装着します。両方を選んだ場合はメディア1から起動します。

起動には内蔵の互換IPLと自作フォントを使います。**汎用ブラウザ版は、X1CkとX1 turbo model 30のどちらも漢字ROMに未対応です。** 互換IPLで起動できるソフトと、内蔵フォントで表示できる文字には範囲があります。選択したファイルはブラウザのメモリで読み込み、アップロードされません。フロッピーは読み取り専用で装着します。入力はゲーム画面にフォーカスを置き、ジョイスティックかX1キーボードを選んで操作します。

X1 turbo model 30でも互換IPLから2Dディスクを起動できます。起動後に実機のturbo BIOSルーチンを呼び出すソフト（HuBASIC CZ-8FB02など）は現状の互換IPLでは動作しません。

**FDを高速読み込み**は両機種、**カセットを高速読み込み**はX1Ckで使えます。ページを開いたときはFDがオフ、カセットがオンです。起動前やプレイ中に個別に設定でき、読み込みが終わると通常速度に戻ります。

ローカルでは、デモと同じEmscripten環境で汎用ブラウザ版をビルドできます。

```powershell
cmake --build build/wasm --target x1e_web
python -m http.server 8766 --bind 127.0.0.1 --directory build/wasm/web/browser-site
```

## 主な機能

### カセットテープとFDDの読み込み高速化

Windows版とAndroid版では、起動やデータ読み込みの待ち時間を短縮できます。フロッピーディスク（2D D88・`.2d`）はX1CkとX1 turbo model 30、カセットテープ（`.tap`）はX1Ckで高速化できます。

高速化は対応する起動・読み込み処理の間だけ働き、その後は通常の実行速度に戻ります。Android版では、起動画面やプレイ中のX1メニューから高速化を切り替えられます。X1Ckでは、FDDとカセットを個別に設定できます。

### ゲームパッドへのキー割り当てとアシスト（Android）

X1のキーボードのキーを、ゲームパッドのボタン、十字キー、左スティックに割り当てられます。たとえば、X1のカーソルキーを十字キーに、EnterをAボタンに割り当てられます。設定は機種と起動メディアごとに保存されます。

**十字キーの割り当て**では、ジョイスティック設定に連動、テンキー 2・4・6・8、カーソルキー、個別に割り当ての4種類から選べます。テンキーとカーソルキーは4方向を一括で設定でき、個別の割り当ては切り替えても保存されます。ジョイスティックを使う設定では、左スティックとA/Bをジョイスティックに使いながら十字キーにキーボードのキーを割り当てられます。

X1メニューの **キーアサイン** から使える **キーアサインアシスト** は、プレイ中の入力処理を観測して、操作に使われるキーの候補を表示します。候補からキーを選んで、割り当てるボタンや方向を指定できます。手動での割り当てや、場面が変わったときのアシストの再実行もできます。

https://github.com/user-attachments/assets/e7c300c8-26bd-467c-aebb-fc064c7c6687

[キーアサインアシストの使い方（元のMP4・約21秒）](docs/videos/how_to_use_assign_assistance_720.mp4)

### ステートセーブ・ロード（Android）

プレイ中のX1メニューから **ステートセーブ** を選ぶと、その時点の状態を保存できます。機種と起動メディアごとに4つの保存スロットがあり、**ステートロード** で保存した場面から再開できます。保存時と同じ機種・ROM・メディア構成を選べば、アプリを開き直したあとも起動画面から復元できます。
