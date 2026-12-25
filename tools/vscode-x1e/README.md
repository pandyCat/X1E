# X1E Development for VS Code

X1E Development は、Windows 版の SHARP X1 エミュレーター「X1E」と連携し、VS Code で X1 向けのゲームやプログラムを新規開発できる拡張機能です。Z80 アセンブリで書いたコードをビルドして起動用ディスクイメージを作成し、X1Ck や X1 turbo model 30 での動作確認とデバッグまで行えます。

同梱サンプルを起点に、PCG によるキャラクター表示や PSG によるサウンドを試しながら、自分のプログラムを作り始められます。

## Windows x64 で導入

1. [Windows x64 用 X1E ZIP をダウンロード](https://github.com/pandyCat/X1E/releases/download/x1e-devenv-win64-v0.0.7/X1E-Windows-x64-devenv-0.0.7.zip)して、任意のフォルダへ展開します。この ZIP は X1E Development 0.0.7 と 0.0.8 に対応しています。[リリースノートと SHA-256](https://github.com/pandyCat/X1E/releases/tag/x1e-devenv-win64-v0.0.7)
2. VS Code の拡張機能ビューで **X1E Development**（`pandycat.x1e-devenv`）をインストールします。Marketplace からインストール済みの場合は、次の設定に進みます。

3. [SjASMPlus](https://github.com/z00m128/sjasmplus/releases) と、使用する機種の IPL・文字 ROM を手元に用意します。VS Code のユーザー設定に以下のパスを指定します。

| 設定 | 指定するファイル |
| --- | --- |
| `x1e.executable` | ZIP から展開した `x1pocket.exe` の絶対パス |
| `x1e.assembler` | `sjasmplus.exe` の絶対パス。PATH 上にあれば既定値の `sjasmplus` を使用できます |
| `x1e.iplRom`、`x1e.fontRom` | X1Ck の 4 KiB IPL ROM、8×8 文字 ROM の絶対パス |
| `x1e.turbo30.iplRom`、`x1e.turbo30.fontRom` | X1 turbo model 30 の 32 KiB IPL/BIOS ROM、8×8 文字 ROM の絶対パス |
| `x1e.turbo30.font16Rom` | model 30 の 8×16 ANK ROM の絶対パス（任意） |

SjASMPlus と ROM は別途用意してください。この Windows ビルドでは MSVC ランタイムを実行ファイルに静的リンクしています。

### サンプルを起動する

**X1E: Build and Run Sample** → **PCG and PSG** → 機種 → **d88** または **2d** を選びます。X1E が IPL 起動し、`X1E SAMPLE BOOT OK` と256字の PCG 一覧を表示します。短い PSG テスト音は一覧の表示時に一度鳴ります。

ディスク生成だけを行う場合は **X1E: Build Sample** を使います。D88 と 2D は両方生成され、保存先は「出力」の **X1E** チャンネルに表示されます。次の起動前に X1E ウィンドウを閉じてください。

### サンプルをデバッグする

1. **X1E: Open Sample Source** → **PCG and PSG** で `boot.asm` を開きます。
2. 4行目の `di` に **F9** でブレークポイントを置きます。
3. **X1E: Debug Sample Source** で機種とディスク形式を選びます。IPL 起動後、`$2000` で停止します。
4. **F11** で1命令ずつ進み、**変数 → CPU** で PC・SP などを確認します。`ld sp,$E000` を実行すると SP が `$E000` になります。

## ライセンス

開発拡張と同梱のサンプルプログラムのソースコードは **MIT** です。同梱の X1E アイコンと PCG 字形データは MIT の対象外です。[拡張の LICENSE](LICENSE.txt)

X1E 本体のコードも MIT です。ブラウザ版の互換ファームウェアは **0BSD** で、『女船長は酔わない』の D88 や画像は MIT の対象外です。

## サンプル一覧

| 選択肢 | ソース | 確認できること | 出力名 |
| --- | --- | --- | --- |
| PCG and PSG | [boot.asm](sample/boot.asm) | 8色 PCG の転送と、PSG のテスト音 | `sample` |
| Multiple PCG Characters (INCBIN) | [pcg-multiple.asm](sample/pcg-multiple.asm) | 書き出したバイナリを読み込み、指定した4文字を登録して表示する | `pcg-multiple` |
| Text VRAM and attributes | [text.asm](sample/text.asm) | 文字コードを `$3000`、文字属性を `$2000` に書き、青・黄・反転表示を使い分ける | `text` |
| Graphics VRAM and color planes | [graphics.asm](sample/graphics.asm) | 青・赤・緑のビットプレーンに同じ座標を書き、7色の帯を描画する | `graphics` |
| Joystick input | [joystick.asm](sample/joystick.asm) | PSG の I/O ポート A から方向とトリガーを読み、押した項目に `*` を表示する | `joystick` |

ジョイスティックの例は、X1E ウィンドウをアクティブにして XInput 対応パッドの方向キーまたは左スティックと A/B を操作します。文字・グラフィック・ジョイスティックの例は [screen.inc](sample/screen.inc) の80桁画面初期化と文字出力を共有します。VS Code 標準デバッガでは、選んだサンプルの本体と、そのサンプルが読み込む `screen.inc` の命令行にブレークポイントを置けます。

## PCG エディタ

1. [sample.x1pcg](sample/sample.x1pcg) を作業先へコピーし、VS Code で開きます。`.x1pcg` ファイルは **X1 PCG Editor** で開きます。
2. **文字一覧**の `00`〜`FF` から文字コードを選び、**カラーパレット**で色を選択して、8×8 のマスをクリックします。文字コードを切り替えて他の字形も編集し、**Ctrl+S** で1つのファイルに保存します。**Ctrl+Z** で編集を元に戻せます。
3. PCG エディタをアクティブにしたまま **X1E: Build and Run Sample** を実行し、**PCG and PSG** を選びます。起動後の一覧では行ラベルがコードの上位桁、列ラベルが下位桁です。たとえば `$7F` は行 `7`・列 `F` です。ビルドにはアクティブな PCG の編集内容を使用し、PCG エディタをアクティブにしていない場合は同梱ファイルを使います。

従来の1字形形式は `$80` に読み込み、編集すると256字の形式で保存します。空の字形はファイル内で省略します。ビルドでは文字コード順に、各字形の8行を青・赤・緑の3バイトずつへ変換して、256字分の6 KiBをディスクに組み込みます。黒は PCG の透明色で、サンプルでは黒い背景が見えます。


### 自作プログラムで PCG を使う

1. PCG エディタで字形を編集し、**PCG バイナリを書き出す…** を押します。コマンドパレットの **X1E: Export PCG Binary** からも書き出せます。保存先は自作ソースと同じフォルダにし、ファイル名を `glyphs.pcg.bin` にします。
2. [pcg-multiple.asm](sample/pcg-multiple.asm) と [pcg-loader.inc](sample/pcg-loader.inc) を同じフォルダにコピーします。`pcg-multiple.asm` を `mycode.asm` に名前変更して使うこともできます。サンプルは `$00`、`$7F`、`$80`、`$FF` の4文字を登録します。表示したい文字コードは `glyph_codes` の表で変更できます。
3. `launch.json` の `program` にコピーしたソースを指定して F5 を押します。X1E の画面では各文字コードのラベルの下に対応する字形が並びます。拡張内で試す場合は **X1E: Build and Run Sample → Multiple PCG Characters (INCBIN)** を選べます。

バイナリは6,144バイトです。文字コード順に24バイトずつ並び、1文字は上から8行、各行は青・赤・緑の順に3バイトです。たとえば `$80` の字形は先頭から `$80 * 24` バイト目にあります。

```asm
    INCLUDE "pcg-loader.inc"
glyph_bank:
    INCBIN "glyphs.pcg.bin"
```

`pcg_begin` は80桁画面と転送用の CRTC 設定を初期化します。`pcg_load_glyph` に **A = 登録する文字コード、HL = 字形の24バイトの先頭**を渡し、必要な文字数だけ呼び出します。`pcg_end` は80桁×25行に戻し、文字・属性 VRAM をクリアします。文字を表示するときは文字 VRAM にコードを書き、対応する属性に `$27` を書いて PCG と3色のビットプレーンを有効にします。

## メモリビューア

1. 導入手順に従い、`x1e.executable` に ZIP から展開した `x1pocket.exe` を指定します。
2. **X1E: Build and Run Sample** で起動し、**X1E: Open Memory Viewer** でパネルを開きます。
3. **Pause** と **Resume** で実行を停止・再開します。操作時の PC とサイクル数が表示されます。
4. `$2000`、`0x2000`、または `message` や `glyph` などのシンボルを入力し、**Read** で最大128バイトを16進数と ASCII で表示します。値は読み取り時点のスナップショットです。シンボルは起動したビルドの SjASMPlus 出力を使用します。

**RAM** は物理 RAM、**CPU map** は IPL ROM の切り替え状態を反映した CPU の読み取り内容です。接続には起動した X1E プロセスの標準入出力パイプを使います。

### ブレークポイントと1命令ステップ

1. **X1E: Build and Debug Sample** を実行し、**PCG and PSG**、機種、ディスク形式を選びます。X1E は IPL の最初の命令の手前で停止し、メモリビューアが開きます。
2. **Breakpoint address or symbol** に `sample_start` または `$2000` を入れ、**Add breakpoint** を押します。**Resume** で IPL から実行し、サンプルの先頭命令 `DI` の手前で停止します。
3. **Step instruction** を押すたびに1命令を実行して停止します。サンプルでは `$2000 → $2001 → $2004 → show_pcg` と PC が変わります。ブレークポイントで停止した直後の **Resume** は、その位置の命令から実行を続けます。
4. 削除するときは、対象のアドレスまたはシンボルを入力して **Remove breakpoint** を押します。設定は起動中の X1E プロセスに保持されます。

PC は停止直後に自動更新されます。停止中に `HALT` を実行したあと、割り込みを受理できない場合は次のステップで停止状態を表示します。

### VS Code 標準デバッガでソース行に停止

1. **X1E: Open Sample Source** で **PCG and PSG** を開き、4行目の `di` の左余白をクリックするか、行上で **F9** を押します。
2. **X1E: Debug Sample Source** で機種とディスク形式を選びます。IPL 起動後、ブレークポイントの命令行が表示されます。
3. **F11** で1命令ずつ進みます。4行目の `di`（`$2000`）から、5行目の `ld sp,$E000`（`$2001`）、6行目の `call show_pcg`（`$2004`）、呼び出し先の `show_pcg`（`$204B`）へ移ります。`call show_pcg` で **F10** を押すと、戻り先の7行目（`$2007`）へ進みます。停止中は「変数」の **CPU** で PC、SP、AF・BC・DE・HL、IX・IY、各8ビットレジスタとサイクル数を確認できます。**Alternate registers and interrupts** には裏レジスタ、I・R、IM、IFF1・IFF2 が表示されます。レジスタ表示には、導入手順の Windows 版 X1E を使います。

ソース行との対応には、起動時に生成した SjASMPlus のリスティングを使用します。命令を出力する行に通常のブレークポイントを置けます。ラベル、コメント、データ定義行のブレークポイントは未検証として表示されます。

## 自作ソースのビルドとデバッグ

ソースを置いたフォルダを VS Code で開き、`.vscode/launch.json` に以下の構成を追加します。例の `mycode.asm` は SjASMPlus でアセンブルでき、`ORG $2000` などで RAM 内の配置先を指定する IPL 起動用プログラムです。

```json
{
  "version": "0.2.0",
  "configurations": [
    {
      "name": "Debug mycode in X1E",
      "type": "x1e",
      "request": "launch",
      "program": "${workspaceFolder}/mycode.asm",
      "model": "x1ck",
      "diskFormat": "d88"
    }
  ]
}
```

- `model` は `x1ck` または `turbo30`、`diskFormat` は `d88` または `2d` です。`program` には絶対パス、ワークスペースからの相対パス、または現在のファイルを使う `${file}` も指定できます。
- F5 のたびにアセンブルし、ソースと同じフォルダの `build/x1e/` に `mycode.d88` と `mycode.2d` を両方生成します。選んだ形式を X1E の FD0 から IPL 起動します。相対パスの `INCLUDE` や `INCBIN` は SjASMPlus で解決します。
- IPL がロードする範囲は `$2000～$DFFF` です。開始位置の既定値は最小の出力アドレスです。先頭にデータがある場合などは、構成に `"entryPoint": "start"` または `"entryPoint": "$4000"` のように指定できます。出力アドレス間の空きはゼロで埋めます。
- 命令行に **F9** でブレークポイントを置き、**F11** でステップし、**変数 → CPU** でレジスタを確認できます。`.asm` が別の言語モードで開く場合は、ステータスバーから **X1E Z80 Assembly** に切り替えてください。インクルードした `.inc` にブレークポイントを置く場合も同じ言語モードを指定できます。

## ソースから拡張を起動・梱包する

リポジトリのルートを VS Code で開き、「実行とデバッグ」の **Run X1E Development Extension** で拡張機能開発ホストを起動できます。開発ホストでは **Debug X1E X1Ck Sample** または **Debug X1E X1 turbo model 30 Sample** の構成も利用できます。

配布用の Windows x64 実行ファイルは、Visual Studio 2022 の C++ ツールでリポジトリのルートからビルドします。

```powershell
cmake -S . -B build/vscode-dist -G "Visual Studio 17 2022" -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build/vscode-dist --config Release --target x1pocket
```

ZIP には `build/vscode-dist/Release/x1pocket.exe`、導入ガイド、リポジトリ直下の `LICENSE` を収録します。Windows x64 用 VSIX は拡張のディレクトリで次を実行して作成します。ローカルで検証するときは、拡張機能ビューの **Install from VSIX…** で作成したファイルを選びます。

```powershell
npx --yes --package=@vscode/vsce@3.6.2 vsce package --target win32-x64 --no-dependencies --no-rewrite-relative-links
```

## main を vscode-devenv に取り込む

X1E リポジトリのルートで `git remote get-url origin` と `git status --short --branch` を実行します。`origin` が `https://github.com/pandyCat/X1E.git` を指し、作業ツリーがクリーンであることを確認してから取り込みます。

```powershell
git switch vscode-devenv
git fetch origin main
git log --oneline HEAD..origin/main
git diff --stat HEAD...origin/main
git merge --no-edit origin/main
```

競合したら `git status` で対象を確認し、両ブランチで必要な変更を残します。解消したファイルを `git add` し、`git diff --cached --check` を通してから `git merge --continue` でマージを完了します。最後に `git status --short --branch` と `git log -1 --oneline` で作業ツリーと取り込み結果を確認します。プッシュは検証結果を確認したうえで、指示があったときに行います。

### Windows Release の CTest

Visual Studio 2022 の C++ 開発環境で、ローカルのテスト用 ROM・メディアを指定して Release の全ターゲットをビルドします。`X1_TEST_ROM_ROOT` は作業用リポジトリと同じ親フォルダにある `x1e/x1_roms` を使う例です。

```powershell
$testRomRoot = (Resolve-Path -LiteralPath '../x1e/x1_roms').Path
cmake -S . -B build/vscode-dist -G "Visual Studio 17 2022" -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DBUILD_TESTING=ON "-DX1_TEST_ROM_ROOT=$testRomRoot"
cmake --build build/vscode-dist --config Release
ctest --test-dir build/vscode-dist -C Release --output-on-failure
```

CTest の合格件数と失敗の有無を記録します。登録されるテストはローカルの ROM・メディアに依存します。`ctest --test-dir build/vscode-dist -C Release -N` で登録内容を確認し、実行できなかった項目があれば記録します。

### VS Code で両機種を確認する

取り込み後のソースから拡張を起動するか、上記の手順で検証用 VSIX を作成してインストールします。`x1e.executable` を今回ビルドした `build/vscode-dist/Release/x1pocket.exe` の絶対パスに設定し、[導入手順](#windows-x64-で導入)に従って SjASMPlus と両機種の IPL・文字 ROM を設定します。

| 機種 | 選ぶディスク形式 |
| --- | --- |
| X1Ck | `d88` |
| X1 turbo model 30 | `2d` |

以下を両方の組み合わせで確認します。

1. **X1E: Build and Run Sample** で **PCG and PSG**、機種、ディスク形式を選びます。X1E が IPL 起動し、`X1E SAMPLE BOOT OK` と PCG 一覧が表示されることを確認します。起動確認後は X1E のウィンドウを閉じます。
2. **X1E: Open Sample Source** で **PCG and PSG** の `boot.asm` を開き、4行目の `di` に **F9** でブレークポイントを置きます。**X1E: Debug Sample Source** で同じ機種と形式を選び、4行目が表示され、PC が `$2000` で停止することを確認します。
3. **F11** を1回ずつ押し、停止行が5行目、6行目に進むことを確認します。**変数 → CPU** で、PC が順に `$2001`、`$2004` となり、`ld sp,$E000` 実行後に SP が `$E000` と表示されることを確認します。

取り込んだ `main` のコミット、CTest の結果、機種ごとの起動とデバッグの結果を記録します。
