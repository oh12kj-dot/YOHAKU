# YOHAKU 現在の引継ぎ

更新 2026-12-04。UE5の編集時から写実的に配置し、アプリ側で商品寸法を調査する要求を維持。

## おすすめ配置（段階1〜5 実装済み。段階4・5は未コミット・未反映）

- 設計書 `docs/ADR-044_おすすめ配置.md`（案）。ボタンで自動配置、3案を並べて比較。モードは「今ある家具」と「家具も選ぶ」。ロックした家具は動かさない。
- 規則34個は1つずつオン・オフ可（第2.1節、研究と経験則の印付き。31個目は「好み（学習）」）。壁・天井・床の仕上げの提案は初期オフ（賃貸のため、参考用）。必ず守る条件4つ（第3節）はオフにできない。
- 採用済み: 照明の提案、好みの学習（写真から・リセット可、段階5）、点数の内訳、使う・使わないの指定。未採用の提案: ラグを作る機能、下書きの家具の印、模様替えの手順図、転倒の向き、色違いの提案など。
- 段階1（ADR-044 第9節）実装済み・未コミット: `apps/ue/Tools/furniture_profile.py`、`YohakuCore/FurnitureProfile.h/.cpp`（試験 `Yohaku.Core.FurnitureProfile`）、`tools/test_furniture_profile.py`、`build-native.ps1` の写し先。Python 232件成功、Core 45件成功。実データ22モデル（Gemma使用、約3分）→ `Models/furniture-profiles.json`、他の1647ファイルは不変。確認用 `local-models/profiles-check.png`（コミット禁止）。
- 2026-12-01 追加: 種類 `tv`（`--force` で変わっていないモデルも作り直し、`user` は保持）。Python 19件・Core 45件成功、実データのテレビを tv に更新。正面の向きはユーザー了承（一旦このまま）。設備（洗面台など）はユーザーが自分でロックするので種類は追加しない。PSFの布判定は正しかった（ページに「レザー調のファブリック」）。
- 素材を商品ページから取る（ADR-044 第10節）実装済み・未コミット・未反映: `FProductSource::MaterialText`（FLYMEe `<dt>素材</dt>`、unico `table.unico-product-detail` の `th` 材質。unicoの形は2026-12-01に実ページで確認）、商品の保存形式 schema 5（2〜4も読める。5は元の色の並びの形を保ったまま `materialText` を追加）、同じページを読み直したときも `materialText` を保存、`multiview_cache.source_context` は `materialText`・`schemaVersion` を除外（このファイルの変更で生成の再利用は一度だけ無効になる）、`furniture_profile.py --candidates` と言葉の対応表（`materialParts`、`sources.materials`）。Python 245件・Core 45件成功。保存済みの商品はまだ schema 2 なので、ページの素材はユーザーが商品を読み込み直した後に入る。
- 段階2（ADR-044 第11節・11.1）実装済み・未コミット・未反映: 2-1 計算（`YohakuCore/Arrangement*`、`ArrangementRules*`、編集 `ArrangeFurniture`）、2-2 画面（右上「おすすめ配置」→部屋・モード→3案のカード（真上の図・点数・理由）→押すと仮表示→「この案にする」で1回の編集、内訳、規則の設定画面、家具の情報がなければ `--no-ai` で自動作成。`RoomArrangement.cpp` 新規）。椅子はテーブル・机の下に奥行の半分まで入ってよい。Core 47件、Shipping `build/arrange-pending` で interaction 151・Smoke 28・Reload 4 成功。画面の画像 `local-models/arrange-*.png`（コミット禁止）。規則の設定は試験では `-YohakuLayoutRoot` の隣、通常は `<LOCALAPPDATA>/Yohaku/Preferences`。
- テレビ台の前は300mm（ADR-044 11.2、ユーザー承認）。ほかの収納は600mmのまま。
- 通常版へ反映済み（2026-12-02 0:32、ユーザー「通常版へ反映してください」）: 段階1・素材の読み取り・段階2を含む。受領 `artifacts/arrange-release.json`（216ファイル、hashesMatch・storesPreserved）。反映前 `build/arrange-release` で Core 47・interaction 151・Smoke 28・Reload 4、反映後 Smoke 28・Reload 4 に合格。旧版は `build/` 内の `…_windows_before_arrange_20261202-003048-df16a3ac`（PowerShell 5.1 で実行したためフォルダー名の「削除対象」が文字化け。中身は旧版）。`build/arrange-pending`・`build/arrange-release` は検証用の残り。
- 2026-12-02 一時フォルダー65件をごみ箱へ（build の検証用・旧版、artifacts の dev-*・native-validation-* など、apps/ue/Saved の Cooked・StagedBuilds・Shaders）。`Models/jobs` はアプリ起動中のため未削除。
- 段階3 照明の提案（ADR-044 第12節）実装済み・通常版へ反映済み（2026-12-02 8:03、ユーザー「反映、コミットし、続けて」。受領 `artifacts/lights-release.json`、216ファイル、反映後 Smoke 28・Reload 4）・コミット `a80c3c8`（段階1〜3と、ほかのセッションの未コミット分をまとめて。`images/` と未追跡の artifacts は含めない。未プッシュ）: 色温度（天井3000K/4000K、席・ベッドの近く2700K、机4000K）、ペンダントをテーブル中心の真上・天板から700mm、壁から600mm以内に照明がなければ点の照明を1つ追加。「照明も提案する」（初期オン、保存しない）。保存形式 v13（`pendantDropMm`、ペンダントの長さを変えたときだけ13で書く）。Core 48、`build/lights-pending` で interaction 166・Smoke 28・Reload 4 成功、受領用 `artifacts/lights-pending-verify/package-verification.json`。画像 `local-models/arrange-lights.png`。小さな見た目の問題: 案2の図の「2700K」の文字がカードの文章に重なる。ペンダントの長さを手で変える欄はない。
- 段階4「家具も選ぶ」（ADR-044 第13節・13.1）実装済み・未反映: `ArrangementSelect.cpp`（用途の枠、上位3候補×組み合わせ最大400、9組を配置して型ごとに選ぶ）、`ArrangementChoices`（使う・使わない、`<Preferences>/arrangement-choices.json`、レイアウトIDごと）、`ArrangeFurniture` に追加・外すを追加。用途にリビングダイニング（ソファ＋ダイニングテーブルの部屋の推定）。Core 50、`build/select-pending` で interaction 185・Smoke 28・Reload 4（受領用 `artifacts/select-pending-verify`）。実データの写しのメインの部屋 2.2〜2.5秒、ダイニング一式とソファは残る。今のライブラリでは「1点外し」の型は出ない（色相の離れた家具がない）。`M_GeneratedPBR_Detail.uasset` はビルド（パッケージ）のたびにエディタが再保存して変わる（コミットしない）。
- 段階5 好みの学習・写真からの学習・リセット（ADR-044 第14節・14.1）実装済み・未コミット・未反映: `YohakuCore/ArrangementTaste.h/.cpp`（`<Preferences>/arrangement-taste.json` schema 1。規則の倍率0.5〜2.0、見た目の重み±3、写真はハッシュ付きの読み取り結果だけ、適用・良い・違うの回数）、規則「好み（学習）」`taste_learned`（家具も選ぶだけ、初期オン、何も学んでいなければ0点）、`FRuleScore::Raw`・`FArrangePlan::Features`・`FArrangementSettings::Multiplier/TasteWeight`。同じ回の同じ案は最初の1回だけ学ぶ。`apps/ue/Tools/room_taste.py`（k-meansの色、Gemmaのテイストと量、`--no-ai` は色だけ。`build-native.ps1` の写し先に追加済み）。画面: カードの「良い」「違う」、「学んだ好み」の欄（設定の画面と案の画面）、「写真から好みを学ぶ」（jpg・png 6枚まで、背景実行、生成中は待つ表示）、「好みをリセット」（確認あり、ごみ箱へ）。壊れたファイルは `.broken` で残す。解釈の一覧は ADR-044 14.1。Core 51（`artifacts/taste-pending-core`）、Shipping `build/taste-pending` で interaction 215・Smoke 28・Reload 4（受領用 `artifacts/taste-pending-verify`）、Python 259。実データ5フォルダー426ファイルのSHA-256は試験の前後で一致。未確認: ユーザーが選んだ本物の部屋写真での読み取り（Gemma使用時）。画面の画像の確認も未。
- `EFurnitureCategory` に `Tv` を追加（名前の表だけに足していて、棚以降が1つずれていた）。static_assert と読み戻しの試験を追加。
- 使えない配置の修正（ADR-044 第15・15.1・15.2節）実装済み・未コミット・未反映: 条件1〜8（椅子の入り込み、前の空き、使う空間、椅子のテーブル、通路、転倒）と規則9〜11（向き・キッチンとの距離・冷蔵庫の扉）。Core 51、`build/fix-pending` で interaction 215・Smoke 28・Reload 4 成功。独立確認 `tools/check_arrangement.py`、画像 `local-models/arrange-fix-*.png`。
- まとまり単位の配置（ADR-044 第16・16.1・16.2節）実装済み・未コミット・未反映: `Arrangement.cpp` を、くつろぐ（ソファ⇄テレビ台、ローテーブル、肘掛け椅子）・食べる（椅子は辺に付く）・寝る・働く・壁付けの単独、の型で組み、基準の家具の位置と向き（壁に沿った90度ごと）だけを探索する方式に変更。「家具も選ぶ」はテレビを必須の枠にした（`ArrangementSelect.cpp`）。天板550mm以上はダイニングテーブル（ユーザー「60cmはローではない」）。必ず守る条件12「テレビを見る範囲を空ける」（ソファ（なければ肘掛け椅子）の正面の両端とテレビの画面の両端を結ぶ四角形に、ローテーブル・ラグ・400mm以下以外を置かない。`ViewViolation`／`PenetrationPoly`）を追加し、座る家具・収納の前の許容を1mmから0.45mmに締めた（`FrontTolMm`）。`ArrangementGroups` は修正前のコードで4件失敗→成功。実データの結果は第16.3.2節（通路幅の修正後の数字）。画像と確認 `artifacts/walk-fix/`（コミット禁止の `local-models/` ではない、実データの写しの図）。`tools/check_arrangement.py` に第16節の確認と表の行（`view` を含む）を追加。`M_GeneratedPBR_Detail.uasset` はビルド・パッケージのたびにUEが書き換える（作業開始時から変更ありの状態。意図した変更ではない）。
- 狭い部屋の扱いと通路幅の修正（ADR-044 第16.3・16.3.1・16.3.2節、2026-12-04）実装済み・未コミット・未反映: (A) 「今ある家具」で、役割が重なる家具（2台目のダイニングテーブル・テレビ台・ソファ。ロック・「必ず使う」は除く）を外した案を作る（`ArrangeRoom`、`FArrangeOptions::bRemoveDuplicates`、理由「役割が重なる」、外さない案が先、窓の前は点数のまま、画面は「外した家具と理由」を両モードで出す）。(B) 通路幅の測り方の修正: `Passage()` と探索の通り道が、100mm格子の「距離 ≥ 幅/2 + 70.8mm」で、450mmが実際は約590〜690mmの要求になっていた。`Passage()` は10mm格子・実際の距離 ≥ 幅/2・8方向に直し、探索の格子は50mm・上乗せ3mm・8方向（`WalkGridMm` `WalkSlackMm`）。条件の値は変えていない。`tools/check_arrangement.py` の歩行の確認も実際の距離・開いたドアの扉つきに直した。試験: `Yohaku.Core.ArrangementDuplicates`（修正前に失敗）、`Yohaku.Core.PassageClearance`（修正前に失敗。470mm可・430mm不可を位置のずれ6通り、斜め471mm可）。
- 検証（2026-12-04）: Core 22試験（`artifacts/walk-pending-verify/core` で Native automation 54チェック）、`build/walk-pending` のパッケージ Smoke 28・Reload 4（`artifacts/walk-pending-verify/package-verification.json`）、interaction 215（`artifacts/sims-interaction-packaged-79ebb908d5944a43b5af83e882472183`）成功。利用者データ426ファイルのSHA256は前後で同一。実データの写し・メインの部屋・シード1〜8の案の数（外す案あり）は 14→23案（案のあるシード7→8）、ソファ1200×700で外さない案は 8→23案（4→8シード）、時間は最大4.7秒（外す案あり）。トイレは1案、洗面は案なし（変わらず）。未解決: 窓の前の幅は点数のまま（550〜400mm）。まだ効く条件は、テレビを見る範囲・収納の前・テレビ台の前・椅子の背・椅子と壁（第16.3.2節の表）。条件の値の見直し（デザイナー判断）は未定。`Preferences/arrangement-choices.json`（空の既定）は利用者のストアに現れたが触らない。
- おしゃれな配置（`docs/ADR-046_おしゃれな配置.md`、2026-12-14）実装済み・ブランチ `claude/yohaku-stylish-arrange` にローカルコミット（未プッシュ）・KJPC で未ビルド・未反映: 組み立て型の計画 Composed（型 L1〜L6・B1〜B4・W1〜W2・D1〜D3 を壁ごと・左右反転ごとに当てはめ、必ず守る条件で直し、見た目 S（M1〜M11、`YohakuCore/ArrangementStyle.cpp`）・快適の関門 C・順位 J = S + 0.3C + T で型の違う3案を選ぶ）。アプリは両モードで Composed を使い、足りなければ ADR-044 の探索（Classic）で補う（`FArrangePlan::Engine`）。`FArrangeOptions` の既定は Classic（既存の試験のため）。必ず守る条件に「ラグがドアの開く範囲に掛からない」「掃き出し窓の前 900mm（20㎡を超える部屋だけ）」を足した。家具も選ぶの候補に組み込みの PSF ソファ v4（2色）と、その配置で使っているモデルを足し、PSF ソファの家具の情報は組み込み（`AddBuiltinFurnitureProfiles`）。案のカードの題に型の名前（例「案1・テレビ正対」）。既定値（KJさん未回答のため仮）は ADR-046 §2。
- 確認（2026-12-14、この環境は Linux で UE はビルドしていない）: `YohakuCore` の計算部分を UE の代わりの最小の定義（リポジトリの外）で clang 18 でコンパイルし、自動試験を同じ本体で実行。新しい試験 `Yohaku.Core.ArrangementComposed.*`（LivingRoom・Bedroom・SmallRoom・Determinism・FallbackToClassic・RugDoorSwing・ExitWindow・ModelCandidates）と `Yohaku.Core.ArrangementStyle.Metrics` はすべて成功。既存の `Yohaku.Core.Arrangement`・`ArrangementLights`・`ArrangementGroups`・`ArrangementDuplicates`・`ArrangementSelect`・`PassageClearance` も成功。`Yohaku.Core.ArrangementSmallRoom` の「Tier 1 is enough」（段階1で0案、段階2で2案）は元のコミット b125582 でも同じく失敗し、時計を10分の1に遅くしても同じ（この変更とは関係ない。KJPC で確かめる）。`Yohaku.Core.ArrangementTaste` の「リセット後に同じ点数」はこの環境の実際の速さでは時々失敗する（元のコミットでも3回中1回、このブランチで4回中2回）。家具も選ぶの1回が9秒の上限まで掛かって探索が時間で切れるためで、時計を10分の1に遅くすると両方とも成功する。C++ と `tools/style_metrics.py` の指標は150通りで差 5e-13 以下。画面側の `RoomArrangement.cpp`・`RoomEditorWidget.cpp`・`RoomController.h` はコンパイルしていない（API を読んで合わせただけ）。Python: `tools/run-python-tests.py` 199件中、生成系の36件は scipy・trimesh・numba・skimage がなく読み込めない（元のコミットでも同じ36件）、ほかは成功。
- KJPC でやること: (1) `tools/build-native.ps1 -Package -ArchiveDirectory build/native-validation/<名前>` と `tools/test-native.ps1 -CoreOnly`（`Yohaku.Core.ArrangementComposed.*`、`Yohaku.Core.ArrangementStyle.Metrics`、既存の `Yohaku.Core.Arrangement*`）。(2) 実データの写しで `Yohaku.Native.ArrangeRealLayout` と `Yohaku.Native.ArrangeRealLayoutSelect` を `-YohakuArrangeLayout=<写し> -YohakuArrangeDump=<フォルダー> -YohakuArrangeRelaxSmall` 付きで回し、`python -I tools/style_metrics.py --check <フォルダー>`（C++ と Python の S・C・J・M の差 ±0.02 以内）と `python tools/check_arrangement.py <フォルダー>`（条件の独立確認）。Classic と比べるときは `-YohakuArrangeEngine=classic`。(3) 画面で3案のカード（題の型の名前、理由が型の文から始まるか）、組み込みの PSF ソファが正面（座面）を部屋に向けて置かれるか、時間（今ある家具5秒・家具も選ぶ10秒）。(4) 狭い部屋では関門 C（0.6 以上）を通る Composed の案が少なく、Classic の案（C がそれより低いこともある）で補われることが多い（6畳の試験で Composed 1案＋Classic 2案）。床を下げるかどうかは KJ さんの判断（ADR-046 §8）。

## 椅子・ソファへの着座（2026-11-25、通常版へ反映済み）

- 歩行中に近くの家具を見てEで座り、再度Eで元の位置に立つ。座ったままマウスで見回せる。「E 座る」「E 立つ」は画面右下。家具の「座る位置の設定」で座面と向きを手動調整でき、設定は同じモデルに共通。
- 通常版は `build/windows`。生成改善A〜Dの検証済み配布ファイル96件と一致する構成で配布。通常版で操作116件・基本28件・再起動4件に合格し、利用者データ1,348件のハッシュ一致を確認。配布記録は `artifacts/seating-release.json`、試験結果は `artifacts/seating-installed-7f2e562e09d746e7a99d16faf7a100d9`。
- 旧配布・配布元・一時検証ファイル865件（約4.0 GiB）をごみ箱へ移動。配布フォルダーは `build/windows`。

## 3Dモデル作成の再設計（2026-11-25、ADR-043、ブランチ `model-redesign` にコミット済み・未プッシュ・通常版へ反映済み）

- 流れ: BiRefNet切り抜き→Gemma 4 12Bで写真判定と素材→TRELLIS.2（構造・形・色）→張り直し256・5万面→写真に合うカメラ→掲載寸法→色の場で素材を割り当て写真で色と細部→法線マップ2048。実装の結果・実測・残る問題は ADR-043 第10節。
- Shippingの検証では、自動試験40成功（EvidenceManifestは専用引数が必要）、interaction 107・Smoke 28・Reload 4、アプリ内生成4商品・文章から家具・手持ち写真に合格。
- 配布: 2026-11-25 10:17 ユーザー承認（「反映してよいです」）でpromote-native。受領 `artifacts/model-redesign-release.json`（206ファイル、hashesMatch・storesPreserved）、旧版 `build/削除対象_windows_before_model-redesign_20261125-101744`。設定は `tools/setup-generation.py` で切替（モデル7個のSHA一致、旧設定 `%LOCALAPPDATA%/Yohaku/LocalGeneration/runtime.previous.json`）。戻すときは旧版と旧設定を同時に戻す（旧モデルが必要）。反映後の通常版で interaction 107・Smoke 28・Reload 4・文章から家具 71秒・TRON 4分3秒（自動確認OK、候補2つ目）に合格、利用者データ1,177ファイル不変。TRONの座面に小さい黒い点が出た（未対応）。
- 20商品の画像: `local-models/result-1..4.jpg`（ユーザーの写真を含むためコミット禁止）。元データ `local-models/final2`・`g2`・`g3`、アプリ内 `local-models/live`。
- 削除済み（2026-11-25ユーザー承認）: 旧アプリ25フォルダー（退役コピー12・検証用の配布13、計27.6GB前後）、旧モデル（Hunyuan3D-2mv・Qwen3-VL-4B・isnet・u2netp）、未使用のSAM 3.1・MoGe-3。`build/`は`windows`のみ。旧版へは戻せない。削除後の通常版で interaction 107・文章から家具・SALAに合格。
- 改善A〜D（ADR-043 第12節）は着座機能とあわせて通常版へ反映済み。縦横比・位置合わせ・ガラス・写真の順番、背面の平板化・木目の方向・色の混入を改善。先行検証で自動試験40成功（EvidenceManifestは専用引数が必要）、interaction 107・Smoke 28・Reload 4、アプリ内生成 NORA 4分39秒・SALA 6分41秒・USM 5分49秒に合格。ユーザーのレイアウトと既存モデルの写しが開くことを確認。20商品の比較元は `local-models/e6`（PORTOとSALAは `e7`）。
- 縁を新品のように整える改善（2026-11-26、ADR-043 第13節）: コミット済み・未プッシュ・通常版へ反映済み（2026-11-26 7:13、ユーザー承認「反映してください」）。受領 `artifacts/edges-release.json`（209ファイル、着座機能も含む）、旧版 `build/削除対象_windows_before_edges_20261126-071317`。反映後の通常版で interaction 120・Smoke 28・Reload 4、アプリ内生成 USM に合格、利用者データ1,354件のハッシュ一致。着座機能のソースは未コミット（別の作業）。20商品は `local-models/k1`（SALA・dining・KAINO・coccoleは `k2`）。
- 写真にない穴を埋める・カメラ候補の位置合わせ（2026-11-26、ADR-043 第14節）: コミット済み・通常版へ反映済み（2026-11-26 23:46、ユーザー承認「反映して」。受領 `artifacts/openings-release.json`、旧版 `build/削除対象_windows_before_openings_20261126-234629`。反映後 interaction 120・Smoke 28・Reload 4、アプリ内NORA生成に合格）。対象はNORA・MERAKIのみ。比較: `local-models/o8`（4商品）、`o6`/`o5`（20商品のカメラ新旧）、アプリ内 `live/q5nora`（正式版の比較 `live/r1nora`）。素材感の確認と改善（ADR-043 第15節）: M3（布・革の混入を揃える）は通常版へ反映済み（2026-11-27 13:20、receipt `artifacts/material-strays-release.json`）。M1写らない面の模様・M2継ぎはぎ・S1候補選び・M4金属の質問文は効果なし（記録のみ）。M5反射・M6二重写りも簡単な補正では直らず（記録のみ）。時間短縮（ADR-043 第16節: GPU中央値、Gemmaのハッシュ記録）は通常版へ反映済み（2026-11-27 13:44、receipt `artifacts/speed-release.json`）、アプリ内NORA 263→244〜258秒。別件: MERAKIのつまみ、NORAの取っ手の二重写り。
- 反映後の候補: 段階6（MERAKI・noraなど箱ものの部品化）、DEMIの桟、ガラスの縁。

## アプリ内ブラウザで商品を追加（FLYMEe・unico）（2026-11-22、通常版へ反映済み・未コミット）

- 理由: unico（Shopify）はブラウザ以外の取得に429を返す（ブラウザを名乗るUAでも429）。取得制限は回避しない方針のため、ユーザーがアプリ内の本物のブラウザ（UE WebBrowser＝CEF/Chromium 128）でページを開き、その表示中のページを読む方式（ユーザー承認）。
- 画面: 商品の画面「ブラウザで探す」→ `SProductBrowser`（`ProductBrowser.cpp`）。戻る・進む・再読み込み・FLYMEe/unicoボタン・アドレス欄・「この商品を追加」。主フレームの移動は flymee.jp / unico-fan.co.jp（https）だけ許可、ポップアップは同じ画面で開くか無視。閉じると破棄（Chromiumは開いている間だけ）。unicoのURLを商品の画面に貼って「読み込む」とブラウザで開く。
- 取り込み: FLYMEe は従来の取得（`Research->Start`）。unico は `GetSource` のHTML → `ParseProduct` → `ParseUnicoPage`（JSON-LD Product のうち url がページと一致するものから名前・色・写真、`_size_title` か表の「サイズ」から W×D×H、mm/cm）。製品ID `unico-<handle>`、出典 `https://www.unico-fan.co.jp/products/<handle>`、写真は `www.unico-fan.co.jp/cdn/shop/files/…?v=` のみ（`&width` を外す、preview_images除外、最大40）。寸法が複数（セット）は理由付きで拒否。仕様違い（offers>1）は注記。
- ワーカー: `multiview_photos.safe_photo` が `unico-` 製品でunicoの写真CDNを許可（CDNは通常の取得で200）。
- 必須の注意: SWebBrowser はWebBrowserモジュールが読み込み済みでないとページを作らない（通常はWebBrowserWidgetプラグインが読む）。`ShowProductBrowser` で `IWebBrowserModule::Get()` を呼ぶ。配布サイズはCEF分 約+330MB（パッケージ計 約1.08GB）。
- 試験: `Yohaku.Core.ProductSource` に unico のURL・解析・改ざん拒否・セット拒否・cm換算（`tests/fixtures/unico-product.html` は構造を模した合成）。実機スモーク `-YohakuBrowserSmoke=<URL>`（`BrowserSmoke.cpp`、`-YohakuBrowserGenerate` と隔離 `-YohakuModelRoot=` で生成まで）。Developmentパッケージで実サイト: unico KRUKI 680×805×970・写真16（約12秒）、unico HOLI 1850×860×770（仕様違い2の注記）、FLYMEe AV Board 1200×400×450（従来経路）成功。LONS（セット、寸法2つ）は複数寸法として理由付きで拒否（実機確認済み）。
- 生成の受け入れ不具合（unico固有ではない）: `material_synthesis.py` は試料に任意の注記（`relabelled`=colourless-wood-sample-beside-wood-coloured-part / `added`=colour-family-missing-from-answer）を付けるが、アプリの `MaterialSynthesis` 検査は試料のキーを6個固定にしていたため、該当する生成は最後に「証拠または形状が欠けている」で拒否されていた（ユーザーの過去ログには該当なし）。この2つの注記（決まった値、1つまで）を許可。`ManifestUncached` の拒否時に行番号をログへ出すようにし、`Yohaku.Native.PublishJob`（`-YohakuPublishJob=<job> -YohakuModelRoot=<隔離>`）で1件の出力を検証できる。修正前は822行で拒否、修正後は公開成功。
- 端から端（Shipping、隔離フォルダー）: unico KRUKI をアプリ内ブラウザで追加→写真から生成 186秒、680×805×970 のモデル公開（1方向の正面写真からの生成＝背面・側面は推定）。見た目の確認は未実施。
- 最終パッケージ `build/browser-pending`: interaction 99・YohakuSmoke 28・Reload 4 成功、ブラウザ経由 FLYMEe PSF・unico KRUKI 成功、LONS 拒否。自動試験 37成功（EvidenceManifest は専用引数が必要で対象外）。ワーカー試験 test_multiview/test_multiview_cache 20件（ComfyUIのPythonで）成功。ユーザー承認で通常版へ反映（受領 `artifacts/browser-release.json`、旧版 `build/削除対象_windows_before_browser_20261122-224303`）。実画面での目視は未実施。

## 照明の選択・直径・スイッチ、モデル削除、家電の型、生成失敗（2026-11-22、通常版へ反映済み・未コミット）

- 生成失敗「No such file: Tools\planar_faces.py」の原因: `tools/build-native.ps1` の手書きの写し先一覧に `planar_faces.py` がなかった（`multiview_reconstruction.py` が読み込む）。一覧に追加し、写した後に「Tools内の .py が読み込む兄弟モジュールが全部あるか」を検査して足りなければ失敗する処理を追加。通常版 `build/windows/Yohaku/Tools` へ `planar_faces.py` を直接コピー済み（アプリのPythonで import 成功を確認）。
- 照明が選べない原因: シーリング・ペンダントの器具（UProceduralMesh）を当たり判定なしで作っていた（点の照明の箱だけ当たる）。`SceneProjection.cpp` の Lathe を当たり判定ありに変更。
- 照明の直径: `FLight::Diameter`（mm、0=標準。標準は `StandardLightDiameter`：シーリング560・円錐396・ドーム420・丸型400・ドラム440・点120）。検査で 50〜1500mm。器具の半径（丸型は全体）と光源の大きさが比例。右の欄「直径 cm」。
- スイッチ: `FLight::bSwitch`（壁の板、高さ1200mm、Yaw=部屋側の向き）。照明タブ「スイッチ」→壁の近くをクリックで最寄りの壁に付く（壁線から56mm、ドラッグも壁沿い）。`EEditType::ToggleSwitch`：その部屋の照明が1つでも点いていれば全部消し、なければ全部点ける（部屋全体の隠れた明かりは触らない、元に戻せる）。歩行中はスイッチを見てE/クリック、見ていなければ前方1.3m以内の最寄りのスイッチ。保存形式 v10（`diameterMm`・`switch`）、v9以前も読める。照明の上限32→64（スイッチを含む）。
- モデル削除: 「言葉から生成」の各タイル右上「×」、管理メニュー「3Dモデルをファイルごと削除」（写真・手持ち・言葉からの全モデル、一覧から消したものも）。確認ダイアログ→ごみ箱へ移動。このレイアウト・保存済みのどのレイアウトが使っていても（読めないレイアウトも）削除しない。`ARoomController::DeleteModelFiles`、`YohakuDesktop::MoveToRecycleBin`。
- 言葉からの品質（洗濯機が筒・薄い板）: 洗濯機・縦型に型がなくAIの自由配置で、外寸と接地の検査しかなかった（`text-v2-b231af43…` 全部円柱、`text-v2-50af298b…` 奥行0.5mm）。`text_assembly.py` に洗濯機（ドラム式600×650×1000・縦型600×600×1000）と電子レンジの型、`local_text_geometry.py` に品質の検査 `check_quality`（部品2未満・最小の辺が最大の5%未満・丸い物でないのに全部円柱を拒否→再試行→失敗）。試験24件成功。実AIでの確認は未実施。エアコン（壁付け）は接地必須の検査があり未対応。
- unico: 下の「アプリ内ブラウザ」節へ移動。
- 検証: エディタのビルド成功。自動試験 37成功、1失敗は `Yohaku.Native.EvidenceManifest`（専用の引数が必要な試験で今回は未指定、変更なし）。`Yohaku.Core.DoorAndLightTypes` に直径・スイッチ・v9互換の試験を追加し成功。`RoomInteractionSmoke` に「天井・ペンダント（直径変更含む）が当たる」「スイッチが壁に付き部屋の照明を切替」「スイッチ板が当たる」を追加。パッケージ `build/switch-delete-pending`（Tools に planar_faces.py あり）で interaction 99件・YohakuSmoke 28件・Reload 4件すべて成功。初回は試験コード側の参照切れ（`const auto &Room` を編集後に使用）で落ちたため複製に修正。修正前に当たらないことの再現試験は未実施（コード上の根拠のみ）。実画面での目視は未実施。ユーザー承認で通常版へ反映（受領 `artifacts/switch-delete-release.json`、旧版 `build/削除対象_windows_before_switch-delete_20261122-213102`）。

## 言葉から生成の一覧タブ・洗面台の品質改善（2026-11-22、通常版へ反映済み・未コミット）

- 家具カテゴリに小タブ「商品・手持ち」「言葉から生成」。後者は「言葉から作成」タイル＋生成済みモデルのタイル（部品から描いた3/4視点の絵・名前・寸法、クリックで配置、新しい順）。絵は `TextModelThumbnail.cpp`（`TextPrimitiveMesh` を投影・背面除去・奥から描画、GPUの撮影なし）。試験 `Yohaku.TextModelThumbnail` / `Yohaku.TextModels` 成功。実GUIは未確認。
- 洗面台の失敗の原因（job `6CA4C782…`）: 型がなく、AIに配置を任せていた。4BのAIの答え（全部品が円柱、床の円盤、ボウルと鏡が高さ50%で浮く）が、外寸と床接地の検査だけで通っていた。
- 対策（ユーザー承認、Tools・未反映）: `text_assembly.py` に洗面台（鏡付き600×500×1850／鏡なし900、収納付きの表現でも洗面台）と洋式便器（タンク付き400×700×800／タンクレス550）の型と標準寸法 `default_size`（指定した寸法が優先）。自由配置は `fit_parts`→`dedupe`（同じ大きさ・位置の重複は大きい方を残す）→`settle`（床か部品の上に10%以内で浮いている部品の群れを下ろす）→`check_structure`（全部品が接触で床につながる、重複なし。違反は再試行のうえ失敗）。以前の「便器12/12成功」の答えも実はタンクが15cm離れて浮いていた。
- 実機（ローカルAI）: 洗面台・便器・フロアランプ・ドラム式洗濯機・電子レンジ・観葉植物・姿見は成功。エアコン・ピアノは浮いた部品で失敗（形として誤り）。試験 `test_text_fit.py`/`test_text_assembly.py` 18件成功。
- 反映（ユーザー承認「Yes, update it」）: 通常版 `build/windows/Yohaku/Tools` の2ファイルだけ差し替え（ネイティブ変更なし）。受領 `artifacts/text-structure-release.json`、旧版 `build/削除対象_windows_tools_before_text-structure_20261122-201802`。通常版のワーカーで洗面台を生成し、型どおり14部品・185cmを確認。アプリ画面での確認は未実施。
- 一覧タブ（ネイティブ）は、別セッションの本体リリース（受領 `artifacts/lights-daylight-release.json`）で通常版に入った。Exeにタブ名があること、Toolsの2ファイルのハッシュがソースと一致することを確認した。画面での目視は未実施。

## 複数のレイアウト保存（2026-11-21、ADR-042、通常版へ反映済み・未コミット）

- 左上「ファイル」: 名前の変更（Enter）・新しいレイアウト・切り替え・削除（開いていないものだけ、ごみ箱へ）・保存した状態に戻す。`current.yohaku.json` は最初のレイアウトのまま。名前と開いているものは `Layouts/saves.json`。
- 新規・切り替えの前に、未保存の変更を保存する。失敗したら中止する。
- 検証: `Yohaku.Native.LayoutSaves` 成功。配布版でSmoke 28+4・Interaction 85・`-YohakuSavesSmoke`・`-YohakuAutosaveSmoke` PASS（利用者レイアウトの複製）。通常版へ反映済み（受領 `artifacts/layout-saves-release.json`、122ファイル、利用者データ保持）。反映後、実データで配置18・一覧14を読めることを確認。配布元と退役コピーは削除した。実GUIの手動操作は未確認。

## 照明器具の形・日光・生成に集中・数値欄のIME（2026-11-22、通常版へ反映済み・未コミット）

- 保存形式 v9（v8以前も読める）: 照明 `pendantStyle`（cone/dome/globe/drum）。古い形式の試験はv9の項目も取り除く。
- 照明器具: `SceneProjection.cpp` の回転体メッシュ（両面、手続き型）。シーリングライトは薄い台座＋発光するドーム型カバー（直径56cm）。ペンダントは天井の座金・コード＋円錐/ドーム（開口、中に電球）、大きい丸型（球全体が発光・点光源）、ドラム（布、点光源）。形は配置時は「照明」上部、置いた後はインスペクタで変更（取り消し可）。上から見るとシーリングライトの天井側は暗い（照らされない面）。
- 日光（環境光）: `YohakuCore/Daylight.h` `SunPosition`（東京35.7°、月の15日、太陽時、北の向き＝平面図の上から時計回り。平面図の上は+Y、右は-X）。`SetDaylight`（太陽 1500、空 10、SkyAtmosphere＋実時間キャプチャの空の光）。GameUserSettings `[Yohaku.Daylight]`、既定は点灯・正午・今月・北が上。表示メニューに日光・時刻・月・北の向き。日光は1人称（歩行）表示だけ。編集表示（屋根と手前の壁が切り取られた状態）では、太陽と空を0にしても部屋が均一に明るくなる経路が特定できず（天井に距離場がない件は屋根の隠し箱で、描画状態の更新漏れも直したが改善せず）、編集表示は照明と作業用の明かりのみ。
- 作業用の明かりの不具合: 光源のアクターを隠しても光は消えない。光源コンポーネントの表示を切り替えるよう修正。
- 計測の注意: 開発版の `-game` は明るさが自動調整され、全照明オフでも平均62になる。明るさの判断は配布版で行う。撮影用 `-YohakuFixtureShot=<dir>`・`-YohakuDaylightShot=<dir>`（`-YohakuSunLux`・`-YohakuSkyIntensity`・`-YohakuShotNoDaylight`・`-YohakuShotNoWorkLight` は調整用）。
- 生成に集中: 生成中カードの「生成に集中」。3D表示を止め、全画面で進み具合・経過時間を表示。Escか「編集に戻る」、または生成が終わると自動で戻る。`-YohakuTextSmoke` が集中の開始と自動終了も確認。
- 数値欄の全角入力: 数値欄（SSpinBox）にフォーカスがある間はIMEを切り、外れたら変換途中を取り消して候補一覧を閉じる（`DesktopIntegration` `SetImeEnabled`、imm32）。全角の数字・小数点・符号も読み取る（`FWideNumberInterface`）。IMEの挙動は実機で未確認。
- 検証: 自動試験38件中37件（EvidenceManifestは既存）。新規 `Yohaku.Core.Daylight`。配布版 Smoke・Interaction 95・`-YohakuTextSmoke`・`-YohakuSavesSmoke` PASS、撮影で照明器具と日光（歩行）を確認。受領 `artifacts/lights-daylight-release.json`。他セッションの言葉からの生成の変更（洗面台など）と文章モデルのタブも同梱。

## ドアの種類・照明・言葉からの生成の失敗・部屋だけ残す新規（2026-11-22、通常版へ反映済み・未コミット）

- 保存形式 v8（v7以前も読める。v8は新しい項目が必須）: 開口 `doorType`（hinged/sliding/closet/entrance。窓はhingedのみ）、照明 `ceiling`/`pendant`/`on`（pendantはceilingのときだけ）、部屋 `roomLight`（部屋全体の照明、既定は消灯）。古いレイアウトは開き戸・照明点灯・部屋全体の照明は消灯として読む。
- ドア: 「ドアと窓」に開き戸・引き戸・クローゼット（観音開き、開閉なし、歩行で通れない）・玄関ドア（濃い木 `M_Walnut`、厚さ6cm、縦長の取っ手、高さ200〜240cm）。種類ごとに幅を記憶（GameUserSettings `[Yohaku.Door] WidthMm`（開き戸）/`WidthMm_<種類>`/`EntranceHeightMm`）。引き戸は壁に沿って面上を動く（`FDoorLeaf::bSlide`）。可動域の表示はドアを置いているときだけ（`RoomEditorWidget.cpp` OnPaint）。窓の幅は配置時のメニュー（標準または40〜240cm）。
- 照明: 「照明」にシーリングライト（天井付け、直径50cm、4000lm・5000K、点灯中は `M_LightDiffuser` が光る）とペンダントライト（天井から70cm、1500lm・2700K）。照明を選んで点灯・消灯（保存・取り消し可能な編集）。部屋全体の照明は既定で消灯し、部屋のインスペクタで「部屋全体を明るくする（作業用）」をオンにできる。歩行中は照明のない部屋は真っ暗。編集中は照明を1つも置いていない部屋だけ影なしの作業用の明かり（`WorkLightLumens` 4000）。照明を置いた部屋はその照明だけで表示する（ユーザー指摘「どこがどのくらい明るくなるか分かる必要」）。表示メニューで作業用の明かりを消せる。品質撮影の `ExpansionSmoke` は部屋全体の照明をオンにして従来の明るさを保つ。
- 言葉からの生成の失敗（2026-11-22更新）: アプリのログで「timed out（約190秒）」、失敗時のAIサーバーのログは1語も出ていない（遅いのではなく止まっている）。実測: アプリなし80〜86語/秒。配布版（1600×900、生成中30fps上限、描画継続 `-YohakuRenderWhileGenerating`）でも76語/秒・10秒で完成、共有メモリ0.3GB → 30fpsの描画とのGPU取り合いは原因として否定。描画上限なし（GPU 99%）では1.4〜2.4語/秒（実験用の設定違い）。ユーザーの失敗時の条件（全画面・解像度・歩行中など）は未確認で、原因は未特定。対策（ユーザー承認）: 操作がないと8fpsにする処理は撤去（生成中も操作するため）。30fps上限と、背面のとき・写真生成画面の表示中の描画停止は維持。言葉からの生成は応答を逐次受け取り、120秒間1語も来ないときだけ失敗、全体15分（`local_text_geometry.py` `stream_answer`）、アプリ側の外枠は20分。進み具合「約n/400・毎秒n語」を生成カードとログに出す。検証 `-YohakuTextSmoke` PASS。受領 `artifacts/gen-wait-release.json`。別件: 「洋式便器」は形の検査で不合格（未対応）。
- 言葉からの生成の形（2026-11-22）: 型は冷蔵庫・テレビ・机/テーブル・椅子・ソファ・棚/収納に加えてベッド（`text_assembly.py`）。それ以外はAIが部品を自由に配置し、以前は外寸から少しでもはみ出すと全体を不合格にしていた（8品目中3つ失敗）。`fit_parts`（`local_text_geometry.py`）で部品を外寸の内側へ寄せ、外寸より大きい部品は縮め、床から浮いていれば床に下ろす。外寸と同じ大きさの部品は輪郭の繰り返しとして外す（3部品以上残るとき）。12品目で12成功（洋式便器・ピアノ・ベッドを含む）。ただし形の妥当性は別問題（例: エアコンが床置き180cm・室外機付き）。待ち時間は「45秒間1語も来ない」で失敗、1回の答えは3分まで、アプリ側の外枠6分。`test_text_fit.py`（実際の便器の答えを使用）。受領 `artifacts/text-fit-release.json`。
- 部屋だけ残す新規: 「ファイル」の「部屋はそのまま・家具なしで新規」（`NewLayout(true)`）。部屋・壁・開口・柱・照明・床を残し、家具と家具の素材を外す（標準の2素材は必須なので残す）。`-YohakuSavesSmoke` に確認を追加しPASS（利用者レイアウトの複製）。
- 検証: Editor 自動試験36件中35件成功（EvidenceManifestは既存の失敗）。新規 `Yohaku.Core.DoorAndLightTypes`。古い形式の試験4件は、v8の新しい項目も取り除くよう更新。配布版 Smoke 28+4・Interaction 95 PASS。受領 `artifacts/doors-lights-release.json`。ドア・照明の見た目と、照明を置いた部屋の明るさは実GUIで未確認。

## ドア（幅・白い木・取っ手）、配置のちらつき、通知の幅（2026-11-21、通常版へ反映済み・未コミット）

- 依頼（高速化セッション経由のユーザー原文）: 中央メッセージが狭い／ドア幅を変えたい／白い木のドア・マットシルバーの取っ手／スナップあり・なし（既存のAlt、Ctrlは追加しない）／ドア配置時のちらつき。
- 通知: `AutoWrapText` が中央寄せで自分の幅に合わせて折り返し、細い列になっていた。`WrapTextAt(860)`・最大幅900・11pt。
- ドア幅: 新しいドアの幅 `DoorWidth`（既定800mm、60〜120cm、GameUserSettings の `[Yohaku.Door] WidthMm` に保存）。「ドアと窓」の上部に「ドアの幅」メニュー（60/70/75/80/90/100cm）。置いたドアは従来どおり選択時の「幅 cm」で変更でき、その値が次のドアの幅にもなる。高さは200cmのまま。
- 見た目: `Tools/door_materials.py`（`prepare_assets.py` からも実行）で `M_WhiteWood`（白い塗装木、縦の薄い木目）・`M_MatteSilver`（金属・粗さ0.42）。ドアの扉と枠は白い木、窓の枠は従来の明るいオーク。取っ手は両面のレバー（座・首・握り、ラッチ側65mm・高さ1m）で、`FDoorLeaf::Hardware` として開閉に追従。
- ちらつき: 配置中のプレビューが開いた開口を作り、次のフレームのメッシュへの当たり判定がその穴を抜けて別の壁や床に当たり、行き来していた。`FirstWallOnRay`（`SceneGeometry.cpp`）でレイアウトの壁データに対して判定（編集表示の切り取りと同じく部屋の外側から見える壁は除外）。当たらないときは従来の最寄りの壁。
- スナップ: ドア・窓の位置もAlt（押している間）で10cm刻みを外す（`SnapFurniture()`）。ショートカット一覧は変更なし。
- 検証: Editor 自動試験35件中34件成功（EvidenceManifestは既存の失敗）。新規 `Yohaku.Core.WallRay`。配布版 Smoke 28+4・Interaction 88（ドア幅3件追加）PASS。受領 `artifacts/door-snap-release.json`（122ファイル、hashesMatch・storesPreserved）。ドアの見た目・ちらつきの解消・Altでの配置は実GUIで未確認（自動キャプチャにドアがない）。

## 生成失敗のカードとアプリのログ（2026-11-21、通常版へ反映済み・未コミット）

- 背景: ユーザー報告「たまに失敗、応答がタイムアウトだったと思う」。過去の失敗の `jobs/*/error.txt` は容量整理で削除済み、Shipping はログなしのため原因は未特定。該当しうる文言は `quantized_photo.py` の写真解析AIの応答待ち（180秒）と起動待ち（240秒）、`multiview_photos.py` の写真取得（30秒）、全体30分。
- ログ: `AppLog.h/.cpp`（`YohakuLog`）。`<LOCALAPPDATA>/Yohaku/Logs/yohaku-YYYYMMDD.log`（`FLocalModels::Root()` の隣）。14日・合計50MB・1日5MBで打ち切り、最初の書き込みで整理。記録: 起動・終了、生成の開始・完了・失敗（秒数、状態文、失敗時は `error.txt` 末尾6000字と `photo-analysis-server.log` 末尾3000字）、再試行。
- 失敗カード: `FGenerationFailureNotice`（`RoomController.h`）。画面上中央に、閉じるまで残す。生成中カード・完成カードの下に積む（`SRoomEditor::ProgressCard/ReadyCard` の高さで配置）。理由は `DescribeGenerationFailure`（`GenerationQueue.cpp`、既知の文言だけ言い換え、不明なものは推測しない）。「もう一度試す」（`FProductResearch::Retry`、予約時の入力の写し）、「詳細」（元の状態文と作業フォルダのエラー）、「ログを開く」。以前の4秒の通知は置き換え。OS通知は従来どおり。
- 検証: Editor の自動試験 34件中33件成功（EvidenceManifestは既存の失敗）。新規 `Yohaku.Native.AppLog`（追記・字下げ・14日・容量の古い順・当日は残す・1日上限・関係ないファイルは残す）、`Yohaku.Native.GenerationFailureWording`（実際の文言）。配布版 Smoke 28+4・Interaction 85 PASS、受領 `artifacts/failure-alert-release.json`（122ファイル、hashesMatch・storesPreserved）。実際の失敗でのカード表示は手動未確認。

## 全画面切り替え・画面表示の非表示（2026-11-21、通常版へ反映済み・未コミット）

- 全画面: 右上ツールバーのボタン（全画面中は終了アイコン）。`ARoomController::ToggleFullscreen` はエンジンの `HandleToggleFullscreenCommand` を呼ぶだけで、既存のF11 / Alt+Enter（DefaultInput.ini）と同じ経路・同じ状態判定（`IsFullScreenViewport`）。
- 画面表示の非表示: Tab（歩行中も可）またはツールバーの目に斜線のボタン。`bHideInterface` でツールバー・ドック・インスペクタ・生成中カード・生成完了トースト・OnPaintのガイド/寸法/カーソルヒントを隠す。開いたダイアログと短い通知は残す。右上に薄い「画面表示を戻す」ボタン。Tab / Escで戻る（編集時のEscは戻しつつ通常のキャンセルも実行）。
- ショートカット一覧の「視点」にTabとF11 / Alt+Enterを追加。
- 検証: パッケージSmoke 28+4、Interaction 85（Tabによる非表示・歩行中の継続・Escでの復帰の5件を追加）PASS。受領 `artifacts/ui-toggle-release.json`（122ファイル、hashesMatch・storesPreserved）。旧版は `build/削除対象_windows_before_ui-toggle_20261121-145620`。全画面の実際の切替と非表示時の見た目は手動未確認。

## 自動保存・生成と起動の追加高速化・容量整理（2026-11-21、通常版へ反映済み・未コミット）

- 自動保存（ユーザー選択「本保存を自動で行う」）: `ARoomController::TickAutosave`。変更が3秒止まったら通常のレイアウトへ保存する（`Save(true)`、通知なし、`Cancel()` しないので操作を中断しない）。失敗したら案内を出し、30秒後に再試行する。終了時は黙って保存し、失敗したときだけ従来の確認を出す。
  - 無人実行・各Smoke・`-YohakuStartupTiming`・`-YohakuNoAutosave` では無効。
  - 確認用の `-YohakuAutosaveSmoke=<file>`: 1つ変更し、9秒後に保存済みで内容一致ならPASS。Editor -gameでPASS。
- 高速化A/C/D/F/H: ADR-041の第3段。
  - 生成: Kartellで442秒→278.5秒。形状はハッシュが一致。
  - 一覧: 0.8秒→0.09秒。
  - テクスチャの縮小版は、保存ではなく計算を速くした（容量のため）。
- 利用者設定 `%LOCALAPPDATA%/Yohaku/LocalGeneration/runtime.json`（変更前の控えは作業用フォルダ）:
  - `shapeQualityMode` を `baseline` にした（Aは配布中の版でも有効）。
- 検証: Rendering 11件成功（MipIdentityを追加）、全体は31件中30件成功（EvidenceManifestは既存の失敗）。Python 4ファイル33件成功。
- 配布: 2026-11-21 09:28にユーザー承認のうえpromote-nativeで反映（receipt `artifacts/autosave-speed-release.json`、122ファイル、ユーザーデータ不変）。
  - 「3Dモデル リアリティ向上」セッションの表面処理の変更（ADR-039/040）も含む（ユーザーが含めることを選択）。
  - 旧版の控えは、ユーザー指示で削除した（切り戻しは不可。`build/` は `windows` のみ）。
  - 配布版の検証: Smoke 28+4・Interaction 80・自動保存の確認がPASS。
  - 起動時間（利用者データの複製、2回目以降）: レイアウト0.79秒・一覧0.05秒・部屋1.07秒、合計約1.9秒（前の配布版は約4.5秒）。
  - 反映後、`runtime.json` の `photoAnalysisParallel` を3にした。
- 容量: `build/` は `build/windows` 以外の55フォルダを削除した（38GB→0.74GB、ユーザー指示）。`artifacts/` は、ユーザーの承認のうえ6.27GBを削除した（6.6GB→674MB）。
  - 対象: `sofa-reconstruction`・`app-quality-integration`・`material-text-release`・`generation-queue` のうち、テストが参照しない部分（`VALIDATION.md` などの記録は残した）。どこからも参照されない5フォルダ（material-synthesis・material-native-tests・quality-camera・storage-audit-20261115・material-fallback-native）は丸ごと削除した。
  - 削除後も、通常の全体試験は31件中30件成功で変わらない。
- 容量（第2回、ユーザー指示、32GB→18GB）: `apps/ue/Saved` の StagedBuilds・Cooked・Shaders、配布版のPDB（232MB、クラッシュ時の記号情報）、利用者の `Models/jobs`（生成の作業フォルダ、691MB）、`node_modules`、`local-models/hunyuan3d-2.1`（6.9GB）、`local-models/Qwen3-VL-8B-Instruct-GGUF`（5.4GB、ADR-024と生成品質改善案で4Bより誤りが多く不採用）、`build/windows-ui` と `build/削除対象_windows_before_ui-toggle_*` を削除し、`git gc` を実行した。
  - 2つ目の形の比較（`compare-single-view`）を再び使うには、2.1モデルの再ダウンロードが必要（`tools/setup-shape-quality.py`）。モデルが無いときは通常の形状のまま進む。
  - 生成済み3Dモデル（ユーザー指示「全て削除、保存した商品は残す、配置中は残す」）: 部屋に配置中の15モデルと同梱の改善版ソファ2つ以外の47フォルダを削除した（430MB→130MB）。レイアウトの `assets` から、配置していない32件の参照を外した（壁・床・家具18個はそのまま。外す前のファイルはscratchpadの `layout-backup`）。保存した商品63件（`ProductCandidates`）は変更なし。配布版の起動で、配置18個・一覧14件を読めることを確認した。
  - `apps/ue/Intermediate`（5.2GB）はEditor用とShipping用のコンパイル結果。削除すると次のビルドが全再構築になり、同じ大きさに戻るため残した。

## 起動の高速化（2026-11-21、通常版へ反映済み・未コミット）

- 要求「起動や家具の読み込みが遅い」。決定・計測・検証は ADR-041。
  - 照合キャッシュ: `LocalModels.cpp`、`verification-cache.json`。
  - mesh.jsonの専用の読取: `FastMesh`。受け付けない文書は従来の`ReadMeshGeneral`に回す。
  - 形状の並列読取: `SceneProjection.cpp`の`GPreparedMeshes`。
  - テクスチャの並列展開: `DecodeLocalTexture`/`CreateDecodedTexture`。
  - 診断用の`-YohakuStartupTiming=<file>`: 各段階の時間を書き出し、最初の描画後に終了する。
- 配布: 「ゲーム UI…」セッションが同じ作業ツリーから`build/windows-own`を作り、promote-nativeで反映した（receipt `artifacts/own-furniture-release.json`、2026-11-21 07:53）。この中に高速化も入っている。
  - 配布版には、ソースからは削除済みの診断用計測（`diagTexturesMs`など、指定時だけJSONに出力）がまだ残っている。次の配布で消える。
- 配布版の計測（利用者データの複製: 配置18・一覧33）:
  - キャッシュなしの初回: レイアウト6.3秒・一覧1.3秒・組立2.3秒。
  - 2〜3回目: レイアウト1.4秒・一覧1.1〜1.2秒・組立1.9〜2.1秒。
  - 変更前はEditorで38〜42秒（配布版の変更前の値は測っていない）。
- 検証: Rendering 10件成功（VerificationCache・FastMeshを含む）、全体は30件中29件成功（EvidenceManifestは既存の失敗）。配布版のSmoke・Interactionは「ゲーム UI…」セッションが実行して成功。実GUIの手動確認は未実施。
- 利用者のModelsフォルダでは、反映後の初回起動時に`verification-cache.json`が作られる。
- 次: テクスチャ（約1.5秒）を裏で処理して後から表示する案（任意）。容量の大きな削減は完了。

## 生成の残り時間・完了通知・手持ちの家具（2026-11-21、通常版へ反映済み・未コミット）

- 配布: 2026-11-21ユーザー承認（起動高速化セッションの変更も含めることに同意）でpromote-native。`build/windows-own`→`build/windows`、receipt `artifacts/own-furniture-release.json`（122ファイルSHA一致、ユーザーデータ2件保持）、旧版`build/削除対象_windows_before_own-furniture_20261121-075316`。反映前の作業ツリーで自動試験29/30（EvidenceManifestのみ）、Smoke 28+4・Interaction 80成功、反映後もSmoke成功。起動高速化セッションには反映済みであることを連絡済み。

- 残り時間: `EstimateGenerationQueue`/`FormatGenerationEstimate`（`GenerationQueue.h`）。写真生成は`<model root>/jobs/*/total-timing.json`の直近10件（再利用分を除く）、言葉からの生成はそのセッション中の実測時間を使う。中央値〜上位25%点の幅で表示し、3件未満のときは数値を出さない。実績は約70〜450秒とばらつきが大きいため幅で示す。生成カードの「待機 n件・残り約…」に表示。
- 完了通知: `FProductResearch::TakeFinished`。YOHAKUが前面にないときは、通知領域の通知とタスクバーの点滅で知らせる（`DesktopIntegration.cpp`、shell32/comdlg32）。無人実行では通知しない。失敗は画面の案内でも知らせる。
- 手持ちの家具: カタログのタイル「手持ちの家具」→名前・幅/奥行/高さ(cm)・写真1〜8枚（Windowsのファイル選択）→写真生成の待ち行列へ。写真は中身で形式を判定（JPEG/PNG/WebP、1枚16MBまで）し、`<model root>/own-photos/<32hex>/<32hex>.<ext>`へ複製する。商品ID `own-<32hex>`、`yohaku-own://<id>/<file>`（`MakeOwnedProduct`、`DecodeProduct`に専用の分岐）。ワーカー（`multiview_photos.download`）はその登録フォルダ内のファイルだけを読み、Webからは取得しない。手持ちの家具では商品ページのボタンを出さない。
- 未確認: 実際の手持ち家具の写真（背景のある室内写真）で、正面写真の判定（VLM）が通るかどうか。
- 検証: 自動試験28成功/1失敗（EvidenceManifestは既存の失敗）。新規`Yohaku.Core.OwnedProduct`（境界・他の登録の写真・`..`・Webの写真・ID不一致を拒否）、`Yohaku.Native.GenerationEstimate`。pytestに`test_owned_photo_reads_only_the_registered_folder`を追加。
- `LocalModels.cpp:94`はUE5.8のJSONキー型（`FSharedString`）のため`FString(*Entry.Key)`に変更（再コンパイルで表面化）。この部分は起動高速化のセッションも把握済み。

## 編集画面の操作・建築・ドア・UX改善（2026-11-20、通常版へ反映済み・未コミット）

- 案内表示: 中央下の案内は4秒で自動非表示。加えて道具ごとの短い一言をカーソル横に常時表示（`CursorHint`、3D領域内のみ）。`?`/右上の?ボタンでショートカット一覧（`bShowShortcuts`、Escで閉じる）。
- カメラ: 編集視点でWASD/矢印が画面基準の平行移動。歩行FOV 90。表示メニュー「場所を選んで歩く」（`ERoomTool::WalkStart`、クリックで立つ・ドラッグで向き、`EnterWalkAt`）。
- 建築: 壁描画は既存の角→壁線→軸揃え→50cmグリッドの順にスナップ。描画中に長さ/幅×奥行のcm表示、ドラッグ中の数字入力で長さ指定（部屋は`370x470`、Enterで確定、`TypeBuildLength`/`TypedLengths`、10〜5000cm）。真上視点は壁高さに外側寸法線・部屋間の壁は壁上に長さ・部屋ごとにm²と帖（1帖=1.62m²、壁芯）。
- グリッド: 半透明`M_EditorGrid`は床との差が5〜20/255しかなく見えなかった（グリッド有無の画像差分で確認）。さらに2方向のストリップの面の向きが逆で、不透明マテリアルでは片方向が消えた。面の向きを揃え、`M_Slate`で描画。
- 重ね描きのずれ（既存の不具合）: `ACameraActor`の既定の16:9固定で、16:9でない窓は上下に黒帯が出る。`ProjectWorldLocationToScreen(...,true)`は黒帯の内側を基準に返すため、選択枠・壁プレビュー・ドア弧が黒帯の高さ（1600×1000で約50px）だけ上にずれていた。`false`（ビューポート全体の座標）に修正し、ソファ選択枠が実物に重なることを画像で確認。
- 家具: 押してドラッグして離すと移動確定（クリック→クリックも従来通り）。R/Shift+Rで15°回転（右クリックは45°のまま。従来の「キー回転無効」試験を更新）。持っている家具から各方向の壁面までの距離を線と数値で表示。壁面8cm以内なら1mm離して吸着（`Yohaku::WallGaps`/`SnapToWalls`、Altで解除、天板上は対象外）。壁の向きは部屋の内側で判定。
- 配置の確認: 確認パネルを開くと、警告の家具・柱・壁・開口を3D上に赤枠と番号`!n`で表示。
- 生成完了: 新しくライブラリに入ったモデルを20秒間トーストで知らせ、「配置する」でそのまま配置（`ReadyModel`/`PlaceReadyModel`）。
- ドア: 開閉状態はレイアウトに保存し、元に戻す/やり直すの対象（`FOpening::Closed`）。シーン形式v7は開口に`closed`が必須。v6以前は開いた状態として読み込む。描画側は`BuildArchitecture`でシーンから閉じたドアの集合を作り直す（開閉の動きは途切れない）。歩行中は閉じたドアを通れない。通り道に立っている時は閉めない。
- 検証: Editorビルド成功。自動試験25成功/1失敗（EvidenceManifestは隔離fixture引数が必要な既存の失敗）。新規`Yohaku.Core.FurnitureGuides`（壁距離・吸着・回転・角・距離外・警告なし・v7往復・v6互換・v7の欠落拒否）、WindowTypesのv4降格試験は`closed`を除去。配布ビルド`build/windows-ux`でSmoke 28+4、Interaction 80成功。`-Visual`で`build-visual.png`と`plan-visual.png`（真上・寸法・選択枠の一致）を出力。
- 配布: 2026-11-20ユーザー承認でpromote-native。receipt `artifacts/ux-improvements-release.json`（122ファイルSHA一致、ユーザーデータ2件保持）。旧版`build/削除対象_windows_before_ux-improvements_20261120-230330`（その前の版`…_before_editor-controls_…`も残存）。反映後の`build/windows`でSmoke 28+4成功。実際の画面での手動確認（ドラッグ移動・数字入力・吸着の感触）は未実施。

## 別角度の写真・浅い角度の面・木の模様（2026-11-20、リポジトリのみ・未反映・未コミット）

- 指摘: greenicheの天板のまだら、Coccoleがプラスチック（天板の模様が読めない）、Portoの見えない面がプラスチック・写真を1枚しか使っていない。決定と数値は ADR-039。
- 変更: `multiview_reconstruction.py`（別角度の写真を最大4枚、表面だけに）、`multiview_texture.py`（別角度の写真は未撮影の面だけを埋める・輪郭6画素を除く・明るさだけ、浅い角度の明るさの層、numbaの深度描画）、`material_synthesis.py`（素材判定の再試行と商品名からの素材、細長い模様の切り出し、木目の斑点除去、はみ出す色だけの補正、浅い角度の層の上限）、`mesh_photo_camera.py`（IoUの基準を輪郭に合わせる）。新規テスト`tools/test_texture_evidence.py`。
- 検証: 9商品で、形の入力に使った写真のカメラの色差は悪化なし（Porto正面5.8→5.4）。Python 25ファイル中24成功（失敗は既存のtest_reviewed_reconstruction）。`artifacts/feedback-1120/`。
- 注意: 2026-11-20 08:11のeditor-controlsの反映で、このADRの途中版の一部が配布物に入っている（アプリは未検証の途中版で生成中）。完成版の反映で解消する。
- 残り: (1) 反映（ユーザー承認待ち）。(2) Portoの正面の細部の相関が0.21→0.13、丸い端に浅い角度の層の境目がうすく残る。(3) クッションの癒着（形状）は未着手。

## 6商品の指摘への共通処理の改善（2026-11-19、通常版へ反映済み・未コミット）

- 配布: 2026-11-19 21:22にユーザー承認（「Deploy it」）のうえpromote-nativeで反映。配布中の版をコピーし、Toolsの6ファイル（material_synthesis・mesh_alignment・multiview_cache・multiview_reconstruction・multiview_texture・新規surface_parts）だけ差し替えた（ネイティブ側の変更なし、UE再ビルドなし）。receipt `artifacts/generation-parts-release.json`（125ファイルSHA一致、Layouts/Candidates不変）。旧版`build/削除対象_windows_before_generation-parts_20261119-212230`。反映前に差し替え版ToolsでFLYMEe・Portoを元ジョブから再実行し、検証済みの結果と画素単位で一致。GUI・スモーク試験は未実施。

- 指示: 「商品ごとに場当たり的に対処せず、モデル生成の標準プロセスとして改善」。決定と数値は ADR-038。
- 変更: `material_synthesis.py`（素材判定の応答上限900、見本の取り直し`validate_samples`、写真の色の上書きを未知の素材だけに限定、見えない面の模様から境目・影を除外、水平面の木目を長辺方向へ）、新規`surface_parts.py`（厚みで脚・枠と本体を分け、小さい部品は素材をそろえる）、`multiview_texture.py`（部品の受け渡し）、`mesh_alignment.py`（上下軸まわりの回転だけの補正）。`multiview_cache.py`・`multiview_reconstruction.py`・`tools/build-native.ps1`に`surface_parts.py`を追加。
- 検証: 7商品で配布中の版と表面工程を再実行し比較（`artifacts/feedback-1119b/`）。見える面の悪化なし、Porto輪郭IoU 0.957→0.970。Python 24ファイル中23成功。失敗1件`test_reviewed_reconstruction`はADR-036でindexのentriesを空にしたことによる既存の失敗（今回の変更と無関係）。
- 不採用: 形の復元解像度256→384（PSF、同じseed）。クッションのくっつきは変わらず、+44秒。
- 残り: (2) Coccoleはジョブが残っておらず再実行できない。反映後にアプリで再生成が必要。他の5商品も、アプリ上のモデルは再生成するまで旧版のまま。(3) クッション・部品のくっつき（形状）。写真の継ぎ目から実際のすき間を彫る処理が必要（設計から）。(4) FLYMEeの前の横木に黄色い強い反射の帯が残る（写真の色の上書き）。
- 道具: `tools/shape-resolution-study.py`（形の復元解像度・面数を変えて再実行、`OCTREE`/`FACES`）。


## 写真との照合と横写真・写真色（2026-11-18、通常版へ反映済み・未コミット）

- 配布: 2026-11-18 19:52にpromote-nativeで反映。差分は`Yohaku/Tools`の6ファイル（evidenced_surface・material_synthesis・mesh_photo_camera・multiview_reconstruction・multiview_texture・photo_camera）。receiptは`artifacts/photo-match-release.json`（124ファイルのSHA一致、ユーザーデータ不変）。旧版は`build/削除対象_windows_before_photo-match_20261118-195235`。反映前に、配布物のToolsでSALA・PSFを再実行した。試作と同じ数値になり、ネイティブが検証する記録の形（materialSynthesis 4、synthesis 7、plan 8、sample 6、photo 9）も変わらないことを確認した。GUI・スモーク試験は実施していない。

- ユーザー指示: 「勝手に限界を決めない。写真から質感も形もわかるはず」「数十秒なら可」。決定と数値は ADR-031。
- 道具: `tools/photo-match.py FOLDER OUT.png`（登録カメラで描画して写真と比較）。`surface-detail-study.py`（`DETAIL_SCALE`環境変数で試験可、`texture-photos.npz`保存）。
- リポジトリだけの変更（テスト全件成功）: `multiview_texture.py`（色ごとの細部比v2・範囲12%、横写真の表面利用、`side_photos`）、`material_synthesis.py`と`evidenced_surface.py`（基準色＝写真の中央値）、`multiview_reconstruction.py`（横写真1枚を`texture_inputs`と`bake`へ）、`photo_camera.py`／`mesh_photo_camera.py`（`boundary_limits`引数）、`tools/test_multiview.py`（13件）。
- 結果: SALA背面の色差6.2→3.1、PSF 9.6→4.8、SALA側面に横写真の木目。正面は4.7→5.2。
- 不採用（撤去済み）: 輪郭への形の合わせ込み。脚の崩れ・天板の波打ちが出て、IoUも悪化した。
- 9商品での比較（ユーザー指摘「PSF・SALAだけでは意味がない」）: ADR-031。7商品で色差が縮み、平均は反映版5.3、素材ごとの正規化後4.7。正規化は2026-11-18 20:48に反映（2ファイル、`artifacts/material-normalize-release.json`、旧版`build/削除対象_windows_before_material-normalize_20261118-204851`。配布物のToolsでSALA・PSFひな形を再実行し、PSFひな形は4.8→3.3、記録の形は不変）。`artifacts/photo-match/bench/`。比較は`YOHAKU_TOOLS`で旧版Toolsを指定して再実行する。
- 共通修正（2026-11-18 21:22反映、`artifacts/registered-detail-release.json`、旧版`build/削除対象_windows_before_registered-detail_20261118-212238`。配布物のToolsでTron 5.5・PSFひな形3.3を再現し、記録の形は不変）: 素材の見落とし部分に写真の局所色、不採用カメラの写真は色と細部に使わない（`multiview_texture.py`の`registered`・`photo_local_colour`、`material_synthesis.py`の`MISSED_MATERIAL_DELTA_E`）。7商品の平均色差は4.7→4.3、Tronは10.8→5.5、ほかは悪化なし。
- 向き判定の比率チェック（ADR-032、2026-11-18 22:25反映）: AVボードの斜め上写真が「左側面」として形に入っていたのを除外し、形が写真どおりになった。
- 部屋写真の背景除去（ADR-033、2026-11-18 22:25反映。4ファイル、`artifacts/view-segment-release.json`、旧版`build/削除対象_windows_before_view-segment_20261118-222540`。配布物でPSFひな形3.3とAVボード通し生成142秒・両カメラ採用を確認。IS-Netのモデルは配布物ではなく`local-models`にある）: 背景が無地でない写真だけIS-Net（`local-models/triposr/segmentation/isnet-general-use.onnx`、ユーザー許可でダウンロード済み）。AVボードのカメラ合わせが採用され、正面色差3.8。7商品は不変。
- 見えない面（ADR-034、反映済み）: 写真の最大の長方形から実寸で模様を作る。隠した面の色差はPSF背面14.2→6.2など4例すべて改善、写っている面はほぼ不変。道具は`HOLDOUT`／`CAMERAS`環境変数。
- ADR-034は2026-11-18 23:10に反映（2ファイル、`artifacts/exemplar-release.json`、旧版`build/削除対象_windows_before_exemplar_20261118-231055`）。
- テクスチャ2048（ADR-035）: 2026-11-19 08:03にユーザー承認のうえ反映（アプリ本体を含む124ファイル、`artifacts/hires-release.json`、旧版`build/削除対象_windows_before_hires_20261119-080333`）。
- ユーザー指摘への対応（ADR-036、2026-11-19 10:48反映。`artifacts/feedback-1119-release.json`、旧版`build/削除対象_windows_before_feedback-1119_20261119-104811`。PSFは共通処理で通し生成281秒・2048を確認。ひな形の元の一覧は`artifacts/user-feedback-1119/reviewed-reconstructions-index.before.json`）: USMの銀色（金属の同点選択）と、革の明るい染み（見落とし素材の誤判定）を修正。PSF専用ひな形は外した（`ReviewedReconstructions/index.json`のentriesを空に。ライブラリ同梱の`ReviewedModels`は変更なし）。生地の光沢: ADR-037を2026-11-19 12:51にユーザー承認のうえ反映（アプリ本体を含む121ファイル。差は実行時に作られるnumbaキャッシュ3件のみ。`artifacts/sheen-release.json`、旧版`build/削除対象_windows_before_sheen_20261119-125148`）。残り: アプリの部屋の照明下での見え方をユーザーが確認。

## 写真の細部の投影（2026-11-18、通常版へ反映済み・未コミット）

- 配布: 2026-11-18 18:48に`build/surface-detail/Windows`をpromote-nativeで反映。差分は`Yohaku/Tools`の5ファイル（multiview_texture・material_synthesis・evidenced_surface・reviewed_reconstruction・multiview_cache）。receiptは`artifacts/surface-detail-release.json`（124ファイルのSHA一致、ユーザーデータ不変）。旧版は`build/削除対象_windows_before_surface-detail_20261118-184822`。反映前に配布物のToolsでSALA・PSFを再実行し、試作と同じテクスチャになること、ネイティブの材質記録の項目数（materialSynthesis 4、synthesis 7、plan 8、sample 6）が変わらないことを確認した。ネイティブのGUI・スモーク試験は実施していない。

- 要求: 「素材の質感が全く出ない、しわも出ない」→ ユーザー判断「写真の細部を使う」（ADR-025を一部改める）。決定と検証は ADR-030。
- 変更: `multiview_texture.py`（`photo_detail`と投影）、`material_synthesis.py`（`PHOTO_RELIEF`、見えている面の色と凹凸）、`evidenced_surface.py`／`reviewed_reconstruction.py`（PSFのひな形処理、主写真のみ）、`multiview_cache.py`（ひな形キャッシュキーに2ファイル追加）。テストを`tools/test_multiview.py`に1件追加（計12件）。
- 試作の道具: `tools/surface-detail-study.py JOB OUT`（形状を作らず表面処理だけを再実行、元のジョブは変えない）、`tools/surface-detail-render.py`（ノーマルマップ込みの描画。`FLAT=1`、`VIEW=x,y,z`、`zoom=`）。実行はruntime.jsonの`python`（ComfyUI組込み）で。
- 証拠: `artifacts/surface-detail/`（SALA・PSFの前後比較）。11月18日前半にユーザーへ送った描画`render.png`は、描画側でUVの上下を逆に読んでいたため、現行版の模様がつぎはぎに見えていた（アプリの表示自体の不具合ではない）。
- 検証: Python 23ファイル成功。細部の計算は1枚0.34秒。
- 残り: PSF左クッション端の帯と座面縁の明るい帯、見えない面の素材（大きな切り抜き）、2mvのテクスチャ1024の解像度。

## 3D生成の写真選別・品質調査（2026-11-18、通常版へ反映済み・未コミット）

- 配布: 2026-11-18 15:28に`build/photo-selection-fix/Windows`をpromote-nativeで`build/windows`へ反映した。差分は`Yohaku/Tools/multiview_photos.py`の1ファイルだけ。receiptは`artifacts/photo-selection-fix-release.json`（121ファイルのSHA一致、ユーザーのLayouts/Candidatesは不変）。旧版は`build/削除対象_windows_before_photo-selection-fix_20261118-152806`。反映前に、配布物の作業用スクリプトでSALAの写真選別が同じ結果になること（front 98db00、back 8f0ca8、53秒）を確認した。ネイティブのGUI・スモーク試験は、Pythonだけの変更のため実施していない。

- 要求は「3D生成の品質が低い。正面以外の写真があっても正面のみで処理する」→「生成時間は増やさない。一から再設計してもよい」→「収納・机から試作」→「小物の焼き込みと、表面の筋・斑点を直す」。
- 変更（`apps/ue/Tools/multiview_photos.py` のみ。`tools/test_multiview.py`は11件）:
  - 前景の縦横比・左右対称・背景偏差・CIELABを記録する。
  - 白背景の側面写真を、寸法比と色で検出して記録する。2mvの入力には使わない。4Bが「正面」と誤判定した側面は、適格から外す（ADR-027）。
  - 収納家具で主写真が部屋に置いた写真のとき、構造確認済みで同じ仕上げの白背景の正面写真を、front枠と素材の採取元にする（ADR-029）。
  - `multiview_cache.py`・`multiview_reconstruction.py`は、配布版と同一に戻した。
- 試作（ADR-028）: 部品構造による再構成（`structured_parts.py`、`structured_reading.py`、`structured_fit.py`、`tools/structured-*.py`、テスト5件）。収納・机では、現行の2mvの輪郭が上限付近にあり、全面置換はしない。正面1枚しかない収納家具の代替として保留する。証拠は `artifacts/structured-study/`。
- 判明したこと:
  - 筋・斑点は旧版（v4/v5）の写真投影によるもので、v9では出ない。既存の旧版モデルは、再生成で直る。
  - 4Bは、側面の左右・同一面の質問・前面構成の読み取りが信頼できない。1024トークンの構造確認（扉・引出し／背板）は、7枚中7枚が正しかった。
  - seedだけで輪郭IoUが0.42〜0.77変わる（PORTO）。
- 検証: Python 23ファイル・106件成功。実worker（隔離フォルダ）でSALAを生成し、小物が消えることを確認した。写真選別の時間は52.2秒（変更前48.2秒）。
- 残り（反映後）:
  - コミット（未承認）。`apps/ue/Tools`の多くはgit未追跡で、作業前の状態は、退役した旧版の `Yohaku/Tools` と一致する。
  - 演出写真の小物の除外は収納家具のみ。他の家具には、背板と正面を見分ける確実な手段がない。

## UI刷新（2026-11-18、通常版へ反映済み）

- 要求「UIがダサい&使いづらい→Sims4を参考に一新」。Slate（`RoomEditorWidget.cpp`/`RoomEditorStyle.h`/`RoomToolIcon.h`）のみ変更、Controller・保存形式は不変。Sims4の素材や外観の複製はせず、配置パターン（下部カタログ＋左分類、右上の丸い道具ボタン、明るいパネル）だけ参考。
- 明るい配色＋青の選択色、丸ボタン。下部ドック: 左2x2分類→小分類タブ→タイル格子（使用中の道具を青表示）。窓は種類別タイルで直接配置（旧: 窓種類メニューの選択が配置開始を兼ねていた）。同じもの/削除/配置を確認は右上へ移動。たたむと分類だけの小型ドック。カメラ枠 `CameraCanvasRect` は新寸法（上84/下262・閉108/右304+）に追従。
- 検証: Development Editorビルド成功、`-game` で YohakuSmoke 28件 PASS、YohakuInteractionSmoke 78件 PASS（部屋が操作パネル外に収まる判定含む）。画面 `artifacts/ui-redesign/`。家具タブ・右欄・商品追加画面の見た目は未撮影。
- 配布: Shipping `build/ui-redesign/Windows` を promote-native で `build/windows` へ反映。receipt `artifacts/ui-redesign-release.json`、121ファイルSHA一致、ユーザーストア不変。配布版でも Smoke 28/Reload 4/Interaction 78 PASS。旧版は `build/削除対象_windows_before_ui-redesign_20261118-112416`。旧版との差は未参照の `ReviewedModels/study-mv-fe244…`（index外）と__pycache__のみ。
## 品質改善のアプリ統合（反映・検証完了）

- ユーザー要求は「前回改善を反映→追加4項目を実装→実生成・評価」。Windows/RTX4060Ti8GBのみ。**画面操作は必要な場面だけ取得し、一段落ごとに停止・解放。PCを継続占有しない。** 今回の再開後は画面操作を一度も使わず、非表示/RenderOffscreenで検証し、全試験アプリ・生成プロセスは終了済み。
- 通常版は `build/windows/Yohaku.exe`、receipt `artifacts/app-quality-final-release.json`。前回改善v11に続き、追加改善v12を反映。実生成版 `study-mv-1ad963d14fdf6a7133b46f9da260a871` を実Modelsへ追加し、28ファイル全SHA一致。同じ商品/仕様の最新カード。版選択の表示は「局所形状・縫製・詳細素材 v12」。既存配置は自動交換しない。
- 実装: 縁固定の局所変形格子、弧長ごとの可変縫製/端フェード/巻込み、独立した微細法線/粗さ/張地マスク、2接写の色分布・コントラスト共有/低周波分離/裁断面位相/非周期合成。46,672面。複数接写を別生地のように混ぜた試作は不採用。写実性はまだ未合格。自動的な精密部品・縫製抽出や内部境界への最適化は未達。
- 通常workerは8出典写真を再取得して全SHA・寸法・選択仕様が一致した場合のみレビュー済み部品レシピを使う。現対象はPSF SOFA2Pブラウン。未知商品は従来推論へ進む。商品IDだけで形状を流用しない。接写からの素材生成は既存Qwen Image2.1 Turbo、loopbackの所有Comfyプロセス。画像解析4Bとは別。一般素材のROIも指定外へ逃がさない。
- Python36件、Native EvidenceManifest、最終Shipping配置保存33＋別プロセス再読込10成功。通常のResearch.Generateで新素材/新形状を生成した商品＋文章FIFOは94.58秒。待機取消・意図的失敗後の続行、ワーカー非重複、部屋/履歴/fps保持を確認。GPU全体ピーク7728MiB。一例の実測であり全商品の性能保証ではない。
- GPU取消はWindows Jobへworkerが子の起動前に自己参加。rootを止めて待つ→Job実メンバーハンドルを保持→Job終了→各ハンドル実終了とactive=0を待つ。active=0だけではCUDA終了より約67ms早いことを単独再現。起動直後/推論中の取消と後続生成をShippingで確認。所有記録の初回書込もfinally内で保護。PID自己申告による終了はしない。
- 公開直前の既存406ファイル全SHA不変、新規モデル28ファイルだけ追加。部屋SHA ACB022DE3E10904C8DAF2BBFCBB48D144852114167DBBDEE41350C0D8CEAE111。過去のB1E448...や6/7点の控えへ戻さない。ユーザー自身の候補/表示状態/生成の変更は保持。`stores-final-readback.json` が正本証拠。
- 検証記録 `artifacts/app-quality-integration/VALIDATION.md`、実描画 `shipping-unified/expansion.png`。通常版の非表示起動で自動取込を確認。ShippingはExecCmds=quitを無視したため自己起動の読取専用プローブだけを終了し、ストア不変を再確認。GUI操作の受入とは区別する。反映作業の残りなし。今後の品質課題は検証記録の「残る品質上の限界」。

## 現在の配布

- `余白を起動.cmd` → `build/windows/Yohaku.exe`。配布元 `build/app-quality-final/Windows`、正本receipt `artifacts/app-quality-final-release.json`。152ファイルSHA一致。Layouts/Candidates/Modelsの既存406ファイル不変。旧版はreceiptのretiredへ保持。今回の検証は非表示描画とデータ照合であり、GUI操作は使用していない。
- 写真全景のUV貼付から、素材の内側を抽出して反復可能なテクスチャを合成する方式へ変更。カメラは形状評価と材質領域の判定に使うが、完成baseColorは合成した素材から作る。布/木/金属等を分け、隠面にも模様を適用。模様不足の細い木枠は観測色のみの推定とし、粗さ/金属度/微細法線/模様の実寸は推定。v9は2mv/2.1双方の実重み・条件入力・素材の出典・記録と出力SHAを厳密検証。旧v1〜v8互換を維持。Fumi v9 study-mv-2d917e11983b40669b515addbd4cdf38 とテーブル v9 study-mv-3c51a0ef4bba4721e941bf8177c1526b を新規追加し、当時の既存データを保持。今回の保存証拠は上記406ファイルの照合を使う。既存配置は自動交換なし。
- 文章生成v2は役割・丸い箱・楕円体・位置/1軸回転を表現し、構造規則で薄いドア、棚の空間、脚の接続を保つ。冷蔵庫/TV/丸机/椅子/ソファ/収納を実Qwenで生成・3方向確認し、金属椅子/肘なしソファ/扉付き収納/汎用ランプも生成。任意対象の高精度再現は未保証。v1とtext-v2-の既存IDを維持。回転部品のローカル描画寸法と衝突AABBを分離し、90度円柱の歩行/高さ/支持/保存再読込を検証。
- 商品/文章を共通FIFOで生成する。入力は予約時固定、ワーカー合計1つ。取消/失敗後続行、画面を閉じても継続、終了時停止、完成時はライブラリー保存して自動配置しない。Windows8GBの常駐3D画面でGPU共有メモリへ退避する実測不具合を修正し、10GiB以下では重みを分割転送。追加候補は4分で協調中止して完成済みモデルを保持する。混在実試験252.8秒成功、2.1候補の形状生成88.4秒。解析キャッシュ等の差があり総時間の一般的な高速化率とは扱わない。
- Python37件成功。Native24組の範囲を検証（23成功＋不足していた旧fixtureのpayloadを実ModelsとSHA照合して復元後、対象1組が成功）。Shipping混在キュー/取消/失敗後続行/入力固定/部屋保持/上限fps復元が成功、文章6種の描画配置保存36+再読込3、写真材質v9は33+10成功。独立Sol Mediumレビューの2件を修正・回帰確認。根拠: `artifacts/material-text-release/VALIDATION.md`、ADR-025、`docs/生成品質改善案.md`。
- 既存のドア4通り、身長80〜220cm、黒いTV、家具上面への配置/高さ（scene v6）、FPSマウス視点/F1設定/感度/左右上下反転/天井、商品ページリンクを維持。詳細はADR-023、`artifacts/product-fixes-validation.md`。窓は建築→窓の種類で標準/掃き出し引違い/腰高引違い/FIX/縦すべり出しを選択する。
- 品質の残り: Fumiの隠れた背クッション形状、隠面の素材割当、木目方向/実寸、反射、任意文章の細部は未解決。生地見本/接写を形状写真と別の経路で使うこと、別仕上げの写真を形状だけに使うこと、複数方向で形状の合否を評価することを次の優先課題とする。全商品で写真とほぼ同一の水準には未達。
## 操作と実装

- 画面取得/操作は必要時だけ。今回は隔離した実GUIで壁/床/家具/商品入力/保存/終了を確認。根拠は `artifacts/gui-acceptance-root.txt` 配下のobservations.jsonと保存scene。カメラ修正後も同じ保存データを開いて俯瞰/真上を確認、保存データSHAは不変。
- Bで壁を左ドラッグ、50cmと水平/垂直/45度、Shift開始で矩形部屋。T/十字を両側分割し、橋を除いた平面グラフの単純な面を部屋へ変換。分岐輪郭、折れ線分割、外壁に接する増築を認識する。
- Kで共有壁を消すと領域統合。消していない間仕切りは独立壁へ、外周削除は床保持。床材は世界50cmセルへ保持。高さ/室内照明不一致、セル内床材競合、残存間仕切り両面の異なる仕上げ、開口消去/分断は全体拒否。穴/入れ子は未対応。
- `SceneWallTopology.cpp`へDrawWall/EraseWallを集約。旧単一直線・非分岐閉鎖処理はSceneBuildEdits.cppから撤去。保存形式v5（windowType）へ更新。v1–v4は読取時のみ移行し、明示保存まで元ファイル不変。
- 床は1マス/矩形、Shiftで部屋全体。壁材は1面/Shift全体。プレビュー分離、一操作一Undo、Esc取消、G床面グリッド、Eで拾う。部屋全体50cm移動。
- 家具/柱/照明は左クリック保持→再クリック配置。回転は右クリックのみ。Alt一時スナップ解除、Shift連続配置。複製も保持。開口は壁沿いプレビューとクリック確定、保持移動。カメラ右ドラッグ/Shift右ドラッグ/ホイール。
- 俯瞰/真上は画面比率・全室の高さ・UIの空き領域からカメラを計算。固定倍率を撤去。初回Slate配置後の一度だけ合わせ、手動操作中に戻さない。室内視点は維持。実GUIで初期表示が下部ドックに隠れる不具合を確認して修正。
- Windows終了確認はMessageBoxWで保存/破棄/取消。前版の欠落RT_DIALOG104由来の終了不能を解消済み。未保存のユーザーアプリを強制終了しない。
- 操作契約 `docs/ADR-009_建築操作と商品モデル.md`、接続/統合契約 `docs/ADR-010_壁接続と領域統合.md`。

## 検証

- 複数商品の生成予約/収納家具の方向再確認: ADR-022/024、artifacts/generation-queue/validation.md。生成中でも別商品を取得/色選択/予約できる。GPU workerは1つ、FIFO、待機32件、個別取消、失敗後続行、完了結果を商品/仕様へ固定し家具一覧へ反映。閉じる/Esc/最小化では継続。アプリ終了時は予約取消（UIに明記）、完了モデルは保存。Editor Native5組、Python6+3+5、Shipping28+4、実GUIで進捗/待機順/取消/最小化を確認。SALA119808の背面誤判定を、4B通常判定と必要時だけの1024画像トークン構造/寸法確認で修正。実正面+背面のembedding=[1,2740,1536]、186.189秒で新規生成。USMも続いて新規生成完了。途中の取消/意図的失敗を越えて自動続行。試験用タイマーの自己解放後参照を修正し、同一成功モデル再利用による最終Shipping確認はpassed=true/scenePreserved=true/frameLimitRestored=true、非フォーカス21サンプルで正常終了。実SALA補正版study-mv-cd5146f14803923d60e2408ccb7cd8edを実Modelsへ追加しhash一致、既存配置は自動交換なし。8B量子化比較は誤判定が残り不採用、削除は自動承認レビューblocked by policyで拒否され試験重み約5.8GBが未使用で残る。通常runtimeは4B。ユーザーの直近2失敗は写真解析90秒タイムアウトであり、フォーカスが原因とは断定しない。最新レイアウト控えはartifacts/generation-queue/user-layout-before-promotion.json（9A929247...）で、早期after-save控えへ戻さない。

- 写真の撮影姿勢と遠近: ADR-021、artifacts/perspective-camera/validation.md。商品/固定画素の特例なしで、直交性を確認できる家具の各写真にカメラを推定。主軸/寸法補正後の実形状へ逆深度・視線を使って投影。USM実写真は横38.138度/上15.702度、代理輪郭IoU0.9705・実形状0.9113。正面/側面/真上の比較orthographic-final.pngで斜めのフレーム線改善を目視。カメラ8件、軸5件、写真5件/量子化3件/キャッシュ5件成功。別AV105853の未補正フォールバックは旧版と表面寄与/画像SHA完全一致。Shipping補正版登録/交換/配置/保存/再読込37+10件、最終新規生成→配置/保存158.224秒、worker2:19、部屋保持/上限fps復元成功。Solレビュー2件を修正し回帰試験済み。撮影角度補正版study-mv-caea51715d2a47f5a3cb3fe8435114ccを実Modelsへ新規追加、旧版/配置は自動交換なし。カメラ未確認の残りは品質概要へ明示。曲面・隠面・取っ手などの誤形状の完全再現は未解決。最新保存控えartifacts/perspective-camera/user-layout-after-save.json（ユーザーが削除したUSM配置を復活させない）。

- 生成家具の軸補正: ADR-020、artifacts/mesh-alignment/validation.md。106700のraw主面軸が35.485度回った状態をAABB寸法フィットしていた。高信頼の直交面を持つ形状のみ剛体回転し、UVを保持してから寸法フィット。支持87.15%、軸残差約88%減。Python5+5+5+3件、新規USMの実生成→配置→保存180.681秒、補正済み既存版のShipping登録/読込/配置/保存/別プロセス再読込33+10検査成功。Editor試験は完了レポートなしで採用せず。軸補正版study-mv-c3d1dd6d281d4106ad16811af681a266を実Modelsへ追加、hash一致、旧配置自動交換なし。元モデル/UVを使った比較画像comparison.pngで幅奥行改善を目視。取っ手二重写り/面のうねり/写真投影と細部の再現性は残る品質課題。現在通常版は起動中、ユーザー最新配置を保存して復元。現在の保存控えartifacts/mesh-alignment/user-layout-after-save.json。過去の保存へ戻さない。

- featuredカラー形式: ADR-019、artifacts/product-usm/validation.md。106700/338316の取得失敗を修正。商品内のtype2コントロールと直接参照先カラー一覧を照合し、schema3のfeatured-rankキー/元rank情報で保存。購入仕様IDと混同せず、旧schema1/2は互換維持。17色、対応写真14色、ギャラリー52枚、77.3×37.3×74cmを実通信で確認。配送注記のみ限定同義、旧仕様/取扱い終了写真は採用しない。TS18件/typecheck、UE16組、Shipping取得→候補保存→別プロセスオフライン再読込成功。独立Sol Medium限定レビュー指摘なし。通常版GUIでURL取得・カラー選択・生成ボタン有効化を確認、ピュアホワイト選択状態で開いている。今回3D生成/形状品質は未検証。未保存のユーザー編集は保存確認の「はい」で保存・正常終了し更新。保存後控えartifacts/product-usm/user-layout-after-save.jsonが現在の編集。以前のレイアウトへ戻さない。

- 単一方向の推定生成: ADR-018、artifacts/single-view/validation.md。ユーザー指定により、全候補を調べても別方向を確定できない場合は、同商品/色/仕様の確認済み正面1枚から生成する。v5とし「1方向の正面写真から生成。背面・側面の形状と材質は推定です。」を生成前/中/後、保存名、生成版、詳細へ表示。実119617/28365は14枚解析→正面1枚→実形状/表面生成130秒、配置/保存まで151.754秒成功。登録/Resolve/ReadMesh/注記保存、v5改変7種拒否とv4の2方向必須維持を含むUE16組、Python5+3+5件、配布28+4件成功。モデル無し・正面未確認・実行エラーを成功扱いするフォールバックは行わない。試験ストアはartifacts内、通常ユーザー配置/候補は保持。現在通常版はfeaturedカラー修正版で起動中。

- 本体カラー写真: artifacts/product-photo-options/validation.md。119617/896328の全項目無効は本体カラー未認識・複合キャプション未対応が原因。本体カラー2件を主選択、取手カラーは追加仕様へ。読点で区切った全項目が掲載仕様名に完全一致する写真のみ使用。TS17件/typecheck、UE ProductSource1組、Shipping実通信/保存/再読込成功、両色の主画像あり。46ファイル通常版反映・データ不変。最終GUI確認はユーザー入力検知で中断、今回3D生成は未実施。


- 単一仕様の商品取得: artifacts/product-single-spec/validation.md。116681/660178は色選択行がないため従来パーサーが失敗していた。仕様グループ/選択行がない場合だけ、構造化Product1件・mpn一致・同商品ギャラリー主画像一致を確認し「掲載仕様」を登録。TS16件/typecheck、UE ProductSource1組、実通信/保存/別プロセス再読込成功。通常版GUIで84×35×182cm、掲載仕様選択、写真候補6枚、生成ボタン有効を確認。実3D生成は今回未実施。


- 小型生成進捗: artifacts/generation-progress-validation.md。商品画面が閉じていて生成中の場合のみヘッダー下中央に幅300の不定進捗バー、現在処理/経過時間を表示。クリックで商品画面へ戻り、完了/失敗/中止で非表示。Editor/Shippingビルド、配布起動28件・再起動4件成功。実画面での見た目とクリックの検証は未実施。


- 待ち時間改善: ADR-016の旧CPU2B版は初回約9分20秒/同条件再利用約16秒。現在はADR-017の量子化4B/CUDA/並列処理へ更新（上記）。内容ハッシュ付きの成功モデル再利用は維持し、モデル/プロジェクタ/ランタイム/設定/コード変更はキャッシュを無効化。


- 複数写真生成: ADR-015/017、artifacts/quantized-photo/validation.md。Qwen3-VL-4B-Instruct-GGUF Q4_K_M＋vision Q8_0（約2.95GB）、llama.cpp b12380 CUDA12.4、モデル1つ/2スロット。取得/前処理/AI判定2並列、進捗・結果ファイルはメインスレッドで更新。厳密な仕様照合、正面必須、Hunyuan3D-2mvの実埋込と写真表面寄与を維持。複数方向未確認時の正面1枚生成はADR-018へ更新。失敗理由を画面に保持、生成中30fpsを完了/失敗/中止/EndPlayで元へ戻す。16枚比較でAI判定10.032→7.437秒、採否/方向は全件一致。AVは初回生成142秒/配置保存含む162.579秒、PSFは部屋表示中の初回生成225秒・同一モデルの再利用で配置保存確認。119617の当時の写真不足拒否は、今回ADR-018の注記付き正面1枚生成成功へ更新。UE16組、配布28+4件、Python5+4+3件成功。独立Sol Mediumレビュー重大指摘なし。写実性の正式合格や全商品成功、1〜2分完了は保証しない。

- AV105853/16357の形状改善: ADR-014、`artifacts/av-quality/validation.md`。旧TripoSRの歪み/開口潰れをneutral meshで確認。当時は写真/寸法を固定した部材別再構成へ限定ルーティング。現在は新規生成をADR-015の複数写真処理へ置換済み。新asset `study-analytic-6df740f383b0ebe4823d0c1ecec15347` を実ライブラリへ追加、旧AVと配置は保持。全15組、最終AnalyticProduct再検査、Python3組、実worker/UE表示を確認。他商品の汎用品質は未解決。部材推定/実物未照合。
- 最新の写真表示と初期カード除外は `artifacts/library-photos/validation.md` で配布ビルド/実GUI確認。ライブラリ機能の自動検証は `artifacts/library-groups/validation.md`、`tests-verified/index.json`の15組成功。101件以上、色/版の集約、削除/復元と管理情報破損/書込失敗保持を含む。配布保存/再起動28+4件成功、TS15件/typecheck成功。AV105853は木材3件に分離し、ウォルナットの完全一致写真を使用。レッドオーク旧仕様/アンティーク取扱い終了は理由付き無効、引出しは未反映を明記。前回窓検証は `artifacts/windows-types/validation.md`。実GUIで窓4種類と両色の改善テーブル、種類変更/Undoの編集欄同期、通常版復元/改善ライブラリを確認。旧カメラ等の過去証拠は下記。
- PORTO: ADR-011、manifest v3/PhotoGuidedAnalytic/mesh v2、新規study-analytic ID。対象118522/23834/23835/1000×750×720のみ写真参照の3部材再構成。現在の新規生成は商品共通の複数写真処理。厚み/脚寸法/木目/反射は推定。旧モデルの自動上書きなし。
- 窓: ADR-012、保存v5。v1–v4互換、built/独立壁/床セル保持。不明/不足/旧形式への追加項目拒否、範囲外変更は文書/履歴を保持。開閉アニメーションなし。
- 進捗エラーはatomic_jsonのWindows共有ロック限定再試行で修正。恒久失敗は上限付き、他のIOエラーは即失敗。失敗時tracebackを保持。

- 商品カラー写真修正: `artifacts/color-photo-fix/validation.md`。TS回帰14件/typecheck、UE ProductSource成功。実GUIで118522の両色選択有効・ナチュラルの写真取得と形状/表面生成完了・配置ボタン有効を確認（保存先隔離）。機能確認で、生成品質の正式採用ではない。

- `artifacts/camera-framing-tests/index.json`: 全12組成功。新規CameraFramingは縦長/横長、大小の室、俯瞰/真上、右パネル相当領域に対する全8隅の深度/可視条件。既存の壁接続/領域統合/保存の検査も成功。
- `camera-runtime-root.txt` 配下interaction.json: UE実投影での俯瞰/真上と文書不変を含む50項目成功。Shipping `camera-framing-interaction.log` 50項目成功、通常起動先も `camera-framing-installed-interaction.log`。詳細 `artifacts/camera-framing-validation.md`。
- 実GUIのサンプル確認: 壁ドラッグ/Undo、床矩形塗り、v4家具保持/RMB45度/配置、商品欄入力のショートカット遮断、保存/終了、修正後の再読込/俯瞰/真上。全操作網羅ではない。隔離保存はv4/1室/家具1/床マス16/独立壁0、SHA16cdebf641e3fc10593ed9db3aeb013fd7fe3bfe0a3720db9f20c0cb8c8229be。
- `camera-framing-performance.log` / `intuitive-performance-210f202fe415462a8a8540d74740b1ff/performance.json`: フルHD/同一生成家具20点/210秒、10秒warmup+60秒×3、frame p95 10.7267/10.7267/10.7042ms、全区間成功。物理入力遅延は未計測。静止品質の完全受入にも代用しない。
- 描画 `artifacts/sims-interaction-packaged-7a21067b5232410aaf2b68d1ac44eb84/build-visual.png`。以前の壁共有辺ID重複のbefore/afterはtopology-attached-beforeとtopology-final-tests、以前の基礎28+4/拡張30+10/商品取得はtopology-*およびbuild-operations-ready-product.logを参照。今回は商品取得コードを変更せず、原サイト自動取得の成功を再宣言しない。
- 公式追加調査 `artifacts/official-source-check-20261113.md`。web取得（4日前クロール）でBAYCREW’S両番号のcm本体記述を確認。BLUE GRAY/ネイビーの表記差あり。アプリと同じ直接取得器は両方403（official-source-direct-20261113.json）。別経路照合と原資料hash固定が未了で、採用状態は不変。

## ソファとデータ保全

- 新規カタログID `study-psf-v4-brown` / `study-psf-v4-blue-gray`、hash `builtin-v4`。既存配置を自動交換しない。旧v3アセット/IDも互換性のため保持。
- 形状 `experiments/ue5-sofa/sofa-model-v4.ts`、`prepare_v4.mjs`。2Pの正面/側面/背面/接写を参照、カウチ別型の写真09は除外。44部品、1500×870×820mm、下部115mm/座面約173.7mmなどは写真推定。
- UE専用の新規張地を各色別々にImageGenで作成、旧v3材質は流用しない。`material-source-v4/generation.md` / `provenance.json`にプロンプト/原画像/SHA。native推定法線/粗さで、実測PBRではない。`apps/ue/Tools/build_sofa_v4.py` / `ue_material_v4.py`、最終画像 `artifacts/ue5-sofa-*-v4*.png`。
- 最新Layouts SHA **1DF8E4951ABB4574107991B88B52B2433B03013388DCBD5E4B9C2FAC201933A4**、Candidates SHA **2C686FBCA7F2F1F859F626D9E8D0EE78FD52936747594D2AA1CA103A6B3A7D4F**。今回の保存済み現行部屋は370×470cm、高さ240cm、家具6点。控え `artifacts/material-text-release/user-layout-before.json` が最新。削除済みFumi配置を復活させず、過去の控えに戻さない。配布更新時に両ストア不変、新モデル追加前の既存Models777ファイルもSHA不変。
- 既存モデル18ファイルの過去照合 `artifacts/build-operations-model-preservation.json`、旧Hunyuanも保持。今回の試験モデル保存先はartifacts内の隔離先。実モデルは変更していない。今回全ファイル照合は `artifacts/library-groups/models-before.json` と配布更新時比較。複数写真版2件の追加時は既存107ファイルSHA不変を確認（artifacts/multiview/models-installed.json）。

## 容量整理後の開発環境

- 2026-11-15に不要ファイル25,257件、71,745,996,505 bytes（66.819 GiB）を削除。通常版と現行生成モデル、背景除去モデル、ソース/材質原画像、Git履歴、実ユーザーデータを保持。残存13,223件は削除前後SHA256一致。
- `node_modules` は削除済み。TS検証/CLIの再開前に `npm.cmd ci`。UEのBinaries/Intermediate/Cooked/ステージも削除済みのため、Editor利用/再パッケージ前は再ビルドが必要。現行の通常配布はそのまま起動可能。
- 旧Hunyuan単眼/Qwen2B/TripoSR本体重み、退役TripoSRソース、展開済みZIP、Pythonキャッシュと隔離試験モデルの不要複製を削除。実ユーザーのModels/Layouts/Candidates/LocalGenerationと共有ComfyUI環境は変更なし。旧設定の未使用キーは保持しているが、現行経路はHunyuan3D-2mv/量子化Qwenを使う。DLL/EXEのruntime-lock対象は保持。
- 基本28件、別プロセス再読込4件、独立した新規ストアで配置操作46件が成功。生成用モデル/ランタイム/背景除去SHA、Comfyコードrevision、依存import/CUDAも成功。今回の整理後に実写真からの再生成は実施していない。
- 過去の試験用モデルコピー/中間payloadは削除済み。過去の記録が指すrawファイルは存在しない場合がある。現行回帰試験に必要なmultiview av/psf、旧生成互換fixture、診断npz、原資料/材質原画像と小型の完了記録は保持。新規検証は隔離ストアへ。

## 残る受入と再開

1. 開口/柱/照明/共有壁削除/取消等を含む残りの物理GUI網羅と入力p95。今回壁/床/家具/商品入力/保存のサンプルとカメラ表示は確認済み。穴/入れ子は未対応、階層/屋根は対象外。領域統合と分岐面認識の実装/自動検査は完了。
2. 公式資料の単位/仕様照合D1〜D5、出典付き訂正/旧新比較/再検査/正式採用。検索経路で公式cm記載を追加確認したが、自動直接取得403、色表現差、別経路照合、原資料hash固定が残り保留。アプリが調査し、ユーザーへ丸投げしない。
3. 校正集合によるM2〜M4形状/輪郭/材質品質、負荷証拠と不変モデル版の対応。写真推定PBRを実物写実品質合格としない。

再開はこのsnapshotと最新ソースを確認。build/test scriptsはtools、配布更新はpromote-native.ps1。ユーザーの通常版が開いていれば保存/正常終了を保護してから更新。権限/継続の定期確認は不要。
