# Nut Launcher

Xfce 4.20 用の Spotlight 風ランチャー(xfce4-panel プラグイン)。C + GTK3 製で、追加ランタイム依存なし。

## ビルド / インストール

```sh
make
sudo make install          # /usr/lib/x86_64-linux-gnu/xfce4/panel/plugins と /usr/share/xfce4/panel/plugins に配置
```

パネルを右クリック →「パネル」→「新しいアイテムを追加」→「Nut Launcher」。
初回追加時に `Super+Space` が自動登録されます(既に使われていれば登録しません)。変更はプラグインの「プロパティ」から。
パネルアイコンの色(自動 / 白 / 黒)と背景の不透明度(30〜100%、既定 85%)もプロパティで変更できます。

アンインストール: パネルからアイテムを削除(ショートカットも削除されます)→ `sudo make uninstall`

## 使い方

| 入力 | 動作 |
|---|---|
| 文字列 | アプリ(日本語名・英語名・キーワード・ひらがな/カタカナ同一視)、ホーム内ファイル、システム操作 |
| `1+2*3`, `sqrt(2)`, `=pi` | 計算。Enter で結果をクリップボードへ |
| `example.com` | URL を開く |
| `>コマンド` | シェルコマンド実行(Shift+Enter で端末内) |
| `?語句` | Web 検索 |
| `~/` `/` | パス補完(Tab で補完) |

キー: ↑↓ / Tab / Ctrl+N,P で選択、Enter 実行、Alt+1〜9 直接実行、Ctrl+Enter 親フォルダを開く、Esc 閉じる。
よく起動するアプリほど上位に来ます(`~/.local/share/nut-launcher/usage.ini`)。

## 構成

- `src/plugin.c` パネルボタン・設定ダイアログ・ホットキー登録(xfconf `xfce4-keyboard-shortcuts` に `xfce4-panel --plugin-event=nut-launcher:popup:bool:true` を登録)
- `src/launcher.c` ポップアップ UI
- `src/apps.c` `.desktop` キャッシュ(GAppInfoMonitor で変更時のみ再構築)
- `src/files.c` ホーム以下の索引をワーカースレッドで構築(隠し・node_modules・vendor 等は除外、15 分で失効)
- `src/calc.c` 計算式パーサ、`src/match.c` 正規化とスコアリング、`src/history.c` 起動履歴

プラグインは外部プロセス(`X-XFCE-Internal=false`)で動作するため、万一落ちてもパネル本体は巻き込みません。

`./nut-launcher-test` でパネル無しで UI を起動、`./nut-launcher-test -q 語句...` で検索結果と所要時間を表示します。
