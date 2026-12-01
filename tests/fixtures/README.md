# 商品抽出の共有資料

`flymee-product.html` は `artifacts/source/flymee-106294.html` の保存済みページを複製した固定資料。UEネイティブとサーバー用TSの双方で、PSF SOFA 2Pの全体外寸1500×870×820mm、ブラウン/ブルーグレーと各写真の抽出を検査する。新しい取得や実物の寸法校正の証拠とは扱わない。

## 素材欄（ADR-044 §10）

- FLYMEe の見本（`flymee-*.html`）9件のうち8件は `<dt>素材</dt><dd>…<br />…</dd>` を持つ（`flymee-featured-colors.html` だけ素材欄がない）。商品の読み取りは `<br>` を改行にした文章を `MaterialText` に入れる（`ProductSourceTests.cpp`）。
- `unico-product.html` は合成した見本。実ページ（DEMI）と同じ形の材質行 `<table class="unico-product-detail"><tr><th>材質</th><td><p>前面・側面・脚部・取手：アッシュ<br>天板：アッシュ突板</p></td></tr>` を、既存のサイズ行の前に置いてある（サイズ行の読み取りは変わらない）。
