# ADR-011: PORTO SMALLの写真参照による形状再構成

対象はFLYMEe 118522、PORTO DINING TABLE SMALL、1000×750×720mm、仕様23834/23835のみ。1枚画像から推定したTripoSRの歪んだ天板・欠け・投影陰影を修復の繰返しで採用しない。平面のD形天板、円柱脚、板脚を、実写真の複数方向と掲載外寸に基づく明示レシピへ分離する。他商品は既存方式を維持する。

天板厚30mm、円柱径220mm/中心X=-225mm、板厚25mm/中心X=472.5mm/幅710mmは写真推定。参照写真・SHA、画素採取領域、推定値、コードSHAをrecipe.jsonへ保持。色別の商品写真の板脚の木部から色・細部を採り、大きな照明むらを除く。反射・粗さ・見えない面は推定で、メーカーCAD/実測PBRと表示しない。

manifest v3はPhotoGuidedAnalytic/porto-small-photo-v1、study-analyticの新規ID。ニューラル重みhashを偽装しない。mesh v2/室内保存v4は維持。v1/v2の読込条件と既存資産を保持。生成は新規モデルだけを追加し、配置済みの参照を自動交換しない。qualityStatusはunadopted-study、calibrated=false。

受入は外寸、天板平面、各部材の閉曲面/法線/非退化三角形、床への接地、部材接続、完全三角形の当たり判定包含、両色の実描画と写真比較。不正なgenerator/settings/source/hashは拒否する。部品寸法・素材の実物一致を機能試験から宣言しない。

参照: https://baycrews.jp/feature/detail/17854 、tests/fixtures/flymee-table.html、artifacts/table-quality/references、artifacts/generation-status-fix/source-natural.jpg。
