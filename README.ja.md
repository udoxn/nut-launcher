# Nut Launcher

![コマンド一覧を表示した Nut Launcher](screenshots/preview.png)

[English](README.md) | 日本語

Xfce パネル用の Spotlight 風ランチャーです。ショートカットを押すと画面中央に検索ボックスが現れ、アプリの起動、ウィンドウの切り替え、ファイルを開く、計算、コマンド実行、クリップボード履歴、タイマーをまとめて扱えます。

C と GTK 3 で書かれた xfce4-panel プラグインです。Xfce 以外の実行時依存はなく、別プロセスで動作するため、万一落ちてもパネル本体は巻き込みません。

- 対象: X11 上の Xfce 4.20(Debian 13 で開発)
- 言語: 英語・日本語(システムの言語設定に従うか、プロパティで選択)

## ビルドとインストール

ビルドに必要なパッケージ(Debian / Ubuntu):

```sh
sudo apt install build-essential pkgconf gettext \
  libxfce4panel-2.0-dev libxfce4util-dev libxfconf-0-dev libgtk-3-dev libx11-dev
```

```sh
make
sudo make install
xfce4-panel -r        # インストール済みのものを更新するときのみ
```

パネルを右クリック →「パネル」→「新しいアイテムを追加」→「**Nut Launcher**」。

初回追加時に **Super+Space** がショートカットとして登録されます(既に使われていれば登録しません)。変更はプラグインの「プロパティ」から行えます(検索欄の右端の歯車ボタンからも開けます)。言語、パネルアイコンの色(自動 / 白 / 黒)、ランチャーのテーマ(デスクトップに合わせる / ライト / ダーク)、背景の不透明度、Web 検索エンジンなどもここで設定できます。

アンインストールは、パネルからアイテムを削除(ショートカットも削除されます)してから `sudo make uninstall` を実行します。

## 使い方

ランチャーで `?` と入力すると、機能の一覧がよく使うものから順に 1 行ずつ出ます(スクロールでき、Alt+1〜9 で先頭 9 行を選べます)。一覧の行で Enter を押すと、そのコマンドが入力欄に入って使い方の例が出ます。そのとき使えるキーは一覧の下に表示されます。

| 入力 | 動作 |
|---|---|
| 文字列 | アプリ、開いているウィンドウ、ホーム内のファイル、システム操作(画面のロック、セッションのダイアログからのログアウト・再起動・シャットダウン・サスペンド) |
| `1+2*3`, `sqrt(2)`, `=pi` | 計算。Enter で結果をコピー |
| `example.com` | URL を開く |
| `>コマンド` | シェルコマンドを裏で実行し、失敗したら通知(Shift+Enter で端末内で実行) |
| `?語句` | Web 検索 |
| `gh 語句`, `yt 語句`, `man ls` | クイックリンク: サイト内検索やコマンド実行を自分のキーワードで呼び出す。`links` で一覧 |
| `~/`, `/` | パスを開く(Tab で補完) |
| `t 5m`, `t 1h30m 会議`, `t 3分 カップ麺`, `t 15:30` | タイマー開始(同時に5つまで)。数字だけなら分。`t ` だけで実行中の一覧、Enter で取消 |
| `e 語句` | 絵文字を名前やキーワードで検索(`e 笑`、`e ハート`、`e fire`)。Enter でコピー、`e ` だけでよく使う絵文字 |
| `cb 語句` | クリップボード履歴を検索。Enter でコピー、Shift+Delete で履歴から削除 |

キー: ↑↓ / Tab / Ctrl+N,P で選択、Enter で実行、Alt+1〜9 で直接実行、Ctrl+Enter でファイルのあるフォルダを開く、Esc で閉じる。

よく起動するアプリほど上位に来ます(`~/.local/share/nut-launcher/usage.ini`)。アプリ名は日本語名でも英語名でも一致し、ひらがなとカタカナは同一視します。

### ウィンドウ

開いているウィンドウも通常の検索結果に出ます(タイトルと WM_CLASS で一致)。Enter でそのウィンドウを前面に出し、別のワークスペースにあれば移動します。

### クイックリンク

自分で決めたキーワードで、`gh nut-launcher` なら GitHub を検索、`man ls` なら端末でマニュアルを開く、といった呼び出しができます。それぞれ URL かコマンドで、`%s` がキーワードに続けて入力した語句に置き換わります(URL ではエンコード、コマンドでは引用符で囲んだ 1 つの引数として渡します)。`%s` が無ければキーワードだけで開きます。キーワードやリンクの名前を入力すると、通常の検索結果にも候補として出ます。設定の「クイックリンクを編集…」で追加・変更・削除できます(`t`・`e`・`cb`・`links` など組み込みコマンドのキーワードは使えません)。`links` と入力すると一覧が見られます。保存先は `~/.config/nut-launcher/quicklinks.ini` で、変更するまでは GitHub・YouTube・Wikipedia・Debian パッケージ・`man` が例として入っています。

### タイマー

実行中のタイマーごとに、画面右上へ小さなウィンドウが下向きに並び、残り時間と一時停止/再開・削除のボタンを表示します。ウィンドウはキーボードのフォーカスを奪わず、ランチャーのテーマに従います。終了するとデスクトップ通知と音で知らせます。一時停止の状態も保存されます。終了時刻を実時間で管理するのでサスペンドを挟んでも正確で、`~/.local/share/nut-launcher/timers.ini` に保存されるためパネルを再起動しても続きます。

### 絵文字

名前とキーワードは、システムにある IBus の絵文字辞書(`ibus-data`)から読み込みます。表示言語と英語の両方で検索できるので、`e 猫` でも `e cat` でも見つかります。IBus が無い環境では Unicode の `emoji-test.txt`(`unicode-data`、英語名)を使います。データは初めて使うときに読み込み、10 分使わなければメモリから解放します。

### クリップボード履歴

メモリ上のみで保持します(最大 200 件、ディスクには保存しません)。パスワードマネージャーが `x-kde-passwordManagerHint` を付けてコピーした内容は、clipman などのクリップボードマネージャーが後から再提供した場合も含めて記録しません。プロパティで無効にできます。

## ソース構成

- `src/plugin.c` パネルボタン・設定ダイアログ・ショートカット登録(xfconf `xfce4-keyboard-shortcuts` に `xfce4-panel --plugin-event=nut-launcher:popup:bool:true` を登録)
- `src/launcher.c` ポップアップ画面
- `src/apps.c` `.desktop` アプリのキャッシュ(変更時のみ再構築)
- `src/files.c` ホームフォルダの索引をワーカースレッドで構築(隠しフォルダ・`node_modules`・`vendor` などは除外)
- `src/windows.c` EWMH によるウィンドウ一覧と切り替え(Xlib のみ使用)
- `src/clip.c` クリップボード履歴
- `src/emoji.c` 絵文字検索(IBus の `.dict` を GVariant として直接読み込み、libibus は不使用)
- `src/timer.c` タイマー(通知は org.freedesktop.Notifications を GDBus で呼び出し)、`src/timerwin.c` タイマーのウィンドウ
- `src/cmd.c` シェルコマンドの実行と失敗の通知
- `src/links.c` クイックリンク、`src/linkedit.c` その編集画面
- `src/calc.c` 計算式パーサ、`src/match.c` 文字列の正規化とスコアリング、`src/history.c` 起動回数
- `po/` 翻訳

`./nut-launcher-test` でパネル無しでポップアップを起動、`./nut-launcher-test -q 語句…` で検索結果と所要時間を表示します。インストール前のビルドで翻訳を使うには `NUT_LOCALEDIR=po/locale` を付けて実行します。

## テスト

```sh
make check                    # 単体テスト(AddressSanitizer/UBSan 付きでビルド)
make check-ui                 # 画面・クリップボード・ウィンドウのテスト(仮想ディスプレイ)
make fuzz                     # 入力の解析処理を60秒間ファジング
make fuzz FUZZ_SECONDS=600
```

`tests/test-core.c` は電卓・タイマーの入力解析・文字列の正規化と照合・絵文字の並び順・ファイルとアプリの検索・使用履歴・タイマー・シェルコマンド(失敗の検出、デーモン、端末での実行)をテストします(`ibus-data` が無い環境では絵文字のテストはスキップ)。`tests/test-ui.c` は仮想の X サーバー上で実際の画面を操作します(コンポジットあり・なしの両方)。`xvfb`・`xfwm4`・`dbus-daemon` が必要で、普段の画面・クリップボード・設定には影響しません。`tests/fuzz-parsers.c` は入力文字列が通る処理すべてにランダムな入力を与えます。`clang` があれば libFuzzer を、無ければ内蔵の簡易ドライバを使います。クラッシュした入力は `build/fuzz-crash-*` に保存され、`build/fuzz-parsers <ファイル>` で再現できます。

## 翻訳

翻訳には gettext を使っています。言語を追加する手順(例: ドイツ語):

```sh
make pot                                 # ソースから po/nut-launcher.pot を生成
msginit -i po/nut-launcher.pot -l de -o po/de.po
echo de >> po/LINGUAS
```

ソースの文言を変更したら、`make update-po` ですべての `.po` を更新します。`po/LINGUAS` に載っている言語は、プロパティの「言語」に自動で並びます。

「言語」の設定はプラグイン自身のプロセスにだけ効きます(`$LANGUAGE` を使用)。ランチャーから起動したアプリは、普段の言語のまま起動します。

## ライセンス

GPL-2.0-or-later。詳細は [LICENSE](LICENSE) を参照してください。

Spotlight は Apple Inc. の商標です。本プロジェクトは Apple Inc. とは関係がなく、承認や支援を受けたものでもありません。
