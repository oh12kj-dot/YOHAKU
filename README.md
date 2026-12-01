# 余白 / YOHAKU

UE5.8.2 / C++ / Slateで実装したWindows用の実寸インテリア編集アプリです。

## 起動

`余白を起動.vbs` をダブルクリックします。通常起動先は `build/windows/Yohaku.exe`。2026-11-18に明るい新UI（下部カタログ・丸い道具ボタン）の版へ更新済みです。UEエディターは不要ですが、Pak・ライブラリー・Toolsを含む配布フォルダー全体が必要です。Gitには配布物や生成モデルの重みを含めないため、cloneだけでは起動できません。

## 操作と実装済み機能

- 下部カタログ（ライフシム系ゲームのビルドモードを参考にした構成）の左の「建築・家具・表面・照明」で分類を選び、上段の小分類（壁と部屋/ドアと窓/柱、床/壁）からタイルを選んで編集します。使用中の道具は青く表示。窓は種類ごとのタイルから直接配置できます。右上の丸ボタンに選択・同じもの(E)・削除(K)・配置を確認・視点（俯瞰/真上/歩く）・表示・設定、左上に戻す/やり直す/保存/ファイル。右欄は選択した対象の設定だけを表示します。
- Bで壁を左ドラッグし、50cmグリッドと水平/垂直/45度で作成。Shiftを押して開始すると矩形の部屋になります。交差・T接続を分割し、分岐を含む閉鎖輪郭は部屋へ、境界間の直線・折れ線は室の分割へ変換します。共有壁の削除で部屋を統合します。部屋は長方形ドラッグまたは自由な輪郭で作成。複数室、斜め壁、共有壁、角と壁のドラッグ、柱、窓・ドア、床・壁の仕上げ、天井高を扱います。自己交差・室の重なり・失効する開口を拒否し、壁の描き直しでも対応する仕上げを保持します。
- 家具は写真カードから選び、左クリックで配置。配置済みの家具もクリックで持ち、次のクリックで置きます。回転は右クリックで時計回り45度に統一。Alt中は10cmスナップを解除し、Shift中の新規配置は連続配置、Escで取消します。仮配置は保存/履歴を変えず、床からはみ出す位置は確定できません。複製・削除もできます。色や家具の交換は中心、または選択壁との符号付き外形距離を維持します。色の登録と交換を一度のUndoで戻せます。
- 床はクリックで1マス、ドラッグで矩形範囲、Shiftで部屋全体。壁材は1面、Shiftで部屋の壁全体。Gで床面グリッド、Eで同じ家具や仕上げを拾い、Kで対象を削除します。
- 部屋全体の50cm移動、柱・照明のクリック保持/再クリック配置/右クリック回転とEsc取消に対応。点・面照明の配置と編集、室内照明の強さ・色温度を変更できます。
- 家具カタログのPSFは新しい写真参照v4モデルです。6列の座面、肘の丸みと縫い目、背クッション、薄い下部を作り直し、両色のUE専用張地を新規作成しました。既存配置は自動交換せず、「色・家具を替える」でv4を選べます。形状・法線・粗さは写真からの推定です。
- 上部に保存・Undo/Redo・視点を集約。俯瞰と真上は画面比率・壁の高さ・操作パネルを考慮し、部屋全体を編集領域に収めます。右ドラッグでカメラ回転（家具を持つ時の右クリックと区別）、Shift+右ドラッグで平行移動、ホイールで拡縮。「表示」から左ドラッグによる視点操作も選べます。Escで道具を終了、Ctrl+Z/Yで履歴、Deleteで選択家具を削除します。
- 家具の立体外形とドアの掃引範囲から干渉候補を表示。始終点と幅を指定する通路探索は100mm格子の保守的な近似です。詳細設定の「家具との表面距離を測る」は描画元三角形を非同期で計測します。内部への包含や実物の誤差、安全性の保証は含みません。
- 日本語フォントはOFLのNoto Sans JPを同梱。白い浮遊パネルと青の選択色、丸い道具ボタンの明るいUI。アイコンはコード描画のオリジナルです。
- 商品URLからFLYMEeの掲載寸法・色・写真・出典を取得し、部屋とは独立した候補として保存。URL→仕様選択→写真から生成→試し置きの順で操作できます。
- TripoSRで実形状と商品写真ごとの専用PBRマップをローカル生成。2色のPSF試作をユーザーのモデル一覧へ追加済みです。既存PSFの素材を生成家具へ流用しません。旧Hunyuan形状の読込は維持し、生成実装はarchiveへ退役しました。
- ローカル保存はscene v4。v1〜v3の家具ID・配置・仕上げを保持して読込み、明示保存まで元ファイルを変更しません。欠損モデルや破損データは読込全体を拒否します。

生成家具は**未採用試作**です。単眼写真の隠れ面・形状・粗さ・金属領域・微細法線には推定を含みます。掲載外寸への寸法合わせは、実物形状の精度を証明しません。アプリの公式資料調査はPSF向けに実装していますが、直接取得した資料では単位が省略されており、公式原サイトも403を返すため照合は保留中です。検索経由で公式のcm記載を追加確認しましたが、色名の表現差・別経路照合・原資料固定が残ります。出典付き訂正・正式採用、校正済みの形状/素材品質、実入力から表示までの遅延測定は未完了です。

未保存でウィンドウの×を押すと、保存・破棄・キャンセルを確認します。終了確認が表示されなかったWindows配布版の不具合を修正済みです。共有壁の削除では床材・家具・開口を保持して部屋を統合します。高さ/室内照明の不一致や、50cmセル内で異なる床材を保存できない場合は変更を拒否します。穴や入れ子の床領域は未対応です。

## 保存と移行

ユーザー別の `%LOCALAPPDATA%/Yohaku` に保存します。

| フォルダー | 内容 |
|---|---|
| `Layouts` | `current.yohaku.json` の部屋と家具配置 |
| `ProductCandidates` | 保存した商品情報 |
| `Models` | 不変IDごとの形状・写真・PBRマップ・来歴・品質記録 |
| `LocalGeneration` | このPCの生成環境設定 |

別PCへ移す場合は配布フォルダー全体と、Layouts/ProductCandidates/Modelsを別途移します。モデルが欠けると配置を復元できません。生成環境のパスは別PCで準備し直します。

## ローカル生成の準備

このPCのComfyUI同梱Python 3.13とCUDAを使用します。有料APIは使いません。商品写真・公式資料の取得と初回モデル取得にネット接続が必要です。部屋編集自体にPythonは不要です。

```powershell
C:/AI/ComfyUI_windows_portable/python_embeded/python.exe tools/setup-generation.py
```

現在の写真生成はTRELLIS.2を使用します。必要な重みと専用パッケージを用意してからセットアップを実行します。スクリプトはComfyUIの版と重みのSHA-256を照合して、アプリの実行設定を書き込みます。重みの出典、配置先、ハッシュは `apps/ue/Tools/generation-models.json` に記録しています。

## 開発と検証

UE5.8.2、Visual Studio C++、Windows SDKを使用します。UEの場所は `YOHAKU_UE_ROOT` で変更できます。

```powershell
powershell -NoProfile -File tools/build-native.ps1 -Package -ArchiveDirectory build/native-validation/check
powershell -NoProfile -File tools/test-native.ps1 -Executable build/native-validation/check/Windows/Yohaku.exe
powershell -NoProfile -File tools/test-interaction-native.ps1 -Executable build/native-validation/check/Windows/Yohaku.exe
powershell -NoProfile -File tools/test-python.ps1
```

ビルドの既定出力は `build/native-validation` 配下の新規フォルダーです。`-ArchiveDirectory` で名前を指定する場合も、別の検証フォルダーを用意してください。通常版の反映では `tools/promote-native.ps1 -Source <検証済みのWindowsディレクトリ> -Verification <package-verification.json>` を使います。配布物の検証記録は `tools/test-native.ps1` が作成します。反映した実行ファイルで起動・再起動を再確認し、失敗時は直前の通常版を復元します。Native Automationだけを実行する場合は `tools/test-native.ps1 -CoreOnly` を使います。検証の保存先と証跡は実行ごとに `artifacts` 配下に作成します。

別プロセスの保存と削除の競合は `tools/test-layout-processes.ps1`、通常版の反映と復旧の手順は `tools/test-native-promotion.ps1` で確認できます。

Pythonの検証は `local-runtime` に準備したパッケージを使用し、`-Python` で起動するPythonを指定できます。現行の生成経路で無効になっている面の直交化を調べる場合は `-Experimental` を指定します。過去のメッシュを使った診断には `YOHAKU_MESH_DIAGNOSTIC` に `mesh-diagnostic.npz` のパスを指定します。

実商品取得とネットワークの確認は `tools/test-product-native.ps1` と `tools/test-native-network.ps1` を使用します。`tools/test-expansion-native.ps1` は `-StudyJob` / `-SecondStudyJob`、実生成は `-Generate` を指定します。

1920x1080、生成家具20点・100万三角形、カメラ周回・配置変更・定期保存を含むShippingの30分試験を完走しました。測定3区間のフレーム時間p95は8.02/8.04/8.05ms。これは当該PC・同じ生成アセット20点での結果であり、全商品や実物再現性の合格ではありません。

最新UI版の検査は `artifacts/studio-ui-*.log`、配置操作26項目は `tools/test-interaction-native.ps1`。配布ファイルのSHA256と保存保全は `artifacts/studio-ui-release.json`、実入力確認は `artifacts/studio-ui-validation.md`。前版の記録は `artifacts/intuitive-*` に保持しています。退役ビルドは [削除対象一覧](build/削除対象一覧.md) に理由を記載しています。

## ソース構成

| 場所 | 責務 |
|---|---|
| `apps/ue/Source/YohakuCore` | mmシーン、幾何、検証、コマンド、履歴、JSON |
| `apps/ue/Source/Yohaku` | Slate、入力、描画、保存、商品調査・モデル管理 |
| `apps/ue/Content` | 専用家具資産・材質・写真カード・編集マップ |
| `apps/ue/Tools` | 資産準備とローカル生成worker |
| `workers/import` / `packages/contracts` | 将来のサーバー用。配布アプリには未接続 |
| `archive` | 退役実装・旧資料。現行ビルドから参照しない |

[現状と再開手順](.ai/HANDOFF.md)、[ADR-007](docs/ADR-007_直感的UIと商品品質.md)、[ADR-008](docs/ADR-008_Sims4操作とタイポグラフィ.md)、[基本設計書](docs/基本設計書.md)、[詳細設計書](docs/詳細設計書.md)を参照してください。認証・サーバー保存・共有・ジョブは将来設計です。
