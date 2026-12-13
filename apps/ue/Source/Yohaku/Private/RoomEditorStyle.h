#pragma once
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Brushes/SlateNoResource.h"
#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/Paths.h"
// Light "build mode" theme: bright floating panels over the 3D room, blue selection, round tool buttons.
namespace YohakuUI
{
inline FLinearColor Color(const TCHAR *Hex)
{
    return FLinearColor::FromSRGBColor(FColor::FromHex(Hex));
}
inline const FLinearColor Ink = Color(TEXT("22314A")), Muted = Color(TEXT("67758C")), Accent = Color(TEXT("2E86DE")),
                          AccentSoft = Color(TEXT("DCEBFB")), AccentDeep = Color(TEXT("1F6DBB")),
                          OnAccent = Color(TEXT("FFFFFF")), Confirm = Color(TEXT("34B26A")),
                          Paper = Color(TEXT("F8FAFD")), SurfaceRaised = Color(TEXT("EDF2F8")),
                          FieldBackground = Color(TEXT("FFFFFF")), Line = Color(TEXT("CFD9E6")),
                          Toast = Color(TEXT("22314A")), Danger = Color(TEXT("D9534F"));
inline FSlateFontInfo Font(int32 Size = 12, bool Strong = false)
{
    static TSharedPtr<const FCompositeFont> Family = []() {
        auto Result = MakeShared<FCompositeFont>();
        for (const TCHAR *Weight : {TEXT("Regular"), TEXT("SemiBold")})
            Result->DefaultTypeface.Fonts.Emplace(FName(Weight),
                                                  FPaths::ProjectContentDir() / TEXT("Slate/Fonts") /
                                                      (FString(TEXT("NotoSansJP-")) + Weight + TEXT(".ttf")),
                                                  EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
        return Result;
    }();
    return FSlateFontInfo(Family, Size, Strong ? FName(TEXT("SemiBold")) : FName(TEXT("Regular")));
}
inline const FSlateBrush *PanelBrush()
{
    static FSlateRoundedBoxBrush Brush(FLinearColor::White, 14.f);
    return &Brush;
}
// Panel with a hairline outline so white cards stay readable over bright rooms.
inline const FSlateBrush *CardBrush()
{
    static FSlateRoundedBoxBrush Brush(FLinearColor::White, 16.f, Line, 1.f);
    return &Brush;
}
// Fully rounded ends whatever the height (half-height rounding); a fixed radius larger than half the
// height makes Slate skip the box entirely.
inline FSlateRoundedBoxBrush Capsule(FLinearColor Fill, FLinearColor Outline = FLinearColor::Transparent,
                                     float Width = 0.f)
{
    return FSlateRoundedBoxBrush(Fill, Outline, Width);
}
inline const FSlateBrush *PillBrush()
{
    static FSlateRoundedBoxBrush Brush = Capsule(FLinearColor::White);
    return &Brush;
}
inline FButtonStyle MakeButton(FLinearColor Fill, FLinearColor Hover, FLinearColor Press, FLinearColor Text,
                               float Radius, FLinearColor Outline = FLinearColor::Transparent)
{
    const float Width = Outline.A > 0 ? 1.f : 0.f;
    const bool Round = Radius <= 0.f; // pass 0 for capsule/circle buttons
    auto Box = [&](FLinearColor C, FLinearColor O, float W) {
        return Round ? Capsule(C, O, W) : FSlateRoundedBoxBrush(C, Radius, O, W);
    };
    return FButtonStyle()
        .SetNormal(Box(Fill, Outline, Width))
        .SetHovered(Box(Hover, Accent, 1.5f))
        .SetPressed(Box(Press, AccentDeep, 1.5f))
        .SetDisabled(Box(SurfaceRaised, FLinearColor::Transparent, 0.f))
        .SetNormalForeground(Text)
        .SetHoveredForeground(Text)
        .SetPressedForeground(Text)
        .SetDisabledForeground(Muted)
        .SetNormalPadding(FMargin(0))
        .SetPressedPadding(FMargin(0));
}
inline const FButtonStyle &EditorButtonStyle()
{
    static FButtonStyle Style = MakeButton(FieldBackground, AccentSoft, Color(TEXT("C6DDF6")), Ink, 8.f, Line);
    return Style;
}
inline const FButtonStyle &PrimaryButtonStyle()
{
    static FButtonStyle Style = MakeButton(Accent, Color(TEXT("4A98E6")), AccentDeep, OnAccent, 8.f);
    return Style;
}
inline const FButtonStyle &ConfirmButtonStyle()
{
    static FButtonStyle Style = MakeButton(Confirm, Color(TEXT("4CC27E")), Color(TEXT("27985A")), OnAccent, 0.f);
    return Style;
}
inline const FButtonStyle &DangerButtonStyle()
{
    static FButtonStyle Style = MakeButton(FieldBackground, Color(TEXT("FBE3E2")), Color(TEXT("F5C9C7")), Danger, 8.f,
                                           Color(TEXT("F0B9B7")));
    return Style;
}
// Round icon buttons (toolbar) and catalog tiles; selection is drawn by the caller as a tint.
inline const FButtonStyle &RoundButtonStyle()
{
    static FButtonStyle Style = MakeButton(FieldBackground, AccentSoft, Color(TEXT("C6DDF6")), Ink, 0.f, Line);
    return Style;
}
inline const FButtonStyle &TileButtonStyle()
{
    static FButtonStyle Style = MakeButton(FieldBackground, AccentSoft, Color(TEXT("C6DDF6")), Ink, 12.f, Line);
    return Style;
}
inline const FCheckBoxStyle &PlainToggleStyle()
{
    static FCheckBoxStyle Style = []() {
        FCheckBoxStyle S = FCoreStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ToggleButtonCheckbox");
        const FSlateNoResource None;
        S.SetCheckBoxType(ESlateCheckBoxType::ToggleButton)
            .SetUncheckedImage(None)
            .SetUncheckedHoveredImage(None)
            .SetUncheckedPressedImage(None)
            .SetCheckedImage(None)
            .SetCheckedHoveredImage(None)
            .SetCheckedPressedImage(None)
            .SetPadding(FMargin(0));
        return S;
    }();
    return Style;
}
inline const FSpinBoxStyle &EditorSpinStyle()
{
    static FSpinBoxStyle Style = FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox");
    static bool Ready = false;
    if (!Ready)
    {
        Style.SetBackgroundBrush(FSlateRoundedBoxBrush(FieldBackground, 8.f, Line, 1.f))
            .SetHoveredBackgroundBrush(FSlateRoundedBoxBrush(FieldBackground, 8.f, Accent, 1.5f))
            .SetActiveFillBrush(FSlateRoundedBoxBrush(AccentSoft, 8.f, Accent, 1.5f))
            .SetInactiveFillBrush(FSlateRoundedBoxBrush(FLinearColor::Transparent, 8.f))
            .SetForegroundColor(Ink);
        Ready = true;
    }
    return Style;
}
inline const FEditableTextBoxStyle &EditorTextBoxStyle()
{
    static FEditableTextBoxStyle Style =
        FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
    static bool Ready = false;
    if (!Ready)
    {
        Style.SetBackgroundImageNormal(FSlateRoundedBoxBrush(FieldBackground, 8.f, Line, 1.f))
            .SetBackgroundImageHovered(FSlateRoundedBoxBrush(FieldBackground, 8.f, Accent, 1.5f))
            .SetBackgroundImageFocused(FSlateRoundedBoxBrush(FieldBackground, 8.f, Accent, 2.f))
            .SetBackgroundImageReadOnly(FSlateRoundedBoxBrush(SurfaceRaised, 8.f, Line, 1.f))
            .SetPadding(FMargin(12, 10))
            .SetTextStyle(FTextBlockStyle().SetFont(Font()).SetColorAndOpacity(Ink))
            .SetForegroundColor(Ink)
            .SetFocusedForegroundColor(Ink)
            .SetReadOnlyForegroundColor(Muted);
        Ready = true;
    }
    return Style;
}
inline TSharedRef<SWidget> MenuSurface(TSharedRef<SWidget> Content)
{
    return SNew(SBorder).BorderImage(CardBrush()).BorderBackgroundColor(FLinearColor::White).Padding(8)[Content];
}
// Shared label/button factories. The three editor-adjacent widgets previously each
// carried private Text/Button variants with different padding, fonts and enabled
// support, which is why call sites fell back to hand-rolled SNew(STextBlock) chains.
// ColorArg=nullptr: Ink, or Muted at sizes <= 10 (the editor's Text() rule).
inline TSharedRef<STextBlock> Label(const FString &Text, int32 Size = 12, const FLinearColor *ColorArg = nullptr,
                                    bool bStrong = false, bool bWrap = false, float WrapWidth = 0.f)
{
    auto Block = SNew(STextBlock)
                     .Font(Font(Size, bStrong))
                     .ColorAndOpacity(ColorArg ? *ColorArg : (Size <= 10 ? Muted : Ink))
                     .Text(FText::FromString(Text));
    if (WrapWidth > 0.f)
        Block->SetWrapTextAt(WrapWidth);
    else if (bWrap)
        Block->SetAutoWrapText(true);
    return Block;
}
// Getter returns the plain string; callers previously wrote
// .Text_Lambda([]() { return FText::FromString(X); }) by hand at every site.
inline TSharedRef<STextBlock> LabelLambda(TFunction<FString()> Getter, int32 Size = 12,
                                          const FLinearColor *ColorArg = nullptr, bool bStrong = false,
                                          bool bWrap = false, float WrapWidth = 0.f)
{
    auto Block = SNew(STextBlock)
                     .Font(Font(Size, bStrong))
                     .ColorAndOpacity(ColorArg ? *ColorArg : (Size <= 10 ? Muted : Ink))
                     .Text_Lambda([Getter]() { return FText::FromString(Getter()); });
    if (WrapWidth > 0.f)
        Block->SetWrapTextAt(WrapWidth);
    else if (bWrap)
        Block->SetAutoWrapText(true);
    return Block;
}
// Value-color overloads for call sites whose color is a computed temporary.
inline TSharedRef<STextBlock> Label(const FString &Text, int32 Size, FLinearColor ColorValue, bool bStrong = false,
                                    bool bWrap = false, float WrapWidth = 0.f)
{
    return Label(Text, Size, &ColorValue, bStrong, bWrap, WrapWidth);
}
inline TSharedRef<STextBlock> LabelLambda(TFunction<FString()> Getter, int32 Size, FLinearColor ColorValue,
                                          bool bStrong = false, bool bWrap = false, float WrapWidth = 0.f)
{
    return LabelLambda(Getter, Size, &ColorValue, bStrong, bWrap, WrapWidth);
}
struct FUiButtonOptions
{
    const FButtonStyle *Style = nullptr; // nullptr: EditorButtonStyle
    TFunction<bool()> Enabled;           // empty: always enabled
    FString Hint;
    FMargin Padding = FMargin(12, 8);
    int32 FontSize = 11;
    bool bStrongText = true;
    const FLinearColor *TextColor = nullptr; // nullptr: the button style's foreground
};
inline TSharedRef<SButton> UiButton(const FString &LabelText, TFunction<void()> Action,
                                    const FUiButtonOptions &Opt = FUiButtonOptions())
{
    auto TextBlock = SNew(STextBlock)
                         .Font(Font(Opt.FontSize, Opt.bStrongText))
                         .ColorAndOpacity(Opt.TextColor ? FSlateColor(*Opt.TextColor) : FSlateColor::UseForeground())
                         .Text(FText::FromString(LabelText));
    return SNew(SButton)
        .ButtonStyle(Opt.Style ? Opt.Style : &EditorButtonStyle())
        .IsFocusable(false)
        .ContentPadding(Opt.Padding)
        .ToolTipText(FText::FromString(Opt.Hint))
        .IsEnabled_Lambda([Enabled = Opt.Enabled]() { return !Enabled || Enabled(); })
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[TextBlock];
}
} // namespace YohakuUI
