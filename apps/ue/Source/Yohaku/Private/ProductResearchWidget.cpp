#include "ProductResearchWidget.h"
#include "ProductPage.h"
#include "ProductResearch.h"
#include "GenerationJobStorage.h"
#include "Async/Async.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "RoomEditorStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/Texture2D.h"
#include "TextureResources.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"

namespace
{
void OpenJobStorage(TWeakPtr<SWidget> Owner, const FString &PhotoRoot, const FString &TextRoot)
{
    Async(EAsyncExecution::ThreadPool, [Owner, PhotoRoot, TextRoot]() {
        auto Entries = Yohaku::GenerationJobStorage::Inspect(PhotoRoot, TextRoot);
        AsyncTask(ENamedThreads::GameThread, [Owner, PhotoRoot, TextRoot, Entries=MoveTemp(Entries)]() {
            if (!Owner.IsValid()) return;
            auto List = SNew(SVerticalBox);
            int64 Total = 0, Duplicates = 0;
            for (const auto &Entry : Entries) { Total += Entry.Bytes; Duplicates += Entry.DuplicateBytes; }
            List->AddSlot().AutoHeight().Padding(8)[SNew(STextBlock).Text(FText::FromString(FString::Printf(
                TEXT("%d件　合計 %.1f MiB　照合済みの重複 %.1f MiB"), Entries.Num(), Total/1048576., Duplicates/1048576.)))];
            for (const auto &Entry : Entries)
            {
                const TCHAR *State = Entry.State == TEXT("legacy-published") ? TEXT("旧履歴・保存済み") :
                    Entry.State == TEXT("published") ? TEXT("保存済み") :
                    Entry.State == TEXT("failed") ? TEXT("失敗") :
                    Entry.State == TEXT("cancelled") ? TEXT("取消") : TEXT("作業中または判定保留");
                auto Row = SNew(SHorizontalBox);
                const FString Label = Entry.Label.IsEmpty() ? Entry.Id.Left(8) : Entry.Label;
                Row->AddSlot().FillWidth(1).Padding(6)[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(FString::Printf(
                    TEXT("%s %s\n%s　%.1f MiB"), Entry.bText ? TEXT("文章") : TEXT("写真"), *Label, State, Entry.Bytes/1048576.)))];
                if (Entry.DuplicateBytes > 0)
                {
                    auto Result = SNew(STextBlock);
                    Row->AddSlot().AutoWidth().Padding(6)[Result];
                    Row->AddSlot().AutoWidth().Padding(6)[SNew(SButton)
                        .Text(FText::FromString(FString::Printf(TEXT("重複 %.1f MiB を整理"), Entry.DuplicateBytes/1048576.)))
                        .OnClicked_Lambda([Entry, Root=Entry.bText ? TextRoot : PhotoRoot, Weak=TWeakPtr<STextBlock>(Result)]() {
                            if (auto Text = Weak.Pin()) Text->SetText(FText::FromString(TEXT("再照合中…")));
                            Async(EAsyncExecution::ThreadPool, [Entry, Root, Weak]() {
                                const int64 Bytes = Yohaku::GenerationJobStorage::CleanLegacy(Root, Entry);
                                AsyncTask(ENamedThreads::GameThread, [Weak, Bytes]() {
                                    if (auto Text = Weak.Pin()) Text->SetText(FText::FromString(Bytes > 0 ?
                                        FString::Printf(TEXT("%.1f MiB を整理"), Bytes/1048576.) : FString(TEXT("整理対象なし"))));
                                });
                            });
                            return FReply::Handled();
                        })];
                }
                List->AddSlot().AutoHeight().Padding(4)[Row];
            }
            FSlateApplication::Get().AddWindow(SNew(SWindow).Title(FText::FromString(TEXT("生成履歴の容量管理")))
                .ClientSize(FVector2D(650, 430))[SNew(SScrollBox) + SScrollBox::Slot()[List]]);
        });
    });
}
}

void SProductResearch::Construct(const FArguments &Args)
{
    Research = Args._Research;
    CloseAction = Args._OnClose;
    const auto R = Research;
    const auto Close = Args._OnClose;
    const auto Place = Args._OnPlaceStudy;
    const auto OpenBrowser = Args._OnOpenBrowser;
    const auto GenerationBlock = [R]() -> FString {
        if (R->IsFetching()) return TEXT("商品情報を読み込んでいます。");
        if (!R->Result.IsSet()) return TEXT("先に商品ページを読み込んでください。");
        if (const FString Block = Yohaku::ProductGenerationBlock(*R->Result); !Block.IsEmpty()) return Block;
        if (!R->CanSaveCandidate()) return TEXT("商品候補の保存先を読み込めないため、生成待ちに追加できません。");
        if (R->GenerationVariantId.IsEmpty()) return TEXT("写真のある色・仕様を選んでください。");
        if (!R->LocalGeneration.Available()) return TEXT("このPCでの3D生成に必要な環境の準備が必要です。");
        return {};
    };
    // unico refuses the app's own request: its URLs open in the in-app browser, where the page is added.
    auto Load = [R, OpenBrowser]() {
        FString Canonical, Error;
        if (Yohaku::ValidateProductUrl(R->Input.TrimStartAndEnd(), Canonical, Error) && Yohaku::IsUnicoProductUrl(Canonical) &&
            OpenBrowser.IsBound())
            OpenBrowser.Execute(R->Input.TrimStartAndEnd());
        else
            R->Start();
    };
    auto Text = [](const FString &Value, int32 Size = 12) {
        return SNew(STextBlock)
            .Text(FText::FromString(Value))
            .Font(YohakuUI::Font(Size, Size >= 16))
            .ColorAndOpacity(YohakuUI::Ink);
    };
    auto Button = [Text](const FString &Label, TFunction<void()> Action, TFunction<bool()> Enabled,
                         bool Primary = false) {
        return SNew(SButton)
            .ButtonStyle(Primary ? &YohakuUI::PrimaryButtonStyle() : &YohakuUI::EditorButtonStyle())
            .ContentPadding(FMargin(16, 11))
            .IsEnabled_Lambda([Enabled]() { return Enabled(); })
            .OnClicked_Lambda([Action]() {
                Action();
                return FReply::Handled();
            })[SNew(STextBlock)
                   .Font(YohakuUI::Font(12, true))
                   .ColorAndOpacity(FSlateColor::UseForeground())
                   .Text(FText::FromString(Label))];
    };
    auto Variants =
        SNew(SComboButton)
            .ContentPadding(FMargin(10, 7))
            .ButtonStyle(&YohakuUI::EditorButtonStyle())
            .IsEnabled_Lambda([R]() { return R->Result.IsSet() && !R->IsFetching(); })
            .ButtonContent()[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Ink).Text_Lambda([R]() {
                if (R->Result.IsSet())
                    for (const auto &V : R->Result->Variants)
                        if (V.Id == R->GenerationVariantId)
                            return FText::FromString(V.Name);
                return FText::FromString(TEXT("色・仕様を選ぶ"));
            })]
            .OnGetMenuContent_Lambda([R, Text]() -> TSharedRef<SWidget> {
                auto List = SNew(SVerticalBox);
                if (R->Result.IsSet())
                    for (const auto &V : R->Result->Variants)
                    {
                        const FString Id = V.Id;
                        List->AddSlot().AutoHeight().Padding(
                            2)[SNew(SButton)
                                   .ButtonStyle(&YohakuUI::EditorButtonStyle())
                                   .IsEnabled(!V.ImageUrl.IsEmpty())
                                   .OnClicked_Lambda([R, Id]() {
                                       R->GenerationVariantId = Id;
                                       FSlateApplication::Get().DismissAllMenus();
                                       return FReply::Handled();
                                   })[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Ink).WrapTextAt(370)
                                       .Text(FText::FromString(V.Name + (V.ImageUrl.IsEmpty()
                                           ? TEXT("\n") + (V.ImageNote.IsEmpty() ? TEXT("対応する写真を特定できません") : V.ImageNote) : TEXT(""))))]];
                    }
                return SNew(SBox).WidthOverride(390).MaxDesiredHeight(
                    330)[YohakuUI::MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[List])];
            });
    auto Saved =
        SNew(SComboButton)
            .ContentPadding(FMargin(10, 7))
            .ButtonStyle(&YohakuUI::EditorButtonStyle())
            .IsEnabled_Lambda([R]() { return !R->IsFetching(); })
            .ButtonContent()[Text(TEXT("保存した商品"))]
            .OnGetMenuContent_Lambda([R, Text]() -> TSharedRef<SWidget> {
                R->ReloadCandidates();
                auto List = SNew(SVerticalBox);
                if (R->SavedCandidates().IsEmpty())
                    List->AddSlot().AutoHeight()[Text(TEXT("保存した商品はありません"))];
                for (const auto &Item : R->SavedCandidates())
                {
                    const auto Id = Item.Id;
                    List->AddSlot().AutoHeight().Padding(3)[SNew(SButton)
                                                                .ButtonStyle(&YohakuUI::EditorButtonStyle())
                                                                .OnClicked_Lambda([R, Id]() {
                                                                    R->OpenCandidate(Id);
                                                                    FSlateApplication::Get().DismissAllMenus();
                                                                    return FReply::Handled();
                                                                })[SNew(STextBlock)
                                                                       .Font(YohakuUI::Font())
                                                                       .ColorAndOpacity(YohakuUI::Ink)
                                                                       .WrapTextAt(360)
                                                                       .Text(FText::FromString(Item.Source.Name))]];
                }
                return SNew(SBox).WidthOverride(400).MaxDesiredHeight(
                    260)[YohakuUI::MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[List])];
            });
    auto Content = SNew(SHorizontalBox);
    auto Left = SNew(SVerticalBox);
    Left->AddSlot().FillHeight(
        1)[SNew(SBorder)
               .BorderImage(YohakuUI::PanelBrush())
               .BorderBackgroundColor(YohakuUI::FieldBackground)
               .Padding(12)[SNew(SOverlay) + SOverlay::Slot()[SNew(SBox).Visibility_Lambda([this]() {
                                return ReferenceTexture.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;
                            })[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&ReferenceBrush)]]] +
                            SOverlay::Slot()
                                .HAlign(HAlign_Center)
                                .VAlign(VAlign_Center)[SNew(STextBlock)
                                                           .Font(YohakuUI::Font())
                                                           .ColorAndOpacity(YohakuUI::Muted)
                                                           .WrapTextAt(220)
                                                           .Visibility_Lambda([this]() {
                                                               return ReferenceTexture.IsValid()
                                                                          ? EVisibility::Collapsed
                                                                          : EVisibility::Visible;
                                                           })
                                                           .Text(FText::FromString(TEXT(
                                                               "商品を調べて色・仕様を選び、家具を作成します")))]]];
    Left->AddSlot().AutoHeight().Padding(0, 14, 0, 6)[Text(TEXT("2  色・仕様を選択"), 12)];
    Left->AddSlot().AutoHeight().Padding(0, 0, 0, 12)[Variants];
    Left->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(SBox)
        .Visibility_Lambda([R, OpenBrowser]() {
            return OpenBrowser.IsBound() && R->Result.IsSet() && Yohaku::IsUnicoProductId(R->Result->ProductId)
                ? EVisibility::Visible : EVisibility::Collapsed;
        })[Button(TEXT("unicoで別の色を選ぶ"), [R, OpenBrowser]() {
            if (R->Result.IsSet()) OpenBrowser.ExecuteIfBound(R->Result->SourceUrl);
        }, [R]() { return !R->IsFetching(); })]];
    Left->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(STextBlock).Font(YohakuUI::Font(10))
        .ColorAndOpacity(YohakuUI::Muted).Text_Lambda([R]() {
            if (!R->Result.IsSet()) return FText::GetEmpty();
            const auto *V = R->Result->Variants.FindByPredicate([R](const auto &P) { return P.Id == R->GenerationVariantId; });
            return FText::FromString(V ? FString::Printf(TEXT("掲載写真候補 %d枚 / 色・仕様・方向を確認して使用"), V->Images.Num()) : FString());
        })];
    Left->AddSlot().AutoHeight()[Button(
        TEXT("3  生成する・生成待ちに追加"), [R]() { R->Generate(R->GenerationVariantId); },
        [GenerationBlock]() { return GenerationBlock().IsEmpty(); }, true)];
    Left->AddSlot().AutoHeight()[SNew(SBox).Padding(FMargin(0, 6, 0, 0))
        .Visibility_Lambda([GenerationBlock]() { return GenerationBlock().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
        [SNew(STextBlock).Font(YohakuUI::Font(11)).ColorAndOpacity(YohakuUI::Ink).AutoWrapText(true)
            .Text_Lambda([GenerationBlock]() { return FText::FromString(GenerationBlock()); })]];
    Left->AddSlot().AutoHeight().Padding(0, 8)[Button(
        TEXT("4  部屋に配置する"), [Place]() { Place.ExecuteIfBound(); },
        [R]() { return !R->IsFetching() && R->DisplayedModel().IsSet(); }, true)];
    Left->AddSlot().AutoHeight().Padding(0, 4)[Button(
        TEXT("元の形のまま表面を作り直す"), [R]() { R->RegenerateSurface(FString()); },
        [R]() { const auto A = R->DisplayedModel(); return A.IsSet() && A->bSurfaceRebuildSupported && R->LocalGeneration.Available(); })];
    Left->AddSlot().AutoHeight().Padding(0, 4)[SNew(SBox)
        .Visibility_Lambda([R]() {
            const auto A = R->DisplayedModel();
            return A.IsSet() && A->bSurfaceRebuildSupported ? EVisibility::Visible : EVisibility::Collapsed;
        })[Button(TEXT("形から作り直す"), [R]() { R->RegenerateShape(); },
            [R]() { return R->LocalGeneration.Available(); })]];
    auto Right = SNew(SVerticalBox);
    Right->AddSlot().AutoHeight()
        [SNew(STextBlock).ColorAndOpacity(YohakuUI::Ink).WrapTextAt(340).Font(YohakuUI::Font(18)).Text_Lambda([R]() {
            return FText::FromString(R->Result.IsSet()                   ? R->Result->Name
                                     : R->DisplayedModel().IsSet() ? R->DisplayedModel()->Name
                                                                         : TEXT("商品情報と作成状況"));
        })];
    Right->AddSlot().AutoHeight().Padding(0,8)[Button(TEXT("商品ページを開く"),[R]() {
        const auto Url=R->Result.IsSet()?R->Result->SourceUrl:R->DisplayedModel().IsSet()?R->DisplayedModel()->SourceUrl:FString();
        FString Error; if (!Yohaku::OpenProductPage(Url,Error)) R->Status=Error;
    },[R]() { return R->Result.IsSet() || (R->DisplayedModel().IsSet() && !R->DisplayedModel()->SourceUrl.IsEmpty() && !Yohaku::IsOwnedProductId(R->DisplayedModel()->ProductId)); })];
    Right->AddSlot().AutoHeight().Padding(
        0,
        14)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Ink).WrapTextAt(340).Text_Lambda([R]() {
        if (!R->Result.IsSet())
        {
            if (R->DisplayedModel().IsSet())
            {
                const auto Size = R->DisplayedModel()->Size;
                return FText::FromString(
                    FString::Printf(TEXT("幅 %.1f × 奥行 %.1f × 高さ %.1f cm\n%s"),
                                    Size.X / 10, Size.Y / 10, Size.Z / 10,
                                    R->DisplayedModel()->DimensionStatus == TEXT("partial-height-estimated")
                                        ? TEXT("全高は生成形状の比率から推定 / 公式資料との照合前")
                                        : TEXT("掲載寸法 / 公式資料との照合前")));
            }
            return FText::FromString(TEXT("FLYMEeの商品URLから、寸法と色・仕様を調べます。"));
        }
        const auto &P = R->Result.GetValue();
        if (!Yohaku::ProductGenerationBlock(P).IsEmpty())
            return FText::GetEmpty();
        const auto *V = P.Variants.FindByPredicate([R](const auto &Item) { return Item.Id == R->GenerationVariantId; });
        const bool HasVariantSize = V && V->WidthMm > 0 && V->DepthMm > 0 && V->HeightMm > 0;
        const auto Model=R->DisplayedModel();
        if(Model.IsSet() && Model->SourceUrl==P.SourceUrl && Model->VariantId==R->GenerationVariantId &&
            Model->DimensionStatus==TEXT("partial-height-estimated"))
            return FText::FromString(FString::Printf(
                TEXT("幅 %.1f × 奥行 %.1f × 全高（推定） %.1f cm\n掲載の本体高さ %.1f cm / 全高は生成形状の比率から推定"),
                Model->Size.X/10,Model->Size.Y/10,Model->Size.Z/10,(HasVariantSize?V->HeightMm:P.HeightMm)/10));
        return FText::FromString(
            FString::Printf(TEXT("幅 %.1f × 奥行 %.1f × 高さ %.1f cm\n掲載寸法 / 公式資料との照合前"),
                            (HasVariantSize ? V->WidthMm : P.WidthMm) / 10,
                            (HasVariantSize ? V->DepthMm : P.DepthMm) / 10,
                            (HasVariantSize ? V->HeightMm : P.HeightMm) / 10));
    })];
    Right->AddSlot().AutoHeight().Padding(
        0,
        8)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([R]() {
        return FText::FromString(R->Status);
    })];
    Right->AddSlot().AutoHeight().Padding(0, 8)[SNew(STextBlock).Font(YohakuUI::Font(10))
        .ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([R]() {
            return FText::FromString(R->Result.IsSet() && Yohaku::ProductGenerationBlock(*R->Result).IsEmpty()
                ? R->Result->AlternateConfiguration : FString());
        })];
    Right->AddSlot().AutoHeight().Padding(
        0, 8)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Ink).WrapTextAt(340).Text_Lambda([R]() {
        return FText::FromString(R->DisplayedGenerationStatus().IsEmpty()
                                     ? (R->LocalGeneration.Available()
                                            ? TEXT("形は基準写真から作り、別角度の写真があれば輪郭を照合します。")
                                            : TEXT("ローカル生成の準備が必要です。"))
                                     : R->DisplayedGenerationStatus());
    })];
    Right->AddSlot().AutoHeight().Padding(0, 8)
        [SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([this]() {
            return FText::FromString(ReferenceError);
        })];
    Right->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).Font(YohakuUI::Font(10))
        .ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([R]() {
            const auto A = R->DisplayedModel();
            if (!A.IsSet() || !A->bSurfaceRebuildSupported) return FText::GetEmpty();
            const auto &Quality = A->QualitySummary;
            if ((Quality.Contains(TEXT("輪郭")) && Quality.StartsWith(TEXT("【下書き】"))) ||
                Quality.Contains(TEXT("すき間が")) || Quality.Contains(TEXT("伸縮しています")) ||
                Quality.Contains(TEXT("形が一致しません")))
                return FText::FromString(TEXT("形を確認してください。手持ち家具は横や背面の全体写真を追加すると照合できます。"));
            if (Quality.Contains(TEXT("模様の位置は推定")) || Quality.Contains(TEXT("素材を確定できず")))
                return FText::FromString(TEXT("色や模様を確認してください。詳細から、表面を作り直す写真を選べます。"));
            return FText::GetEmpty();
        })];
    Right->AddSlot().AutoHeight().Padding(
        0, 8)[Button(TEXT("商品を保存"), [R]() { R->SaveCandidate(); }, [R]() { return R->CanSaveCandidate(); })];
    Right->AddSlot().AutoHeight()
        [SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([R]() {
            return FText::FromString(R->CandidateStatus);
        })];
    Right->AddSlot().AutoHeight().Padding(0, 14)[Text(TEXT("生成予約・履歴"), 14)];
    Right->AddSlot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
        .WrapTextAt(340).Text_Lambda([R]() { return FText::FromString(R->GenerationQueue().JournalNotice().IsEmpty()
            ? R->QueueProgress() : R->GenerationQueue().JournalNotice()); })];
    Right->AddSlot().AutoHeight()[SAssignNew(QueueRows, SVerticalBox)];
    Right->AddSlot().AutoHeight().Padding(0, 8)[Text(TEXT("生成は1件ずつ実行します。画面を閉じても続行します。\nアプリを終了すると、実行中・待機中の予約は取り消されます。"), 10)];
    Right->AddSlot().FillHeight(1).Padding(
        0, 12)[SNew(SScrollBox) + SScrollBox::Slot()[SNew(SExpandableArea)
                                                         .BorderImage(YohakuUI::PanelBrush())
                                                         .BorderBackgroundColor(YohakuUI::SurfaceRaised)
                                                         .InitiallyCollapsed(true)
                                                         .HeaderContent()[Text(TEXT("出典・寸法と品質の詳細"))]
                                                         .BodyContent()[SNew(SVerticalBox) +
                                                            SVerticalBox::Slot().AutoHeight()[SNew(STextBlock)
                                                                .Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted)
                                                                .WrapTextAt(320).Text_Lambda([R]() { return FText::FromString(R->Summary()); })] +
                                                            SVerticalBox::Slot().AutoHeight()[SAssignNew(PhotoUseRows, SVerticalBox)]]]];
    Content->AddSlot().FillWidth(.44f).Padding(0, 0, 20, 0)[Left];
    Content->AddSlot().FillWidth(.56f)[SNew(SScrollBox) + SScrollBox::Slot()[Right]];
    ChildSlot
        [SNew(SBorder)
             .BorderImage(YohakuUI::PanelBrush())
             .BorderBackgroundColor(YohakuUI::Paper)
             .Padding(28)
                 [SNew(SVerticalBox) +
                  SVerticalBox::Slot().AutoHeight()
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(TEXT("商品から家具を追加"), 22)] +
                       SHorizontalBox::Slot().AutoWidth()[Button(
                           TEXT("閉じる"), [Close]() { Close.ExecuteIfBound(); }, []() { return true; })]] +
                  SVerticalBox::Slot().AutoHeight().Padding(
                      0, 5, 0, 20)[Text(TEXT("商品URLを読み込むか、「ブラウザで探す」でFLYMEe・unicoの商品ページを開いて追加し、色を選んで、このPCで3D家具を作成します。"), 11)] +
                  SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 7)[Text(TEXT("1  商品URL"), 12)] +
                  SVerticalBox::Slot().AutoHeight()
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().FillWidth(1).Padding(
                           0, 0, 12, 0)[SNew(SEditableTextBox)
                                            .Style(&YohakuUI::EditorTextBoxStyle())
                                            .Font(YohakuUI::Font(12))
                                            .IsReadOnly_Lambda([R]() { return R->IsFetching(); })
                                            .Text_Lambda([R]() { return FText::FromString(R->Input); })
                                            .HintText(FText::FromString(TEXT("https://flymee.jp/product/... / https://www.unico-fan.co.jp/products/...")))
                                            .OnTextChanged_Lambda([R](const FText &T) { R->SetInput(T.ToString()); })
                                            .OnTextCommitted_Lambda([R, Load](const FText &, ETextCommit::Type Type) {
                                                if (Type == ETextCommit::OnEnter && !R->IsFetching())
                                                    Load();
                                            })] +
                       SHorizontalBox::Slot().AutoWidth()[Button(
                           TEXT("商品を読み込む"), [Load]() { Load(); },
                           [R]() { return !R->IsFetching() && !R->Input.TrimStartAndEnd().IsEmpty(); }, true)] +
                       SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)[Button(
                           TEXT("ブラウザで探す"), [OpenBrowser]() { OpenBrowser.ExecuteIfBound(FString()); },
                           []() { return true; })]] +
                  SVerticalBox::Slot().AutoHeight().Padding(
                      0, 10, 0,
                      0)[SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()[Saved] +
                         SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[Button(TEXT("生成履歴の容量管理"), [Weak=TWeakPtr<SWidget>(AsShared())]() {
                             OpenJobStorage(Weak, Yohaku::FLocalModels::Root(), Yohaku::FTextModels::Root());
                         }, []() { return true; })] +
                         SHorizontalBox::Slot().AutoWidth().Padding(10, 0)[SNew(SBox).Visibility_Lambda(
                             [R]() { return R->IsFetching() ? EVisibility::Visible : EVisibility::Collapsed; })[Button(
                             TEXT("処理を中止"), [R]() { R->Cancel(); }, []() { return true; })]]] +
                  SVerticalBox::Slot().FillHeight(1).Padding(0, 18, 0, 0)[Content]]];
}
void SProductResearch::Tick(const FGeometry &Geometry, double Time, float Delta)
{
    SCompoundWidget::Tick(Geometry, Time, Delta);
    if (QueueRows.IsValid() && QueueRevision != Research->GenerationQueue().Revision)
    {
        QueueRevision = Research->GenerationQueue().Revision;
        QueueRows->ClearChildren();
        int32 Waiting = 0;
        for (const auto &Job : Research->GenerationQueue().Entries())
        {
            const auto Id = Job.Id;
            const bool Pending = Job.State == EGenerationJobState::Pending;
            const bool Running = Job.State == EGenerationJobState::Running;
            const bool Interrupted = Job.State == EGenerationJobState::Interrupted;
            FString State = Pending ? FString::Printf(TEXT("待機 %d番目"), ++Waiting) : Running ? TEXT("生成中") :
                Job.State == EGenerationJobState::Succeeded ? TEXT("完了") :
                Job.State == EGenerationJobState::Failed ? TEXT("失敗") : Interrupted ? TEXT("中断") : TEXT("取消済み");
            auto Row = SNew(SHorizontalBox);
            Row->AddSlot().FillWidth(1)[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
                .WrapTextAt(270).Text(FText::FromString(State + TEXT(" / ") + (Job.Kind == EGenerationJobKind::Text ? TEXT("文章 / ") + Job.Prompt : Job.Source.Name + TEXT(" / ") + Job.VariantName) +
                    (Job.State == EGenerationJobState::Failed || Interrupted ? TEXT("\n") + Job.Status : FString())))];
            if (Pending || Running || Interrupted || Job.Result.IsSet())
                Row->AddSlot().AutoWidth()[SNew(SButton).ButtonStyle(&YohakuUI::EditorButtonStyle())
                    .OnClicked_Lambda([R=Research,Id,Pending,Running,Interrupted]() {
                        if (Pending || Running) R->CancelGeneration(Id);
                        else if (Interrupted) R->RetryInterrupted(Id);
                        else R->SelectGenerated(Id);
                        return FReply::Handled();
                    })[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
                        .Text(FText::FromString(Pending ? TEXT("取消") : Running ? TEXT("中止") : Interrupted ? TEXT("再試行") : TEXT("確認")))]];
            if (Interrupted)
                Row->AddSlot().AutoWidth()[SNew(SButton).Text(FText::FromString(TEXT("破棄")))
                    .OnClicked_Lambda([R=Research,Id]() { R->CancelGeneration(Id); return FReply::Handled(); })];
            QueueRows->AddSlot().AutoHeight().Padding(0, 4)[Row];
        }
    }
    const auto Displayed = Research->DisplayedModel();
    const FString Id = Displayed.IsSet() ? Displayed->Id : FString();
    if (Id == ReferenceId)
        return;
    ReferenceId = Id;
    ReferenceBrush.SetResourceObject(nullptr);
    ReferenceTexture.Reset();
    ReferenceError.Empty();
    if (PhotoUseRows.IsValid()) PhotoUseRows->ClearChildren();
    PhotoUseBrushes.Reset();
    PhotoUseTextures.Reset();
    if (Id.IsEmpty())
        return;
    const auto &Asset = *Displayed;
    if (Asset.Id.StartsWith(TEXT("text-v2-"))) return;
    if (PhotoUseRows.IsValid())
        for (const auto &Photo : Asset.PhotoUseRows)
        {
            FString Error;
            UTexture2D *Preview = Photo.Thumbnail.IsEmpty() ? nullptr : Yohaku::LoadLocalTexture(Photo.Thumbnail, true, 8192, Error, false, Photo.Hash, 160);
            auto MakePhotoBrush = [this](UTexture2D *Texture) {
                PhotoUseTextures.Emplace(Texture);
                auto Brush = MakeShared<FSlateBrush>();
                Brush->SetResourceObject(Texture);
                Brush->ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
                PhotoUseBrushes.Add(Brush);
                return Brush;
            };
            auto Row = SNew(SHorizontalBox);
            if (Preview)
            {
                const auto Brush = MakePhotoBrush(Preview);
                Row->AddSlot().AutoWidth().Padding(0, 0, 8, 0)
                    [SNew(SBox).WidthOverride(56).HeightOverride(46)
                        [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&Brush.Get())]]];
            }
            Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)
                [SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
                    .Text(FText::FromString(Photo.Label)).AutoWrapText(true)];
            if (Asset.bSurfaceRebuildSupported && !Photo.PhotoId.IsEmpty() && Research->LocalGeneration.Available())
                Row->AddSlot().AutoWidth()
                    [SNew(SButton).Text(FText::FromString(TEXT("この写真で表面を作り直す")))
                        .OnClicked_Lambda([R=Research, Id=Photo.PhotoId]() {
                            R->RegenerateSurface(Id);
                            return FReply::Handled();
                        })];
            if (!Photo.PhotoId.IsEmpty()) PhotoUseRows->AddSlot().AutoHeight().Padding(0, 3)[Row];
            if (Photo.Comparison.IsEmpty()) continue;
            UTexture2D *Comparison = Yohaku::LoadLocalTexture(Photo.Comparison, true, 1024, Error, false, Photo.ComparisonHash, 646);
            if (!Comparison) continue;
            const auto Brush = MakePhotoBrush(Comparison);
            PhotoUseRows->AddSlot().AutoHeight().Padding(0, 3)
                [SNew(SVerticalBox) +
                    SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(10))
                        .ColorAndOpacity(YohakuUI::Muted).Text(FText::FromString(Photo.PhotoId.IsEmpty() ? Photo.Label : Photo.bAligned
                            ? TEXT("左　元写真　　右　3D（照合した角度）")
                            : TEXT("左　元写真　　右　3D（撮影角度を照合できませんでした）")))] +
                    SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredWidth(340).MaxDesiredHeight(175)
                        [SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&Brush.Get())]]]];
        }
    ReferenceError = TEXT("参照写真を表示できませんでした。");
    UTexture2D *Texture =
        Yohaku::LoadLocalTexture(Asset.ImageFile, true, 4096, ReferenceError, false, Asset.ImageHash, 600);
    if (!Texture)
        return;
    ReferenceTexture.Reset(Texture);
    ReferenceBrush.SetResourceObject(Texture);
    ReferenceBrush.ImageSize = FVector2D(Texture->GetSizeX(), Texture->GetSizeY());
    ReferenceError = TEXT("生成元の写真 / 背面・正面方向は推定。寸法・材質は未照合です。");
}
FReply SProductResearch::OnMouseButtonDown(const FGeometry &, const FPointerEvent &)
{
    return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Mouse);
}
FReply SProductResearch::OnKeyDown(const FGeometry &, const FKeyEvent &Event)
{
    if (Event.GetKey() == EKeys::Escape)
    {
        CloseAction.ExecuteIfBound();
    }
    return FReply::Handled();
}
