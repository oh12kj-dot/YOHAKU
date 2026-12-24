# 保持方針（フォルダー肥大化防止）

`artifacts/`、`build/`、`local-models/`、`local-runtime/` は gitignore 対象で、
gitからは復元できません。この方針はそれらを上限内に保ち、削除を意図的なものにします。

ツール: `py -3 -I tools/clean_yohaku.py inventory|check|prune-artifacts|prune-build`
（標準ライブラリのみ。`py`ランチャーが無い環境では通常の `python` でも可。
削除系は `--apply` を付けたときだけ実際に消し、削除前にmanifestを残します）

## 棚卸し（2026-12-21実測）

| 領域 | 実測 | 扱い |
|---|---|---|
| `local-models/` | 約6.70 GiB（ほぼGemma 4 12Bの重み） | 削除対象にしない。インベントリ記録と異常増加の警告のみ |
| `local-runtime/` | 約1.59 GiB | 同上（削除しない） |
| `artifacts/` | 約0.14 GiB（うち `user-products/` 約67.5 MiB） | 予算2 GiB。超過は `check` がFAIL |
| `build/` | 約0 GiB（この機械には現行リリース `build/windows` が現在不在） | 管理分（`windows`を除く）予算2 GiB。超過はFAIL |
| `.git/` | 約0.87 GiB | 記録のみ（警告は2 GiB超） |
| `apps/ue` のキャッシュ | 現在ほぼ無し | `cleanup-generated.ps1 -IncludeUeCache` が担当（記録のみ） |

## 予算

- `artifacts/`：上限 **2 GiB**（ハード予算。`check` FAIL）
- `build/`：上限 **2 GiB**。ただし現行リリース出力 `build/windows` は保持ピンとして
  予算計算から別扱いし、単独でサイズを記録します（予算FAILの対象ではない）
- `local-models/`：警告のみ、閾値 **10 GiB**（基準6.70 GiBから約+3.3 GiB増加したら警告）
- `local-runtime/`：警告のみ、閾値 **3 GiB**（基準1.59 GiB）
- `.git/`：警告のみ、閾値 **2 GiB**。`apps/ue`キャッシュ合計：警告のみ、閾値 **15 GiB**

予算超過のFAILは、ブートストラップ（保持基準そのものが予算を超えて常時FAIL）にならない範囲で
定期的に測り直します。基準値を変えたらこの文書と `tools/clean_yohaku.py` の定数を同時に更新します。

## 強制（2026-12-21）

予算だけでは再び肥大化するため、次の3点を強制します。

- **セッション開始時**：`check` を実行し、予算FAILを直してから作業に入ります
  （詳細は `AGENTS.md`）。存在しない領域は0として扱うため、フレッシュクローンでもFAILしません。
- **`tools/build-native.ps1` の末尾**：`prune-build --apply --grace-hours 6` を warn-only で実行します
  （失敗してもビルドは失敗扱いにしません）。6時間の猶予は出来たての成果物を守ります。
- **削除プロトコル**：下記の通り、dry-runとmanifestを必須とします。

## 保持ピン（削除対象にしない）

ピンは部分文字列ではなく、**トップレベルの正確な名前**（大文字小文字を区別しない）で指定します。
部分文字列ピンは、似た名前のフォルダーを大量に保持してしまう事故の原因になります
（Racingリポジトリの2026-12-15監査の教訓）。

- `artifacts/user-products/`（利用者の商品データ）
- `artifacts/` 直下の `*.json`（リリース受領書などのreceipt JSON群・出典記録）
- `build/windows/`（現行リリース）
- `build/retention-manifests/`（このツールのmanifest記録先）
- `build/.yohaku-release.lock`（反映時のロックファイル）

これらの中身は削除も移動もしません。ピン留めを外すときはこの文書と
`tools/clean_yohaku.py` のピン集合を同時に更新し、理由をここに残します。

## ツールの分担

- `tools/cleanup-generated.ps1`（既存）：**世代管理**。`artifacts/native-validation-<guid>`、
  `*-pending-verify`、`build/native-validation/<runId>`、`build/*_before_*`、
  `*-release-pending-*`、`*-release-failed-*`、`*-pending`、`*-validation`、各種 `-symbols`、
  `build/native-scratch/<runId>` について最新世代を残し、旧世代を削除します（dry-run既定）。
  UEキャッシュは `-IncludeUeCache` 時のみ、エディター終了確認付きで対象にします。
- `tools/clean_yohaku.py`（新規）：**全体予算**。`check`（予算超過FAIL）、`inventory`、
  `prune-artifacts`、`prune-build`。pruneは予算超過時に古い順（最終更新が古い順）に
  予算内へ戻るまで削除し、ps1が担当する世代ファミリーと保持ピンは対象外です。
  世代ファミリーだけが肥大化している場合は `cleanup-generated.ps1 -Apply` を使います。

## 削除プロトコル

1. `inventory` で領域サイズと各トップレベルの分類（`KEEP-PINNED` / `PS1-OWNED` / `CANDIDATE`）を確認します。
2. `prune-artifacts` / `prune-build` は **dry-runが既定**です。まずdry-runで候補と削減量を確認します。
3. `--apply` は削除前にmanifest（ファイル一覧とサイズ、exe/dll/pak/utoc/ucasのSHA-256）を
   `build/retention-manifests/<日時>-prune-*/manifest.json` に書き、書けなければ中止します。
   保全領域（manifest記録先）は常に `build/` 配下です。
4. 削除直前に各候補を再検証します（ピンでないこと、ワークスペース内であること、リンクでないこと、
   git追跡下でないこと）。manifest作成中に昇格された現行リリース等はここで保護されます。
5. 候補はトップレベル単位のみです。直近 `--grace-hours`（既定6時間）以内に更新されたものと、
   10 MiB未満の小さいものは自動削除しません。リリースロック（`build/.yohaku-release.lock`）が
   保持されている間はprune自体を実行しません。
6. フォルダー内のjunction／シンボリックリンクは、削除前にリンク自体だけを取り除きます
   （リンク先の実データは残ります）。なおCPython 3.14ではjunctionは `is_symlink()` で検出できないため、
   ツールは `is_junction()` も併用しています。

テスト（実ディレクトリを消しません）:
`py -3 -I -B -m unittest discover -s tools -p test_clean_yohaku.py -v`
および通常のPython検証 `tools/test-python.ps1`（`tools/test_*.py` を自動発見します）。
