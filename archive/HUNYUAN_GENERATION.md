# 退役した形状のみの生成コード

2026-11-09。現行のUE5クライアントはTripoSRによる形状・UV・色・専用PBR生成へ統合した。

`hunyuan-shape-worker.py`、`local_3d_geometry.py`、`setup-local-3d.py` は旧生成の再現用保管で、現行配布へコピーしない。旧setupは現在のruntime profileを置き換えるため、通常のセットアップとして実行しない。

現行の準備は `tools/setup-textured-3d.py`。既存Hunyuanの不変モデルは現行クライアントでも読み、ユーザーの保存済みモデル・候補・レイアウトは削除しない。ファイル移動のハッシュ記録は `artifacts/intuitive-retired-generation.json`。
