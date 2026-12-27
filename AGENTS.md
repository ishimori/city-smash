# AGENTS.md

> 全エージェント共通の正本（Codex は直接、Claude Code は CLAUDE.md の `@AGENTS.md` インポート経由で読む）

## プロジェクト概要

街を壊し、崩れる様子を角度を変えて楽しむゲーム（仮称 city-smash）。このMac専用で、業務システムのSEONEとは無関係。

- **技術スタック**: Unreal Engine 5.9（`/Users/Shared/Epic Games/UE_5.9`）、Xcode
- **方針と試した記録**: `NOTES.md`（作業の前に必ず読む。起動方法と操作もここ）
- **ドキュメント一覧**: `doc/DOC-MAP.md`

## コマンド

| コマンド | 用途 |
|---------|------|
| `./遊ぶ.command` | ゲームの起動（ダブルクリックでも可、約10秒） |
| `Tools/build.sh` | C++を直したあとのビルド（約8秒） |
| `bash scripts/doc-check.sh` | 文書の整合性チェック（DOC-MAP孤児・リンク切れ・本書の大きさ） |
| `bash scripts/dd-index-gen.sh` | DD索引の再生成 |
| `bash scripts/dd-health.sh` | DDの滞留・閉じ忘れの点検 |

## 試作の開発方針（MVP）

- **速さ**: 利用者が「これは楽しい！」と確信するまでラフ版で作る。画質・抽象化・将来への備えは作り込まない
- **品質**: テストコードは最小限。壊れても気づきにくい計算には書く。ビルドが通っただけで完成とせず、起動して画面で確かめる
- **ラフ版の間の記録**: 1回ごとの試作は `NOTES.md` に数行で残し、DDは必須にしない。DDを作るのは、利用者が頼んだとき、または後戻りしにくい決定（エンジンの変更、作り直しになる構造の変更）のとき
- **確信を得た後**: 画質や街を作り込む段階へ進むときは、方針を見直すDDを起こし、以後はDDを基本にする
- **文書**: `doc/L1/` は要件、`doc/L2/` は基本設計（今どうなっているか）。必要になってから書き、詳細設計書は作らない。理由と経緯はDDに書く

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
