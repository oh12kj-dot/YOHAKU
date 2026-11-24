#include "ProductResearchWidget.h"
#include "ProductPage.h"
#include "ProductResearch.h"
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

void SProductResearch::Construct(const FArguments &Args)
{
    Research = Args._Research;
    CloseAction = Args._OnClose;
    const auto R = Research;
    const auto Close = Args._OnClose;
    const auto Place = Args._OnPlaceStudy;
    const auto OpenBrowser = Args._OnOpenBrowser;
    // unico refuses the app's own request: its URLs open in the in-app browser, where the page is added.
    auto Load = [R, OpenBrowser]() {
        FString Canonical, Error;
        if (Yohaku::ValidateProductUrl(R->Input.TrimStartAndEnd(), Canonical, Error) && Yohaku::IsUnicoProductUrl(Canonical) &&
            OpenBrowser.IsBound())
            OpenBrowser.Execute(Canonical);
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
    Left->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[SNew(STextBlock).Font(YohakuUI::Font(10))
        .ColorAndOpacity(YohakuUI::Muted).Text_Lambda([R]() {
            if (!R->Result.IsSet()) return FText::GetEmpty();
            const auto *V = R->Result->Variants.FindByPredicate([R](const auto &P) { return P.Id == R->GenerationVariantId; });
            return FText::FromString(V ? FString::Printf(TEXT("掲載写真候補 %d枚 / 色・仕様・方向を確認して使用"), V->Images.Num()) : FString());
        })];
    Left->AddSlot().AutoHeight()[Button(
        TEXT("3  生成する・生成待ちに追加"), [R]() { R->Generate(R->GenerationVariantId); },
        [R]() { return R->CanSaveCandidate() && !R->GenerationVariantId.IsEmpty() && R->LocalGeneration.Available(); },
        true)];
    Left->AddSlot().AutoHeight().Padding(0, 8)[Button(
        TEXT("4  部屋に配置する"), [Place]() { Place.ExecuteIfBound(); },
        [R]() { return !R->IsFetching() && R->DisplayedModel().IsSet(); }, true)];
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
            return FText::FromString(R->Result.IsSet() ? R->Result->AlternateConfiguration : FString());
        })];
    Right->AddSlot().AutoHeight().Padding(
        0, 8)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Ink).WrapTextAt(340).Text_Lambda([R]() {
        return FText::FromString(R->DisplayedGenerationStatus().IsEmpty()
                                     ? (R->LocalGeneration.Available()
                                            ? TEXT("複数方向の写真を優先します。別方向を確定できない場合は1方向で生成し、背面・側面は推定と表示します。")
                                            : TEXT("ローカル生成の準備が必要です。"))
                                     : R->DisplayedGenerationStatus());
    })];
    Right->AddSlot().AutoHeight().Padding(0, 8)
        [SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([this]() {
            return FText::FromString(ReferenceError);
        })];
    Right->AddSlot().AutoHeight().Padding(
        0, 8)[Button(TEXT("商品を保存"), [R]() { R->SaveCandidate(); }, [R]() { return R->CanSaveCandidate(); })];
    Right->AddSlot().AutoHeight()
        [SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(YohakuUI::Muted).WrapTextAt(340).Text_Lambda([R]() {
            return FText::FromString(R->CandidateStatus);
        })];
    Right->AddSlot().AutoHeight().Padding(0, 14)[Text(TEXT("生成予約・履歴"), 14)];
    Right->AddSlot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
        .WrapTextAt(340).Text_Lambda([R]() { return FText::FromString(R->QueueProgress()); })];
    Right->AddSlot().AutoHeight()[SAssignNew(QueueRows, SVerticalBox)];
    Right->AddSlot().AutoHeight().Padding(0, 8)[Text(TEXT("生成は1件ずつ実行します。画面を閉じても続行します。\nアプリを終了すると、実行中・待機中の予約は取り消されます。"), 10)];
    Right->AddSlot().FillHeight(1).Padding(
        0, 12)[SNew(SScrollBox) + SScrollBox::Slot()[SNew(SExpandableArea)
                                                         .BorderImage(YohakuUI::PanelBrush())
                                                         .BorderBackgroundColor(YohakuUI::SurfaceRaised)
                                                         .InitiallyCollapsed(true)
                                                         .HeaderContent()[Text(TEXT("出典・寸法と品質の詳細"))]
                                                         .BodyContent()[SNew(STextBlock)
                                                                            .Font(YohakuUI::Font())
                                                                            .ColorAndOpacity(YohakuUI::Muted)
                                                                            .WrapTextAt(320)
                                                                            .Text_Lambda([R]() {
                                                                                return FText::FromString(R->Summary());
                                                                            })]]];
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
            FString State = Pending ? FString::Printf(TEXT("待機 %d番目"), ++Waiting) : Running ? TEXT("生成中") :
                Job.State == EGenerationJobState::Succeeded ? TEXT("完了") :
                Job.State == EGenerationJobState::Failed ? TEXT("失敗") : TEXT("取消済み");
            auto Row = SNew(SHorizontalBox);
            Row->AddSlot().FillWidth(1)[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
                .WrapTextAt(270).Text(FText::FromString(State + TEXT(" / ") + (Job.Kind == EGenerationJobKind::Text ? TEXT("文章 / ") + Job.Prompt : Job.Source.Name + TEXT(" / ") + Job.VariantName) +
                    (Job.State == EGenerationJobState::Failed ? TEXT("\n") + Job.Status : FString())))];
            if (Pending || Running || Job.Result.IsSet())
                Row->AddSlot().AutoWidth()[SNew(SButton).ButtonStyle(&YohakuUI::EditorButtonStyle())
                    .OnClicked_Lambda([R=Research,Id,Pending,Running]() {
                        if (Pending || Running) R->CancelGeneration(Id); else R->SelectGenerated(Id);
                        return FReply::Handled();
                    })[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Ink)
                        .Text(FText::FromString(Pending ? TEXT("取消") : Running ? TEXT("中止") : TEXT("確認")))]];
            QueueRows->AddSlot().AutoHeight().Padding(0, 4)[Row];
        }
    }
    const FString Id = Research->DisplayedModel().IsSet() ? Research->DisplayedModel()->Id : FString();
    if (Id == ReferenceId)
        return;
    ReferenceId = Id;
    ReferenceBrush.SetResourceObject(nullptr);
    ReferenceTexture.Reset();
    ReferenceError.Empty();
    if (Id.IsEmpty())
        return;
    const auto Asset = Research->DisplayedModel().GetValue();
    if (Asset.Id.StartsWith(TEXT("text-v2-"))) return;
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
