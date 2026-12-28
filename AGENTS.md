# AGENTS.md

> 全エージェント共通の正本（Codex は直接、Claude Code は CLAUDE.md の `@AGENTS.md` インポート経由で読む）

## プロジェクト概要

街を壊し、崩れる様子を角度を変えて楽しむゲーム（仮称 city-smash）。このMac専用で、業務システムのSEONEとは無関係。

- **技術スタック**: Unreal Engine 5.9（`/Users/Shared/Epic Games/UE_5.9`）、Xcode
- **遊び方と操作**: `README.md`
- **方針と試した記録**: `NOTES.md`（作業の前に必ず読む）
- **ドキュメント一覧**: `doc/DOC-MAP.md`

## 今の状態（2026-12-28、ここで一区切り）

- `NOTES.md` の5つの段は終わり、30発勝負、5つの武器、8種類の街、昼夜、見直しまで遊べる
- 直前の作業は突撃戦車（DD-020、確認待ち）。利用者の感想をまだ聞いていない
- 再開するときは、まず突撃戦車の感想を聞く。次の候補はドローン（ヘリから放つと、自分で狙って攻撃する）
- 分かっていないこと: 約200棟を壊し続ける測定で、3回に1回だけ画面が約1秒止まった（DD-020のログ）

## コマンド

| コマンド | 用途 |
|---------|------|
| `./遊ぶ.command` | ゲームの起動（ダブルクリックでも可、約12〜16秒） |
| `Tools/build.sh` | C++を直したあとのビルド（約8秒） |
| `Tools/perf.sh` | 重さと酔いが上限内かの確認（約35秒、単独で実行） |
| `Tools/make_assets.sh` | 素材（窓・土煙・炎）を作るPythonを直したあとの作り直し（約10秒） |
| `bash scripts/doc-check.sh` | 文書の整合性チェック（DOC-MAP孤児・リンク切れ・本書の大きさ） |
| `bash scripts/dd-index-gen.sh` | DD索引の再生成 |
| `bash scripts/dd-health.sh` | DDの滞留・閉じ忘れの点検 |

## 開発方針（作り込み段階、DD-001で決定）

- **進め方**: 1つの変更ごとに1つのDDにし、遊んだ感想を聞いてから次へ進む。次のものを先に作らない
- **守る上限**: `doc/L1/requirements.md` の重さ・酔い・試す速さを割ったら、先へ進まずに直す
- **品質**: テストコードは最小限。壊れても気づきにくい計算には書く。ビルドが通っただけで完成とせず、起動して画面で確かめる
- **変えないこと**: 壊れ方の計算と、矢印キーとマウスだけの操作（マウスだけでも遊べる。DD-015）。外の素材を使うときは先に利用者へ聞く
- **文書**: `doc/L1/` は要件、`doc/L2/` は基本設計（今どうなっているか）。必要になってから書き、詳細設計書は作らない。理由と経緯はDDに書く

## コードの地図（`Source/CitySmash/`）

| ファイル | 受け持ち |
|---------|---------|
| `SmashGame` | ゲーム本体。ヘリの操作と視点、武器、巻き込み、自動確認 |
| `Tower` | ビル1棟の作りと壊れ方の計算、`Tuning.ini` の読み込み（`FTuning`） |
| `TowerLight.cpp` | 軽い崩れ方（たくさん崩れても重くしない）と、溶ける動き |
| `Landmark.cpp` | 目玉の建物の形と崩れ方 |
| `Layout`、`City.h` | 街の並び（番号から決まる）、坂と海の地形 |
| `Street`、`Dust` | 車・木・街灯、土煙・炎・火花 |
| `Tank.cpp`、`TankModel.cpp` | 突撃戦車の動き、形 |
| `ScoreBoard` | 点数、弾、武器の一覧、画面のボタン |
| `Replay` | 崩れる場面の見直し |
| `Shapes`、`SmashSound` | 形と音をコードで作る道具 |

`Content/` の素材は `Tools/make_*.py` から作る。`Content/` を直接編集しない。

## 画面で確かめる

操作の台本を渡すと、自動で遊んで撮影し、最後の撮影の後に終了する。次の例は、夜の街でビルを1回撃ち、2枚撮る。

```bash
./遊ぶ.command -Free -City=6 -Hour=2 -nosound -UseFixedTimeStep -FPS=60 -ShotDir=/tmp/city-smash -Shots=4,8 "-Keys=2,CurX,0.5;2,CurY,0.45;2.1,LeftMouseButton,1;2.2,LeftMouseButton,0;"
```

- `-Keys` は「秒,キー,値」の並び。`CurX`・`CurY` はカーソルの位置（画面の幅と高さを1とする）、キーは1で押す・0で離す
- `-City` は街の番号（1〜。同じ番号なら同じ街）、`-Hour` は0=昼・1=夕暮れ・2=夜、`-Free` は撃ち放題
- `-UseFixedTimeStep -FPS=60` は撮影用。重さを測るときは付けない
- ログは `~/Library/Logs/CitySmash/CitySmash.log`。このゲームの記録は `SMASH` で始まる
- 同じ台本でも、崩れ方と点数は毎回少しばらつく。前後を比べるときは、何回か走らせる

## 気をつけること

- **利用者の点数の記録を守る**: `Saved/Score.txt` と `Saved/ScoreWide.txt` は消さない・書き換えない。`-Keys` か `-Shots` を付ければ保存されない。保存を試すときは `-ScoreFile=` で別のファイルを使う
- **利用者が遊んでいることがある**: 止めてよいのは自分が起動したものだけ。重さを測る前に、ほかのゲームが動いていないか確かめる
- `Tuning.ini` の値は、`Tower.h` の `FTuning` に書いた値より優先される。両方を直す
- `Tools/build.sh` と `Tools/make_assets.sh` は同時に動かさない
- 視点を勝手に動かす、画面を揺らす、画面全体を光らせる変更は入れない（利用者が画面酔いした）

## DD設定

- **DDフォルダ**: `doc/DD/` / **アーカイブ**: `doc/archived/DD/` / **テンプレート**: `doc/templates/dd_template.md`
- **パス設定**: ルート直下の `.dd-config`（上の実パスと常に一致させる）
- **ステータス**: 固定6種（検討中/進行中/確認待ち/保留/見送り/完了）+ 補足列。語彙ルール: `doc/templates/guides.md` §3
- **スキル**: `/dd new|list|log|archive|search|rebuild-index|health`（Claude Code: `.claude/skills/` / Codex: `.agents/skills/` — 同一内容のミラー）
- **検証**: 変えた範囲だけを確かめる。全件の見張り: なし
- **レビュー**: DDタスクに組み込まない — 完了報告を見た人間が都度指示（`doc/templates/guides.md` §10）
- **コミット**: DDの作業は `DD-{番号}: 概要`。stage は対象ファイルを明示し、`git add -A` は使わない。大きな素材は採用した最終版だけを入れる。pushは頼まれたときだけ

## ドキュメント更新義務

- `doc/` に文書を追加・移動したら `doc/DOC-MAP.md` も更新する（DDは載せない。自動生成の索引が持つ）
- DD-INDEX.md・DD-INDEX-done.md は直接編集せず、`bash scripts/dd-index-gen.sh` で再生成する
