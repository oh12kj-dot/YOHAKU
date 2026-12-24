# YOHAKU エージェント向け指示

## セッション開始時チェック（必須）

作業を始める前に、リポジトリ直下で次を実行し、**FAILを直してから**着手すること。

```powershell
py -3 -I tools/clean_yohaku.py check
```

- `check` は `artifacts/` と `build/`（現行リリース `build/windows` を除く）の
  ハード予算（各2 GiB）超過でFAILします。FAILしたら、まずdry-runで候補を確認します。
  - 予算超過のprune: `py -3 -I tools/clean_yohaku.py prune-artifacts` / `prune-build`
    （実際に消すのは `--apply` を付けたときだけ。削除前にmanifestが `build/retention-manifests/` へ残ります）
  - 世代ファミリーの整理: `tools/cleanup-generated.ps1`（dry-run既定、世代ごとに最新を保持）
- WARN（`local-models/`・`local-runtime/` の異常増加など）は作業を止めませんが、
  原因らしきものがあれば報告に含めること。
- 領域が存在しない場合は0として扱われます（フレッシュクローンでもFAILしません）。

## 保持方針

予算・保持ピン・削除プロトコルは `docs/retention.md` が正です。要点:

- **削除・移動禁止**: `local-models/`、`local-runtime/`、`artifacts/user-products/`、
  `artifacts/` 直下のreceipt JSON群、`build/windows`（現行リリース）
- 生成物の世代管理は `tools/cleanup-generated.ps1`、全体予算とFAIL判定は
  `tools/clean_yohaku.py` が担当します。重複して消さないこと。
- 削除はdry-run→確認→`--apply`（manifest付き）の順序を守ること。
  保全領域（manifest等）は `build/` 配下に置くこと。
- `tools/build-native.ps1` の末尾では `prune-build` がwarn-onlyで自動実行されます
  （ビルドを失敗させません）。

## 検証

Pythonの単体テストは `tools/test-python.ps1`（`tools/test_*.py` を自動発見）。
対象を絞る場合は `py -3 -I -B -m unittest discover -s tools -p <ファイル名> -v`。
