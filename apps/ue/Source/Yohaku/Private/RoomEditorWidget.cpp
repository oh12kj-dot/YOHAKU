#include "RoomEditorWidget.h"
#include "ProductPage.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "ProductResearchWidget.h"
#include "ProductResearch.h"
#include "Rendering/DrawElementTypes.h"
#include "RoomController.h"
#include "SceneProjection.h"
#include "LayoutStorage.h"
#include "LocalModels.h"
#include "RoomEditorStyle.h"
#include "RoomToolIcon.h"
#include "TextureResources.h"
#include "TextModels.h"
#include "ProductBrowser.h"
#include "WebBrowserModule.h"
#include "TextModelThumbnail.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Views/SListView.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SLeafWidget.h"
#include "Algo/Count.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
using namespace YohakuUI;
namespace
{
// Layout metrics in Slate units; CameraCanvasRect uses the same numbers so framing avoids the panels.
constexpr float EdgeMargin = 16.f, ToolbarReserve = 84.f, DockOpenReserve = 262.f, DockClosedReserve = 108.f,
                InspectorWidth = 304.f, TileWidth = 88.f, TileHeight = 80.f;
const TCHAR *CategoryNames[] = {TEXT("建築"), TEXT("家具"), TEXT("表面"), TEXT("照明")};
const TCHAR *CategorySymbols[] = {TEXT("house"), TEXT("sofa"), TEXT("roller"), TEXT("bulb")};
const TCHAR *CategoryHints[] = {TEXT("壁・部屋・ドア・窓・柱"), TEXT("家具を選んで配置・商品や言葉から作成"),
                                TEXT("床材・壁材を塗る"), TEXT("照明の配置と部屋全体の明るさ")};

TSharedRef<SWidget> WindowTypeSelector(TWeakObjectPtr<ARoomController> C)
{
    return SNew(SComboButton).ButtonStyle(&EditorButtonStyle()).ContentPadding(FMargin(10, 8))
        .ButtonContent()[SNew(STextBlock).Font(Font()).ColorAndOpacity(Ink).WrapTextAt(150).Text_Lambda([C]() {
            return FText::FromString(C.IsValid() ? Yohaku::WindowTypeName(C->OpeningWindowType) : TEXT("窓の種類"));
        })]
        .OnGetMenuContent_Lambda([C]() -> TSharedRef<SWidget> {
            auto Menu = SNew(SVerticalBox);
            for (const auto Type : {Yohaku::EWindowType::Generic, Yohaku::EWindowType::SlidingFullHeight,
                                   Yohaku::EWindowType::SlidingWaist, Yohaku::EWindowType::Fixed, Yohaku::EWindowType::Casement})
                Menu->AddSlot().AutoHeight().Padding(2)[SNew(SButton).ButtonStyle(&EditorButtonStyle())
                    .ContentPadding(FMargin(12, 9)).OnClicked_Lambda([C, Type]() {
                        if (C.IsValid()) C->SetWindowType(Type);
                        FSlateApplication::Get().DismissAllMenus();
                        return FReply::Handled();
                    })[SNew(STextBlock).Font(Font()).ColorAndOpacity(Ink).Text(FText::FromString(Yohaku::WindowTypeName(Type)))]];
            return MenuSurface(Menu);
        });
}
class SModelPhoto : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SModelPhoto)
    {
    }
    SLATE_ARGUMENT(Yohaku::FAsset, Asset)
    SLATE_ARGUMENT(FString, TexturePath)
    SLATE_END_ARGS() void Construct(const FArguments &Args)
    {
        FString Error;
        const auto &Asset = Args._Asset;
        auto *Image = Args._TexturePath.IsEmpty()
                          ? Yohaku::LoadLocalTexture(Asset.ImageFile, true, 4096, Error, false, Asset.ImageHash, 256)
                          : LoadObject<UTexture2D>(nullptr, *Args._TexturePath);
        if (Image)
        {
            Texture.Reset(Image);
            Brush.SetResourceObject(Image);
            Brush.ImageSize = FVector2D(Image->GetSizeX(), Image->GetSizeY());
            ChildSlot[SNew(SScaleBox).Stretch(EStretch::ScaleToFit)[SNew(SImage).Image(&Brush)]];
        }
        else
            ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock)
                          .Font(YohakuUI::Font(10))
                          .Text(FText::FromString(TEXT("写真なし")))
                          .ColorAndOpacity(Muted)];
    }

  private:
    TStrongObjectPtr<UTexture2D> Texture;
    FSlateBrush Brush;
};
TSharedRef<STextBlock> Text(const FString &Label, int32 Size = 12)
{
    return SNew(STextBlock)
        .Text(FText::FromString(Label))
        .Font(YohakuUI::Font(Size, Size >= 15))
        .ColorAndOpacity(Size <= 10 ? Muted : Ink)
        .AutoWrapText(Size <= 11);
}
// Style is explicit at the call site (danger/primary); it must never be inferred from the label text.
TSharedRef<SButton> Button(const FString &Label, TFunction<void()> Action, const FString &Hint = FString(),
                           const FButtonStyle *StyleArg = nullptr)
{
    const FButtonStyle *Style = StyleArg ? StyleArg : &EditorButtonStyle();
    return SNew(SButton)
        .ButtonStyle(Style)
        .IsFocusable(false)
        .ContentPadding(FMargin(12, 8))
        .HAlign(HAlign_Center)
        .ToolTipText(FText::FromString(Hint))
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[SNew(STextBlock)
               .Font(Font(11, true))
               .ColorAndOpacity(FSlateColor::UseForeground())
               .Text(FText::FromString(Label))];
}
TSharedRef<SWidget> Separator()
{
    return SNew(SBox).WidthOverride(1).HeightOverride(28).Padding(0)[SNew(SBorder)
                                                                         .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                                                                         .BorderBackgroundColor(Line)];
}
// Round icon button for the floating toolbars. Active tools are filled with the accent colour.
TSharedRef<SWidget> RoundButton(const FString &Symbol, const FString &Hint, TFunction<void()> Action,
                                TFunction<bool()> Active = nullptr, const FButtonStyle *Style = nullptr,
                                float Size = 44.f)
{
    const bool Filled = Style == &ConfirmButtonStyle() || Style == &PrimaryButtonStyle();
    return SNew(SBox).WidthOverride(Size).HeightOverride(Size)[SNew(SButton)
        .ButtonStyle(Style ? Style : &RoundButtonStyle())
        .IsFocusable(false)
        .ContentPadding(0)
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        .ToolTipText(FText::FromString(Hint))
        .ButtonColorAndOpacity_Lambda([Active]() { return Active && Active() ? Accent : FLinearColor::White; })
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[SNew(SRoomToolIcon).Symbol(Symbol).Size(Size * .5f).Tint_Lambda([Active, Filled]() {
            return Filled || (Active && Active()) ? OnAccent : Ink;
        })]];
}
TSharedRef<SWidget> RoundMenu(const FString &Symbol, const FString &Hint, TFunction<TSharedRef<SWidget>()> Content,
                              float Size = 44.f)
{
    return SNew(SBox).WidthOverride(Size).HeightOverride(Size)[SNew(SComboButton)
        .ButtonStyle(&RoundButtonStyle())
        .HasDownArrow(false)
        .ContentPadding(0)
        .HAlign(HAlign_Center)
        .VAlign(VAlign_Center)
        .ToolTipText(FText::FromString(Hint))
        .ButtonContent()[SNew(SRoomToolIcon).Symbol(Symbol).Size(Size * .5f)]
        .OnGetMenuContent_Lambda([Content]() { return Content(); })];
}
TSharedRef<SWidget> ToolbarPill(TSharedRef<SWidget> Content)
{
    return SNew(SBorder).BorderImage(PillBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .94f)).Padding(FMargin(8, 6))
        [Content];
}
// Accepts full-width digits, signs and points (「２７」「．５」) as well as half-width ones.
struct FWideNumberInterface : TDefaultNumericTypeInterface<double>
{
    virtual bool IsCharacterValid(TCHAR Ch) const override
    {
        return TDefaultNumericTypeInterface<double>::IsCharacterValid(NarrowCharacter(Ch));
    }
    virtual TOptional<double> FromString(const FString &Text, const double &Existing) override
    {
        FString Narrow = Text;
        for (TCHAR &Ch : Narrow)
            Ch = NarrowCharacter(Ch);
        return TDefaultNumericTypeInterface<double>::FromString(Narrow.TrimStartAndEnd(), Existing);
    }
  private:
    static TCHAR NarrowCharacter(TCHAR Ch)
    {
        if (Ch >= 0xFF01 && Ch <= 0xFF5E) return TCHAR(Ch - 0xFEE0);
        if (Ch == 0x3000) return TEXT(' ');
        if (Ch == 0x30FC || Ch == 0x2212) return TEXT('-');
        return Ch;
    }
};
TSharedRef<SWidget> Field(const FString &Label, TFunction<double()> Get, TFunction<void(double)> Set, double Min,
                          double Max, double Step = 10, TFunction<bool()> Enabled = {})
{
    static const TSharedRef<INumericTypeInterface<double>> Wide = MakeShared<FWideNumberInterface>();
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 8, 0)
               [SNew(STextBlock).Font(YohakuUI::Font(11)).ColorAndOpacity(Ink).Text(FText::FromString(Label))] +
           SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(
               108)[SNew(SSpinBox<double>)
                        .Style(&EditorSpinStyle())
                        .IsEnabled_Lambda([Enabled]() { return !Enabled || Enabled(); })
                        .Font(YohakuUI::Font())
                        .MinValue(Min)
                        .MaxValue(Max)
                        .Delta(Step)
                        .MaxFractionalDigits(Step < 1 ? 2 : 1)
                        .TypeInterface(Wide)
                        .Value_Lambda([Get]() { return Get(); })
                        .OnValueCommitted_Lambda([Set](double V, ETextCommit::Type) { Set(V); })]];
}
TSharedRef<SWidget> Menu(TFunction<FString()> Caption, TFunction<TSharedRef<SWidget>()> Content)
{
    return SNew(SComboButton)
        .ContentPadding(FMargin(12, 8))
        .ButtonStyle(&EditorButtonStyle())
        .ButtonContent()[SNew(STextBlock)
                             .Font(YohakuUI::Font(11, true))
                             .ColorAndOpacity(Ink)
                             .Text_Lambda([Caption]() { return FText::FromString(Caption()); })
                             .AutoWrapText(false)]
        .OnGetMenuContent_Lambda([Content]() { return Content(); });
}
TSharedRef<SWidget> MenuBox(TSharedRef<SVerticalBox> Content)
{
    return SNew(SBox).WidthOverride(300).MaxDesiredHeight(
        360)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[Content])];
}
// Style of the door being placed, or of the selected door.
Yohaku::EDoorType CurrentDoorType(TWeakObjectPtr<ARoomController> C)
{
    if (!C.IsValid()) return Yohaku::EDoorType::Hinged;
    const auto *O = C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; });
    return O && O->Kind == Yohaku::EOpeningKind::Door ? O->DoorType : C->DraftDoorType;
}
// Hinge side and swing for hinged doors; for sliding doors the side it slides to and the face it runs on;
// for closet doors only the room side matters (where the knobs are).
FString DoorSwingLabel(Yohaku::EDoorType Type, bool End, bool Inward)
{
    if (Type == Yohaku::EDoorType::Sliding)
        return FString(End ? TEXT("終点側へ引く") : TEXT("始点側へ引く")) + (Inward ? TEXT("・内側") : TEXT("・外側"));
    if (Type == Yohaku::EDoorType::Closet)
        return Inward ? TEXT("内側に開く") : TEXT("外側に開く");
    return FString(End ? TEXT("終点側吊元・") : TEXT("始点側吊元・")) + (Inward ? TEXT("内開き") : TEXT("外開き"));
}
TSharedRef<SWidget> DoorSwingSelector(TWeakObjectPtr<ARoomController> C)
{
    return Menu([C]() {
        const auto Type = CurrentDoorType(C);
        return FString(Type == Yohaku::EDoorType::Sliding ? TEXT("引き方：") : TEXT("開き方：")) +
               DoorSwingLabel(Type, C.IsValid() && C->bHingeAtEnd, !C.IsValid() || C->bSwingInward);
    }, [C]() {
        auto M = SNew(SVerticalBox);
        const auto Type = CurrentDoorType(C);
        M->AddSlot().AutoHeight().Padding(4)[Text(TEXT("始点・終点は壁を描いた向きが基準です"), 10)];
        for (bool End : {false, true}) for (bool Inward : {true, false})
        {
            if (Type == Yohaku::EDoorType::Closet && End) continue;
            const FString Label = DoorSwingLabel(Type, End, Inward);
            M->AddSlot().AutoHeight().Padding(2)[Button(Label, [C, End, Inward]() {
                if (C.IsValid()) C->SetDoorSwing(End, Inward);
                FSlateApplication::Get().DismissAllMenus();
            })];
        }
        return MenuBox(M);
    });
}
// Width of the next door: common Japanese door widths, plus the selected door's own field in the inspector.
TSharedRef<SWidget> DoorWidthSelector(TWeakObjectPtr<ARoomController> C)
{
    return Menu([C]() {
        return FString::Printf(TEXT("幅：%dcm"), C.IsValid() ? FMath::RoundToInt32(C->DoorWidth / 10) : 80);
    }, [C]() {
        auto M = SNew(SVerticalBox);
        M->AddSlot().AutoHeight().Padding(4)[Text(TEXT("置いたドアの幅は、選んだときの「幅 cm」でも変えられます"), 10)];
        const auto Type = C.IsValid() ? C->DraftDoorType : Yohaku::EDoorType::Hinged;
        const int32 Standard = FMath::RoundToInt32(Yohaku::DoorDefaults(Type).Width / 10);
        const TArray<int32> Choices = Type == Yohaku::EDoorType::Closet    ? TArray<int32>{80, 120, 160, 180, 240}
                                      : Type == Yohaku::EDoorType::Sliding ? TArray<int32>{70, 80, 90, 120, 160, 180}
                                                                           : TArray<int32>{60, 70, 75, 80, 90, 100};
        for (const int32 Cm : Choices)
            M->AddSlot().AutoHeight().Padding(2)[Button(FString::Printf(TEXT("%dcm%s"), Cm, Cm == Standard ? TEXT("（標準）") : TEXT("")), [C, Cm]() {
                if (C.IsValid()) C->SetDoorWidth(Cm * 10.);
                FSlateApplication::Get().DismissAllMenus();
            })];
        return MenuBox(M);
    });
}
// Pendant shape: for the next pendant, or the selected one when a pendant is selected.
TSharedRef<SWidget> PendantStyleSelector(TWeakObjectPtr<ARoomController> C)
{
    return Menu([C]() {
        if (!C.IsValid()) return FString();
        const auto *L = C->SelectedLightData();
        return TEXT("形：") + Yohaku::PendantStyleName(L && L->bPendant ? L->PendantStyle : C->DraftPendantStyle);
    }, [C]() {
        auto M = SNew(SVerticalBox);
        for (const auto Style : {Yohaku::EPendantStyle::Cone, Yohaku::EPendantStyle::Dome, Yohaku::EPendantStyle::Globe,
                                 Yohaku::EPendantStyle::Drum})
            M->AddSlot().AutoHeight().Padding(2)[Button(Yohaku::PendantStyleName(Style), [C, Style]() {
                if (C.IsValid()) C->SetPendantStyle(Style);
                FSlateApplication::Get().DismissAllMenus();
            })];
        return MenuBox(M);
    });
}
TSharedRef<SWidget> EntranceHeightSelector(TWeakObjectPtr<ARoomController> C)
{
    return Menu([C]() {
        return FString::Printf(TEXT("高さ：%dcm"), C.IsValid() ? FMath::RoundToInt32(C->EntranceHeight / 10) : 220);
    }, [C]() {
        auto M = SNew(SVerticalBox);
        for (const int32 Cm : {200, 210, 220, 230, 240})
            M->AddSlot().AutoHeight().Padding(2)[Button(FString::Printf(TEXT("%dcm%s"), Cm, Cm == 220 ? TEXT("（標準）") : TEXT("")), [C, Cm]() {
                if (C.IsValid()) C->SetEntranceHeight(Cm * 10.);
                FSlateApplication::Get().DismissAllMenus();
            })];
        return MenuBox(M);
    });
}
// Width of the next window: the type's standard, or a common width.
TSharedRef<SWidget> WindowWidthSelector(TWeakObjectPtr<ARoomController> C)
{
    return Menu([C]() {
        if (!C.IsValid()) return FString();
        return C->WindowWidth > 0 ? FString::Printf(TEXT("窓の幅：%dcm"), FMath::RoundToInt32(C->WindowWidth / 10))
                                  : FString::Printf(TEXT("窓の幅：標準（%dcm）"), FMath::RoundToInt32(Yohaku::WindowDefaults(C->OpeningWindowType).Width / 10));
    }, [C]() {
        auto M = SNew(SVerticalBox);
        M->AddSlot().AutoHeight().Padding(4)[Text(TEXT("置いた窓の幅は、選んだときの「幅 cm」でも変えられます"), 10)];
        M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("種類ごとの標準"), [C]() {
            if (C.IsValid()) C->SetWindowWidth(0);
            FSlateApplication::Get().DismissAllMenus();
        })];
        for (const int32 Cm : {40, 60, 80, 120, 165, 180, 240})
            M->AddSlot().AutoHeight().Padding(2)[Button(FString::Printf(TEXT("%dcm"), Cm), [C, Cm]() {
                if (C.IsValid()) C->SetWindowWidth(Cm * 10.);
                FSlateApplication::Get().DismissAllMenus();
            })];
        return MenuBox(M);
    });
}
TSharedRef<SWidget> Section(const FString &Label)
{
    return SNew(SBox).Padding(FMargin(0, 14, 0, 6))[SNew(STextBlock).Font(YohakuUI::Font(11, true))
                                                         .ColorAndOpacity(Muted).Text(FText::FromString(Label))];
}
// Catalog tile: icon or swatch or photo above a short label; highlighted while its tool is active.
TSharedRef<SWidget> Tile(const FString &Label, const FString &Symbol, TFunction<void()> Action,
                         const FString &Hint = FString(), TFunction<bool()> Active = nullptr,
                         FLinearColor Swatch = FLinearColor::Transparent, const FString &Photo = FString())
{
    auto IsOn = [Active]() { return Active && Active(); };
    TSharedRef<SWidget> Visual = SNew(SRoomToolIcon).Symbol(Symbol).Size(34).Tint_Lambda([IsOn]() {
        return IsOn() ? OnAccent : Ink;
    });
    if (Swatch.A > 0)
        Visual = SNew(SBox).WidthOverride(56).HeightOverride(36)[SNew(SBorder)
                                                                    .BorderImage(PanelBrush())
                                                                    .BorderBackgroundColor(Swatch)];
    if (!Photo.IsEmpty())
        Visual = SNew(SBox).WidthOverride(70).HeightOverride(40)[SNew(SModelPhoto).TexturePath(Photo)];
    return SNew(SBox).WidthOverride(TileWidth).HeightOverride(TileHeight)[SNew(SButton)
        .ButtonStyle(&TileButtonStyle())
        .IsFocusable(false)
        .ContentPadding(FMargin(4, 6, 4, 4))
        .ToolTipText(FText::FromString(Hint.IsEmpty() ? Label : Label + TEXT("\n") + Hint))
        .ButtonColorAndOpacity_Lambda([IsOn]() { return IsOn() ? Accent : FLinearColor::White; })
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[SNew(SVerticalBox) +
           SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)[Visual] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0).HAlign(HAlign_Center)
               [SNew(STextBlock).Font(YohakuUI::Font(10, true)).Justification(ETextJustify::Center)
                    .WrapTextAt(TileWidth - 8).Text(FText::FromString(Label))
                    .ColorAndOpacity_Lambda([IsOn]() { return FSlateColor(IsOn() ? OnAccent : Ink); })]]];
}
// Pill-shaped sub-category tab.
TSharedRef<SWidget> SubTab(const FString &Label, TFunction<bool()> Active, TFunction<void()> Action)
{
    static const FButtonStyle Style = MakeButton(SurfaceRaised, AccentSoft, Color(TEXT("C6DDF6")), Ink, 0.f);
    return SNew(SButton)
        .ButtonStyle(&Style)
        .IsFocusable(false)
        .ContentPadding(FMargin(14, 6))
        .ButtonColorAndOpacity_Lambda([Active]() { return Active() ? Accent : FLinearColor::White; })
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[SNew(STextBlock).Font(YohakuUI::Font(11, true)).Text(FText::FromString(Label))
               .ColorAndOpacity_Lambda([Active]() { return FSlateColor(Active() ? OnAccent : Muted); })];
}
TSharedRef<SWidget> Check(const FString &Label, TFunction<bool()> Get, TFunction<void(bool)> Set)
{
    static FSlateRoundedBoxBrush Box(FLinearColor::White, 5.f, Line, 1.5f);
    return SNew(SCheckBox)
        .Style(&PlainToggleStyle())
        .IsFocusable(false)
        .IsChecked_Lambda([Get]() { return Get() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
        .OnCheckStateChanged_Lambda([Set](ECheckBoxState V) { Set(V == ECheckBoxState::Checked); })
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
             [SNew(SBox).WidthOverride(20).HeightOverride(20)
                  [SNew(SBorder).BorderImage(&Box).Padding(1)
                       .BorderBackgroundColor_Lambda([Get]() { return FSlateColor(Get() ? Accent : FLinearColor::White); })
                       [SNew(SRoomToolIcon).Symbol(TEXT("check")).Size(16).Tint(OnAccent)
                            .Visibility_Lambda([Get]() { return Get() ? EVisibility::HitTestInvisible : EVisibility::Hidden; })]]] +
         SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
             [SNew(STextBlock).Font(YohakuUI::Font(11)).ColorAndOpacity(Ink).AutoWrapText(true).Text(FText::FromString(Label))]];
}
TSharedRef<SWidget> SettingsPanel(TWeakObjectPtr<ARoomController> C)
{
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[Text(TEXT("設定 / 1人称視点"), 18)];
    Box->AddSlot().AutoHeight().Padding(0, 12)[Field(TEXT("身長 cm"), [C]() { return C.IsValid() ? C->PersonHeightCm : 170.; },
        [C](double V) { if (C.IsValid()) C->SetPersonHeight(V); },80,220,1)];
    Box->AddSlot().AutoHeight().Padding(0, 8)[Field(TEXT("マウス感度（度 / カウント）"), [C]() { return C.IsValid() ? C->MouseSensitivity : .15; },
        [C](double V) { if (C.IsValid()) C->SetMouseSettings(V,C->bInvertMouseX,C->bInvertMouseY); },.01,2,.01)];
    Box->AddSlot().AutoHeight().Padding(0, 8)[Check(TEXT("マウス視点の左右を反転"), [C]() { return C.IsValid() && C->bInvertMouseX; },
        [C](bool V) { if (C.IsValid()) C->SetMouseSettings(C->MouseSensitivity,V,C->bInvertMouseY); })];
    Box->AddSlot().AutoHeight().Padding(0, 8)[Check(TEXT("マウス視点の上下を反転"), [C]() { return C.IsValid() && C->bInvertMouseY; },
        [C](bool V) { if (C.IsValid()) C->SetMouseSettings(C->MouseSensitivity,C->bInvertMouseX,V); })];
    Box->AddSlot().AutoHeight().Padding(0, 12)[Text(TEXT("歩く：マウス移動で見回す・WASDで歩行\nF1で設定を開く / Escで編集へ戻る\n設定中は歩行と視点操作を一時停止します"), 11)];
    Box->AddSlot().AutoHeight()[Button(TEXT("閉じる / 視点操作へ戻る"), [C]() { if (C.IsValid()) C->ToggleSettings(); })];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(Paper).Padding(24)[Box];
}
// "手持ちの家具": a piece the user already owns, from its measured size and a few photos.
TSharedRef<SWidget> FailureCard(TWeakObjectPtr<ARoomController> C)
{
    auto Failure = [C]() -> const FGenerationFailureNotice * {
        return C.IsValid() && C->FailedGeneration.IsSet() ? &C->FailedGeneration.GetValue() : nullptr;
    };
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
             [SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(Color(TEXT("B5462F"))).AutoWrapText(true).Text_Lambda([Failure]() {
                 const auto *F = Failure();
                 return FText::FromString(F ? FString::Printf(TEXT("「%s」の3D家具を作れませんでした"), *F->Name) : FString());
             })] +
         SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
             [RoundButton(TEXT("close"), TEXT("閉じる"), [C]() { if (C.IsValid()) { C->FailedGeneration.Reset(); C->bShowFailureDetails = false; } },
                          nullptr, nullptr, 30)]];
    Box->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
        [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([Failure]() {
            const auto *F = Failure();
            return FText::FromString(F ? F->Reason : FString());
        })];
    Box->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
        [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true)
             .Visibility_Lambda([Failure]() { const auto *F = Failure(); return F && F->Others > 0 ? EVisibility::Visible : EVisibility::Collapsed; })
             .Text_Lambda([Failure]() {
                 const auto *F = Failure();
                 return FText::FromString(F ? FString::Printf(TEXT("ほかに%d件失敗しています。生成画面で確認できます。"), F->Others) : FString());
             })];
    // Details: the worker's own words, so a repeated failure can be reported precisely.
    Box->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
        [SNew(SBox).MaxDesiredHeight(180).Visibility_Lambda([C]() {
            return C.IsValid() && C->bShowFailureDetails ? EVisibility::Visible : EVisibility::Collapsed;
        })[SNew(SScrollBox) + SScrollBox::Slot()
               [SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([Failure]() {
                   const auto *F = Failure();
                   if (!F) return FText();
                   return FText::FromString(F->Status + (F->Details.IsEmpty() ? FString() : TEXT("\n\n") + F->Details.Right(3000)) +
                                            TEXT("\n\nこの内容はログにも保存しています（14日間）。"));
               })]]];
    Box->AddSlot().AutoHeight().Padding(0, 10, 0, 0)
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
             [SNew(SButton).ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false).ContentPadding(FMargin(14, 8))
                  .OnClicked_Lambda([C]() { if (C.IsValid()) C->RetryFailedGeneration(); return FReply::Handled(); })
                  [SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground()).Text(FText::FromString(TEXT("もう一度試す")))]] +
         SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
             [SNew(SButton).ButtonStyle(&EditorButtonStyle()).IsFocusable(false).ContentPadding(FMargin(12, 8))
                  .OnClicked_Lambda([C]() { if (C.IsValid()) C->bShowFailureDetails = !C->bShowFailureDetails; return FReply::Handled(); })
                  [SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground()).Text_Lambda([C]() {
                      return FText::FromString(C.IsValid() && C->bShowFailureDetails ? TEXT("詳細を隠す") : TEXT("詳細"));
                  })]] +
         SHorizontalBox::Slot().AutoWidth()
             [Button(TEXT("ログを開く"), [C]() { if (C.IsValid()) C->OpenLogFolder(); }, TEXT("ログの保存先フォルダを開きます"))]];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .98f)).Padding(FMargin(16, 12))[Box];
}
TSharedRef<SWidget> OwnFurniturePanel(TWeakObjectPtr<ARoomController> C)
{
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()
        [SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(TEXT("手持ちの家具を登録"), 18)] +
         SHorizontalBox::Slot().AutoWidth()
             [RoundButton(TEXT("close"), TEXT("閉じる（Esc）"), [C]() { if (C.IsValid()) C->bShowOwnFurniture = false; }, nullptr, nullptr, 30)]];
    Box->AddSlot().AutoHeight().Padding(0, 8, 0, 12)
        [Text(TEXT("今ある家具を写真と実測サイズから3Dにして、新しい家具と並べて確かめられます。生成は端末内で行い、写真は外部へ送りません。"), 11)];
    Box->AddSlot().AutoHeight()[Text(TEXT("名前"), 11)];
    Box->AddSlot().AutoHeight().Padding(0, 4, 0, 10)[SNew(SEditableTextBox).Style(&EditorTextBoxStyle())
        .Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->OwnName : FString()); })
        .HintText(FText::FromString(TEXT("リビングのローテーブル")))
        .OnTextChanged_Lambda([C](const FText &T) { if (C.IsValid()) C->OwnName = T.ToString(); })];
    Box->AddSlot().AutoHeight()[Field(TEXT("幅 cm"), [C]() { return C.IsValid() ? C->OwnWidthCm : 80.; },
                                      [C](double V) { if (C.IsValid()) C->OwnWidthCm = V; }, 5, 1000, 1)];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Field(TEXT("奥行 cm"), [C]() { return C.IsValid() ? C->OwnDepthCm : 45.; },
                                                    [C](double V) { if (C.IsValid()) C->OwnDepthCm = V; }, 5, 1000, 1)];
    Box->AddSlot().AutoHeight()[Field(TEXT("高さ cm"), [C]() { return C.IsValid() ? C->OwnHeightCm : 80.; },
                                      [C](double V) { if (C.IsValid()) C->OwnHeightCm = V; }, 5, 1000, 1)];
    Box->AddSlot().AutoHeight().Padding(0, 4, 0, 10)[Text(TEXT("いちばん外側をメジャーで測った値を入れてください（3Dはこの大きさに合わせます）。"), 10)];
    Box->AddSlot().AutoHeight()
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth()[Button(TEXT("写真を選ぶ…"), [C]() { if (C.IsValid()) C->PickOwnPhotos(); })] +
         SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(10, 0)
             [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([C]() {
                 if (!C.IsValid() || C->OwnPhotos.IsEmpty()) return FText::FromString(TEXT("まだ選んでいません"));
                 return FText::FromString(FString::Printf(TEXT("%d枚選択"), C->OwnPhotos.Num()));
             })]];
    Box->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
        [SNew(SBox).Visibility_Lambda([C]() {
             return C.IsValid() && !C->OwnPhotos.IsEmpty() && C->OwnPhotos.Num() <= 8
                 ? EVisibility::Visible : EVisibility::Collapsed;
         })[Menu([C]() {
             FString Name;
             if (C.IsValid() && C->OwnPhotos.IsValidIndex(C->OwnReferencePhoto))
                 Name = FPaths::GetCleanFilename(C->OwnPhotos[C->OwnReferencePhoto]);
             if (Name.Len() > 36)
                 Name = Name.Left(23) + TEXT("…") + Name.Right(12);
             return TEXT("基準写真：") + Name;
         }, [C]() {
             auto Options = SNew(SVerticalBox);
             if (C.IsValid())
                 for (int32 Index = 0; Index < C->OwnPhotos.Num(); ++Index)
                     Options->AddSlot().AutoHeight().Padding(2)
                         [Button(FPaths::GetCleanFilename(C->OwnPhotos[Index]), [C, Index]() {
                             if (C.IsValid() && C->OwnPhotos.IsValidIndex(Index))
                                 C->OwnReferencePhoto = Index;
                             FSlateApplication::Get().DismissAllMenus();
                         }, C->OwnPhotos[Index])];
             return MenuBox(Options);
         })]];
    Box->AddSlot().AutoHeight().Padding(0, 8)
        [Text(TEXT("・写真の順番は自由です。正面か斜め正面から、家具全体が写った写真を1枚以上含めてください。\n・基準写真は、家具全体の形や色が分かりやすい1枚を選んでください。\n・横や背面の写真も追加できます（合計8枚まで）。"), 10)];
    Box->AddSlot().AutoHeight()[SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FLinearColor(.85f, .2f, .15f)).AutoWrapText(true)
        .Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->OwnStatus : FString()); })];
    Box->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[SNew(SButton).ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false)
        .ContentPadding(FMargin(14, 9)).HAlign(HAlign_Center)
        .IsEnabled_Lambda([C]() {
            return C.IsValid() && C->OwnPhotos.IsValidIndex(C->OwnReferencePhoto) && C->OwnPhotos.Num() <= 8 &&
                   !C->OwnName.TrimStartAndEnd().IsEmpty();
        })
        .OnClicked_Lambda([C]() {
            if (C.IsValid()) C->RegisterOwnFurniture();
            return FReply::Handled();
        })[SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(FSlateColor::UseForeground())
               .Text(FText::FromString(TEXT("3Dにする（バックグラウンドで生成）")))]];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(Paper).Padding(24)[Box];
}
// ---- ADR-044 section 11, part 2-2: おすすめ配置. A top-down picture of one plan (room, furniture in its main colour, front
// direction, locked pieces crossed out), the plan cards, the score breakdown and the rule settings.
constexpr float ArrangePanelWidth = 396.f;
class SArrangeDiagram : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SArrangeDiagram) : _PlanIndex(-1), _Size(140.f) {}
    SLATE_ARGUMENT(TWeakObjectPtr<ARoomController>, Controller)
    SLATE_ARGUMENT(int32, PlanIndex) // -1: the present layout
    SLATE_ARGUMENT(float, Size)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args)
    {
        Controller = Args._Controller;
        PlanIndex = Args._PlanIndex;
        Size = Args._Size;
    }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size, Size); }
    virtual int32 OnPaint(const FPaintArgs &, const FGeometry &Geometry, const FSlateRect &, FSlateWindowElementList &Elements, int32 Layer,
                          const FWidgetStyle &, bool) const override
    {
        const FSlateBrush *White = FCoreStyle::Get().GetBrush("WhiteBrush");
        FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), PanelBrush(), ESlateDrawEffect::None, FLinearColor(.93f, .95f, .98f, 1.f));
        const auto C = Controller;
        if (!C.IsValid() || !C->ArrangeScene.IsSet()) return Layer + 1;
        const Yohaku::FScene &Scene = C->ArrangeScene.GetValue();
        const Yohaku::FRoom *Room = Scene.Room(C->ArrangeRoomId);
        if (!Room || Room->Polygon.Num() < 3) return Layer + 1;
        const Yohaku::FArrangePlan *Plan = nullptr;
        if (C->ArrangeResult.IsValid() && C->ArrangeResult->Plans.IsValidIndex(PlanIndex)) Plan = &C->ArrangeResult->Plans[PlanIndex];
        FBox2D Bounds(ForceInit);
        for (const FVector2D &P : Room->Polygon) Bounds += P;
        const FVector2D Local = FVector2D(Geometry.GetLocalSize());
        const double Pad = 8.0;
        const double Scale = FMath::Min((Local.X - 2 * Pad) / FMath::Max(Bounds.GetSize().X, 1.0), (Local.Y - 2 * Pad) / FMath::Max(Bounds.GetSize().Y, 1.0));
        const FVector2D Origin = (Local - Bounds.GetSize() * Scale) / 2;
        // Scene X to the right, scene Z down.
        auto ToLocal = [&](const FVector2D &P) { return FVector2f(float(Origin.X + (P.X - Bounds.Min.X) * Scale), float(Origin.Y + (P.Y - Bounds.Min.Y) * Scale)); };
        auto Outline = [&](const TArray<FVector2D> &Poly, const FLinearColor &Colour, float Thickness, int32 At) {
            TArray<FVector2f> Points;
            for (const FVector2D &P : Poly) Points.Add(ToLocal(P));
            if (!Points.IsEmpty())
            {
                const FVector2f First = Points[0];
                Points.Add(First);
            }
            FSlateDrawElement::MakeLines(Elements, At, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Colour, true, Thickness);
        };
        // A filled rectangle given by its four corners (the order Footprint() returns: local -x-y, +x-y, +x+y, -x+y).
        auto Quad = [&](const TArray<FVector2D> &Corners, const FLinearColor &Fill, int32 At) {
            if (Corners.Num() != 4) return;
            const FVector2f A = ToLocal(Corners[0]), B = ToLocal(Corners[1]), D = ToLocal(Corners[3]);
            const FVector2f Centre = (A + ToLocal(Corners[2])) / 2;
            const FVector2f Along = B - A, Across = D - A;
            const float Angle = FMath::Atan2(Along.Y, Along.X);
            const FVector2f Extent(Along.Size(), Across.Size());
            FSlateDrawElement::MakeRotatedBox(Elements, At, Geometry.ToPaintGeometry(Extent, FSlateLayoutTransform(Centre - Extent / 2)), White,
                                              ESlateDrawEffect::None, Angle, TOptional<FVector2f>(), FSlateDrawElement::RelativeToElement, Fill);
        };
        {
            const FVector2f Min = ToLocal(Bounds.Min), Max = ToLocal(Bounds.Max);
            if (Room->Polygon.Num() == 4)
                FSlateDrawElement::MakeBox(Elements, Layer + 1, Geometry.ToPaintGeometry(Max - Min, FSlateLayoutTransform(Min)), White, ESlateDrawEffect::None, FLinearColor::White);
            Outline(Room->Polygon, Ink, 2.f, Layer + 2);
        }
        for (const Yohaku::FColumn &Column : Scene.Columns)
            if (Column.RoomId == Room->Id) Quad(Yohaku::ColumnFootprint(Column), FLinearColor(.35f, .38f, .43f, 1.f), Layer + 3);
        // doors (orange) and windows (blue) along the walls they belong to
        const TArray<Yohaku::FWallSegment> Walls = Yohaku::Walls(Scene);
        for (const Yohaku::FOpening &Opening : Scene.Openings)
        {
            const Yohaku::FWallSegment *Wall = Walls.FindByPredicate([&](const Yohaku::FWallSegment &W) { return W.Id == Opening.WallId && W.RoomId == Room->Id; });
            if (!Wall) continue;
            const FVector2D Dir = (Wall->B - Wall->A).GetSafeNormal();
            const FVector2D From = Wall->A + Dir * Opening.Offset, To = From + Dir * Opening.Width;
            TArray<FVector2f> Seg = {ToLocal(From), ToLocal(To)};
            FSlateDrawElement::MakeLines(Elements, Layer + 4, Geometry.ToPaintGeometry(), Seg, ESlateDrawEffect::None,
                                         Opening.Kind == Yohaku::EOpeningKind::Door ? Color(TEXT("D9822B")) : Color(TEXT("5BA8E8")), true, 4.f);
        }
        // furniture; pieces standing on another piece are left out so the picture stays readable
        const auto DrawPiece = [&](const Yohaku::FItem &Original, const Yohaku::FItem &Item, const Yohaku::FAsset &Asset, bool bAdded) {
            const FArrangeLook *Look = C->ArrangeLooks.Find(Original.Id);
            FLinearColor Fill = Look ? Look->Colour : FArrangeLook().Colour;
            if (Original.bPositionLocked) Fill = FMath::Lerp(Fill, FLinearColor(.5f, .52f, .56f, 1.f), .55f);
            const TArray<FVector2D> Corners = Yohaku::Footprint(Item, Asset);
            Quad(Corners, Fill, Layer + 5);
            Outline(Corners, bAdded ? Accent : Original.bPositionLocked ? Ink : FLinearColor(.13f, .19f, .29f, .75f), bAdded ? 2.5f : Original.bPositionLocked ? 2.f : 1.f, Layer + 6);
            if (Corners.Num() != 4) return;
            const FVector2D Centre = (Corners[0] + Corners[2]) / 2;
            const FVector2D Front = Yohaku::FurnitureFront(Item, Look ? Look->bFrontPositiveY : true);
            const double Depth = FVector2D::Distance(Corners[0], Corners[3]) / 2, HalfWidth = FVector2D::Distance(Corners[0], Corners[1]) / 2;
            // the front: a bar on the front edge and a thin line to it
            const FVector2D Edge = Centre + Front * Depth, Side(-Front.Y, Front.X);
            TArray<FVector2f> Bar = {ToLocal(Edge - Side * HalfWidth * .8), ToLocal(Edge + Side * HalfWidth * .8)};
            TArray<FVector2f> Spoke = {ToLocal(Centre), ToLocal(Edge)};
            FSlateDrawElement::MakeLines(Elements, Layer + 7, Geometry.ToPaintGeometry(), Bar, ESlateDrawEffect::None, Ink, true, 3.f);
            FSlateDrawElement::MakeLines(Elements, Layer + 7, Geometry.ToPaintGeometry(), Spoke, ESlateDrawEffect::None, FLinearColor(.13f, .19f, .29f, .6f), true, 1.f);
            if (Original.bPositionLocked)
            {
                // locked: crossed out
                TArray<FVector2f> D1 = {ToLocal(Corners[0]), ToLocal(Corners[2])}, D2 = {ToLocal(Corners[1]), ToLocal(Corners[3])};
                FSlateDrawElement::MakeLines(Elements, Layer + 7, Geometry.ToPaintGeometry(), D1, ESlateDrawEffect::None, FLinearColor(.13f, .19f, .29f, .85f), true, 1.5f);
                FSlateDrawElement::MakeLines(Elements, Layer + 7, Geometry.ToPaintGeometry(), D2, ESlateDrawEffect::None, FLinearColor(.13f, .19f, .29f, .85f), true, 1.5f);
            }
            if (bAdded)
            {
                // a plus sign in the middle: this piece comes from the library (ADR-044 section 13)
                const float Arm = 5.f;
                const FVector2f At = ToLocal(Centre);
                TArray<FVector2f> H = {At - FVector2f(Arm, 0), At + FVector2f(Arm, 0)}, V = {At - FVector2f(0, Arm), At + FVector2f(0, Arm)};
                FSlateDrawElement::MakeLines(Elements, Layer + 8, Geometry.ToPaintGeometry(), H, ESlateDrawEffect::None, Accent, true, 2.f);
                FSlateDrawElement::MakeLines(Elements, Layer + 8, Geometry.ToPaintGeometry(), V, ESlateDrawEffect::None, Accent, true, 2.f);
            }
        };
        for (const Yohaku::FItem &Original : Scene.Items)
        {
            if (Original.RoomId != Room->Id || Original.BaseHeight > 0) continue;
            if (Plan && Plan->RemovedItemIds.Contains(Original.Id)) continue; // taken out by this plan
            const Yohaku::FAsset *Asset = Scene.Asset(Original.AssetId);
            if (!Asset) continue;
            Yohaku::FItem Item = Original;
            if (Plan)
                if (const Yohaku::FItem *Moved = Plan->Poses.FindByPredicate([&](const Yohaku::FItem &P) { return P.Id == Original.Id; })) Item = *Moved;
            DrawPiece(Original, Item, *Asset, false);
        }
        if (Plan)
            for (const Yohaku::FItem &Added : Plan->AddedItems)
            {
                if (Added.BaseHeight > 0) continue;
                const Yohaku::FAsset *Asset = Plan->AddedAssets.FindByPredicate([&](const Yohaku::FAsset &A) { return A.Id == Added.AssetId; });
                if (!Asset) Asset = Scene.Asset(Added.AssetId);
                if (Asset) DrawPiece(Added, Added, *Asset, true);
            }
        // ADR-044 section 12: the lights of the room as this plan leaves them, with their colour temperature; a light the plan adds has a ring
        {
            const Yohaku::FArrangePlan *LightPlan = Plan ? Plan : (C->ArrangeResult.IsValid() ? &C->ArrangeResult->Current : nullptr);
            if (LightPlan)
                for (const Yohaku::FLight &Light : LightPlan->RoomLights)
                {
                    const FVector2f At = ToLocal(FVector2D(Light.X, Light.Z));
                    const bool bAdded = Plan && Plan->AddedLights.ContainsByPredicate([&](const Yohaku::FLight &A) { return A.Id == Light.Id; });
                    const float Radius = Light.bCeiling ? 6.f : 5.f;
                    const float Warm = FMath::Clamp(float((Light.Temperature - 2200.) / 3000.), 0.f, 1.f);
                    const FLinearColor Tint = FMath::Lerp(FLinearColor(1.f, .62f, .16f, 1.f), FLinearColor(.72f, .86f, 1.f, 1.f), Warm);
                    if (bAdded)
                        FSlateDrawElement::MakeBox(Elements, Layer + 8, Geometry.ToPaintGeometry(FVector2f(Radius * 2 + 6, Radius * 2 + 6), FSlateLayoutTransform(At - FVector2f(Radius + 3, Radius + 3))),
                                                   PillBrush(), ESlateDrawEffect::None, Accent);
                    FSlateDrawElement::MakeBox(Elements, Layer + 9, Geometry.ToPaintGeometry(FVector2f(Radius * 2, Radius * 2), FSlateLayoutTransform(At - FVector2f(Radius, Radius))),
                                               PillBrush(), ESlateDrawEffect::None, Tint);
                    FSlateDrawElement::MakeText(Elements, Layer + 10, Geometry.ToPaintGeometry(FVector2f(44, 12), FSlateLayoutTransform(At + FVector2f(Radius + 1, -7))),
                                                FString::Printf(TEXT("%dK"), FMath::RoundToInt(Light.Temperature)), YohakuUI::Font(8, true), ESlateDrawEffect::None, Ink);
                }
        }
        return Layer + 11;
    }

  private:
    TWeakObjectPtr<ARoomController> Controller;
    int32 PlanIndex = -1;
    float Size = 140.f;
};

const Yohaku::FArrangePlan *ArrangePlanOf(const ARoomController *C, int32 Index)
{
    if (!C || !C->ArrangeResult.IsValid()) return nullptr;
    if (Index < 0) return &C->ArrangeResult->Current;
    return C->ArrangeResult->Plans.IsValidIndex(Index) ? &C->ArrangeResult->Plans[Index] : nullptr;
}
FString RoomLabel(const Yohaku::FScene &Scene, const FGuid &Id)
{
    const Yohaku::FRoom *Room = Scene.Room(Id);
    const int32 Count = Algo::CountIf(Scene.Items, [&](const Yohaku::FItem &I) { return I.RoomId == Id; });
    return FString::Printf(TEXT("%s（家具 %d点）"), Room ? *Room->Name : TEXT("部屋"), Count);
}
FString ScoreText(const Yohaku::FArrangePlan *Plan) { return Plan ? FString::Printf(TEXT("%.1f点"), Plan->Total) : FString(); }

TSharedRef<SWidget> SmallButton(const FString &Label, TFunction<void()> Action, const FButtonStyle *Style = nullptr, const FString &Hint = FString())
{
    return SNew(SButton).ButtonStyle(Style ? Style : &EditorButtonStyle()).IsFocusable(false).ContentPadding(FMargin(10, 5)).HAlign(HAlign_Center)
        .ToolTipText(FText::FromString(Hint))
        .OnClicked_Lambda([Action]() { Action(); return FReply::Handled(); })
        [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(FSlateColor::UseForeground()).Text(FText::FromString(Label))];
}

TSharedRef<SWidget> ArrangeCard(TWeakObjectPtr<ARoomController> C, int32 I)
{
    auto Plan = [C, I]() { return C.IsValid() ? ArrangePlanOf(C.Get(), I) : nullptr; };
    return SNew(SBox).Visibility_Lambda([Plan]() { return Plan() ? EVisibility::Visible : EVisibility::Collapsed; })
        [SNew(SBorder).BorderImage(CardBrush()).Padding(FMargin(8))
            .BorderBackgroundColor_Lambda([C, I]() { return C.IsValid() && C->ArrangePreview == I ? FSlateColor(AccentSoft) : FSlateColor(FLinearColor::White); })
            .ToolTipText(FText::FromString(TEXT("押すと、3D表示でこの案を仮に表示します")))
            .OnMouseButtonDown_Lambda([C, I](const FGeometry &, const FPointerEvent &) {
                if (C.IsValid()) C->PreviewArrangement(I);
                return FReply::Handled();
            })
            [SNew(SHorizontalBox) +
             SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(140).HeightOverride(140)[SNew(SArrangeDiagram).Controller(C).PlanIndex(I).Size(140)]] +
             SHorizontalBox::Slot().FillWidth(1).Padding(10, 0, 0, 0)
                 [SNew(SVerticalBox) +
                  SVerticalBox::Slot().AutoHeight()
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Font(13, true)).ColorAndOpacity(Ink).Text_Lambda([Plan, I]() {
                           const auto *P = Plan();
                           return FText::FromString(P && P->bSelect ? FString::Printf(TEXT("案%d・%s"), I + 1, *P->TypeName) : FString::Printf(TEXT("案%d"), I + 1));
                       })] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Font(Font(13, true)).ColorAndOpacity(Accent).Text_Lambda([Plan]() { return FText::FromString(ScoreText(Plan())); })]] +
                  SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)
                      [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).Text_Lambda([C, Plan]() {
                          const auto *P = Plan();
                          if (!P || !C.IsValid() || !C->ArrangeResult.IsValid()) return FText();
                          const double Delta = P->Total - C->ArrangeResult->Current.Total;
                          return FText::FromString(FString::Printf(TEXT("今の配置より %+.1f点"), Delta));
                      })] +
                  SVerticalBox::Slot().FillHeight(1).Padding(0, 6, 0, 6)
                      [SNew(SVerticalBox) +
                       SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([Plan]() { return FText::FromString(Plan() ? Plan()->Reason : FString()); })] +
                       SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
                           [SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([Plan]() { return FText::FromString(Plan() ? Plan()->LightSummary : FString()); })] +
                       SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0) // ADR-044 15.2: the layout holds no outlets, switches or air conditioners
                           [SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([Plan]() { return FText::FromString(Plan() ? FString(TEXT("コンセントやスイッチの位置はご自身で確かめてください")) : FString()); })] +
                       SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
                           [SNew(STextBlock).Font(Font(9, true)).ColorAndOpacity(Accent).AutoWrapText(true)
                                .Visibility_Lambda([Plan]() { return Plan() && (Plan()->bSelect || !Plan()->Removed.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed; })
                                .Text_Lambda([Plan]() {
                                    const auto *P = Plan();
                                    if (!P || !(P->bSelect || !P->Removed.IsEmpty())) return FText();
                                    FString Out = FString::Printf(TEXT("＋ 加える %d点　－ 外す %d点"), P->AddedItems.Num(), P->Removed.Num());
                                    for (int32 K = 0; K < P->AddedNames.Num() && K < 3; ++K) Out += TEXT("\n＋ ") + P->AddedNames[K];
                                    if (P->AddedNames.Num() > 3) Out += FString::Printf(TEXT("\n　ほか%d点"), P->AddedNames.Num() - 3);
                                    return FText::FromString(Out);
                                })]] +
                  SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("良い"), [C, I]() { if (C.IsValid()) C->MarkArrangementLiked(I); }, nullptr,
                                                                                           TEXT("この案は好みだと学びます。案は適用しません"))] +
                       SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("違う"), [C, I]() { if (C.IsValid()) C->MarkArrangementDisliked(I); }, nullptr,
                                                                                           TEXT("この案は好みと違うと学びます。案は適用しません"))] +
                       SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                           [SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).Text_Lambda([C, I]() {
                               const uint8 *V = C.IsValid() ? C->ArrangeVerdicts.Find(I) : nullptr;
                               return FText::FromString(!V ? FString() : *V == 2 ? FString(TEXT("違うと学びました")) : FString(TEXT("好みとして学びました")));
                           })]] +
                  SVerticalBox::Slot().AutoHeight()
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("内訳"), [C, I]() { if (C.IsValid()) C->ShowArrangeBreakdown(I); }, nullptr, TEXT("規則ごとの点数を見ます"))] +
                       SHorizontalBox::Slot().FillWidth(1)[SmallButton(TEXT("この案にする"), [C, I]() { if (C.IsValid()) C->ApplyArrangement(I); }, &PrimaryButtonStyle(),
                                                                         TEXT("家具を動かします。元に戻す1回で戻せます"))]]]]];
}

// ADR-044 section 14: what has been learned (three sentences and the counts), the photos button and the reset button.
TSharedRef<SWidget> ArrangeTastePanel(TWeakObjectPtr<ARoomController> C)
{
    return SNew(SBorder).BorderImage(CardBrush()).Padding(FMargin(10, 8))
        [SNew(SVerticalBox) +
         SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(Ink).Text(FText::FromString(TEXT("学んだ好み")))] +
         SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
             [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->ArrangeTasteSummary() : FString()); })] +
         SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
             [SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->ArrangeTasteCounts() : FString()); })] +
         SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
             [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Accent).AutoWrapText(true)
                  .Visibility_Lambda([C]() { return C.IsValid() && (C->ArrangeTasteBusy() || !C->ArrangeTasteMessage.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed; })
                  .Text_Lambda([C]() {
                      if (!C.IsValid()) return FText();
                      if (C->ArrangeTasteStage == EArrangeTasteStage::Waiting) return FText::FromString(TEXT("生成が終わるまで待っています（写真の解析は生成と同じGPUを使います）"));
                      if (C->ArrangeTasteStage == EArrangeTasteStage::Reading) return FText::FromString(TEXT("写真を読んでいます。しばらくお待ちください"));
                      return FText::FromString(C->ArrangeTasteMessage);
                  })] +
         SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
             [SNew(SHorizontalBox) +
              SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("写真から好みを学ぶ"), [C]() { if (C.IsValid()) C->LearnTastePhotosFromDialog(); }, nullptr,
                                                                                  TEXT("部屋の写真（jpg・png、6枚まで）から配色とテイストを読み取ります。写真は端末の外に出さず、コピーも残しません"))] +
              SHorizontalBox::Slot().AutoWidth()[SmallButton(TEXT("好みをリセット"), [C]() { if (C.IsValid()) C->ResetArrangeTaste(); }, nullptr,
                                                             TEXT("学んだ好みを消して初期状態に戻します。規則の設定と使う・使わないの指定は変わりません"))]]];
}

TSharedRef<SWidget> ArrangeBreakdownView(TWeakObjectPtr<ARoomController> C)
{
    auto Rows = SNew(SVerticalBox);
    const TArray<Yohaku::FArrangementRuleInfo> &Infos = Yohaku::ArrangementRuleInfos();
    for (int32 K = 0; K < Infos.Num(); ++K)
    {
        const FString Key = Infos[K].Key;
        const FString Name = Infos[K].Name;
        const FString Mark = Infos[K].Kind == Yohaku::ERuleKind::Research ? TEXT("研究") : TEXT("経験則");
        auto Row = [C, K]() -> const Yohaku::FRuleScore * {
            if (!C.IsValid()) return nullptr;
            const auto *P = ArrangePlanOf(C.Get(), C->ArrangeBreakdown);
            return P && P->Breakdown.IsValidIndex(K) ? &P->Breakdown[K] : nullptr;
        };
        Rows->AddSlot().AutoHeight().Padding(0, 2)
            [SNew(SBorder).BorderImage(PanelBrush()).BorderBackgroundColor(SurfaceRaised).Padding(FMargin(8, 5))
                [SNew(SHorizontalBox) +
                 SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                     [SNew(SVerticalBox) +
                      SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Ink).AutoWrapText(true).Text(FText::FromString(Name))] +
                      SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).Text(FText::FromString(Mark))]] +
                 SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)
                     [SNew(SBox).MinDesiredWidth(88).MaxDesiredWidth(120)[SNew(STextBlock).Font(Font(10, true)).Justification(ETextJustify::Right).AutoWrapText(true)
                          .ColorAndOpacity_Lambda([Row]() {
                              const auto *R = Row();
                              if (!R || R->State != Yohaku::ERuleState::Scored) return FSlateColor(Muted);
                              return FSlateColor(R->Points > 0.05 ? Confirm : R->Points < -0.05 ? Danger : Ink);
                          })
                          .Text_Lambda([Row]() {
                              const auto *R = Row();
                              if (!R) return FText();
                              switch (R->State)
                              {
                              case Yohaku::ERuleState::Off: return FText::FromString(TEXT("オフ"));
                              case Yohaku::ERuleState::Unchanged: return FText::FromString(TEXT("このモードでは変わりません"));
                              case Yohaku::ERuleState::NoTarget: return FText::FromString(TEXT("対象なし（0点）"));
                              default: return FText::FromString(FString::Printf(TEXT("%+.1f点"), R->Points));
                              }
                          })]] +
                 SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                     [SmallButton(TEXT("設定"), [C, Key]() { if (C.IsValid()) C->OpenArrangeRules(Key); }, nullptr, TEXT("この規則の設定を開きます"))]]];
    }
    return SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [SNew(STextBlock).Font(Font(13, true)).ColorAndOpacity(Ink).Text_Lambda([C]() {
                        if (!C.IsValid()) return FText();
                        const auto *P = ArrangePlanOf(C.Get(), C->ArrangeBreakdown);
                        const FString Title = C->ArrangeBreakdown < 0 ? FString(TEXT("今の配置")) : FString::Printf(TEXT("案%d"), C->ArrangeBreakdown + 1);
                        return FText::FromString(Title + TEXT("の内訳　") + ScoreText(P));
                    })] +
                SHorizontalBox::Slot().AutoWidth()[SmallButton(TEXT("案の一覧へ"), [C]() { if (C.IsValid()) C->ArrangeBreakdown = -2; })]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 6)
               [Text(TEXT("点数は規則ごとの合計です。オフの規則は入りません。「設定」から規則を切り替えられます"), 10)] +
           SVerticalBox::Slot().FillHeight(1)
               [SNew(SScrollBox) +
                SScrollBox::Slot().Padding(0, 0, 6, 0)
                    [SNew(SVerticalBox) +
                     SVerticalBox::Slot().AutoHeight()[Rows] +
                     SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 2)
                         [SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(Ink)
                              .Visibility_Lambda([C]() { const auto *P = C.IsValid() ? ArrangePlanOf(C.Get(), C->ArrangeBreakdown) : nullptr; return P && (P->bSelect || !P->Removed.IsEmpty()) && C->ArrangeBreakdown >= 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                              .Text(FText::FromString(TEXT("外した家具と理由（ライブラリには残ります）")))] +
                     SVerticalBox::Slot().AutoHeight()
                         [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true)
                              .Visibility_Lambda([C]() { const auto *P = C.IsValid() ? ArrangePlanOf(C.Get(), C->ArrangeBreakdown) : nullptr; return P && (P->bSelect || !P->Removed.IsEmpty()) && C->ArrangeBreakdown >= 0 ? EVisibility::Visible : EVisibility::Collapsed; })
                              .Text_Lambda([C]() {
                                  const auto *P = C.IsValid() ? ArrangePlanOf(C.Get(), C->ArrangeBreakdown) : nullptr;
                                  FString Out;
                                  if (P && (P->bSelect || !P->Removed.IsEmpty()))
                                      for (const Yohaku::FRemovedItem &R : P->Removed) Out += (Out.IsEmpty() ? TEXT("") : TEXT("\n")) + FString(TEXT("－ ")) + R.Name + TEXT("　") + R.Reason;
                                  return FText::FromString(Out.IsEmpty() ? FString(TEXT("外す家具はありません")) : Out);
                              })]]];
}

TSharedRef<SWidget> ArrangePlansView(TWeakObjectPtr<ARoomController> C)
{
    auto Cards = SNew(SVerticalBox);
    for (int32 I = 0; I < 3; ++I) Cards->AddSlot().AutoHeight().Padding(0, 4)[ArrangeCard(C, I)];
    return SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
                        if (!C.IsValid() || !C->ArrangeScene.IsSet()) return FText();
                        const auto *P = ArrangePlanOf(C.Get(), -1);
                        return FText::FromString(RoomLabel(C->ArrangeScene.GetValue(), C->ArrangeRoomId) + TEXT("　今の配置 ") + ScoreText(P));
                    })] +
                SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)[SmallButton(TEXT("元の表示"), [C]() { if (C.IsValid()) C->PreviewArrangement(-1); }, nullptr, TEXT("3D表示を今の配置に戻します"))] +
                SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)[SmallButton(TEXT("内訳"), [C]() { if (C.IsValid()) C->ShowArrangeBreakdown(-1); }, nullptr, TEXT("今の配置の点数の内訳"))]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Danger).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeResult.IsValid() && !C->ArrangeResult->bCurrentValid ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text(FText::FromString(TEXT("今の配置は、重ならない・ドアが開く・歩いて行けるなどの条件を一部満たしていません")))] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeResult.IsValid() && C->ArrangeResult->Plans.Num() < 3 ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text_Lambda([C]() { return FText::FromString(C.IsValid() && C->ArrangeResult.IsValid() ? C->ArrangeResult->Message : FString()); })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeResult.IsValid() && C->ArrangeResult->Notes.ContainsByPredicate([](const FString &N) { return N.StartsWith(TEXT("家具の情報がありません")); }) ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text_Lambda([C]() {
                        FString Out;
                        if (C.IsValid() && C->ArrangeResult.IsValid())
                            for (const FString &N : C->ArrangeResult->Notes)
                                if (N.StartsWith(TEXT("家具の情報がありません"))) Out += (Out.IsEmpty() ? TEXT("") : TEXT("\n")) + N;
                        return FText::FromString(Out);
                    })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Danger).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeResult.IsValid() && !C->ArrangeResult->SlotNotes.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text_Lambda([C]() { return FText::FromString(C.IsValid() && C->ArrangeResult.IsValid() ? FString::Join(C->ArrangeResult->SlotNotes, TEXT("\n")) : FString()); })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeResult.IsValid() && C->ArrangeResult->bSelect ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text_Lambda([C]() {
                        if (!C.IsValid() || !C->ArrangeResult.IsValid()) return FText();
                        return FText::FromString(TEXT("部屋の用途：") + Yohaku::RoomUseName(C->ArrangeResult->Use) + (C->ArrangeResult->bUseInferred ? TEXT("（家具から推定）") : TEXT("")));
                    })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
               [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Color(TEXT("D9822B"))).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->bArrangeRulesChanged ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text(FText::FromString(TEXT("規則や設定を変えました。もう一度計算すると反映されます")))] +
           SVerticalBox::Slot().FillHeight(1).Padding(0, 4, 0, 6)
               [SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 6, 0)[SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Cards] + SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)[ArrangeTastePanel(C)]]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
               [Check(TEXT("照明も提案する"), [C]() { return C.IsValid() && C->bArrangeLights; }, [C](bool V) { if (C.IsValid()) C->SetArrangeLights(V); })] +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("規則の設定"), [C]() { if (C.IsValid()) C->OpenArrangeRules(FString()); })] +
                SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("もう一度計算"), [C]() { if (C.IsValid()) C->RunArrangement(); })] +
                SHorizontalBox::Slot().FillWidth(1) +
                SHorizontalBox::Slot().AutoWidth()[SmallButton(TEXT("やめる"), [C]() { if (C.IsValid()) C->CloseArrangement(); }, nullptr, TEXT("3D表示を元に戻して閉じます（Esc）"))]];
}

// ADR-044 section 13: the furniture of the room and the library models, each with its "おまかせ / 必ず使う / 使わない" button. The rows are
// rebuilt when the room, its furniture or the library changes.
class SArrangeChoiceList : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SArrangeChoiceList) {}
    SLATE_ARGUMENT(TWeakObjectPtr<ARoomController>, Controller)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args)
    {
        Controller = Args._Controller;
        Rebuild();
    }
    virtual void Tick(const FGeometry &Geometry, const double Now, const float Delta) override
    {
        SCompoundWidget::Tick(Geometry, Now, Delta);
        if (Signature() != Last) Rebuild();
    }

  private:
    TWeakObjectPtr<ARoomController> Controller;
    FString Last;
    FString Signature() const
    {
        const auto C = Controller;
        if (!C.IsValid()) return FString();
        int32 Count = 0;
        for (const Yohaku::FItem &I : C->Document.Get().Items) Count += I.RoomId == C->ArrangeRoomId && I.BaseHeight == 0;
        return FString::Printf(TEXT("%s|%d|%d|%d|%d|%d"), *C->ArrangeRoomId.ToString(), Count, C->ModelLibrary.Num(), int32(C->ArrangeStage), int32(C->ArrangeMode),
                               C->ArrangeLibraryOverride.IsSet() ? C->ArrangeLibraryOverride->Num() : -1);
    }
    static TSharedRef<SWidget> Row(const FString &Name, const FString &Sub, bool bLocked, TFunction<Yohaku::EUseChoice()> Get, TFunction<void()> Cycle)
    {
        return SNew(SHorizontalBox) +
               SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 2, 6, 2)
                   [SNew(SVerticalBox) +
                    SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Ink).Text(FText::FromString(Name))] +
                    SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(9)).ColorAndOpacity(Muted).Text(FText::FromString(Sub))]] +
               SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                   [SNew(SBox).MinDesiredWidth(84)
                        [SNew(SButton).ButtonStyle(&EditorButtonStyle()).IsFocusable(false).ContentPadding(FMargin(8, 3)).HAlign(HAlign_Center).IsEnabled(!bLocked)
                             .ToolTipText(FText::FromString(bLocked ? TEXT("ロックした家具は、動かさず、外しません") : TEXT("押すたびに おまかせ → 必ず使う → 使わない と切り替わります")))
                             .OnClicked_Lambda([Cycle]() { Cycle(); return FReply::Handled(); })
                             [SNew(STextBlock).Font(Font(10, true))
                                  .ColorAndOpacity_Lambda([Get, bLocked]() {
                                      if (bLocked) return FSlateColor(Muted);
                                      const Yohaku::EUseChoice V = Get();
                                      return FSlateColor(V == Yohaku::EUseChoice::Must ? Confirm : V == Yohaku::EUseChoice::Never ? Danger : Ink);
                                  })
                                  .Text_Lambda([Get, bLocked]() {
                                      if (bLocked) return FText::FromString(TEXT("ロック中"));
                                      const Yohaku::EUseChoice V = Get();
                                      return FText::FromString(V == Yohaku::EUseChoice::Must ? TEXT("必ず使う") : V == Yohaku::EUseChoice::Never ? TEXT("使わない") : TEXT("おまかせ"));
                                  })]]];
    }
    void Rebuild()
    {
        const auto C = Controller;
        Last = Signature();
        auto List = SNew(SVerticalBox);
        if (C.IsValid())
        {
            List->AddSlot().AutoHeight().Padding(0, 0, 0, 2)[SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Muted).Text(FText::FromString(TEXT("この部屋の家具")))];
            const Yohaku::FScene &Scene = C->Document.Get();
            int32 Rows = 0;
            for (const Yohaku::FItem &Item : Scene.Items)
            {
                if (Item.RoomId != C->ArrangeRoomId || Item.BaseHeight > 0) continue;
                const Yohaku::FAsset *Asset = Scene.Asset(Item.AssetId);
                const FGuid Id = Item.Id;
                ++Rows;
                List->AddSlot().AutoHeight()[Row(Asset ? (Asset->Name.IsEmpty() ? Asset->Id : Asset->Name) : FString(TEXT("家具")), Item.bPositionLocked ? TEXT("ロックした家具（動かさず、外しません）") : TEXT(""),
                                                  Item.bPositionLocked, [C, Id]() { return C.IsValid() ? C->ArrangeChoices.OfItem(Id) : Yohaku::EUseChoice::Auto; },
                                                  [C, Id]() { if (C.IsValid()) C->CycleArrangeItemChoice(Id); })];
            }
            if (Rows == 0) List->AddSlot().AutoHeight()[Text(TEXT("家具がありません"), 10)];
            List->AddSlot().AutoHeight().Padding(0, 8, 0, 2)[SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Muted).Text(FText::FromString(TEXT("ライブラリの家具（加えてよい家具）")))];
            TArray<Yohaku::FAsset> Library = C->ArrangeLibraryModels();
            Library.Sort([](const Yohaku::FAsset &A, const Yohaku::FAsset &B) { return A.Name == B.Name ? A.Id < B.Id : A.Name < B.Name; });
            for (const Yohaku::FAsset &Asset : Library)
            {
                const FString Id = Asset.Id;
                List->AddSlot().AutoHeight()[Row(Asset.Name.IsEmpty() ? Asset.Id : Asset.Name,
                                                  FString::Printf(TEXT("%.0f × %.0f × %.0f cm"), Asset.Size.X / 10, Asset.Size.Y / 10, Asset.Size.Z / 10), false,
                                                  [C, Id]() { return C.IsValid() ? C->ArrangeChoices.OfModel(Id) : Yohaku::EUseChoice::Auto; },
                                                  [C, Id]() { if (C.IsValid()) C->CycleArrangeModelChoice(Id); })];
            }
            if (Library.IsEmpty()) List->AddSlot().AutoHeight()[Text(TEXT("ライブラリに家具がありません"), 10)];
        }
        ChildSlot[SNew(SBox).MaxDesiredHeight(220)[SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 8, 0)[List]]];
    }
};

TSharedRef<SWidget> ArrangeSetupView(TWeakObjectPtr<ARoomController> C)
{
    // The choices scroll; the buttons stay at the bottom of the panel.
    return SNew(SVerticalBox) +
           SVerticalBox::Slot().FillHeight(1)
               [SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 6, 0)
                [SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4)
               [SNew(STextBlock).Font(Font(11)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
                   return FText::FromString(C.IsValid() && C->ArrangeMode == EArrangeMode::Select
                                                ? TEXT("部屋の用途に合わせて、何を置くか（何を置かないか）も選んだ案を3つ出します。ロックした家具は動かさず、外しません。外した家具はライブラリに残ります")
                                                : TEXT("今ある家具の位置と向きを変えた案を、3つ出します。ロックした家具は動かしません"));
               })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 2)[Text(TEXT("部屋"), 10)] +
           SVerticalBox::Slot().AutoHeight()
               [Menu([C]() { return C.IsValid() ? RoomLabel(C->Document.Get(), C->ArrangeRoomId) : FString(); },
                     [C]() {
                         auto M = SNew(SVerticalBox);
                         if (C.IsValid())
                             for (const FGuid &Id : C->ArrangeRoomChoices())
                             {
                                 const FString Label = RoomLabel(C->Document.Get(), Id);
                                 M->AddSlot().AutoHeight().Padding(2)[Button(Label, [C, Id]() {
                                     FSlateApplication::Get().DismissAllMenus();
                                     if (C.IsValid()) C->ChooseArrangeRoom(Id);
                                 })];
                             }
                         return MenuBox(M);
                     })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 2)[Text(TEXT("モード"), 10)] +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SubTab(TEXT("今ある家具"), [C]() { return C.IsValid() && C->ArrangeMode == EArrangeMode::Existing; },
                                                                              [C]() { if (C.IsValid()) C->SetArrangeMode(EArrangeMode::Existing); })] +
                SHorizontalBox::Slot().AutoWidth()[SubTab(TEXT("家具も選ぶ"), [C]() { return C.IsValid() && C->ArrangeMode == EArrangeMode::Select; },
                                                           [C]() { if (C.IsValid()) C->SetArrangeMode(EArrangeMode::Select); })]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
               [SNew(SVerticalBox)
                    .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeMode == EArrangeMode::Select ? EVisibility::Visible : EVisibility::Collapsed; }) +
                SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)[Text(TEXT("部屋の用途"), 10)] +
                SVerticalBox::Slot().AutoHeight()
                    [SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 4)) +
                     SWrapBox::Slot()[SubTab(TEXT("おまかせ"), [C]() { return C.IsValid() && !C->bArrangeUseGiven; }, [C]() { if (C.IsValid()) C->SetArrangeUse(false, C->ArrangeUse); })] +
                     SWrapBox::Slot()[SubTab(TEXT("リビング"), [C]() { return C.IsValid() && C->bArrangeUseGiven && C->ArrangeUse == Yohaku::ERoomUse::Living; }, [C]() { if (C.IsValid()) C->SetArrangeUse(true, Yohaku::ERoomUse::Living); })] +
                     SWrapBox::Slot()[SubTab(TEXT("寝室"), [C]() { return C.IsValid() && C->bArrangeUseGiven && C->ArrangeUse == Yohaku::ERoomUse::Bedroom; }, [C]() { if (C.IsValid()) C->SetArrangeUse(true, Yohaku::ERoomUse::Bedroom); })] +
                     SWrapBox::Slot()[SubTab(TEXT("仕事部屋"), [C]() { return C.IsValid() && C->bArrangeUseGiven && C->ArrangeUse == Yohaku::ERoomUse::Work; }, [C]() { if (C.IsValid()) C->SetArrangeUse(true, Yohaku::ERoomUse::Work); })] +
                     SWrapBox::Slot()[SubTab(TEXT("リビングダイニング"), [C]() { return C.IsValid() && C->bArrangeUseGiven && C->ArrangeUse == Yohaku::ERoomUse::LivingDining; }, [C]() { if (C.IsValid()) C->SetArrangeUse(true, Yohaku::ERoomUse::LivingDining); })] +
                     SWrapBox::Slot()[SubTab(TEXT("ダイニング"), [C]() { return C.IsValid() && C->bArrangeUseGiven && C->ArrangeUse == Yohaku::ERoomUse::Dining; }, [C]() { if (C.IsValid()) C->SetArrangeUse(true, Yohaku::ERoomUse::Dining); })]] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
                    [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
                        if (!C.IsValid()) return FText();
                        return FText::FromString(C->bArrangeUseGiven ? TEXT("「") + Yohaku::RoomUseName(C->ArrangeUse) + TEXT("」として考えます")
                                                                     : TEXT("部屋の家具から「") + Yohaku::RoomUseName(C->ArrangeInferredUse) + TEXT("」と推定しています"));
                    })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 2)[Text(TEXT("使う・使わない（家具ごと）"), 10)] +
                SVerticalBox::Slot().AutoHeight()[SNew(SArrangeChoiceList).Controller(C)]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
               [Check(TEXT("照明も提案する"), [C]() { return C.IsValid() && C->bArrangeLights; }, [C](bool V) { if (C.IsValid()) C->SetArrangeLights(V); })] +
           SVerticalBox::Slot().AutoHeight().Padding(28, 0, 0, 0)
               [Text(TEXT("色温度を使い方に合わせ、ペンダントをテーブルの真上へ、壁を照らす灯りを足します"), 10)] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)[ArrangeTastePanel(C)] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)
               [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Danger).AutoWrapText(true)
                    .Visibility_Lambda([C]() { return C.IsValid() && !C->ArrangeSettingsError.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
                    .Text(FText::FromString(TEXT("規則の設定ファイルを読めなかったので、初期設定を使います")))]]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("規則の設定"), [C]() { if (C.IsValid()) C->OpenArrangeRules(FString()); })] +
                SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false).ContentPadding(FMargin(14, 8)).HAlign(HAlign_Center)
                    .OnClicked_Lambda([C]() { if (C.IsValid()) C->RunArrangement(); return FReply::Handled(); })
                    [SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground()).Text(FText::FromString(TEXT("計算する")))]]];
}

TSharedRef<SWidget> ArrangePanel(TWeakObjectPtr<ARoomController> C)
{
    auto Body = SNew(SWidgetSwitcher).WidgetIndex_Lambda([C]() {
        if (!C.IsValid()) return 0;
        switch (C->ArrangeStage)
        {
        case EArrangeStage::Working: return 1;
        case EArrangeStage::Plans: return C->ArrangeBreakdown == -2 ? 2 : 3;
        case EArrangeStage::Failed: return 4;
        default: return 0;
        }
    });
    Body->AddSlot()[ArrangeSetupView(C)];
    Body->AddSlot()[SNew(SVerticalBox) +
                    SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 8)[SNew(SBox).HeightOverride(6)[SNew(SProgressBar).Percent(TOptional<float>()).FillColorAndOpacity(Accent)]] +
                    SVerticalBox::Slot().AutoHeight()[Text(TEXT("家具の情報を確かめて、配置を考えています。数秒かかります"), 11)] +
                    SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[SmallButton(TEXT("やめる"), [C]() { if (C.IsValid()) C->CloseArrangement(); })]];
    Body->AddSlot()[ArrangePlansView(C)];
    Body->AddSlot()[ArrangeBreakdownView(C)];
    Body->AddSlot()[SNew(SVerticalBox) +
                    SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SNew(STextBlock).Font(Font(11)).ColorAndOpacity(Ink).AutoWrapText(true)
                        .Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->ArrangeMessage : FString()); })] +
                    SVerticalBox::Slot().AutoHeight().Padding(0, 6)
                        [SNew(SHorizontalBox) +
                         SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("もう一度計算"), [C]() { if (C.IsValid()) C->RunArrangement(); }, &PrimaryButtonStyle())] +
                         SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SmallButton(TEXT("設定に戻る"), [C]() { if (C.IsValid()) C->ChooseArrangeRoom(C->ArrangeRoomId); }, nullptr, TEXT("部屋・モード・使う／使わないの指定を変えます"))] +
                         SHorizontalBox::Slot().AutoWidth()[SmallButton(TEXT("やめる"), [C]() { if (C.IsValid()) C->CloseArrangement(); })]]];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .97f)).Padding(FMargin(16, 12, 12, 14))
        [SNew(SVerticalBox) +
         SVerticalBox::Slot().AutoHeight()
             [SNew(SHorizontalBox) +
              SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Font(15, true)).ColorAndOpacity(Ink).Text(FText::FromString(TEXT("おすすめ配置")))] +
              SHorizontalBox::Slot().AutoWidth()[RoundButton(TEXT("close"), TEXT("やめる（Esc）"), [C]() { if (C.IsValid()) C->CloseArrangement(); }, nullptr, nullptr, 30)]] +
         SVerticalBox::Slot().FillHeight(1).Padding(0, 4, 0, 0)[Body]];
}

// 「おすすめ配置の規則」: every rule of ADR-044 section 2.1 on or off, with its mark and one line of explanation.
TSharedRef<SWidget> ArrangeRulesPanel(TWeakObjectPtr<ARoomController> C, TSharedPtr<SScrollBox> &OutScroll, TMap<FString, TSharedPtr<SWidget>> &OutRows)
{
    auto List = SNew(SVerticalBox);
    for (const Yohaku::FArrangementRuleInfo &Info : Yohaku::ArrangementRuleInfos())
    {
        const FString Key = Info.Key;
        const FString Mark = Info.Kind == Yohaku::ERuleKind::Research ? TEXT("研究") : TEXT("経験則");
        TSharedRef<SWidget> Row = SNew(SBorder).BorderImage(PanelBrush()).Padding(FMargin(10, 6))
            .BorderBackgroundColor_Lambda([C, Key]() { return C.IsValid() && C->ArrangeRuleFocus == Key ? FSlateColor(AccentSoft) : FSlateColor(SurfaceRaised); })
            [SNew(SVerticalBox) +
             SVerticalBox::Slot().AutoHeight()
                 [SNew(SHorizontalBox) +
                  SHorizontalBox::Slot().FillWidth(1)[Check(Info.Name, [C, Key]() { return C.IsValid() && C->ArrangeSettings.IsOn(Key); },
                                                            [C, Key](bool V) { if (C.IsValid()) C->SetArrangeRule(Key, V); })] +
                  SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
                      [SNew(SBorder).BorderImage(PillBrush()).BorderBackgroundColor(Info.Kind == Yohaku::ERuleKind::Research ? AccentSoft : Line).Padding(FMargin(8, 1))
                           [SNew(STextBlock).Font(Font(9, true)).ColorAndOpacity(Ink).Text(FText::FromString(Mark))]]] +
             SVerticalBox::Slot().AutoHeight().Padding(28, 2, 0, 0)[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).AutoWrapText(true).Text(FText::FromString(Info.Description))] +
             SVerticalBox::Slot().AutoHeight().Padding(28, 2, 0, 0)
                 [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Color(TEXT("D9822B"))).Visibility(Info.bUsedInStage2 ? EVisibility::Collapsed : EVisibility::Visible)
                      .Text(FText::FromString(Yohaku::ArrangementRuleUsedInSelect(Key) ? TEXT("「家具も選ぶ」モードで使います") : TEXT("この段階では使いません")))]];
        OutRows.Add(Key, Row);
        List->AddSlot().AutoHeight().Padding(0, 2)[Row];
    }
    SAssignNew(OutScroll, SScrollBox) + SScrollBox::Slot().Padding(0, 0, 8, 0)[List];
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(TEXT("おすすめ配置の規則"), 18)] +
         SHorizontalBox::Slot().AutoWidth()[RoundButton(TEXT("close"), TEXT("閉じる（Esc）"), [C]() { if (C.IsValid()) C->CloseArrangeRules(); }, nullptr, nullptr, 30)]];
    Box->AddSlot().AutoHeight().Padding(0, 4, 0, 6)[Text(TEXT("オフにした規則は点数に入りません。「必ず守る条件」（重ならない・ドアが開く・歩いて行ける・収納の前を空ける）はオフにできません"), 10)];
    Box->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
        [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Color(TEXT("D9822B"))).AutoWrapText(true)
             .Visibility_Lambda([C]() { return C.IsValid() && C->ArrangeSettings.HeightRulesConflict() ? EVisibility::Visible : EVisibility::Collapsed; })
             .Text(FText::FromString(TEXT("注意：「高さの変化」と「家具の高さを揃える」は逆の考え方です。両方オンのときは、どちらの点数も入ります")))];
    Box->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
        [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Danger).AutoWrapText(true)
             .Visibility_Lambda([C]() { return C.IsValid() && !C->ArrangeSettingsError.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
             .Text(FText::FromString(TEXT("設定ファイルを読めなかったので、初期設定を使っています。ここで変えると、新しく保存します")))];
    Box->AddSlot().AutoHeight().Padding(0, 0, 0, 8)
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[Text(TEXT("机は窓の横：利き手"), 11)] +
         SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SubTab(TEXT("右利き"), [C]() { return C.IsValid() && C->ArrangeSettings.Hand == Yohaku::EHandedness::Right; },
                                                                       [C]() { if (C.IsValid()) C->SetArrangeHand(Yohaku::EHandedness::Right); })] +
         SHorizontalBox::Slot().AutoWidth()[SubTab(TEXT("左利き"), [C]() { return C.IsValid() && C->ArrangeSettings.Hand == Yohaku::EHandedness::Left; },
                                                    [C]() { if (C.IsValid()) C->SetArrangeHand(Yohaku::EHandedness::Left); })]];
    Box->AddSlot().FillHeight(1)[SNew(SBox).HeightOverride(480)[OutScroll.ToSharedRef()]];
    Box->AddSlot().AutoHeight().Padding(0, 10, 0, 0)
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth()[Button(TEXT("規則を初期設定に戻す"), [C]() { if (C.IsValid()) C->ResetArrangeRules(); },
                                                    TEXT("オン・オフだけを戻します。学習した重みと利き手は変わりません"))] +
         SHorizontalBox::Slot().FillWidth(1) +
         SHorizontalBox::Slot().AutoWidth()[Button(TEXT("閉じる"), [C]() { if (C.IsValid()) C->CloseArrangeRules(); })]];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(Paper).Padding(24)[Box];
}
// Every shortcut in one place ("?" toggles). Rows are key -> action, grouped the way the editor is used.
TSharedRef<SWidget> ShortcutPanel(TWeakObjectPtr<ARoomController> C)
{
    struct FGroup
    {
        const TCHAR *Title;
        TArray<TPair<const TCHAR *, const TCHAR *>> Rows;
    };
    const TArray<FGroup> Groups = {
        {TEXT("基本"), {{TEXT("Ctrl+Z"), TEXT("戻す")}, {TEXT("Ctrl+Y / Ctrl+Shift+Z"), TEXT("やり直す")}, {TEXT("Ctrl+S"), TEXT("保存")},
                       {TEXT("Ctrl+O"), TEXT("開く")}, {TEXT("Esc"), TEXT("道具を終了・選択を解除")}, {TEXT("F1"), TEXT("設定")},
                       {TEXT("?"), TEXT("この一覧")}}},
        {TEXT("視点"), {{TEXT("WASD / 矢印"), TEXT("視点を移動（Shiftで速く）")}, {TEXT("右ドラッグ"), TEXT("回転")},
                       {TEXT("Shift+右ドラッグ"), TEXT("平行移動")}, {TEXT("ホイール"), TEXT("拡大・縮小")}, {TEXT("G"), TEXT("グリッドの表示")},
                       {TEXT("Tab"), TEXT("画面表示を隠す・戻す")}, {TEXT("F11 / Alt+Enter"), TEXT("全画面表示")}}},
        {TEXT("道具"), {{TEXT("H"), TEXT("選択")}, {TEXT("B"), TEXT("壁を描く")}, {TEXT("K"), TEXT("削除の道具")},
                       {TEXT("E"), TEXT("同じものを選ぶ")}, {TEXT("Delete"), TEXT("選んだものを削除")}}},
        {TEXT("家具"), {{TEXT("Ctrl+クリック"), TEXT("家具を複数選択・解除")},
                       {TEXT("ドラッグ"), TEXT("移動して置く（複数選択時はまとめて移動）")}, {TEXT("クリック→クリック"), TEXT("持ち上げて置く")},
                       {TEXT("R / Shift+R"), TEXT("15°回転")}, {TEXT("右クリック"), TEXT("45°回転")},
                       {TEXT("Shift+クリック"), TEXT("続けて置く")}, {TEXT("Alt（押している間）"), TEXT("グリッド・壁への吸着を解除")}}},
        {TEXT("建築"), {{TEXT("ドラッグ中に数字"), TEXT("長さをcmで指定・Enterで確定")}, {TEXT("部屋: 数字 X 数字"), TEXT("幅と奥行を指定")},
                       {TEXT("Shift+ドラッグ"), TEXT("壁の道具で四角い部屋")}, {TEXT("ダブルクリック"), TEXT("ドアを開閉（保存されます）")}}},
        {TEXT("歩く"), {{TEXT("WASD / 矢印"), TEXT("歩く")}, {TEXT("マウス"), TEXT("見回す")}, {TEXT("クリック / E"), TEXT("ドアを開閉・スイッチで照明を切替")},
                         {TEXT("E"), TEXT("椅子やソファに座る・立つ")},
                       {TEXT("Esc"), TEXT("編集へ戻る")}}},
    };
    auto Column = [&](int32 From, int32 To) {
        auto Box = SNew(SVerticalBox);
        for (int32 G = From; G < To; ++G)
        {
            Box->AddSlot().AutoHeight().Padding(0, G == From ? 0 : 14, 0, 4)[Text(Groups[G].Title, 13)];
            for (const auto &Row : Groups[G].Rows)
                Box->AddSlot().AutoHeight().Padding(0, 2)
                    [SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(150)
                         [SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Accent).Text(FText::FromString(Row.Key))]] +
                     SHorizontalBox::Slot().FillWidth(1)
                         [SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink).AutoWrapText(true).Text(FText::FromString(Row.Value))]];
        }
        return Box;
    };
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()
        [SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(TEXT("ショートカット"), 18)] +
         SHorizontalBox::Slot().AutoWidth()
             [RoundButton(TEXT("close"), TEXT("閉じる（Esc / ?）"), [C]() { if (C.IsValid()) C->bShowShortcuts = false; }, nullptr, nullptr, 30)]];
    Box->AddSlot().AutoHeight().Padding(0, 14, 0, 0)
        [SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 20, 0)[Column(0, 3)] +
         SHorizontalBox::Slot().FillWidth(1)[Column(3, Groups.Num())]];
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(Paper).Padding(24)[Box];
}
TArray<Yohaku::FAsset> ListedTextModels()
{
    auto Models = Yohaku::FTextModels::List();
    TSet<FString> Hidden;
    FString Error;
    if (Yohaku::FLocalModels::ReadHidden(Hidden, Error))
        Models.RemoveAll([&](const auto &A) { return Hidden.Contains(A.Id); });
    return Models;
}
FString ModelVersionLabel(const Yohaku::FAsset &A)
{
    TArray<FString> Parts;
    for (const FString &Part : {A.VariantName, A.GeneratedAt, A.GeneratorName})
        if (!Part.IsEmpty())
            Parts.Add(Part);
    return Parts.IsEmpty() ? A.Name : FString::Join(Parts, TEXT(" / "));
}
void AddModelDeletion(TSharedRef<SVerticalBox> List, TWeakObjectPtr<ARoomController> C, const Yohaku::FAsset &Asset)
{
    if (!C.IsValid()) return;
    bool bSaveOpenLayout = false;
    FString Error;
    const auto Users = C->LayoutsUsingModel(Asset.Id, bSaveOpenLayout, Error);
    if (Users.IsEmpty() && Error.IsEmpty())
    {
        List->AddSlot().AutoHeight().Padding(2)[Button(TEXT("3Dファイルをゴミ箱へ"), [C, Asset]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->DeleteModelFiles(Asset);
        })];
        return;
    }
    const auto AddMessage = [&](const FString &Message) {
        List->AddSlot().AutoHeight().Padding(4)[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Ink)
            .WrapTextAt(270).Text(FText::FromString(Message))];
    };
    if (!Users.IsEmpty())
        AddMessage(TEXT("配置中のため、3Dファイルを削除できません。"));
    for (const auto &Layout : Users)
    {
        if (Layout.Id == C->EditedLayoutId())
            AddMessage(Layout.Name + TEXT("（編集中）"));
        else
            List->AddSlot().AutoHeight().Padding(2)[Button(Layout.Name + TEXT(" を開く"), [C, Layout]() {
                FSlateApplication::Get().DismissAllMenus();
                if (C.IsValid()) C->OpenLayout(Layout.Id);
            })];
    }
    if (!Error.IsEmpty())
        AddMessage(Error);
}
TSharedRef<SWidget> ModelChoices(TWeakObjectPtr<ARoomController> C, const TArray<Yohaku::FAsset> &Versions, bool Manage)
{
    auto List = SNew(SVerticalBox);
    if (Manage)
    {
        TArray<FString> Ids;
        for (const auto &A : Versions) Ids.Add(A.Id);
        List->AddSlot().AutoHeight().Padding(2)[Button(TEXT("一覧から非表示"), [C, Ids]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->SetLibraryHidden(Ids, true);
        })];
        if (Versions.Num() == 1)
            AddModelDeletion(List, C, Versions[0]);
        else
            List->AddSlot().AutoHeight().Padding(2)[Menu([]() { return FString(TEXT("3Dファイルをゴミ箱へ")); }, [C, Versions]() {
                auto Rows = SNew(SVerticalBox);
                for (const auto &A : Versions)
                    Rows->AddSlot().AutoHeight().Padding(2)[Menu([A]() { return ModelVersionLabel(A); }, [C, A]() {
                        auto Actions = SNew(SVerticalBox);
                        AddModelDeletion(Actions, C, A);
                        return MenuBox(Actions);
                    })];
                return SNew(SBox).WidthOverride(460).MaxDesiredHeight(420)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[Rows])];
            })];
    }
    else
        for (const auto &A : Versions)
            List->AddSlot().AutoHeight().Padding(2)[Button(ModelVersionLabel(A), [C, A]() {
                FSlateApplication::Get().DismissAllMenus();
                if (C.IsValid()) C->PlaceStudyAsset(A);
            })];
    return SNew(SBox).WidthOverride(Manage ? 300 : 460).MaxDesiredHeight(420)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[List])];
}
TSharedRef<SWidget> FurnitureModelTile(TWeakObjectPtr<ARoomController> C, const FString &Name, const FString &Detail,
                                       TSharedRef<SWidget> Thumbnail, const TArray<Yohaku::FAsset> &Versions, bool bText)
{
    const bool bSingle = Versions.Num() == 1;
    FString TipText = Name;
    if (bText && !Versions[0].QualitySummary.IsEmpty())
        TipText += TEXT("\n") + Versions[0].QualitySummary;
    TipText += bSingle ? TEXT("\nクリックで配置") : TEXT("\n色・仕様と版を選んで配置");
    const FText Tip = FText::FromString(TipText);
    auto Content = SNew(SHorizontalBox) +
        SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
            [SNew(SBox).WidthOverride(72).HeightOverride(64)[SNew(SBorder).BorderImage(PanelBrush())
                .BorderBackgroundColor(SurfaceRaised).Padding(2)[Thumbnail]]] +
        SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 27, 0)[SNew(SVerticalBox) +
            SVerticalBox::Slot().FillHeight(1)[SNew(STextBlock).Font(Font(10, true)).ColorAndOpacity(Ink)
                .AutoWrapText(true).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                .Clipping(EWidgetClipping::ClipToBounds).Text(FText::FromString(Name))] +
            SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted)
                .Text(FText::FromString(Detail))]];
    TSharedRef<SWidget> Primary = SNullWidget::NullWidget;
    if (bSingle)
        Primary = SNew(SButton).ButtonStyle(&TileButtonStyle()).ContentPadding(6).ToolTipText(Tip)
            .OnClicked_Lambda([C, A = Versions[0], bText]() {
                if (C.IsValid())
                {
                    if (bText) C->PlaceTextAsset(A);
                    else C->PlaceStudyAsset(A);
                }
                return FReply::Handled();
            })[Content];
    else
        Primary = SNew(SComboButton).ButtonStyle(&TileButtonStyle()).HasDownArrow(false).ContentPadding(6).ToolTipText(Tip)
            .ButtonContent()[Content].OnGetMenuContent_Lambda([C, Versions]() { return ModelChoices(C, Versions, false); });
    return SNew(SBox).WidthOverride(TileWidth * 3).HeightOverride(TileHeight)[SNew(SOverlay) +
        SOverlay::Slot()[Primary] +
        SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(3)
            [SNew(SComboButton).ButtonStyle(&EditorButtonStyle()).HasDownArrow(false).ContentPadding(FMargin(6, 2))
                .ToolTipText(FText::FromString(Name + TEXT("の管理")))
                .ButtonContent()[Text(TEXT("…"), 12)]
                .OnGetMenuContent_Lambda([C, Versions]() { return ModelChoices(C, Versions, true); })]];
}
TSharedRef<SWidget> ProductLibraryMenu(TWeakObjectPtr<ARoomController> C, bool Replace)
{
    auto List = SNew(SVerticalBox);
    if (!C.IsValid()) return MenuBox(List);
    C->ReloadModelLibrary(false);
    const auto Groups = Yohaku::GroupModelLibrary(C->ModelLibrary);
    for (const auto &Group : Groups)
    {
        List->AddSlot().AutoHeight().Padding(4, 8)[SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(Ink)
            .WrapTextAt(365).Text(FText::FromString(Group.Name))];
        TArray<FString> GroupIds;
        for (const auto &Color : Group.Colors)
        {
            for (const auto &A : Color.Versions) GroupIds.Add(A.Id);
            const auto Latest = Color.Versions[0];
            List->AddSlot().AutoHeight().Padding(0, 3)[SNew(SHorizontalBox) +
                SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)[SNew(SBox).WidthOverride(64).HeightOverride(48)[
                    SNew(SModelPhoto).Asset(Latest)]] +
                SHorizontalBox::Slot().FillWidth(1)[Button(Color.Name + TEXT(" を選ぶ"), [C, Latest, Replace]() {
                    FSlateApplication::Get().DismissAllMenus();
                    if (C.IsValid()) { if (Replace) C->ReplaceAsset(Latest.Id); else C->InspectStudy(Latest); }
                })] + SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)[Menu([Color]() { return FString::Printf(TEXT("%d版"), Color.Versions.Num()); }, [C, Color, Replace]() {
                    auto Versions = SNew(SVerticalBox);
                    for (const auto &A : Color.Versions)
                    {
                        Versions->AddSlot().AutoHeight().Padding(2)[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted)
                            .WrapTextAt(260).Text(FText::FromString(A.GeneratedAt + TEXT(" / ") + A.GeneratorName))];
                        Versions->AddSlot().AutoHeight().Padding(2)[Button(TEXT("この版を選ぶ"), [C, A, Replace]() {
                            FSlateApplication::Get().DismissAllMenus();
                            if (C.IsValid()) { if (Replace) C->ReplaceAsset(A.Id); else C->InspectStudy(A); }
                        })];
                        Versions->AddSlot().AutoHeight().Padding(2)[Button(TEXT("この版を一覧から非表示"), [C, A]() {
                            FSlateApplication::Get().DismissAllMenus();
                            if (C.IsValid()) C->SetLibraryHidden({A.Id}, true);
                        })];
                        if (!Replace)
                            Versions->AddSlot().AutoHeight().Padding(2)[Menu([]() { return FString(TEXT("この版の3Dファイルを管理")); }, [C, A]() {
                                auto Actions = SNew(SVerticalBox);
                                AddModelDeletion(Actions, C, A);
                                return MenuBox(Actions);
                            })];
                    }
                    return MenuBox(Versions);
                })]];
        }
        List->AddSlot().AutoHeight().Padding(0, 4)[Button(TEXT("この家具を一覧から非表示"), [C, GroupIds]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->SetLibraryHidden(GroupIds, true);
        })];
    }
    List->AddSlot().AutoHeight().Padding(0, 8)[Text(TEXT("非表示にした家具もレイアウトに残ります。"), 10)];
    if (!Replace)
        List->AddSlot().AutoHeight()[Menu([]() { return FString(TEXT("非表示の家具を一覧に戻す")); }, [C]() {
            auto Removed = SNew(SVerticalBox);
            if (C.IsValid())
            {
                auto All = Yohaku::FLocalModels::List(true);
                All.Append(Yohaku::FTextModels::List());
                TSet<FString> Hidden;
                FString Error;
                Yohaku::FLocalModels::ReadHidden(Hidden, Error);
                for (const auto &A : All)
                    if (Hidden.Contains(A.Id))
                        Removed->AddSlot().AutoHeight().Padding(2)[Button(A.Name + (A.GeneratedAt.IsEmpty() ? FString() : TEXT(" / ") + A.GeneratedAt), [C, A]() {
                            FSlateApplication::Get().DismissAllMenus();
                            if (C.IsValid()) C->SetLibraryHidden({A.Id}, false);
                        })];
                if (Removed->NumSlots() == 0)
                    Removed->AddSlot().AutoHeight().Padding(4)[Text(Error.IsEmpty() ? TEXT("非表示の家具はありません") : Error, 10)];
            }
            return SNew(SBox).WidthOverride(500).MaxDesiredHeight(400)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[Removed])];
        })];
    if (!Replace)
        List->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Menu([]() { return FString(TEXT("3Dファイルをゴミ箱へ")); }, [C]() {
            auto Models = SNew(SVerticalBox);
            Models->AddSlot().AutoHeight().Padding(4)[Text(TEXT("生成した3Dモデルのファイルを削除します（ごみ箱へ移動）。配置しているレイアウトがあるモデルは削除できません。一覧から消したモデルも含みます。"), 10)];
            if (C.IsValid())
            {
                TArray<Yohaku::FAsset> All = Yohaku::FLocalModels::List(true);
                All.Append(Yohaku::FTextModels::List());
                for (const auto &A : All)
                {
                    const bool Text = A.Id.StartsWith(TEXT("text-v2-"));
                    Models->AddSlot().AutoHeight().Padding(2)[SNew(SHorizontalBox) +
                        SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(STextBlock).Font(Font(10))
                            .ColorAndOpacity(Ink).WrapTextAt(360)
                            .Text(FText::FromString((Text ? TEXT("言葉から：") : TEXT("")) + A.Name +
                                                    (A.GeneratedAt.IsEmpty() ? FString() : TEXT(" / ") + A.GeneratedAt)))] +
                        SHorizontalBox::Slot().AutoWidth()[Menu([]() { return FString(TEXT("削除")); }, [C, A]() {
                            auto Actions = SNew(SVerticalBox);
                            AddModelDeletion(Actions, C, A);
                            return MenuBox(Actions);
                        })]];
                }
                if (All.IsEmpty())
                    Models->AddSlot().AutoHeight().Padding(4)[Text(TEXT("生成したモデルはありません"), 10)];
            }
            return SNew(SBox).WidthOverride(520).MaxDesiredHeight(460)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[Models])];
        })];
    return SNew(SBox).WidthOverride(410).MaxDesiredHeight(460)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[List])];
}
TSharedRef<SWidget> TextFurnitureMenu(TWeakObjectPtr<ARoomController> C)
{
    auto M = SNew(SVerticalBox);
    M->AddSlot().AutoHeight()[Text(TEXT("言葉から家具・家電を生成"), 15)];
    M->AddSlot().AutoHeight().Padding(0, 8)[Text(TEXT("種類・寸法・形・素材を指定できます。未指定寸法はAIの推定です。"), 11)];
    M->AddSlot().AutoHeight()[SNew(SBox).WidthOverride(410)[SNew(SEditableTextBox).Style(&EditorTextBoxStyle())
        .Text_Lambda([C]() { return FText::FromString(C.IsValid() ? C->FurniturePrompt : FString()); })
        .HintText(FText::FromString(TEXT("冷蔵庫 / 丸いダイニングテーブル / 幅80cmの3段本棚")))
        .OnTextChanged_Lambda([C](const FText &T) { if (C.IsValid()) C->FurniturePrompt = T.ToString(); })]];
    M->AddSlot().AutoHeight().Padding(0, 8)[SNew(SButton).ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false)
        .ContentPadding(FMargin(14, 9)).HAlign(HAlign_Center)
        .OnClicked_Lambda([C]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->CreateTextFurniture();
            return FReply::Handled();
        })[SNew(STextBlock).Font(Font(12, true)).ColorAndOpacity(FSlateColor::UseForeground())
               .Text(FText::FromString(TEXT("ローカルAIで生成")))]];
    if (C.IsValid() && C->Research)
    {
        int32 Waiting = 0;
        for (const auto &Job : C->Research->GenerationQueue().Entries())
        {
            const bool Pending = Job.State == EGenerationJobState::Pending;
            const bool Running = Job.State == EGenerationJobState::Running;
            if (Pending) ++Waiting;
            if (Job.Kind != EGenerationJobKind::Text) continue;
            const auto Id = Job.Id;
            const FString State = Pending ? FString::Printf(TEXT("待機 %d番目"), Waiting) : Running ? TEXT("生成中") :
                Job.State == EGenerationJobState::Succeeded ? TEXT("完了") :
                Job.State == EGenerationJobState::Failed ? TEXT("失敗") : TEXT("取消済み");
            auto Row = SNew(SHorizontalBox);
            const FString Detail = Running ? C->Research->TextGeneration.Status : Job.Status;
            Row->AddSlot().FillWidth(1)[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).WrapTextAt(320)
                .Text(FText::FromString(State + TEXT(" / ") + Job.Prompt + TEXT("\n") + Detail))];
            if (Pending || Running)
                Row->AddSlot().AutoWidth()[Button(Pending ? TEXT("取消") : TEXT("中止"), [C,Id]() {
                    if (C.IsValid() && C->Research) C->Research->CancelGeneration(Id);
                    FSlateApplication::Get().DismissAllMenus();
                })];
            else if (Job.Result.IsSet())
            {
                const auto Asset = Job.Result.GetValue();
                Row->AddSlot().AutoWidth()[Button(TEXT("配置"), [C,Asset]() {
                    FSlateApplication::Get().DismissAllMenus(); if (C.IsValid()) C->PlaceTextAsset(Asset);
                })];
            }
            M->AddSlot().AutoHeight().Padding(0, 4)[Row];
        }
    }
    M->AddSlot().AutoHeight()[Text(TEXT("未指定の寸法・細部は推定。メーカー商品の再現ではありません"), 10)];
    M->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Menu([]() { return FString(TEXT("以前に言葉から生成した家具")); }, [C]() {
        auto List = SNew(SVerticalBox);
        for (const auto &A : ListedTextModels()) List->AddSlot().AutoHeight().Padding(2)[Button(A.Name, [C,A]() {
            FSlateApplication::Get().DismissAllMenus(); if (C.IsValid()) C->PlaceTextAsset(A);
        })];
        return MenuBox(List);
    })];
    return SNew(SBox).WidthOverride(450)[MenuSurface(SNew(SBox).Padding(8)[M])];
}
TSharedRef<SWidget> PlacedFurnitureMenu(TWeakObjectPtr<ARoomController> C)
{
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight().Padding(6)[Text(TEXT("配置済み家具と価格"), 13)];
    Box->AddSlot().AutoHeight().Padding(6, 2, 6, 8)[SNew(STextBlock).Font(YohakuUI::Font(13, true))
        .ColorAndOpacity(Ink).Text_Lambda([C]() {
            if (!C.IsValid()) return FText::GetEmpty();
            int64 Total = 0;
            int32 Missing = 0;
            for (const auto &Item : C->Document.Get().Items)
                if (Item.PriceYen < 0) ++Missing;
                else Total += Item.PriceYen;
            const FText Amount = FText::AsNumber(Total);
            if (Missing)
                return FText::Format(NSLOCTEXT("Yohaku", "PartialFurnitureTotal", "入力済み {0}円（未入力 {1}点）"),
                                     Amount, FText::AsNumber(Missing));
            return FText::Format(NSLOCTEXT("Yohaku", "FurnitureTotal", "合計 {0}円"), Amount);
        })];
    Box->AddSlot().AutoHeight().Padding(6, 0, 6, 6)[Text(TEXT("1点ごとの価格（円）を入力し、Enterで確定"), 10)];
    if (C.IsValid())
    {
        const auto &Scene = C->Document.Get();
        if (Scene.Items.IsEmpty())
            Box->AddSlot().AutoHeight().Padding(6)[Text(TEXT("配置済みの家具はありません"), 11)];
        for (const auto &Item : Scene.Items)
        {
            const auto *Asset = Scene.Asset(Item.AssetId);
            const auto *Room = Scene.Room(Item.RoomId);
            if (!Asset || !Room) continue;
            const FString Name = Asset->VariantName.IsEmpty() ? Asset->Name : Asset->Name + TEXT(" / ") + Asset->VariantName;
            Box->AddSlot().AutoHeight().Padding(6, 4)[
                SNew(SHorizontalBox) +
                SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 8, 0)[
                    SNew(STextBlock).Font(YohakuUI::Font(11)).ColorAndOpacity(Ink).AutoWrapText(true)
                    .Text(FText::FromString(Name + TEXT("  ·  ") + Room->Name))] +
                SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[
                    SNew(SBox).WidthOverride(104)[SNew(SEditableTextBox).Style(&EditorTextBoxStyle())
                    .HintText(FText::FromString(TEXT("未入力")))
                    .SelectAllTextWhenFocused(true)
                    .Text_Lambda([C, Id = Item.Id]() {
                        if (!C.IsValid()) return FText::GetEmpty();
                        const auto *Live = C->Document.Get().Items.FindByPredicate([&](const auto &I) { return I.Id == Id; });
                        return Live && Live->PriceYen >= 0 ? FText::AsNumber(Live->PriceYen) : FText::GetEmpty();
                    })
                    .OnTextCommitted_Lambda([C, Id = Item.Id](const FText &Value, ETextCommit::Type Commit) {
                        if (C.IsValid() && Commit == ETextCommit::OnEnter) C->SetFurniturePrice(Id, Value.ToString());
                    })]]];
        }
    }
    return SNew(SBox).WidthOverride(400).MaxDesiredHeight(440)[MenuSurface(SNew(SScrollBox) + SScrollBox::Slot()[Box])];
}

TSharedRef<SWidget> PlanningToolsMenu(TWeakObjectPtr<ARoomController> C)
{
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight().Padding(2)[Button(TEXT("2点メジャー"), [C]() {
        if (C.IsValid()) C->SetTool(ERoomTool::Measure);
        FSlateApplication::Get().DismissAllMenus();
    }, TEXT("床・壁・家具の2点をクリックして測ります"))];
    const int32 Count = C.IsValid() ? C->FurnitureSelection.Num() : 0;
    if (Count >= 2)
    {
        Box->AddSlot().AutoHeight().Padding(4, 8, 4, 2)[Text(
            FString::Printf(TEXT("%d点を選択中 · 最初の家具を基準に揃える"), Count), 10)];
        const TCHAR *Horizontal[] = {TEXT("右端"), TEXT("横の中心"), TEXT("左端")};
        const TCHAR *Depth[] = {TEXT("手前側"), TEXT("奥行の中心"), TEXT("奥側")};
        for (bool bAlongX : {true, false})
        {
            auto Row = SNew(SHorizontalBox);
            for (int32 Anchor = -1; Anchor <= 1; ++Anchor)
                Row->AddSlot().FillWidth(1).Padding(2)[Button(
                    (bAlongX ? Horizontal : Depth)[Anchor + 1], [C, bAlongX, Anchor]() {
                        if (C.IsValid()) C->AlignFurniture(bAlongX, Anchor);
                        FSlateApplication::Get().DismissAllMenus();
                    }, TEXT("真上視点の向きを基準に揃えます"))];
            Box->AddSlot().AutoHeight()[Row];
        }
    }
    return MenuBox(Box);
}

TSharedRef<SWidget> ViewMenu(TWeakObjectPtr<ARoomController> C)
{
    auto M = SNew(SVerticalBox);
    M->AddSlot().AutoHeight().Padding(4)[Text(TEXT("表示と視点"), 15)];
    // Daylight: sun and sky through the windows for a month and time; north is set on the plan.
    M->AddSlot().AutoHeight().Padding(4, 4)[Check(TEXT("日光（歩いているときに、窓から入る太陽と空の光）"),
        [C]() { return C.IsValid() && C->bDaylight; },
        [C](bool V) { if (C.IsValid()) C->SetDaylight(V, C->DaylightMonth, C->DaylightHour, C->NorthDeg); })];
    M->AddSlot().AutoHeight().Padding(4, 2)[Field(TEXT("時刻（時）"), [C]() { return C.IsValid() ? C->DaylightHour : 12.; },
        [C](double V) { if (C.IsValid()) C->SetDaylight(C->bDaylight, C->DaylightMonth, V, C->NorthDeg); }, 0, 24, .5)];
    M->AddSlot().AutoHeight().Padding(4, 2)[Field(TEXT("月"), [C]() { return C.IsValid() ? double(C->DaylightMonth) : 6.; },
        [C](double V) { if (C.IsValid()) C->SetDaylight(C->bDaylight, FMath::RoundToInt32(V), C->DaylightHour, C->NorthDeg); }, 1, 12, 1)];
    M->AddSlot().AutoHeight().Padding(4, 2)[Field(TEXT("北の向き °"), [C]() { return C.IsValid() ? C->NorthDeg : 0.; },
        [C](double V) { if (C.IsValid()) C->SetDaylight(C->bDaylight, C->DaylightMonth, C->DaylightHour, V); }, 0, 359, 15)];
    M->AddSlot().AutoHeight().Padding(4, 0, 4, 8)[Text(TEXT("日光は1人称で歩いているときに表示します。北の向きは、真上から見た図の上を0°として時計回り。東京付近の太陽の位置で計算します"), 10)];
    M->AddSlot().AutoHeight().Padding(4, 4)[Check(TEXT("照明のない部屋に作業用の明かり"),
        [C]() { return C.IsValid() && C->Projection && C->Projection->bWorkLightEnabled; },
        [C](bool V) { if (C.IsValid() && C->Projection) { C->Projection->bWorkLightEnabled = V; C->Projection->SetFirstPerson(C->bWalking); } })];
    M->AddSlot().AutoHeight().Padding(4, 0, 4, 6)[Text(TEXT("照明を置いた部屋は、編集中もその照明の明るさだけで表示します。消すと全部屋が実際の明るさになります"), 10)];
    M->AddSlot().AutoHeight().Padding(4)[Field(TEXT("身長 cm"), [C]() { return C.IsValid() ? C->PersonHeightCm : 170.; },
        [C](double V) { if (C.IsValid()) C->SetPersonHeight(V); }, 80, 220)];
    M->AddSlot().AutoHeight().Padding(4, 0)[SNew(STextBlock).Font(Font(10)).ColorAndOpacity(Muted).Text_Lambda([C]() {
        return FText::FromString(FString::Printf(TEXT("目線高 約%.1fcm（身長の93%%）"), C.IsValid() ? C->PersonHeightCm * .93 : 158.1));
    })];
    M->AddSlot().AutoHeight().Padding(2, 8, 2, 2)[Button(TEXT("1人称で歩く"), [C]() {
        FSlateApplication::Get().DismissAllMenus();
        if (C.IsValid()) C->EnterWalk();
    })];
    M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("場所を選んで歩く"), [C]() {
        FSlateApplication::Get().DismissAllMenus();
        if (C.IsValid()) C->PickWalkStart();
    }, TEXT("床をクリックした場所から歩き始めます。ドラッグで向きも決められます"))];
    M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("ドラッグで視点を回転"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::CameraOrbit);
            C->Notice = TEXT("ドラッグで回転 / Escで終了");
        }
        FSlateApplication::Get().DismissAllMenus();
    })];
    M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("ドラッグで視点を移動"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::CameraPan);
            C->Notice = TEXT("ドラッグで平行移動 / Escで終了");
        }
        FSlateApplication::Get().DismissAllMenus();
    })];
    M->AddSlot().AutoHeight().Padding(4, 8)[Check(TEXT("10cm刻みで配置"), [C]() { return C.IsValid() && C->bSnap; },
        [C](bool V) { if (C.IsValid()) C->bSnap = V; })];
    M->AddSlot().AutoHeight().Padding(4)[Text(TEXT("WASD / 矢印で視点を移動（Shiftで速く）\n右ドラッグで回転\nShift＋右ドラッグで平行移動\nホイールで拡大・縮小\n?でショートカット一覧"), 10)];
    return MenuBox(M);
}
} // namespace
void SRoomEditor::ChooseCategory(int32 Next)
{
    if (Category == Next)
        bCatalogOpen = !bCatalogOpen;
    else
    {
        Category = Next;
        bCatalogOpen = true;
    }
    if (Controller.IsValid())
    {
        Controller->Cancel();
        if (Next == 1) Controller->ReloadModelLibrary();
    }
}
bool SRoomEditor::InspectorVisible() const
{
    const auto C = Controller;
    return C.IsValid() && C->ArrangeStage == EArrangeStage::Closed && (bShowWarnings || C->SelectedItem() || C->SelectedOpening.IsValid() ||
                           C->SelectedColumnData() || C->SelectedLightData() || C->bRoomSelected ||
                           C->SelectedWall.IsValid());
}
TSharedRef<SWidget> SRoomEditor::CategoryButton(int32 I, bool Compact)
{
    const float W = Compact ? 64.f : 98.f, H = Compact ? 64.f : 98.f;
    auto IsOn = [this, I]() { return Category == I && bCatalogOpen; };
    return SNew(SBox).WidthOverride(W).HeightOverride(H)[SNew(SButton)
        .ButtonStyle(&TileButtonStyle())
        .IsFocusable(false)
        .ContentPadding(4)
        .ToolTipText(FText::FromString(FString(CategoryNames[I]) + TEXT("\n") + CategoryHints[I]))
        .ButtonColorAndOpacity_Lambda([IsOn]() { return IsOn() ? Accent : FLinearColor::White; })
        .OnClicked_Lambda([this, I]() {
            ChooseCategory(I);
            return FReply::Handled();
        })[SNew(SVerticalBox) +
           SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)
               [SNew(SRoomToolIcon).Symbol(CategorySymbols[I]).Size(Compact ? 28.f : 44.f).Tint_Lambda([IsOn]() {
                   return IsOn() ? OnAccent : Ink;
               })] +
           SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 2, 0, 2)
               [SNew(STextBlock).Font(YohakuUI::Font(Compact ? 10 : 12, true)).Text(FText::FromString(CategoryNames[I]))
                    .ColorAndOpacity_Lambda([IsOn]() { return FSlateColor(IsOn() ? OnAccent : Ink); })]]];
}
void SRoomEditor::Construct(const FArguments &Args)
{
    Controller = Args._Controller;
    const auto C = Controller;
    // ---- Top left: brand, history, save, file.
    auto Left = SNew(SHorizontalBox);
    Left->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 12, 0)
        [SNew(STextBlock).Font(YohakuUI::Font(16, true)).ColorAndOpacity(Accent).Text(FText::FromString(TEXT("YOHAKU")))];
    Left->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("undo"), TEXT("戻す（Ctrl+Z）"), [C]() { if (C.IsValid()) C->Undo(); })];
    Left->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("redo"), TEXT("やり直す（Ctrl+Y）"), [C]() { if (C.IsValid()) C->Redo(); })];
    Left->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[Separator()];
    Left->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("save"), TEXT("保存（Ctrl+S）"),
        [C]() { if (C.IsValid()) C->Save(); }, nullptr, &ConfirmButtonStyle())];
    Left->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 6, 0)[SNew(STextBlock).Font(YohakuUI::Font(11, true))
        .ColorAndOpacity_Lambda([C]() { return FSlateColor(C.IsValid() && C->Document.Dirty() ? Color(TEXT("D9822B")) : Muted); })
        .Text_Lambda([C]() { return FText::FromString(C.IsValid() && C->Document.Dirty() ? TEXT("● 未保存") : TEXT("保存済み")); })];
    Left->AddSlot().AutoWidth().Padding(3, 0)[RoundMenu(TEXT("folder"), TEXT("ファイル"), [C]() {
        auto M = SNew(SVerticalBox);
        const auto Layouts = Yohaku::FLayoutStorage::List();
        const FString ActiveId = Yohaku::FLayoutStorage::ActiveId();
        const FString EditedId = C.IsValid() ? C->EditedLayoutId() : FString();
        const auto *Edited = Layouts.FindByPredicate([&](const auto &Layout) { return Layout.Id == EditedId; });
        M->AddSlot().AutoHeight().Padding(4, 4, 4, 2)[Text(TEXT("開いているレイアウトの名前（Enterで変更）"), 10)];
        M->AddSlot().AutoHeight().Padding(2)[SNew(SEditableTextBox).Style(&EditorTextBoxStyle())
            .IsEnabled(Edited != nullptr)
            .Text(FText::FromString(Edited ? Edited->Name : FString()))
            .OnTextCommitted_Lambda([C, EditedId, Name = Edited ? Edited->Name : FString()](const FText &T, ETextCommit::Type How) {
                if (How == ETextCommit::OnEnter && C.IsValid() && C->EditedLayoutId() == EditedId && T.ToString() != Name)
                    C->RenameLayout(EditedId, T.ToString());
            })];
        M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("新しいレイアウト"), [C]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->NewLayout();
        }, TEXT("今のレイアウトを保存してから、空の部屋で始めます"))];
        M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("別名で保存"), [C]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->SaveLayoutAs();
        }, TEXT("今の部屋と家具を新しいレイアウトに保存します。名前は保存後に変更できます"))];
        M->AddSlot().AutoHeight().Padding(2)[Button(TEXT("部屋はそのまま・家具なしで新規"), [C]() {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid()) C->NewLayout(true);
        }, TEXT("今のレイアウトを保存してから、同じ部屋・壁・ドア・窓・柱・照明で、家具のない新しいレイアウトを作ります"))];
        M->AddSlot().AutoHeight().Padding(2)[Menu([]() { return FString(TEXT("配置済み家具と価格")); },
            [C]() { return PlacedFurnitureMenu(C); })];
        M->AddSlot().AutoHeight().Padding(4, 10, 4, 2)[Text(TEXT("レイアウトを切り替える"), 10)];
        for (const auto &S : Layouts)
        {
            const FString Id = S.Id;
            auto Row = SNew(SHorizontalBox);
            Row->AddSlot().FillWidth(1)[Button((Id == EditedId ? TEXT("● ") : TEXT("")) + S.Name, [C, Id]() {
                FSlateApplication::Get().DismissAllMenus();
                if (C.IsValid()) C->OpenLayout(Id);
            }, S.Modified.ToString(TEXT("最終保存 %Y/%m/%d %H:%M（UTC）")))];
            if (Id != ActiveId && Id != EditedId)
                Row->AddSlot().AutoWidth().Padding(4, 0, 0, 0)[Button(TEXT("削除"), [C, Id]() {
                    FSlateApplication::Get().DismissAllMenus();
                    if (C.IsValid()) C->DeleteLayout(Id);
                }, TEXT("このレイアウトをごみ箱へ移動します"), &DangerButtonStyle())];
            M->AddSlot().AutoHeight().Padding(2)[Row];
        }
        M->AddSlot().AutoHeight().Padding(2, 10, 2, 2)[Button(TEXT("保存した状態に戻す"), [C]() {
            if (C.IsValid()) C->Load();
            FSlateApplication::Get().DismissAllMenus();
        }, TEXT("開いているレイアウトを、最後に保存した状態から読み直します"))];
        return MenuBox(M);
    })];
    // ---- Top right: global tools, camera, display.
    auto Right = SNew(SHorizontalBox);
    auto Tool = [C](ERoomTool T) { return [C, T]() { return C.IsValid() && C->Tool == T; }; };
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("cursor"), TEXT("選択（H / Esc）\n家具をクリックして持つ・右クリックで回転\nCtrl＋クリックで家具を複数選択"),
        [C]() { if (C.IsValid()) C->ClearSelection(); },
        [this, C]() { return C.IsValid() && C->Tool == ERoomTool::Select && !bShowWarnings; })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("dropper"), TEXT("同じものを選ぶ（E）\n家具・床・壁をクリックして同じものを持つ"),
        [C]() { if (C.IsValid()) C->SetTool(ERoomTool::Eyedropper); }, Tool(ERoomTool::Eyedropper))];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("hammer"), TEXT("削除（K）\n家具・壁・開口をクリックして削除"),
        [C]() { if (C.IsValid()) C->SetTool(ERoomTool::EraseWall); }, Tool(ERoomTool::EraseWall))];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("checklist"), TEXT("配置を確認\n干渉候補と通路幅のチェック"),
        [this]() { bShowWarnings = !bShowWarnings; }, [this]() { return bShowWarnings; })];
    Right->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3, 0)[Menu([]() { return FString(TEXT("配置ツール")); },
        [C]() { return PlanningToolsMenu(C); })];
    Right->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(3, 0)[SNew(SButton).ButtonStyle(&EditorButtonStyle()).IsFocusable(false).ContentPadding(FMargin(12, 8))
        .ToolTipText(FText::FromString(TEXT("今ある家具の位置と向きを変えた配置案を、3つ出します")))
        .ButtonColorAndOpacity_Lambda([C]() { return C.IsValid() && C->ArrangeStage != EArrangeStage::Closed ? Accent : FLinearColor::White; })
        .OnClicked_Lambda([C]() { if (C.IsValid()) C->OpenArrangement(); return FReply::Handled(); })
        [SNew(STextBlock).Font(Font(11, true)).Text(FText::FromString(TEXT("おすすめ配置")))
             .ColorAndOpacity_Lambda([C]() { return FSlateColor(C.IsValid() && C->ArrangeStage != EArrangeStage::Closed ? OnAccent : Ink); })]];
    Right->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[Separator()];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("overview"), TEXT("俯瞰で全体を見る"), [C]() { if (C.IsValid()) C->View(0); })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("top"), TEXT("真上から見る（平面図）"), [C]() { if (C.IsValid()) C->View(1); })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("walk"), TEXT("1人称で歩く（WASD）"), [C]() { if (C.IsValid()) C->View(2); },
        [C]() { return C.IsValid() && C->bWalking; })];
    Right->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[Separator()];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundMenu(TEXT("eye"), TEXT("表示と視点の設定"), [C]() { return ViewMenu(C); })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("eye-off"), TEXT("画面表示を隠す（Tab）\n部屋だけを表示・Tab / Escで戻す"),
        [C]() { if (C.IsValid()) C->ToggleInterface(); })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[SNew(SWidgetSwitcher)
        .WidgetIndex_Lambda([C]() { return C.IsValid() && C->IsFullscreen() ? 1 : 0; })
        + SWidgetSwitcher::Slot()[RoundButton(TEXT("fullscreen"), TEXT("全画面表示（F11）"), [C]() { if (C.IsValid()) C->ToggleFullscreen(); })]
        + SWidgetSwitcher::Slot()[RoundButton(TEXT("fullscreen-exit"), TEXT("全画面を終了（F11）"), [C]() { if (C.IsValid()) C->ToggleFullscreen(); })]];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("help"), TEXT("ショートカット一覧（?）"),
        [C]() { if (C.IsValid()) C->bShowShortcuts = !C->bShowShortcuts; }, [C]() { return C.IsValid() && C->bShowShortcuts; })];
    Right->AddSlot().AutoWidth().Padding(3, 0)[RoundButton(TEXT("gear"), TEXT("設定（F1）"), [C]() { if (C.IsValid()) C->ToggleSettings(); })];

    // ---- Bottom dock: category rail + sub tabs + catalog grid.
    auto Rail = SNew(SUniformGridPanel).SlotPadding(FMargin(4));
    for (int32 I = 0; I < 4; ++I)
        Rail->AddSlot(I % 2, I / 2)[CategoryButton(I, false)];
    auto CompactRail = SNew(SHorizontalBox);
    for (int32 I = 0; I < 4; ++I)
        CompactRail->AddSlot().AutoWidth().Padding(4, 0)[CategoryButton(I, true)];

    auto SubTabs = SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return Category; });
    {
        auto Build = SNew(SHorizontalBox);
        const TCHAR *Tabs[] = {TEXT("壁と部屋"), TEXT("ドアと窓"), TEXT("柱")};
        for (int32 I = 0; I < 3; ++I)
            Build->AddSlot().AutoWidth().Padding(2, 0)[SubTab(Tabs[I], [this, I]() { return BuildTab == I; },
                                                              [this, C, I]() { BuildTab = I; if (C.IsValid()) C->Cancel(); })];
        SubTabs->AddSlot()[Build];
        auto Furniture = SNew(SHorizontalBox);
        const TCHAR *FurnitureTabs[] = {TEXT("商品・手持ち"), TEXT("言葉から生成")};
        for (int32 I = 0; I < 2; ++I)
            Furniture->AddSlot().AutoWidth().Padding(2, 0)[SubTab(FurnitureTabs[I], [this, I]() { return FurnitureTab == I; },
                                                                  [this, C, I]() { FurnitureTab = I; if (C.IsValid()) C->Cancel(); })];
        SubTabs->AddSlot()[Furniture];
        auto Surface = SNew(SHorizontalBox);
        Surface->AddSlot().AutoWidth().Padding(2, 0)[SubTab(TEXT("床"), [this]() { return bFloorPalette; }, [this]() { bFloorPalette = true; })];
        Surface->AddSlot().AutoWidth().Padding(2, 0)[SubTab(TEXT("壁"), [this]() { return !bFloorPalette; }, [this]() { bFloorPalette = false; })];
        SubTabs->AddSlot()[Surface];
        SubTabs->AddSlot()[SNew(SBox)];
    }
    auto Options = SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return Category; });
    {
        auto Build = SNew(SHorizontalBox);
        // Door options while a door is chosen (or nothing yet), window width while a window is chosen.
        auto DoorOptions = [this, C]() { return BuildTab == 1 && !(C.IsValid() && C->Tool == ERoomTool::PlaceWindow); };
        Build->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).Visibility_Lambda([DoorOptions]() {
            return DoorOptions() ? EVisibility::Visible : EVisibility::Collapsed;
        })[DoorSwingSelector(C)]];
        Build->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)[SNew(SBox).Visibility_Lambda([DoorOptions]() {
            return DoorOptions() ? EVisibility::Visible : EVisibility::Collapsed;
        })[DoorWidthSelector(C)]];
        Build->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)[SNew(SBox).Visibility_Lambda([DoorOptions, C]() {
            return DoorOptions() && C.IsValid() && C->DraftDoorType == Yohaku::EDoorType::Entrance ? EVisibility::Visible : EVisibility::Collapsed;
        })[EntranceHeightSelector(C)]];
        Build->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).Visibility_Lambda([this, C]() {
            return BuildTab == 1 && C.IsValid() && C->Tool == ERoomTool::PlaceWindow ? EVisibility::Visible : EVisibility::Collapsed;
        })[WindowWidthSelector(C)]];
        Build->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)[SNew(SBox).Visibility_Lambda([C]() {
            return C.IsValid() && C->Tool == ERoomTool::Polygon ? EVisibility::Visible : EVisibility::Collapsed;
        })[SNew(SButton).ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false).ContentPadding(FMargin(14, 8))
               .OnClicked_Lambda([C]() { if (C.IsValid()) C->FinishPolygon(); return FReply::Handled(); })
               [SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground())
                    .Text(FText::FromString(TEXT("輪郭を確定")))]]];
        Options->AddSlot()[Build];
        auto Furniture = SNew(SHorizontalBox);
        Furniture->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 12, 0)[Check(TEXT("家具の上に合わせる"),
            [C]() { return C.IsValid() && C->bPlaceOnFurniture; }, [C](bool V) { if (C.IsValid()) C->bPlaceOnFurniture = V; })];
        Furniture->AddSlot().AutoWidth().VAlign(VAlign_Center)[Menu(
            []() { return FString(TEXT("作成した家具・管理")); }, [C]() { return ProductLibraryMenu(C, false); })];
        Options->AddSlot()[Furniture];
        Options->AddSlot()[SNew(SBox).VAlign(VAlign_Center)[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(Muted)
            .Text_Lambda([this]() {
                return FText::FromString(bFloorPalette ? TEXT("クリックで1マス・ドラッグで範囲・Shiftで部屋全体 / Gでグリッド")
                                                       : TEXT("クリックで1面・Shiftで部屋の壁全体"));
            })]];
        Options->AddSlot()[SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Center).Visibility_Lambda([C]() {
            return C.IsValid() && C->Tool == ERoomTool::PlacePendantLight ? EVisibility::Visible : EVisibility::Collapsed;
        })[PendantStyleSelector(C)]];
    }
    auto Catalog = SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return Category; });
    for (int32 I = 0; I < 4; ++I)
        Catalog->AddSlot()[BuildCatalog(I)];

    auto CatalogArea = SNew(SVerticalBox) +
        SVerticalBox::Slot().AutoHeight()
            [SNew(SHorizontalBox) +
             SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 14, 0)
                 [SNew(STextBlock).Font(YohakuUI::Font(15, true)).ColorAndOpacity(Ink)
                      .Text_Lambda([this]() { return FText::FromString(CategoryNames[Category]); })] +
             SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SubTabs] +
             SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(12, 0)[Options] +
             SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                 [RoundButton(TEXT("chevron-down"), TEXT("カタログをたたむ"), [this]() { bCatalogOpen = false; }, nullptr, nullptr, 32)]] +
        SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SBox).HeightOverride(TileHeight * 2 + 14)[Catalog]];

    auto Dock = SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .97f)).Padding(10)
        [SNew(SHorizontalBox) +
         SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Rail] +
         SHorizontalBox::Slot().AutoWidth().Padding(10, 4)[SNew(SBox).WidthOverride(1)[SNew(SBorder)
             .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Line)]] +
         SHorizontalBox::Slot().FillWidth(1).Padding(0, 4, 4, 4)[CatalogArea]];
    auto CompactDock = SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .97f)).Padding(10)
        [SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()[CompactRail] +
         SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 2, 0)
             [RoundButton(TEXT("chevron-up"), TEXT("カタログを開く"), [this]() { bCatalogOpen = true; }, nullptr, nullptr, 32)]];

    // ---- Inspector card for the current selection.
    auto Inspector = SNew(SWidgetSwitcher).WidgetIndex_Lambda([this, C]() {
        if (bShowWarnings)
            return 5;
        if (!C.IsValid())
            return 0;
        if (C->SelectedItem())
            return 1;
        if (C->SelectedOpening.IsValid())
            return 2;
        if (C->SelectedColumnData())
            return 3;
        if (C->SelectedLightData())
            return 4;
        return 0;
    });
    Inspector->AddSlot()[BuildRoomInspector()];
    Inspector->AddSlot()[BuildFurnitureInspector()];
    Inspector->AddSlot()[BuildOpeningInspector()];
    Inspector->AddSlot()[BuildColumnInspector()];
    Inspector->AddSlot()[BuildLightInspector()];
    Inspector->AddSlot()[BuildWarnings()];
    auto Context = SNew(SVerticalBox) +
        SVerticalBox::Slot().AutoHeight()
            [SNew(SHorizontalBox) +
             SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                 [SNew(STextBlock).Font(YohakuUI::Font(10, true)).ColorAndOpacity(Accent).Text_Lambda([this]() {
                     return FText::FromString(bShowWarnings ? TEXT("チェック") : TEXT("選択中"));
                 })] +
             SHorizontalBox::Slot().AutoWidth()[RoundButton(TEXT("close"), TEXT("閉じる（Esc）"), [this, C]() {
                 bShowWarnings = false;
                 if (C.IsValid())
                     C->ClearSelection();
             }, nullptr, nullptr, 30)]] +
        SVerticalBox::Slot().FillHeight(1).Padding(0, 4, 0, 0)[SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 6, 0)[Inspector]];

    // Hidden-interface mode keeps only dialogs the user opened, the brief notice and a faint way back.
    auto Shown = [C]() { return !(C.IsValid() && C->bHideInterface); };
    auto Chrome = [Shown](TSharedRef<SWidget> Content) -> TSharedRef<SWidget> {
        return SNew(SBox).Visibility_Lambda([Shown]() { return Shown() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })[Content];
    };
    auto DockReserve = [this, Shown]() { return !Shown() ? 24.f : bCatalogOpen ? DockOpenReserve : DockClosedReserve; };
    // Top-centre cards (progress, ready, failure) stack downward instead of covering each other.
    auto Below = [this](bool bAfterReady) {
        return TAttribute<FMargin>::CreateLambda([this, bAfterReady]() {
            float Top = ToolbarReserve;
            for (const auto &Card : {ProgressCard, bAfterReady ? ReadyCard : TSharedPtr<SBox>()})
                if (Card.IsValid() && Card->GetVisibility().IsVisible())
                    Top += Card->GetDesiredSize().Y + 8;
            return FMargin(16, Top, 16, 0);
        });
    };
    RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SRoomEditor::PollArrangement));
    ChildSlot[SNew(SOverlay) +
              SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(EdgeMargin, 14, 0, 0)[Chrome(ToolbarPill(Left))] +
              SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 14, EdgeMargin, 0)[Chrome(ToolbarPill(Right))] +
              SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 14, EdgeMargin, 0)
                  [SNew(SBox).RenderOpacity(.55f).Visibility_Lambda([Shown]() { return Shown() ? EVisibility::Collapsed : EVisibility::Visible; })
                      [RoundButton(TEXT("eye"), TEXT("画面表示を戻す（Tab / Esc）"), [C]() { if (C.IsValid()) C->ToggleInterface(); }, nullptr, nullptr, 36)]] +
              SOverlay::Slot()
                  .HAlign(HAlign_Right)
                  .VAlign(VAlign_Fill)
                  .Padding(TAttribute<FMargin>::CreateLambda([DockReserve]() {
                      return FMargin(0, ToolbarReserve, EdgeMargin, DockReserve());
                  }))[SNew(SBox).WidthOverride(InspectorWidth).Visibility_Lambda([this]() {
                      return InspectorVisible() && !(Controller.IsValid() && Controller->bHideInterface) ? EVisibility::Visible : EVisibility::Collapsed;
                  })[SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .97f)).Padding(FMargin(16, 12, 10, 14))[Context]]] +
              SOverlay::Slot()
                  .HAlign(HAlign_Right)
                  .VAlign(VAlign_Fill)
                  .Padding(TAttribute<FMargin>::CreateLambda([DockReserve]() { return FMargin(0, ToolbarReserve, EdgeMargin, DockReserve()); }))
                  [SNew(SBox).WidthOverride(ArrangePanelWidth).Visibility_Lambda([C]() {
                      return C.IsValid() && C->ArrangePanelVisible() ? EVisibility::Visible : EVisibility::Collapsed;
                  })[ArrangePanel(C)]] +
              SOverlay::Slot()
                  .HAlign(HAlign_Center)
                  .VAlign(VAlign_Bottom)
                  .Padding(TAttribute<FMargin>::CreateLambda([DockReserve]() { return FMargin(16, 0, 16, DockReserve() - 4); }))
                      [SNew(SBox).MaxDesiredWidth(900)[SNew(SBorder)
                           // Brief, wide, single-line hint. It fades out instead of covering the room.
                           .Visibility_Lambda([C]() {
                               return C.IsValid() && C->NoticeVisible()
                                          ? EVisibility::HitTestInvisible
                                          : EVisibility::Collapsed;
                           })
                           .BorderImage(PillBrush())
                           .BorderBackgroundColor(FLinearColor(Toast.R, Toast.G, Toast.B, .9f))
                           .Padding(FMargin(14, 5))[SNew(STextBlock)
                                                        .ColorAndOpacity(OnAccent)
                                                        .Font(YohakuUI::Font(11, true))
                                                        .Justification(ETextJustify::Center)
                                                        // AutoWrapText in a centred slot wraps at its own (shrinking) width,
                                                        // which squeezed notices into a narrow column. Wrap at a fixed width.
                                                        .WrapTextAt(860)
                                                        .Text_Lambda([C]() {
                                                            if (!C.IsValid()) return FText();
                                                            return FText::FromString(C->Notice);
                                                        })]]] +
              SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(0, 0, 24, 24)
                  [SNew(SBorder)
                       .Visibility_Lambda([C]() {
                           return C.IsValid() && !C->WalkSeatHint().IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
                       })
                       .BorderImage(PillBrush()).BorderBackgroundColor(FLinearColor(Toast.R, Toast.G, Toast.B, .9f))
                       .Padding(FMargin(12, 5))[SNew(STextBlock).ColorAndOpacity(OnAccent).Font(YohakuUI::Font(11, true))
                           .Text_Lambda([C]() { return C.IsValid() ? FText::FromString(C->WalkSeatHint()) : FText(); })]] +
              SOverlay::Slot().VAlign(VAlign_Bottom).Padding(EdgeMargin, 0, EdgeMargin, 14)
                  [Chrome(SNew(SBox).Visibility_Lambda([this]() { return bCatalogOpen ? EVisibility::Visible : EVisibility::Collapsed; })[Dock])] +
              SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(EdgeMargin, 0, 0, 14)
                  [Chrome(SNew(SBox).Visibility_Lambda([this]() { return bCatalogOpen ? EVisibility::Collapsed : EVisibility::Visible; })[CompactDock])] +
              SOverlay::Slot()
                  .HAlign(HAlign_Center)
                  .VAlign(VAlign_Top)
                  .Padding(16, ToolbarReserve, 16, 0)[SAssignNew(ProgressCard, SBox)
                      .WidthOverride(400)
                      .Visibility_Lambda([C]() {
                          return C.IsValid() && C->Research && !C->bShowResearch && !C->bHideInterface &&
                                         C->Research->HasGenerationWork()
                                     ? EVisibility::Visible
                                     : EVisibility::Collapsed;
                      })[SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1)[SNew(SButton)
                          .ButtonStyle(&TileButtonStyle())
                          .ContentPadding(FMargin(14, 10))
                          .ToolTipText(FText::FromString(TEXT("生成はバックグラウンドで続いています。クリックで詳細を表示")))
                          .OnClicked_Lambda([C]() {
                              if (C.IsValid()) C->OpenProduct();
                              return FReply::Handled();
                          })[SNew(SVerticalBox) +
                              SVerticalBox::Slot().AutoHeight()[SNew(STextBlock)
                                  .Text(FText::FromString(TEXT("3D家具を生成中…")))
                                  .Font(YohakuUI::Font(12, true)).ColorAndOpacity(Ink)] +
                              SVerticalBox::Slot().AutoHeight().Padding(0, 6)[SNew(SBox).HeightOverride(5)[
                                  SNew(SProgressBar).Percent(TOptional<float>()).FillColorAndOpacity(Accent)]] +
                              SVerticalBox::Slot().AutoHeight()[SNew(STextBlock)
                                  .Font(YohakuUI::Font(10)).ColorAndOpacity(Muted)
                                  .WrapTextAt(290)
                                  .Text_Lambda([C]() {
                                      return FText::FromString(C.IsValid() && C->Research
                                                                  ? C->Research->QueueProgress() : FString());
                                  })]]] +
                          // Focus: stop the 3D view so the GPU is all the generator's, and watch the progress.
                          SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)[SNew(SButton)
                              .ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false).ContentPadding(FMargin(10, 8))
                              .ToolTipText(FText::FromString(TEXT("3D表示を止めて生成だけに集中します。進み具合を全画面で表示します（Escで戻る）")))
                              .OnClicked_Lambda([C]() { if (C.IsValid()) C->SetGenerationFocus(true); return FReply::Handled(); })
                              [SNew(STextBlock).Font(YohakuUI::Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground())
                                   .Text(FText::FromString(TEXT("生成に集中")))]]]] +
              SOverlay::Slot()[SNew(SBorder)
                                   .Visibility_Lambda([C]() {
                                       return C.IsValid() && C->bShowResearch ? EVisibility::Visible
                                                                              : EVisibility::Collapsed;
                                   })
                                   .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                                   .BorderBackgroundColor(FLinearColor(.05f, .08f, .14f, .45f))
                                   .OnMouseButtonDown_Lambda(
                                       [](const FGeometry &, const FPointerEvent &) { return FReply::Handled(); })] +
              SOverlay::Slot()
                  .HAlign(HAlign_Center)
                  .VAlign(VAlign_Center)[SNew(SBox).WidthOverride(820).HeightOverride(700).Visibility_Lambda([C]() {
                      return C.IsValid() && C->bShowResearch ? EVisibility::Visible : EVisibility::Collapsed;
                  })[SNew(SProductResearch)
                         .Research(C->Research)
                         .OnClose_Lambda([C]() {
                             if (C.IsValid())
                                 C->bShowResearch = false;
                             FSlateApplication::Get().SetAllUserFocusToGameViewport();
                         })
                         .OnPlaceStudy_Lambda([C]() {
                             if (C.IsValid())
                                 C->PlaceGenerated();
                         })
                         .OnOpenBrowser_Lambda([C](const FString &Url) {
                             if (C.IsValid())
                                 C->OpenProductBrowser(Url);
                         })]] +
              SOverlay::Slot()[SNew(SBorder)
                                   .Visibility_Lambda([C]() {
                                       return C.IsValid() && C->bShowBrowser ? EVisibility::Visible : EVisibility::Collapsed;
                                   })
                                   .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                                   .BorderBackgroundColor(FLinearColor(.05f, .08f, .14f, .45f))
                                   .Padding(FMargin(40, 30))
                                   .OnMouseButtonDown_Lambda(
                                       [](const FGeometry &, const FPointerEvent &) { return FReply::Handled(); })
                                       [SAssignNew(BrowserHost, SBox)]] +
              SOverlay::Slot()[SNew(SBorder).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowSettings ? EVisibility::Visible : EVisibility::Collapsed;
              }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.05f,.08f,.14f,.5f))
                  .OnMouseButtonDown_Lambda([](const FGeometry &,const FPointerEvent &) { return FReply::Handled(); })] +
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(500).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowSettings ? EVisibility::Visible : EVisibility::Collapsed;
              })[SettingsPanel(C)]] +
              // A finished generation offers placement right here instead of only in the generation dialog.
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(Below(false))
                  [SAssignNew(ReadyCard, SBox).WidthOverride(380).Visibility_Lambda([C]() {
                      return C.IsValid() && C->ReadyModelVisible() && !C->bHideInterface ? EVisibility::Visible : EVisibility::Collapsed;
                  })[SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .97f)).Padding(FMargin(14, 10))
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                           [SNew(STextBlock).Font(YohakuUI::Font(11, true)).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([C]() {
                               if (!C.IsValid() || !C->ReadyModel.IsSet()) return FText();
                               const auto &M = C->ReadyModel.GetValue();
                               const FString Name = !M.ProductName.IsEmpty() ? M.ProductName : !M.Name.IsEmpty() ? M.Name : FString(TEXT("家具"));
                               return FText::FromString(FString::Printf(TEXT("「%s」の3D家具ができました"), *Name));
                           })] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 4, 0)
                           [Button(TEXT("配置する"), [C]() { if (C.IsValid()) C->PlaceReadyModel(); })] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                           [RoundButton(TEXT("close"), TEXT("閉じる"), [C]() { if (C.IsValid()) C->ReadyModel.Reset(); }, nullptr, nullptr, 30)]]]] +
              // A failed generation stays until closed or retried; details and the log explain the cause.
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(Below(true))
                  [SNew(SBox).WidthOverride(440).Visibility_Lambda([C]() {
                      return C.IsValid() && C->FailureVisible() ? EVisibility::Visible : EVisibility::Collapsed;
                  })[FailureCard(C)]] +
              SOverlay::Slot()[SNew(SBorder).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowArrangeRules && C->ArrangeStage != EArrangeStage::Closed ? EVisibility::Visible : EVisibility::Collapsed;
              }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.05f, .08f, .14f, .45f))
                  .OnMouseButtonDown_Lambda([](const FGeometry &, const FPointerEvent &) { return FReply::Handled(); })] +
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(680).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowArrangeRules && C->ArrangeStage != EArrangeStage::Closed ? EVisibility::Visible : EVisibility::Collapsed;
              })[ArrangeRulesPanel(C, ArrangeRulesScroll, ArrangeRuleRows)]] +
              SOverlay::Slot()[SNew(SBorder).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowShortcuts ? EVisibility::Visible : EVisibility::Collapsed;
              }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.05f, .08f, .14f, .35f))
                  .OnMouseButtonDown_Lambda([C](const FGeometry &, const FPointerEvent &) {
                      if (C.IsValid()) C->bShowShortcuts = false;
                      return FReply::Handled();
                  })] +
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(720).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowShortcuts ? EVisibility::Visible : EVisibility::Collapsed;
              })[ShortcutPanel(C)]] +
              SOverlay::Slot()[SNew(SBorder).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bGenerationFocus && !C->bShowBrowser && !C->bShowResearch ? EVisibility::Visible : EVisibility::Collapsed;
              }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.04f, .06f, .10f, 1.f))
                  .OnMouseButtonDown_Lambda([](const FGeometry &, const FPointerEvent &) { return FReply::Handled(); })
                  .HAlign(HAlign_Center).VAlign(VAlign_Center)
                  [SNew(SBox).WidthOverride(560)[SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor(1, 1, 1, .98f))
                      .Padding(FMargin(28, 24))[SNew(SVerticalBox) +
                          SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(18, true)).ColorAndOpacity(Ink)
                              .Text(FText::FromString(TEXT("生成に集中しています")))] +
                          SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 14)[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(Muted)
                              .AutoWrapText(true).Text(FText::FromString(TEXT("家具の生成はGPUをほぼすべて使うため、終わるまで3D表示を止めています。終わると自動で部屋に戻ります。")))] +
                          SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(6)[
                              SNew(SProgressBar).Percent(TOptional<float>()).FillColorAndOpacity(Accent)]] +
                          SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 0)[SNew(STextBlock).Font(YohakuUI::Font(12)).ColorAndOpacity(Ink)
                              .AutoWrapText(true).Text_Lambda([C]() {
                                  return FText::FromString(C.IsValid() && C->Research ? C->Research->QueueProgress() : FString());
                              })] +
                          SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(Muted)
                              .Text_Lambda([C]() {
                                  const int32 Seconds = C.IsValid() ? FMath::FloorToInt32(FPlatformTime::Seconds() - C->GenerationFocusStarted) : 0;
                                  return FText::FromString(FString::Printf(TEXT("集中してから %d:%02d"), Seconds / 60, Seconds % 60));
                              })] +
                          SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0, 18, 0, 0)
                              [SNew(SHorizontalBox) +
                               SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
                                   [Button(TEXT("ブラウザで探す"), [C]() {
                                       if (C.IsValid()) C->OpenProductBrowser(FString());
                                   })] +
                               SHorizontalBox::Slot().AutoWidth()
                                   [Button(TEXT("商品を追加"), [C]() { if (C.IsValid()) C->OpenProduct(); }, TEXT("続けて生成する商品を予約します"))] +
                               SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                                   [Button(TEXT("生成を中止"), [C]() { if (C.IsValid()) C->StopGeneration(); },
                                           TEXT("生成と予約をすべて中止して、部屋に戻ります"))]]]]]] +
              SOverlay::Slot()[SNew(SBorder).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowOwnFurniture ? EVisibility::Visible : EVisibility::Collapsed;
              }).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.05f, .08f, .14f, .45f))
                  .OnMouseButtonDown_Lambda([](const FGeometry &, const FPointerEvent &) { return FReply::Handled(); })] +
              SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(520).Visibility_Lambda([C]() {
                  return C.IsValid() && C->bShowOwnFurniture ? EVisibility::Visible : EVisibility::Collapsed;
              })[OwnFurniturePanel(C)]]];
}
TSharedRef<SWidget> SRoomEditor::BuildCatalog(int32 Index)
{
    const auto C = Controller;
    auto MakeWrap = []() { return SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 6)); };
    auto Scroll = [](TSharedRef<SWidget> Content) -> TSharedRef<SWidget> {
        return SNew(SScrollBox) + SScrollBox::Slot()[Content];
    };
    auto ToolIs = [C](ERoomTool T) -> TFunction<bool()> { return [C, T]() { return C.IsValid() && C->Tool == T; }; };
    if (Index == 0)
    {
        auto Walls = MakeWrap(), Openings = MakeWrap(), Columns = MakeWrap();
        Walls->AddSlot()[Tile(TEXT("壁"), TEXT("wall"), [C]() { if (C.IsValid()) C->SetTool(ERoomTool::DrawWall); },
                              TEXT("B / ドラッグで壁・Shiftで四角い部屋"), ToolIs(ERoomTool::DrawWall))];
        Walls->AddSlot()[Tile(TEXT("部屋"), TEXT("room"), [C]() { if (C.IsValid()) C->SetTool(ERoomTool::AddRoom); },
                              TEXT("対角にドラッグして部屋を作る"), ToolIs(ERoomTool::AddRoom))];
        Walls->AddSlot()[Tile(TEXT("自由な形"), TEXT("polygon"), [C]() {
            if (C.IsValid())
            {
                C->bOrthogonalDrawing = false;
                C->StartPolygon(false);
            }
        }, TEXT("頂点をクリックして輪郭を描き「輪郭を確定」"), ToolIs(ERoomTool::Polygon))];
        Walls->AddSlot()[Tile(TEXT("壁・角"), TEXT("wallmove"), [C]() {
            if (C.IsValid())
            {
                C->SetTool(ERoomTool::MoveWall);
                C->Notice = TEXT("壁の中央は平行に移動 / 角のハンドルは自由に移動");
            }
        }, TEXT("壁の中央または角のハンドルをドラッグ"), ToolIs(ERoomTool::MoveWall))];
        Walls->AddSlot()[Tile(TEXT("部屋を移動"), TEXT("move"), [C]() { if (C.IsValid()) C->SetTool(ERoomTool::MoveRoom); },
                              TEXT("床をドラッグして部屋と中の家具をまとめて移動"), ToolIs(ERoomTool::MoveRoom))];
        const struct { Yohaku::EDoorType Type; const TCHAR *Label, *Icon, *Hint; } Doors[] = {
            {Yohaku::EDoorType::Hinged, TEXT("ドア"), TEXT("door"), TEXT("開き戸。幅と開き方は右上で選べます（標準は幅80cm・高さ200cm）")},
            {Yohaku::EDoorType::Sliding, TEXT("引き戸"), TEXT("door-sliding"), TEXT("白い木の引き戸。引く向きと幅は右上で選べます（標準は幅80cm）")},
            {Yohaku::EDoorType::Closet, TEXT("クローゼット"), TEXT("closet"), TEXT("観音開きの扉（開閉しません）。幅は右上で選べます（標準は120cm）")},
            {Yohaku::EDoorType::Entrance, TEXT("玄関ドア"), TEXT("door-entrance"), TEXT("濃い木の玄関ドア。幅と高さは右上で選べます（標準は幅90cm・高さ220cm）")}};
        for (const auto &D : Doors)
        {
            const auto Type = D.Type;
            const FString Label = D.Label;
            Openings->AddSlot()[Tile(Label, D.Icon, [C, Type, Label]() {
                if (C.IsValid())
                {
                    C->SetDoorType(Type);
                    C->Notice = Label + TEXT("を付ける壁をクリック / Altを押している間は10cm刻みを外します");
                }
            }, D.Hint, [C, Type]() { return C.IsValid() && C->Tool == ERoomTool::PlaceDoor && C->DraftDoorType == Type; })];
        }
        const TPair<Yohaku::EWindowType, const TCHAR *> Windows[] = {
            {Yohaku::EWindowType::SlidingWaist, TEXT("win-waist")},
            {Yohaku::EWindowType::SlidingFullHeight, TEXT("win-full")},
            {Yohaku::EWindowType::Casement, TEXT("win-casement")},
            {Yohaku::EWindowType::Fixed, TEXT("win-fixed")},
            {Yohaku::EWindowType::Generic, TEXT("win-generic")}};
        for (const auto &W : Windows)
        {
            const auto Type = W.Key;
            Openings->AddSlot()[Tile(Yohaku::WindowTypeName(Type), W.Value, [C, Type]() {
                if (C.IsValid())
                {
                    C->ClearSelection();
                    C->SetWindowType(Type);
                }
            }, TEXT("付ける壁をクリック"), [C, Type]() {
                return C.IsValid() && C->Tool == ERoomTool::PlaceWindow && C->OpeningWindowType == Type;
            })];
        }
        Columns->AddSlot()[Tile(TEXT("柱"), TEXT("column"), [C]() {
            if (C.IsValid())
            {
                C->SetTool(ERoomTool::PlaceColumn);
                C->Notice = TEXT("柱を置く床をクリック");
            }
        }, TEXT("床をクリックして配置"), ToolIs(ERoomTool::PlaceColumn))];
        return SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return BuildTab; }) +
               SWidgetSwitcher::Slot()[Scroll(Walls)] + SWidgetSwitcher::Slot()[Scroll(Openings)] +
               SWidgetSwitcher::Slot()[Scroll(Columns)];
    }
    if (Index == 1)
    {
        FurnitureWrap = MakeWrap();
        TextModelWrap = MakeWrap();
        RefreshModelCatalog();
        return SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return FurnitureTab; }) +
               SWidgetSwitcher::Slot()[Scroll(FurnitureWrap.ToSharedRef())] +
               SWidgetSwitcher::Slot()[Scroll(TextModelWrap.ToSharedRef())];
    }
    if (Index == 2)
    {
        const TCHAR *Floors[] = {TEXT("オーク"), TEXT("ウォルナット"), TEXT("白木"), TEXT("石")};
        const TCHAR *Walls[] = {TEXT("アイボリー"), TEXT("セージ"), TEXT("クレイ"), TEXT("白"), TEXT("スレート")};
        const FLinearColor FloorColors[] = {
            {.72f, .56f, .33f}, {.28f, .17f, .10f}, {.83f, .77f, .60f}, {.52f, .53f, .52f}};
        const FLinearColor WallColors[] = {
            {.86f, .83f, .74f}, {.48f, .58f, .45f}, {.63f, .42f, .32f}, {.95f, .95f, .91f}, {.29f, .34f, .35f}};
        auto Switch = SNew(SWidgetSwitcher).WidgetIndex_Lambda([this]() { return bFloorPalette ? 0 : 1; });
        for (int32 Kind = 0; Kind < 2; ++Kind)
        {
            auto Colors = MakeWrap();
            for (int32 I = 0; I < (Kind == 0 ? 4 : 5); ++I)
                Colors->AddSlot()[Tile(
                    Kind == 0 ? Floors[I] : Walls[I], TEXT(""),
                    [C, I, Kind]() {
                        if (C.IsValid())
                            C->StartPainting(I, Kind == 0);
                    },
                    Kind == 0 ? TEXT("ドラッグで範囲 / Shiftで部屋全体") : TEXT("クリックで1面 / Shiftで部屋の壁全体"),
                    [C, I, Kind]() {
                        return C.IsValid() && C->Tool == ERoomTool::PaintSurface && C->PaintFinish == I &&
                               C->bPaintFloor == (Kind == 0);
                    },
                    Kind == 0 ? FloorColors[I] : WallColors[I])];
            Switch->AddSlot()[Scroll(Colors)];
        }
        return Switch;
    }
    auto Lights = MakeWrap();
    Lights->AddSlot()[Tile(TEXT("シーリングライト"), TEXT("ceiling-light"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PlaceCeilingLight);
            C->Notice = TEXT("シーリングライトを付ける位置の床をクリック（天井に付きます）");
        }
    }, TEXT("天井付けの丸い照明（4000lm・昼白色）。選んで点灯・消灯できます"), ToolIs(ERoomTool::PlaceCeilingLight))];
    Lights->AddSlot()[Tile(TEXT("ペンダントライト"), TEXT("pendant"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PlacePendantLight);
            C->Notice = TEXT("ペンダントライトを吊るす位置の床をクリック（天井から70cm下がります）");
        }
    }, TEXT("天井から吊り下げる照明（1500lm・電球色）。形（円錐・ドーム・大きい丸型・ドラム）は右上で選べます。選んで点灯・消灯できます"), ToolIs(ERoomTool::PlacePendantLight))];
    Lights->AddSlot()[Tile(TEXT("面の照明"), TEXT("arealight"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PlaceAreaLight);
            C->Notice = TEXT("照明を付ける位置の床をクリック");
        }
    }, TEXT("天井付けの面光源"), ToolIs(ERoomTool::PlaceAreaLight))];
    Lights->AddSlot()[Tile(TEXT("点の照明"), TEXT("bulb"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PlacePointLight);
            C->Notice = TEXT("照明を付ける位置の床をクリック");
        }
    }, TEXT("ペンダント・スタンドなどの点光源"), ToolIs(ERoomTool::PlacePointLight))];
    Lights->AddSlot()[Tile(TEXT("スイッチ"), TEXT("switch"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PlaceSwitch);
            C->Notice = TEXT("スイッチを付ける壁の近くをクリック（床から120cm）");
        }
    }, TEXT("壁のスイッチ。歩いて見るときにEキーかクリックで、その部屋の照明をまとめて点灯・消灯します"), ToolIs(ERoomTool::PlaceSwitch))];
    Lights->AddSlot()[Tile(TEXT("部屋の明るさ"), TEXT("sun"), [C]() {
        if (C.IsValid())
        {
            C->ClearSelection();
            C->bRoomSelected = true;
        }
    }, TEXT("部屋全体の明るさと色温度"), [C]() { return C.IsValid() && C->bRoomSelected; })];
    return Scroll(Lights);
}
void SRoomEditor::RefreshModelCatalog()
{
    if (!FurnitureWrap.IsValid() || !Controller.IsValid()) return;
    const auto C = Controller;
    FurnitureWrap->ClearChildren();
    FurnitureWrap->AddSlot()[Tile(TEXT("商品URLから"), TEXT("link"), [C]() { if (C.IsValid()) C->OpenProduct(); },
                                  TEXT("商品ページのURLから寸法・写真を取得して3D家具を作る"))];
    FurnitureWrap->AddSlot()[Tile(TEXT("手持ちの家具"), TEXT("sofa"), [C]() {
        if (C.IsValid()) { C->OwnStatus.Reset(); C->bShowOwnFurniture = true; }
    }, TEXT("今ある家具を写真と実測サイズから3Dにする"))];
    FurnitureWrap->AddSlot()[SNew(SBox).WidthOverride(TileWidth).HeightOverride(TileHeight)[SNew(SComboButton)
        .ButtonStyle(&TileButtonStyle())
        .HasDownArrow(false)
        .ContentPadding(FMargin(4, 6, 4, 4))
        .ToolTipText(FText::FromString(TEXT("言葉から作成\n種類・寸法・素材を書いてローカルAIで生成")))
        .ButtonContent()[SNew(SVerticalBox) +
            SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SRoomToolIcon).Symbol(TEXT("spark")).Size(34)] +
            SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0).HAlign(HAlign_Center)
                [SNew(STextBlock).Font(YohakuUI::Font(10, true)).ColorAndOpacity(Ink).Text(FText::FromString(TEXT("言葉から作成")))]]
        .OnGetMenuContent_Lambda([C]() { return TextFurnitureMenu(C); })]];
    for (const auto &Group : Yohaku::GroupModelLibrary(C->ModelLibrary))
    {
        TArray<Yohaku::FAsset> Versions;
        for (const auto &Color : Group.Colors)
            Versions.Append(Color.Versions);
        const FString Detail = Versions.Num() == 1 ? Versions[0].VariantName :
            FString::Printf(TEXT("%d 色・仕様 / %d 版"), Group.Colors.Num(), Versions.Num());
        FurnitureWrap->AddSlot()[FurnitureModelTile(C, Group.Name, Detail, SNew(SModelPhoto).Asset(Versions[0]), Versions, false)];
    }
    if (!TextModelWrap.IsValid()) return;
    // Models generated from words: a drawing of each model's parts, its name and size. Click to place.
    TextModelWrap->ClearChildren();
    TextModelWrap->AddSlot()[SNew(SBox).WidthOverride(TileWidth).HeightOverride(TileHeight)[SNew(SComboButton)
        .ButtonStyle(&TileButtonStyle())
        .HasDownArrow(false)
        .ContentPadding(FMargin(4, 6, 4, 4))
        .ToolTipText(FText::FromString(TEXT("言葉から作成\n種類・寸法・素材を書いてローカルAIで生成")))
        .ButtonContent()[SNew(SVerticalBox) +
            SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SRoomToolIcon).Symbol(TEXT("spark")).Size(34)] +
            SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0).HAlign(HAlign_Center)
                [SNew(STextBlock).Font(YohakuUI::Font(10, true)).ColorAndOpacity(Ink).Text(FText::FromString(TEXT("言葉から作成")))]]
        .OnGetMenuContent_Lambda([C]() { return TextFurnitureMenu(C); })]];
    for (const auto &A : ListedTextModels())
    {
        FString Name = A.Name;
        Name.RemoveFromEnd(TEXT("（文章生成・概形）"));
        const FString Size = FString::Printf(TEXT("%.0f×%.0f×%.0fcm"), A.Size.X / 10, A.Size.Y / 10, A.Size.Z / 10);
        TextModelWrap->AddSlot()[FurnitureModelTile(C, Name, Size, SNew(STextModelThumbnail).Asset(A), {A}, true)];
    }
}
void SRoomEditor::ShowProductBrowser(const FString &Url)
{
    if (!BrowserHost.IsValid() || !Controller.IsValid())
        return;
    const auto C = Controller;
    // SWebBrowser only creates a page when the WebBrowser module (Chromium) is already loaded; load it here.
    if (!IWebBrowserModule::Get().IsWebModuleAvailable())
    {
        C->Notice = TEXT("アプリ内のブラウザを起動できませんでした。商品URLを貼り付けて読み込んでください（unicoは非対応）");
        C->CloseProductBrowser(true);
        return;
    }
    TSharedRef<SProductBrowser> NewBrowser = SNew(SProductBrowser)
        .Research(C->Research)
        .InitialUrl(Url)
        .OnClose_Lambda([C]() { if (C.IsValid()) C->CloseProductBrowser(false); })
        .OnImported_Lambda([C]() { if (C.IsValid()) C->CloseProductBrowser(true); });
    Browser = NewBrowser;
    BrowserHost->SetContent(NewBrowser);
    FSlateApplication::Get().SetKeyboardFocus(NewBrowser);
}
void SRoomEditor::HideProductBrowser()
{
    // Destroying the widget closes the page and its Chromium process.
    Browser.Reset();
    if (BrowserHost.IsValid())
        BrowserHost->SetContent(SNullWidget::NullWidget);
}
TSharedRef<SWidget> SRoomEditor::BuildRoomInspector()
{
    const auto C = Controller;
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[SNew(STextBlock).ColorAndOpacity(Ink).Font(YohakuUI::Font(17)).Text_Lambda([C]() {
        return FText::FromString(C.IsValid() ? (C->SelectedWall.IsValid() ? TEXT("壁") : C->CurrentRoom().Name)
                                             : TEXT("部屋"));
    })];
    for (int32 I = 0; I < 3; ++I)
        Box->AddSlot().AutoHeight().Padding(
            0, 5)[SNew(SBox).Visibility_Lambda([C, I]() {
            if (I == 2)
                return EVisibility::Visible;
            if (!C.IsValid())
                return EVisibility::Collapsed;
            const auto &R = C->CurrentRoom();
            if (R.Polygon.Num() != 4)
                return EVisibility::Collapsed;
            for (int32 K = 0; K < 4; ++K)
            {
                auto A = R.Polygon[K], B = R.Polygon[(K + 1) % 4];
                if (A.X != B.X && A.Y != B.Y)
                    return EVisibility::Collapsed;
            }
            return EVisibility::Visible;
        })
                      [Field(
                          I == 0   ? TEXT("幅 cm")
                          : I == 1 ? TEXT("奥行 cm")
                                   : TEXT("天井高 cm"),
                          [C, I]() {
                              if (!C.IsValid())
                                  return 0.;
                              const auto &R = C->CurrentRoom();
                              return (I == 0 ? R.Width() : I == 1 ? R.Depth() : R.Height) / 10;
                          },
                          [C, I](double V) {
                              if (!C.IsValid())
                                  return;
                              const auto R = C->CurrentRoom();
                              if (I == 2)
                              {
                                  Yohaku::FEdit E;
                                  E.Type = Yohaku::EEditType::SetPolygon;
                                  E.RoomId = R.Id;
                                  E.Room = R;
                                  E.Room.Height = V * 10;
                                  C->Execute(E);
                              }
                              else
                                  C->SetRoom(I == 0 ? V * 10 : R.Width(), I == 1 ? V * 10 : R.Depth(), R.Height);
                          },
                          I == 2 ? 100 : 50, I == 2 ? 600 : 3000)]];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Button(TEXT("壁をドラッグして動かす"), [C]() {
        if (C.IsValid())
            C->SetTool(ERoomTool::MoveWall);
    })];
    Box->AddSlot().AutoHeight()[Button(TEXT("輪郭を描き直す"), [C]() {
        if (C.IsValid())
        {
            C->bOrthogonalDrawing = false;
            C->StartPolygon(true);
        }
    })];
    Box->AddSlot().AutoHeight()[Section(TEXT("部屋全体の照明"))];
    // Off by default: the room has only a faint ambient, and ceiling lights (照明 tab) light it for real.
    Box->AddSlot().AutoHeight()[Check(TEXT("部屋全体を明るくする（作業用）"),
        [C]() { return C.IsValid() && C->CurrentRoom().bRoomLight; },
        [C](bool V) { if (C.IsValid()) C->SetRoomLighting(C->CurrentRoom().LightIntensity, C->CurrentRoom().LightTemperature, V); })];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Text(TEXT("ふだんは消えています。編集中は作業用の薄い明かりで見え、歩くと照明のない部屋は真っ暗です。照明タブのシーリングライトやペンダントライトを置くと、そこから光ります"), 10)];
    auto RoomLightControls = SNew(SVerticalBox).Visibility_Lambda([C]() {
        return C.IsValid() && C->CurrentRoom().bRoomLight ? EVisibility::Visible : EVisibility::Collapsed;
    });
    RoomLightControls->AddSlot().AutoHeight()[Field(
        TEXT("明るさ %"), [C]() { return C.IsValid() ? C->CurrentRoom().LightIntensity / 160 : 100.; },
        [C](double V) {
            if (C.IsValid())
                C->SetRoomLighting(V * 160, C->CurrentRoom().LightTemperature, true);
        },
        0, 300, 5)];
    auto Tones = SNew(SHorizontalBox);
    const TCHAR *Labels[] = {TEXT("暖色"), TEXT("自然"), TEXT("白色")};
    for (int32 I = 0; I < 3; ++I)
        Tones->AddSlot().FillWidth(1).Padding(2, 6)[Button(Labels[I], [C, I]() {
            const double Temperatures[] = {3000, 5000, 6500};
            if (C.IsValid())
                C->SetRoomLighting(C->CurrentRoom().LightIntensity, Temperatures[I], true);
        })];
    RoomLightControls->AddSlot().AutoHeight()[Tones];
    Box->AddSlot().AutoHeight()[RoomLightControls];
    Box->AddSlot().AutoHeight().Padding(0, 16)[Button(TEXT("この部屋を削除"), [C]() {
        if (C.IsValid())
            C->RemoveRoom();
    }, FString(), &DangerButtonStyle())];
    return Box;
}
TSharedRef<SWidget> SRoomEditor::BuildFurnitureInspector()
{
    const auto C = Controller;
    const auto CanMove = [C]() { return C.IsValid() && !C->IsSelectedPositionLocked(); };
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()
        [SNew(STextBlock).ColorAndOpacity(Ink).AutoWrapText(true).Font(YohakuUI::Font(15)).Text_Lambda([C]() {
            const auto *I = C.IsValid() ? C->SelectedItem() : nullptr;
            const auto *A = I ? C->Document.Get().Asset(I->AssetId) : nullptr;
            return FText::FromString(A ? A->Name : TEXT("家具"));
        })];
    Box->AddSlot().AutoHeight().Padding(
        0, 7)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
        const auto *I = C.IsValid() ? C->SelectedItem() : nullptr;
        const auto *A = I ? C->Document.Get().Asset(I->AssetId) : nullptr;
        return FText::FromString(A ? FString::Printf(TEXT("幅 %.1f × 奥行 %.1f × 高さ %.1f cm"), A->Size.X / 10,
                                                     A->Size.Y / 10, A->Size.Z / 10)
                                   : FString());
    })];
    Box->AddSlot().AutoHeight().Padding(0, 6)[SNew(SBox).Visibility_Lambda([C]() {
        const auto *I=C.IsValid()?C->SelectedItem():nullptr; const auto *A=I?C->Document.Get().Asset(I->AssetId):nullptr;
        return A && !A->SourceUrl.IsEmpty() && !Yohaku::IsOwnedProductId(A->ProductId)?EVisibility::Visible:EVisibility::Collapsed;
    })[Button(TEXT("商品ページを開く"),[C]() {
        const auto *I=C.IsValid()?C->SelectedItem():nullptr; const auto *A=I?C->Document.Get().Asset(I->AssetId):nullptr;
        if (A) { FString Error; if (!Yohaku::OpenProductPage(A->SourceUrl,Error)) C->Notice=Error; }
    })]];
    Box->AddSlot().AutoHeight().Padding(0, 4)[SNew(SBox).Visibility_Lambda([C]() {
        return C.IsValid() && C->SelectedRegenerationAsset() ? EVisibility::Visible : EVisibility::Collapsed;
    })[Menu([]() { return FString(TEXT("3Dモデルを再生成")); }, [C]() {
        auto Actions = SNew(SVerticalBox);
        const auto *Asset = C.IsValid() ? C->SelectedRegenerationAsset() : nullptr;
        if (!Asset) return MenuBox(Actions);
        const FGuid ItemId = C->Selected;
        const auto Queue = [C, ItemId](bool bSurfaceOnly) {
            FSlateApplication::Get().DismissAllMenus();
            if (C.IsValid() && C->Selected == ItemId) C->RegenerateSelectedModel(bSurfaceOnly);
        };
        const bool bText = Asset->Id.StartsWith(TEXT("text-v2-"));
        Actions->AddSlot().AutoHeight().Padding(0, 3)[Button(
            bText ? TEXT("元の説明から作り直す") : TEXT("元の写真から形を作り直す"), [Queue]() { Queue(false); })];
        if (Asset->bSurfaceRebuildSupported)
            Actions->AddSlot().AutoHeight().Padding(0, 3)[Button(
                TEXT("表面だけ作り直す"), [Queue]() { Queue(true); })];
        Actions->AddSlot().AutoHeight().Padding(4, 8)[Text(TEXT("生成後、新しいモデルは家具の交換メニューから選べます。"), 10)];
        return MenuBox(Actions);
    })]];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Check(TEXT("配置をロック"),
        [C]() { return C.IsValid() && C->IsSelectedPositionLocked(); },
        [C](bool) { if (C.IsValid()) C->ToggleSelectedPositionLock(); })];
    auto Actions = SNew(SHorizontalBox);
    Actions->AddSlot().FillWidth(1)[Button(TEXT("複製"), [C]() {
        if (C.IsValid())
            C->Duplicate();
    })];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Actions];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Menu(
        []() { return FString(TEXT("色・家具を替える")); },
        [C]() {
            auto List = SNew(SVerticalBox);
            if (C.IsValid())
            {
                C->ReloadModelLibrary(false);
                auto Assets = C->Document.Get().Assets;
                for (const auto &A : C->ModelLibrary)
                    if (!Assets.ContainsByPredicate([&](const auto &B) { return B.Id == A.Id; }))
                        Assets.Add(A);
                for (const auto &Id : {FString(TEXT("study-psf-v4-brown")), FString(TEXT("study-psf-v4-blue-gray"))})
                {
                    Yohaku::FAsset A;
                    FString Error;
                    if (!Assets.ContainsByPredicate([&](const auto &V) { return V.Id == Id; }) &&
                        Yohaku::BuiltinAsset(Id, TEXT("builtin-v4"), A, Error))
                        Assets.Add(A);
                }
                const auto *Item = C->SelectedItem();
                const auto *SelectedAsset = Item ? C->Document.Get().Asset(Item->AssetId) : nullptr;
                const bool bTextSelected = SelectedAsset && SelectedAsset->Id.StartsWith(TEXT("text-v2-"));
                auto Product = [](FString Url) {
                    int32 Query;
                    if (Url.FindChar('?', Query))
                        Url.LeftInline(Query);
                    return Url;
                };
                for (int32 Group = 0; Group < 2; ++Group)
                {
                    bool Heading = false;
                    for (const auto &A : Assets)
                    {
                        if (A.bGeneratedStudy || (bTextSelected && A.Id.StartsWith(TEXT("text-v2-")))) continue;
                        const bool Same = SelectedAsset && Product(A.SourceUrl) == Product(SelectedAsset->SourceUrl) &&
                                          A.bGeneratedStudy == SelectedAsset->bGeneratedStudy;
                        if (Same != (Group == 0))
                            continue;
                        if (!Heading)
                        {
                            List->AddSlot().AutoHeight().Padding(
                                4, 8)[Text(Group == 0 ? TEXT("同じ商品の色・仕様") : TEXT("ほかの家具"), 11)];
                            Heading = true;
                        }
                        const FString Id = A.Id;
                        const FString Label = A.Name + (Id.EndsWith(TEXT("brown"))       ? TEXT(" / ブラウン")
                                                        : Id.EndsWith(TEXT("blue-gray")) ? TEXT(" / ブルーグレー")
                                                                                         : FString());
                        List->AddSlot().AutoHeight().Padding(0, 3)[SNew(SButton)
                                                                       .ButtonStyle(&EditorButtonStyle())
                                                                       .ContentPadding(8)
                                                                       .IsEnabled(!Item || Id != Item->AssetId)
                                                                       .OnClicked_Lambda([C, Id]() {
                                                                           if (C.IsValid())
                                                                               C->ReplaceAsset(Id);
                                                                           FSlateApplication::Get().DismissAllMenus();
                                                                           return FReply::Handled();
                                                                       })[SNew(STextBlock)
                                                                              .ColorAndOpacity(Ink)
                                                                              .WrapTextAt(250)
                                                                              .Font(YohakuUI::Font(11))
                                                                              .Text(FText::FromString(Label))]];
                    }
                }
                if (bTextSelected)
                {
                    List->AddSlot().AutoHeight().Padding(4, 8)[Text(TEXT("言葉から作成した家具"), 11)];
                    for (const auto &Model : Yohaku::FTextModels::List())
                    {
                        if (Model.Id == Item->AssetId) continue;
                        List->AddSlot().AutoHeight().Padding(0, 3)[Button(Model.Name, [C, Id = Model.Id]() {
                            if (C.IsValid()) C->ReplaceAsset(Id);
                            FSlateApplication::Get().DismissAllMenus();
                        })];
                    }
                }
            }
                List->AddSlot().AutoHeight()[Menu([]() { return FString(TEXT("作成した家具の色・仕様")); },
                    [C]() { return ProductLibraryMenu(C, true); })];
            return MenuBox(List);
        })];
    auto Fine = SNew(SVerticalBox);
    Fine->AddSlot().AutoHeight().Padding(0, 5)[Field(TEXT("床からの高さ cm"), [C]() {
        const auto *P = C.IsValid() ? C->SelectedItem() : nullptr; return P ? P->BaseHeight / 10 : 0.;
    }, [C](double V) { if (C.IsValid()) C->SetFurnitureHeight(V); }, 0, 3000, 1, CanMove)];
    Fine->AddSlot().AutoHeight()[SNew(SBox).IsEnabled_Lambda(CanMove)[
        Button(TEXT("床に置く（高さ0cm）"), [C]() { if (C.IsValid()) C->SetFurnitureHeight(0); })]];
    for (int32 I = 0; I < 3; ++I)
        Fine->AddSlot().AutoHeight().Padding(0, 4)[Field(
            I == 0   ? TEXT("横位置 cm")
            : I == 1 ? TEXT("縦位置 cm")
                     : TEXT("向き °"),
            [C, I]() {
                const auto *P = C.IsValid() ? C->SelectedItem() : nullptr;
                return P ? (I == 0 ? P->X / 10 : I == 1 ? P->Z / 10 : FMath::RadiansToDegrees(P->Yaw)) : 0.;
            },
            [C, I](double V) {
                if (C.IsValid())
                    if (const auto *P = C->SelectedItem())
                        C->EditPose(I == 0 ? V * 10 : P->X, I == 1 ? V * 10 : P->Z,
                                    I == 2 ? V : FMath::RadiansToDegrees(P->Yaw));
            },
            I == 2 ? -360 : -10000, I == 2 ? 360 : 10000, I == 2 ? 15 : 10, CanMove)];
    Fine->AddSlot().AutoHeight().Padding(0, 6)[Check(
        TEXT("選んだ壁との距離を保って交換"), [C]() { return C.IsValid() && C->bKeepWallDistance; },
        [C](bool V) {
            if (C.IsValid())
                C->bKeepWallDistance = V;
        })];
    Fine->AddSlot().AutoHeight()[Text(TEXT("基準にする壁を選んでから交換します。"), 10)];
    Fine->AddSlot().AutoHeight().Padding(0, 10)[Button(TEXT("家具との表面距離を測る"), [C]() {
        if (C.IsValid())
            C->MeasureSurfaceDistance();
    })];
    Fine->AddSlot()
        .AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(Muted).WrapTextAt(230).Text_Lambda([C]() {
            return FText::FromString(C.IsValid() && C->SurfaceMeasureItem == C->Selected ? C->SurfaceMeasureStatus
                                                                                         : FString());
        })];
    Box->AddSlot().AutoHeight().Padding(0, 10)[SNew(SExpandableArea)
                                                   .BorderImage(PanelBrush())
                                                   .BorderBackgroundColor(SurfaceRaised)
                                                   .InitiallyCollapsed(true)
                                                   .HeaderContent()[Text(TEXT("詳しい位置・交換設定"), 11)]
                                                   .BodyContent()[Fine]];
    auto Seating = SNew(SVerticalBox);
    const auto SeatEnabled = [C]() { return C.IsValid() && C->SelectedSeatProfile().OffsetCm.Z > 0; };
    Seating->AddSlot().AutoHeight().Padding(0, 4)[Check(TEXT("このモデルに座れるようにする"), SeatEnabled,
        [C](bool Enabled) { if (C.IsValid()) C->SetSelectedSeatEnabled(Enabled); })];
    const TCHAR *SeatLabels[] = {TEXT("座面の高さ cm"), TEXT("左右（中心から）cm"), TEXT("前後（中心から）cm"), TEXT("向きの補正 °")};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(SeatLabels); ++Index)
    {
        const int32 Axis = (Index + 2) % 3;
        const bool IsAngle = Index == 3;
        const double Min = Index == 0 ? 1. : IsAngle ? -180. : -500.;
        const double Max = Index == 0 ? 1000. : IsAngle ? 180. : 500.;
        Seating->AddSlot().AutoHeight().Padding(0, 4)[Field(SeatLabels[Index], [C, Axis, IsAngle]() {
            const auto Seat = C.IsValid() ? C->SelectedSeatProfile() : FSeatProfile{};
            return IsAngle ? Seat.FacingCorrection : Seat.OffsetCm[Axis];
        }, [C, Axis, IsAngle](double Value) {
            if (!C.IsValid()) return;
            auto Seat = C->SelectedSeatProfile();
            if (IsAngle) Seat.FacingCorrection = Value;
            else Seat.OffsetCm[Axis] = Value;
            C->SetSelectedSeatProfile(Seat);
        }, Min, Max, IsAngle ? 15 : 1, SeatEnabled)];
    }
    Seating->AddSlot().AutoHeight().Padding(0, 4)[Button(TEXT("自動判定に戻す"), [C]() {
        if (C.IsValid()) C->ResetSelectedSeatProfile();
    })];
    Seating->AddSlot().AutoHeight()[Text(TEXT("同じモデルを使う家具に共通の設定です。"), 10)];
    Box->AddSlot().AutoHeight().Padding(0, 4)[SNew(SExpandableArea)
        .BorderImage(PanelBrush()).BorderBackgroundColor(SurfaceRaised).InitiallyCollapsed(true)
        .HeaderContent()[Text(TEXT("座る位置の設定"), 11)].BodyContent()[Seating]];
    Box->AddSlot().AutoHeight().Padding(
        0, 12)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
        const auto *I = C.IsValid() ? C->SelectedItem() : nullptr;
        const auto *A = I ? C->Document.Get().Asset(I->AssetId) : nullptr;
        if (!A)
            return FText();
        if (A->Id.StartsWith(TEXT("text-"))) return FText::FromString(A->QualitySummary);
        return FText::FromString(A->PhotoUseSummary.IsEmpty() ? TEXT("写真の利用内訳は記録されていません") : A->PhotoUseSummary);
    })];
    Box->AddSlot().AutoHeight().Padding(0, 14)[Button(
        TEXT("削除"),
        [C]() {
            if (C.IsValid())
                C->DeleteSelected();
        },
        TEXT("Delete"))];
    return Box;
}
TSharedRef<SWidget> SRoomEditor::BuildOpeningInspector()
{
    const auto C = Controller;
    const auto CanMove = [C]() { return C.IsValid() && !C->IsSelectedPositionLocked(); };
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(17, true)).ColorAndOpacity(Ink).Text_Lambda([C]() {
        const auto *O = C.IsValid() ? C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; }) : nullptr;
        if (!O) return FText::FromString(TEXT("窓・ドア"));
        return FText::FromString(O->Kind == Yohaku::EOpeningKind::Window ? Yohaku::WindowTypeName(O->WindowType) : Yohaku::DoorTypeName(O->DoorType));
    })];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Check(TEXT("配置をロック"),
        [C]() { return C.IsValid() && C->IsSelectedPositionLocked(); },
        [C](bool) { if (C.IsValid()) C->ToggleSelectedPositionLock(); })];
    Box->AddSlot().AutoHeight().Padding(0, 8)[SNew(SVerticalBox).IsEnabled_Lambda(CanMove).Visibility_Lambda([C]() {
        const auto *O = C.IsValid() ? C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; }) : nullptr;
        return O && O->Kind == Yohaku::EOpeningKind::Window ? EVisibility::Visible : EVisibility::Collapsed;
    }) + SVerticalBox::Slot().AutoHeight()[WindowTypeSelector(C)] + SVerticalBox::Slot().AutoHeight().Padding(0, 6)[
        Text(TEXT("種類を変更すると標準寸法を適用します"), 10)]];
    auto Apply = [C]() {
        if (!C.IsValid())
            return;
        const auto *O =
            C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; });
        if (O)
            C->AddOpening(O->Kind);
    };
    const TCHAR *Labels[] = {TEXT("壁の端から cm"), TEXT("幅 cm"), TEXT("高さ cm"), TEXT("床からの高さ cm")};
    for (int32 I = 0; I < 4; ++I)
        Box->AddSlot().AutoHeight().Padding(0, 5)[Field(
            Labels[I],
            [C, I]() {
                if (!C.IsValid())
                    return 0.;
                return (I == 0   ? C->OpeningOffset
                        : I == 1 ? C->OpeningWidth
                        : I == 2 ? C->OpeningHeight
                                 : C->OpeningSill) /
                       10;
            },
            [C, I, Apply](double V) {
                if (!C.IsValid())
                    return;
                V *= 10;
                if (I == 0)
                    C->OpeningOffset = V;
                else if (I == 1)
                {
                    C->OpeningWidth = V;
                    // A door's new width also becomes the width for the next door placed.
                    const auto *O = C->Document.Get().Openings.FindByPredicate([&](const auto &X) { return X.Id == C->SelectedOpening; });
                    if (O && O->Kind == Yohaku::EOpeningKind::Door)
                        C->SetDoorWidth(V);
                }
                else if (I == 2)
                    C->OpeningHeight = V;
                else
                    C->OpeningSill = V;
                Apply();
            },
            I == 0 || I == 3 ? 0 : 30, I == 0 ? 3000 : 500, 10,
            [CanMove, I]() { return (I == 1 || I == 2) || CanMove(); })];
    auto DoorControls = SNew(SVerticalBox).Visibility_Lambda([C]() {
        const auto *O = C.IsValid() ? C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; }) : nullptr;
        return O && O->Kind == Yohaku::EOpeningKind::Door ? EVisibility::Visible : EVisibility::Collapsed;
    });
    DoorControls->AddSlot().AutoHeight().Padding(0, 8)[Text(TEXT("ドアの開き方"), 12)];
    DoorControls->AddSlot().AutoHeight()[DoorSwingSelector(C)];
    // Closet doors are fixed: no open/close.
    auto Openable = [C]() {
        const auto *O = C.IsValid() ? C->Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == C->SelectedOpening; }) : nullptr;
        return O && Yohaku::IsOpenableDoor(*O) ? EVisibility::Visible : EVisibility::Collapsed;
    };
    DoorControls->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SButton)
        .Visibility_Lambda(Openable)
        .ContentPadding(FMargin(10, 6))
        .IsFocusable(false)
        .OnClicked_Lambda([C]() { if (C.IsValid()) C->ToggleSelectedDoor(); return FReply::Handled(); })
        [SNew(STextBlock).Font(YohakuUI::Font(11, true)).Text_Lambda([C]() {
            return FText::FromString(C.IsValid() && C->IsSelectedDoorOpen() ? TEXT("ドアを閉める") : TEXT("ドアを開ける"));
        })]];
    DoorControls->AddSlot().AutoHeight().Padding(0, 4)[SNew(SBox).Visibility_Lambda(Openable)[
        Text(TEXT("ドアはダブルクリック、歩行中はクリックかEでも開閉できます。開け閉めの状態は保存されます"), 10)]];
    Box->AddSlot().AutoHeight()[DoorControls];
    Box->AddSlot().AutoHeight().Padding(0, 18)[Button(TEXT("削除"), [C]() {
        if (C.IsValid())
            C->RemoveOpening();
    }, FString(), &DangerButtonStyle())];
    return Box;
}
TSharedRef<SWidget> SRoomEditor::BuildColumnInspector()
{
    const auto C = Controller;
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[Text(TEXT("柱"), 17)];
    const TCHAR *Labels[] = {TEXT("幅 cm"), TEXT("奥行 cm"), TEXT("高さ cm"), TEXT("横位置 cm"), TEXT("縦位置 cm")};
    for (int32 I = 0; I < 5; ++I)
        Box->AddSlot().AutoHeight().Padding(0, 5)[Field(
            Labels[I],
            [C, I]() {
                const auto *P = C.IsValid() ? C->SelectedColumnData() : nullptr;
                return P ? (I == 0   ? P->Width
                            : I == 1 ? P->Depth
                            : I == 2 ? P->Height
                            : I == 3 ? P->X
                                     : P->Z) /
                               10
                         : 0.;
            },
            [C, I](double V) {
                if (!C.IsValid())
                    return;
                const auto *P = C->SelectedColumnData();
                if (!P)
                    return;
                auto Next = *P;
                V *= 10;
                if (I == 0)
                    Next.Width = V;
                else if (I == 1)
                    Next.Depth = V;
                else if (I == 2)
                    Next.Height = V;
                else if (I == 3)
                    Next.X = V;
                else
                    Next.Z = V;
                C->EditColumn(Next);
            },
            I >= 3 ? -3000 : 10,
            I >= 3   ? 3000
            : I == 2 ? 600
                     : 500)];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Text(TEXT("クリックで持つ / 再クリックで配置 / 右クリックで回転"), 10)];
    Box->AddSlot().AutoHeight().Padding(0, 4)[Button(TEXT("複製"), [C]() {
        if (C.IsValid())
            C->Duplicate();
    })];
    Box->AddSlot().AutoHeight().Padding(0, 14)[Button(TEXT("削除"), [C]() {
        if (C.IsValid())
            C->DeleteSelected();
    }, FString(), &DangerButtonStyle())];
    return Box;
}
TSharedRef<SWidget> SRoomEditor::BuildLightInspector()
{
    const auto C = Controller;
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[SNew(STextBlock).Font(YohakuUI::Font(17, true)).ColorAndOpacity(Ink).Text_Lambda([C]() {
        const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
        return FText::FromString(!P ? TEXT("照明") : P->bSwitch ? TEXT("スイッチ") : P->bPendant ? TEXT("ペンダントライト") : P->bCeiling ? TEXT("シーリングライト") : TEXT("照明"));
    })];
    Box->AddSlot().AutoHeight().Padding(0, 8, 0, 4)[SNew(SButton)
        .ButtonStyle(&PrimaryButtonStyle()).IsFocusable(false).ContentPadding(FMargin(12, 8)).HAlign(HAlign_Center)
        .OnClicked_Lambda([C]() {
            const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
            if (P && P->bSwitch) C->ToggleSwitch(P->Id);
            else if (P) C->SetLightOn(P->Id, !P->bOn);
            return FReply::Handled();
        })[SNew(STextBlock).Font(Font(11, true)).ColorAndOpacity(FSlateColor::UseForeground()).Text_Lambda([C]() {
            const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
            if (P && P->bSwitch) return FText::FromString(P->bOn ? TEXT("部屋の照明を消す") : TEXT("部屋の照明をつける"));
            return FText::FromString(P && P->bOn ? TEXT("消灯する") : TEXT("点灯する"));
        })]];
    Box->AddSlot().AutoHeight().Padding(0, 4)[SNew(SBox).Visibility_Lambda([C]() {
        const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
        return P && P->bSwitch ? EVisibility::Visible : EVisibility::Collapsed;
    })[Text(TEXT("この部屋の照明をまとめて切り替えます。歩いて見るときはスイッチを見てEキーかクリック。ドラッグで壁に沿って動かせます。"), 10)]];
    Box->AddSlot().AutoHeight().Padding(0, 5)[SNew(SBox).Visibility_Lambda([C]() {
        const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
        return P && !P->bSwitch ? EVisibility::Visible : EVisibility::Collapsed;
    })[Field(
        TEXT("直径 cm"),
        [C]() {
            const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
            return P ? Yohaku::LightDiameter(*P) / 10 : 0.;
        },
        [C](double V) {
            const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
            if (!P || P->bSwitch)
                return;
            auto Next = *P;
            const double Mm = FMath::Clamp(V * 10, Yohaku::MinLightDiameter, Yohaku::MaxLightDiameter);
            // The standard size is stored as 0 so it keeps following the fixture's style.
            Next.Diameter = FMath::IsNearlyEqual(Mm, Yohaku::StandardLightDiameter(*P), .5) ? 0 : Mm;
            C->EditLight(Next);
        },
        Yohaku::MinLightDiameter / 10, Yohaku::MaxLightDiameter / 10, 1)]];
    Box->AddSlot().AutoHeight().Padding(0, 4)[SNew(SBox).Visibility_Lambda([C]() {
        const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
        return P && P->bPendant ? EVisibility::Visible : EVisibility::Collapsed;
    })[PendantStyleSelector(C)]];
    const TCHAR *Labels[] = {TEXT("明るさ lm"), TEXT("色温度 K"), TEXT("床からの高さ cm"), TEXT("傾き °")};
    for (int32 I = 0; I < 4; ++I)
        Box->AddSlot().AutoHeight().Padding(0, 5)[SNew(SBox).Visibility_Lambda([C, I]() {
            // Ceiling and pendant lights hang from the ceiling and point down: height and tilt follow from that.
            const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
            return P && (P->bSwitch || (I >= 2 && P->bCeiling)) ? EVisibility::Collapsed : EVisibility::Visible;
        })[Field(
            Labels[I],
            [C, I]() {
                const auto *P = C.IsValid() ? C->SelectedLightData() : nullptr;
                return P ? (I == 0 ? P->Intensity : I == 1 ? P->Temperature : I == 2 ? P->Height / 10 : P->Pitch) : 0.;
            },
            [C, I](double V) {
                if (!C.IsValid())
                    return;
                const auto *P = C->SelectedLightData();
                if (!P)
                    return;
                auto Next = *P;
                if (I == 0)
                    Next.Intensity = V;
                else if (I == 1)
                    Next.Temperature = V;
                else if (I == 2)
                    Next.Height = V * 10;
                else
                    Next.Pitch = V;
                C->EditLight(Next);
            },
            I == 0   ? 0
            : I == 1 ? 1500
            : I == 2 ? 10
                     : -90,
            I == 0   ? 50000
            : I == 1 ? 10000
            : I == 2 ? 600
                     : 90,
            I == 0   ? 100
            : I == 1 ? 100
                     : 10)]];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Text(TEXT("クリックで持つ / 再クリックで配置 / Escで取消"), 10)];
    Box->AddSlot().AutoHeight().Padding(0, 5)[Button(TEXT("複製"), [C]() {
        if (C.IsValid())
            C->Duplicate();
    })];
    Box->AddSlot().AutoHeight().Padding(0, 14)[Button(TEXT("削除"), [C]() {
        if (C.IsValid())
            C->DeleteSelected();
    }, FString(), &DangerButtonStyle())];
    return Box;
}
TSharedRef<SWidget> SRoomEditor::BuildWarnings()
{
    const auto C = Controller;
    auto Box = SNew(SVerticalBox);
    Box->AddSlot().AutoHeight()[Text(TEXT("配置の確認"), 17)];
    Box->AddSlot().AutoHeight().Padding(
        0, 8)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(Ink).AutoWrapText(true).Text_Lambda([C]() {
        if (!C.IsValid())
            return FText();
        FString S = C->CachedWarnings.IsEmpty() ? TEXT("重なり候補はありません")
                                                : FString::Printf(TEXT("%d件の確認候補（3Dでは赤枠と番号で表示）\n"), C->CachedWarnings.Num());
        TSet<FString> Messages;
        for (const auto &W : C->CachedWarnings)
            Messages.Add(W.Message);
        for (const auto &M : Messages)
            S += TEXT("・") + M + TEXT("\n");
        return FText::FromString(S);
    })];
    Box->AddSlot().AutoHeight()[Section(TEXT("通路幅"))];
    Box->AddSlot().AutoHeight()[Field(
        TEXT("必要幅 cm"), [C]() { return C.IsValid() ? C->PassageWidth / 10 : 80.; },
        [C](double V) {
            if (C.IsValid())
            {
                C->PassageWidth = V * 10;
                C->PassageResult = {};
            }
        },
        30, 200, 5)];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Button(TEXT("始点を選ぶ"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PassageStart);
            C->Notice = TEXT("床で通路の始点をクリック");
        }
    })];
    Box->AddSlot().AutoHeight()[Button(TEXT("終点を選ぶ"), [C]() {
        if (C.IsValid())
        {
            C->SetTool(ERoomTool::PassageEnd);
            C->Notice = TEXT("床で通路の終点をクリック");
        }
    })];
    Box->AddSlot().AutoHeight().Padding(0, 6)[Button(TEXT("通路を調べる"), [C]() {
        if (C.IsValid())
            C->CheckPassage();
    })];
    Box->AddSlot().AutoHeight().Padding(
        0, 8)[SNew(STextBlock).Font(YohakuUI::Font()).ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([C]() {
        return FText::FromString(C.IsValid() ? C->PassageResult.Message : FString());
    })];
    Box->AddSlot().AutoHeight()[Text(TEXT("判定は形状に基づく目安です。実物の通行を保証するものではありません。"), 10)];
    return Box;
}
int32 SRoomEditor::OnPaint(const FPaintArgs &Args, const FGeometry &Geometry, const FSlateRect &Cull,
                           FSlateWindowElementList &Elements, int32 Layer, const FWidgetStyle &Style,
                           bool Enabled) const
{
    const auto C = Controller;
    // Hidden interface also drops the painted guides, labels and cursor hint: only the room remains.
    if (C.IsValid() && !C->bHideInterface && GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
    {
        const FIntPoint Pixels = GEngine->GameViewport->Viewport->GetSizeXY();
        // Whole-viewport pixels: the camera letterboxes to 16:9, and view-rect-relative coordinates drew every
        // overlay offset by the bar height on other window shapes.
        auto Project = [&](FVector2D P, FVector2f &Out) {
            FVector2D Screen;
            if (!C->ProjectWorldLocationToScreen(FVector(P.X / 10, P.Y / 10, 1), Screen, false) || Pixels.X < 1 ||
                Pixels.Y < 1)
                return false;
            Out = FVector2f(Screen.X * Geometry.GetLocalSize().X / Pixels.X,
                            Screen.Y * Geometry.GetLocalSize().Y / Pixels.Y);
            return true;
        };
        auto Draw = [&](const TArray<FVector2D> &Points, FLinearColor Color, bool Close = false) {
            TArray<FVector2f> Screen;
            for (auto P : Points)
            {
                FVector2f Q;
                if (!Project(P, Q))
                    return;
                Screen.Add(Q);
            }
            if (Close && Screen.Num() > 1)
            {
                const FVector2f First = Screen[0];
                Screen.Add(First);
            }
            if (Screen.Num() > 1)
                FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Screen,
                                             ESlateDrawEffect::None, Color, true, 2);
        };
        if (const auto *I = C->DisplayPose())
            if (const auto *A = C->PreviewAsset())
                Draw(Yohaku::Footprint(*I, *A),
                     C->HoldingFurniture() && !C->FurniturePlacementError().IsEmpty() ? FLinearColor(.9f, .12f, .1f)
                                                                                      : Accent,
                     true);
        FVector2D A, B;
        if (const auto *E = C->BuildPreviewEdit())
        {
            const auto Color = C->bWallPreviewValid ? Accent : FLinearColor(.95, .3, .24);
            if (E->Type == Yohaku::EEditType::DrawWall)
                Draw({E->StrokeWall.A, E->StrokeWall.B}, Color);
            else if (E->Type == Yohaku::EEditType::AddRoom)
                Draw(E->Room.Polygon, Color, true);
        }
        if (!C->PolygonPoints.IsEmpty())
        {
            auto Points = C->PolygonPoints;
            if (C->FloorPoint(B))
            {
                A = Points.Last();
                if (C->bOrthogonalDrawing)
                {
                    if (FMath::Abs(B.X - A.X) > FMath::Abs(B.Y - A.Y))
                        B.Y = A.Y;
                    else
                        B.X = A.X;
                }
                B.X = FMath::GridSnap(B.X, C->bSnap ? 100. : 1.);
                B.Y = FMath::GridSnap(B.Y, C->bSnap ? 100. : 1.);
                Points.Add(B);
            }
            Draw(Points, FLinearColor(.4f, .85f, .55f));
            for (auto P : C->PolygonPoints)
            {
                FVector2f Q;
                if (Project(P, Q))
                    FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(),
                                                 TArray<FVector2f>{Q + FVector2f(-3, -3), Q + FVector2f(3, -3),
                                                                   Q + FVector2f(3, 3), Q + FVector2f(-3, 3),
                                                                   Q + FVector2f(-3, -3)},
                                                 ESlateDrawEffect::None, FLinearColor::White, true, 2);
            }
        }
        if (const auto *Column = C->SelectedColumnData())
            Draw(Yohaku::ColumnFootprint(*Column), Accent, true);
        if (C->Tool == ERoomTool::PlaceColumn && C->FloorPoint(B))
        {
            Yohaku::FColumn Column;
            Column.X = FMath::GridSnap(B.X, C->bSnap ? 100. : 1.);
            Column.Z = FMath::GridSnap(B.Y, C->bSnap ? 100. : 1.);
            Draw(Yohaku::ColumnFootprint(Column), Accent, true);
        }
        const auto &Architecture = C->WallPreview.IsSet() ? C->WallPreview.GetValue() : C->Document.Get();
        const bool bShowChangedLengths = C->Tool == ERoomTool::MoveWall && C->IsMovingWall() && C->WallPreview.IsSet();
        for (const auto &W : Yohaku::Walls(Architecture))
            if (W.Id == C->SelectedWall || C->Tool == ERoomTool::MoveWall)
            {
                const double Length = (W.B - W.A).Size();
                if (W.Id == C->SelectedWall && !bShowChangedLengths)
                    Draw({W.A, W.B}, Accent);
                FVector2f Q;
                if (C->Tool == ERoomTool::MoveWall && Project(W.A, Q))
                    FSlateDrawElement::MakeBox(
                        Elements, Layer,
                        Geometry.ToPaintGeometry(FVector2f(8, 8), FSlateLayoutTransform(Q - FVector2f(4, 4))),
                        PanelBrush(), ESlateDrawEffect::None, Accent);
                if (Project((W.A + W.B) / 2, Q))
                {
                    FSlateDrawElement::MakeBox(
                        Elements, Layer,
                        Geometry.ToPaintGeometry(FVector2f(10, 10), FSlateLayoutTransform(Q - FVector2f(5, 5))),
                        PanelBrush(), ESlateDrawEffect::None, Accent);
                    if (W.Id == C->SelectedWall && !bShowChangedLengths)
                        FSlateDrawElement::MakeText(
                            Elements, Layer,
                            Geometry.ToPaintGeometry(FVector2f(150, 24), FSlateLayoutTransform(Q + FVector2f(10, -20))),
                            FString::Printf(TEXT("%.2f m"), Length / 1000), YohakuUI::Font(11),
                            ESlateDrawEffect::None, Ink);
                }
            }
        if (C->Tool == ERoomTool::SelectFurnitureSet)
        {
            const auto &Scene = C->Document.Get();
            const auto &Preview = C->GroupPreview();
            for (const auto &Item : Scene.Items)
                if (const auto *Asset = Scene.Asset(Item.AssetId); Asset && C->FurnitureSelection.Contains(Item.Id))
                {
                    const auto *Pose = Preview.FindByPredicate([&](const auto &P) { return P.Id == Item.Id; });
                    Draw(Yohaku::Footprint(Pose ? *Pose : Item, *Asset), Accent, true);
                }
        }
        if (C->Tool == ERoomTool::Measure && C->MeasureStart.IsSet())
        {
            auto ProjectPoint = [&](const FVector &Point, FVector2f &Out) {
                FVector2D Screen;
                if (Pixels.X < 1 || Pixels.Y < 1 || !C->ProjectWorldLocationToScreen(Point / 10., Screen, false))
                    return false;
                Out = FVector2f(Screen.X * Geometry.GetLocalSize().X / Pixels.X,
                                Screen.Y * Geometry.GetLocalSize().Y / Pixels.Y);
                return true;
            };
            const FVector Start = *C->MeasureStart;
            FVector End;
            const bool bHasEnd = C->MeasureEnd.IsSet();
            if (bHasEnd) End = *C->MeasureEnd;
            FVector2f StartScreen, EndScreen;
            if (ProjectPoint(Start, StartScreen))
            {
                auto Dot = [&](FVector2f At) {
                    FSlateDrawElement::MakeBox(Elements, Layer + 1,
                        Geometry.ToPaintGeometry(FVector2f(8, 8), FSlateLayoutTransform(At - FVector2f(4, 4))),
                        PanelBrush(), ESlateDrawEffect::None, Accent);
                };
                Dot(StartScreen);
                if ((bHasEnd || C->MeasurePoint(End)) && ProjectPoint(End, EndScreen))
                {
                    const TArray<FVector2f> MeasureLine = {StartScreen, EndScreen};
                    FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(), MeasureLine,
                                                 ESlateDrawEffect::None, Accent, true, 2);
                    if (bHasEnd) Dot(EndScreen);
                    const FVector Delta = End - Start;
                    const FVector2f Mid = (StartScreen + EndScreen) / 2 + FVector2f(8, -24);
                    FSlateDrawElement::MakeBox(Elements, Layer + 1,
                        Geometry.ToPaintGeometry(FVector2f(280, 24), FSlateLayoutTransform(Mid - FVector2f(4, 3))),
                        PanelBrush(), ESlateDrawEffect::None, FLinearColor::White);
                    FSlateDrawElement::MakeText(Elements, Layer + 2,
                        Geometry.ToPaintGeometry(FVector2f(280, 24), FSlateLayoutTransform(Mid)),
                        FString::Printf(TEXT("直線 %.1f　水平 %.1f　高さ %.1f cm"), Delta.Size() / 10,
                                        FVector2D(Delta.X, Delta.Y).Size() / 10, FMath::Abs(Delta.Z) / 10),
                        YohakuUI::Font(11), ESlateDrawEffect::None, Ink);
                }
            }
        }
        Draw(C->PassageResult.Path, FLinearColor(.2f, .8f, 1.f));
        // Door swing areas only while placing a door (the held preview included), so they never clutter the floor.
        const Yohaku::FScene &DoorScene = C->Tool == ERoomTool::PlaceDoor && C->WallPreview.IsSet() ? *C->WallPreview : C->Document.Get();
        const auto DoorWalls = Yohaku::Walls(DoorScene);
        for (const auto &O : DoorScene.Openings)
            if (C->Tool == ERoomTool::PlaceDoor && O.Kind == Yohaku::EOpeningKind::Door)
            {
                const auto *W = DoorWalls.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
                if (!W)
                    continue;
                const auto Along = (W->B - W->A).GetSafeNormal(), N = FVector2D(-Along.Y, Along.X) * (O.SwingInward ? 1. : -1.);
                if (O.DoorType == Yohaku::EDoorType::Sliding)
                {
                    // Where the panel goes when opened: alongside the wall on its side.
                    const auto Dir = O.HingeAtEnd ? Along : -Along;
                    const auto From = W->A + Along * (O.Offset + (O.HingeAtEnd ? O.Width : 0));
                    Draw({From + N * 70, From + N * 70 + Dir * (O.Width - 80)}, FLinearColor(.8f, .6f, .25f));
                    continue;
                }
                const bool Pair = O.DoorType == Yohaku::EDoorType::Closet;
                const double Leaf = Pair ? O.Width / 2 : O.Width;
                for (const bool AtEnd : Pair ? TArray<bool>{false, true} : TArray<bool>{O.HingeAtEnd})
                {
                    const auto H = W->A + Along * (O.Offset + (AtEnd ? O.Width : 0));
                    const auto T = Along * (AtEnd ? -1. : 1.);
                    TArray<FVector2D> Arc{H};
                    for (int32 I = 0; I <= 12; ++I)
                    {
                        double Angle = UE_DOUBLE_HALF_PI * I / 12;
                        Arc.Add(H + Leaf * (FMath::Cos(Angle) * T + FMath::Sin(Angle) * N));
                    }
                    Arc.Add(H);
                    Draw(Arc, FLinearColor(.8f, .6f, .25f));
                }
            }
        PaintGuides(Geometry, Elements, Layer, Project, Draw);
    }
    return SCompoundWidget::OnPaint(Args, Geometry, Cull, Elements, Layer + 3, Style, Enabled);
}
void SRoomEditor::PaintGuides(const FGeometry &Geometry, FSlateWindowElementList &Elements, int32 Layer,
                              TFunctionRef<bool(FVector2D, FVector2f &)> Project,
                              TFunctionRef<void(const TArray<FVector2D> &, FLinearColor, bool)> Draw) const
{
    const auto C = Controller;
    const auto &Scene = C->Document.Get();
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const FLinearColor Warn(.9f, .15f, .12f), Dim(.25f, .32f, .42f), Plate(1, 1, 1, .95f);
    // A small rounded tag centred on a screen point, above the overlay lines (text above its plate).
    auto PlateTag = [&](FVector2f At, const FString &S, FLinearColor Back, FLinearColor Fore) {
        if (S.IsEmpty())
            return;
        const auto Font = YohakuUI::Font(10, true);
        const FVector2f TextSize(Measure->Measure(S, Font));
        const FVector2f Box = TextSize + FVector2f(14, 4), Origin = At - Box / 2;
        FSlateDrawElement::MakeBox(Elements, Layer + 1, Geometry.ToPaintGeometry(Box, FSlateLayoutTransform(Origin)),
                                   PillBrush(), ESlateDrawEffect::None, Back);
        FSlateDrawElement::MakeText(Elements, Layer + 2,
                                    Geometry.ToPaintGeometry(TextSize, FSlateLayoutTransform(Origin + FVector2f(7, 2))), S,
                                    Font, ESlateDrawEffect::None, Fore);
    };
    auto WorldTag = [&](FVector2D P, const FString &S, FLinearColor Back, FLinearColor Fore,
                        FVector2f Nudge = FVector2f::ZeroVector) {
        FVector2f Q;
        if (Project(P, Q))
            PlateTag(Q + Nudge, S, Back, Fore);
    };
    auto Cm = [](double Mm) { return FString::Printf(TEXT("%dcm"), FMath::RoundToInt(Mm / 10)); };
    // Label a segment beside its midpoint, pushed off the line on screen so it never covers it.
    auto SegmentTag = [&](FVector2D A, FVector2D B, const FString &S, FLinearColor Fore) {
        FVector2f P, Q;
        if (!Project(A, P) || !Project(B, Q))
            return;
        const FVector2f D = Q - P;
        const float L = D.Size();
        const FVector2f N = L > 1 ? FVector2f(-D.Y / L, D.X / L) : FVector2f(0, -1);
        PlateTag((P + Q) / 2 + N * (N.Y > 0 ? -16.f : 16.f), S, Plate, Fore);
    };

    if (C->Tool == ERoomTool::MoveWall && C->IsMovingWall() && C->WallPreview.IsSet())
    {
        TMap<FGuid, double> OriginalLengths;
        for (const auto &Wall : Yohaku::Walls(Scene))
            OriginalLengths.Add(Wall.Id, (Wall.B - Wall.A).Size());
        TArray<TPair<FVector2D, FVector2D>> Labelled;
        for (const auto &Wall : Yohaku::Walls(*C->WallPreview))
        {
            const double Length = (Wall.B - Wall.A).Size();
            const double *Original = OriginalLengths.Find(Wall.Id);
            const bool bChanged = Original && !FMath::IsNearlyEqual(*Original, Length, .01);
            if (!bChanged && Wall.Id != C->SelectedWall) continue;
            if (Labelled.ContainsByPredicate([&](const auto &D) {
                    return (D.Key.Equals(Wall.A, .01) && D.Value.Equals(Wall.B, .01)) ||
                           (D.Key.Equals(Wall.B, .01) && D.Value.Equals(Wall.A, .01));
                }))
                continue;
            Labelled.Add({Wall.A, Wall.B});
            Draw({Wall.A, Wall.B}, Accent, false);
            SegmentTag(Wall.A, Wall.B, FString::Printf(TEXT("%.1f cm"), Length / 10), Accent);
        }
    }

    // 1. Live dimensions while drawing walls / rooms (typed digits drive the geometry, so it shows them too).
    if (const auto *E = C->BuildPreviewEdit())
    {
        const auto Fore = C->bWallPreviewValid ? Accent : Warn;
        if (E->Type == Yohaku::EEditType::DrawWall)
            SegmentTag(E->StrokeWall.A, E->StrokeWall.B, Cm((E->StrokeWall.B - E->StrokeWall.A).Size()), Fore);
        else if (E->Type == Yohaku::EEditType::AddRoom && E->Room.Polygon.Num() == 4)
        {
            const auto Min = E->Room.Min(), Max = E->Room.Max();
            SegmentTag({Min.X, Min.Y}, {Max.X, Min.Y}, Cm(Max.X - Min.X), Fore);
            SegmentTag({Max.X, Min.Y}, {Max.X, Max.Y}, Cm(Max.Y - Min.Y), Fore);
        }
    }
    for (int32 I = 1; I < C->PolygonPoints.Num(); ++I)
        SegmentTag(C->PolygonPoints[I - 1], C->PolygonPoints[I], Cm((C->PolygonPoints[I] - C->PolygonPoints[I - 1]).Size()), Dim);

    // 2. Clearances from the held furniture to the surrounding wall faces.
    if (C->HoldingFurniture())
        if (const auto *Pose = C->DisplayPose())
            if (const auto *Asset = C->PreviewAsset())
                for (const auto &G : Yohaku::WallGaps(Scene, *Pose, *Asset, 3000))
                {
                    const bool Flush = G.Gap <= 1.5 && G.Gap >= -.5;
                    const auto Fore = G.Gap < -.5 ? Warn : Accent;
                    if (!Flush)
                        Draw({G.From, G.To}, FLinearColor(Fore.R, Fore.G, Fore.B, .8f), false);
                    WorldTag((G.From + G.To) / 2, Flush ? FString(TEXT("壁にぴったり")) : Cm(FMath::Max(G.Gap, 0.)), Plate, Fore);
                }

    // 3. Placement check: outline each warning's parts in the room itself, numbered like the list.
    if (bShowWarnings)
    {
        const auto WallList = Yohaku::Walls(Scene);
        const FVector2D None(TNumericLimits<double>::Max());
        auto Outline = [&](const FGuid &Id) {
            if (!Id.IsValid())
                return None;
            if (const auto *I = Scene.Items.FindByPredicate([&](const auto &V) { return V.Id == Id; }))
            {
                if (const auto *A = Scene.Asset(I->AssetId))
                    Draw(Yohaku::Footprint(*I, *A), Warn, true);
                return FVector2D(I->X, I->Z);
            }
            if (const auto *Col = Scene.Columns.FindByPredicate([&](const auto &V) { return V.Id == Id; }))
            {
                Draw(Yohaku::ColumnFootprint(*Col), Warn, true);
                return FVector2D(Col->X, Col->Z);
            }
            if (const auto *W = WallList.FindByPredicate([&](const auto &V) { return V.Id == Id; }))
            {
                Draw({W->A, W->B}, Warn, false);
                return (W->A + W->B) / 2;
            }
            if (const auto *O = Scene.Openings.FindByPredicate([&](const auto &V) { return V.Id == Id; }))
                if (const auto *W = WallList.FindByPredicate([&](const auto &V) { return V.Id == O->WallId; }))
                {
                    const auto T = (W->B - W->A).GetSafeNormal();
                    Draw({W->A + T * O->Offset, W->A + T * (O->Offset + O->Width)}, Warn, false);
                    return W->A + T * (O->Offset + O->Width / 2);
                }
            return None;
        };
        for (int32 I = 0; I < C->CachedWarnings.Num(); ++I)
        {
            const auto &W = C->CachedWarnings[I];
            const auto At = Outline(W.First);
            Outline(W.Second);
            if (At != None)
                WorldTag(At, FString::Printf(TEXT("!%d"), I + 1), Warn, FLinearColor::White, FVector2f(0, -16.f * (I % 3)));
        }
    }

    // 4. The top view reads as a plan: a dimension line outside every outer wall, an inline length on
    // walls between rooms, and the floor area of each room. Drawn at wall-top height so the perspective
    // top view keeps them outside the visible wall tops.
    const FIntPoint ViewPixels = GEngine->GameViewport->Viewport->GetSizeXY();
    auto ProjectAt = [&](FVector2D P, double ZCm, FVector2f &Out) {
        FVector2D Screen;
        if (ViewPixels.X < 1 || ViewPixels.Y < 1 || !C->ProjectWorldLocationToScreen(FVector(P.X / 10, P.Y / 10, ZCm), Screen, false))
            return false;
        Out = FVector2f(Screen.X * Geometry.GetLocalSize().X / ViewPixels.X, Screen.Y * Geometry.GetLocalSize().Y / ViewPixels.Y);
        return true;
    };
    auto DrawAt = [&](std::initializer_list<FVector2D> Points, double ZCm, FLinearColor Color) {
        TArray<FVector2f> Screen;
        for (auto P : Points)
        {
            FVector2f Q;
            if (!ProjectAt(P, ZCm, Q))
                return;
            Screen.Add(Q);
        }
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Screen, ESlateDrawEffect::None, Color, true, 1.5f);
    };
    if (C->IsPlanView() && !C->BuildPreviewEdit() && !C->IsMovingWall())
    {
        TArray<TPair<FVector2D, FVector2D>> Done;
        for (const auto &W : Yohaku::Walls(Scene))
        {
            const double L = (W.B - W.A).Size();
            const auto *Room = Scene.Room(W.RoomId);
            if (L < 300 || !Room || Room->Polygon.IsEmpty() || Done.ContainsByPredicate([&](const auto &D) {
                    return (D.Key.Equals(W.A, 1) && D.Value.Equals(W.B, 1)) || (D.Key.Equals(W.B, 1) && D.Value.Equals(W.A, 1));
                }))
                continue;
            Done.Add({W.A, W.B});
            const double Top = W.Height / 10 + 2;
            const auto T = (W.B - W.A) / L, Mid = (W.A + W.B) / 2;
            auto N = FVector2D(-T.Y, T.X);
            if (Yohaku::PointInRoom(*Room, Mid + N * 10, false))
                N = -N; // outward
            FVector2f Q;
            if (Scene.Rooms.ContainsByPredicate([&](const auto &R) { return Yohaku::PointInRoom(R, Mid + N * 300, false); }))
            {
                // Between two rooms: a plain length on the wall top keeps both rooms readable.
                if (ProjectAt(Mid, Top, Q))
                    PlateTag(Q, Cm(L), FLinearColor(1, 1, 1, .8f), Dim);
                continue;
            }
            const auto A = W.A + N * 400, B = W.B + N * 400;
            const FLinearColor DimLine(Dim.R, Dim.G, Dim.B, .75f);
            DrawAt({W.A + N * 100, W.A + N * 480}, Top, DimLine);
            DrawAt({W.B + N * 100, W.B + N * 480}, Top, DimLine);
            DrawAt({A, B}, Top, DimLine);
            DrawAt({A - (T + N) * 60, A + (T + N) * 60}, Top, DimLine);
            DrawAt({B - (T + N) * 60, B + (T + N) * 60}, Top, DimLine);
            if (ProjectAt((A + B) / 2, Top, Q))
                PlateTag(Q, Cm(L), Plate, Dim);
        }
        for (const auto &R : Scene.Rooms)
        {
            if (R.Polygon.IsEmpty())
                continue;
            double Area = 0;
            FVector2D Centroid = FVector2D::ZeroVector;
            for (int32 I = 0; I < R.Polygon.Num(); ++I)
            {
                const auto P = R.Polygon[I], Q = R.Polygon[(I + 1) % R.Polygon.Num()];
                Area += P.X * Q.Y - Q.X * P.Y;
                Centroid += P / R.Polygon.Num();
            }
            const double M2 = FMath::Abs(Area) / 2 / 1e6;
            // 1帖 = 1.62m² (real-estate display rule); measured on the wall centre lines.
            WorldTag(Centroid, FString::Printf(TEXT("%s  %.1fm²・約%.1f帖"), *R.Name, M2, M2 / 1.62), FLinearColor(1, 1, 1, .85f), Dim);
        }
    }

    // 5. A short hint for the active tool beside the pointer, only over the open 3D area.
    const FString Hint = C->CursorHint();
    float MouseX = 0, MouseY = 0;
    if (!Hint.IsEmpty() && C->GetMousePosition(MouseX, MouseY) && ViewPixels.X > 0 && ViewPixels.Y > 0)
    {
        const FVector2D Normal(MouseX / ViewPixels.X, MouseY / ViewPixels.Y);
        if (CameraCanvasRect().IsInside(Normal))
        {
            const auto Size = Geometry.GetLocalSize();
            const FVector2f Box = FVector2f(Measure->Measure(Hint, YohakuUI::Font(10, true))) + FVector2f(14, 4);
            FVector2f At(Normal.X * Size.X + 20, Normal.Y * Size.Y + 24);
            At.X = FMath::Min(At.X, float(Size.X) - Box.X - 16);
            PlateTag(At + Box / 2, Hint, FLinearColor(.12f, .16f, .22f, .82f), FLinearColor::White);
        }
    }
}

// Opening the rule screen from a breakdown row scrolls to that rule; the rows are laid out one frame after the screen appears.
EActiveTimerReturnType SRoomEditor::PollArrangement(double, float)
{
    const auto C = Controller;
    if (C.IsValid() && C->ArrangeScrollPending > 0 && C->bShowArrangeRules)
    {
        if (--C->ArrangeScrollPending == 0 && ArrangeRulesScroll.IsValid())
            if (const TSharedPtr<SWidget> *Row = ArrangeRuleRows.Find(C->ArrangeRuleFocus)) ArrangeRulesScroll->ScrollDescendantIntoView(Row->ToSharedRef(), true);
    }
    return EActiveTimerReturnType::Continue;
}
FBox2D SRoomEditor::CameraCanvasRect() const
{
    const auto Size = GetCachedGeometry().GetLocalSize();
    if (Size.X <= 0 || Size.Y <= 0)
        return FBox2D(FVector2D(.05, .10), FVector2D(.95, .74));
    // Same logical Slate units as the toolbars, dock, and inspector above; DPI cancels in the ratios.
    const bool bArrange = Controller.IsValid() && Controller->ArrangePanelVisible();
    const double Left = 24., Right = bArrange ? ArrangePanelWidth + EdgeMargin + 20. : InspectorVisible() ? InspectorWidth + EdgeMargin + 20. : 24.,
                 Bottom = (bCatalogOpen ? DockOpenReserve : DockClosedReserve) + 8.;
    return FBox2D(FVector2D(FMath::Min(Left / Size.X, .1), FMath::Min((ToolbarReserve + 8.) / Size.Y, .25)),
                  FVector2D(FMath::Max(1 - Right / Size.X, .55), FMath::Max(1 - Bottom / Size.Y, .55)));
}
