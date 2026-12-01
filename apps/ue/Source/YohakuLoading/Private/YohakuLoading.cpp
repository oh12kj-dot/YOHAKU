#include "Brushes/SlateDynamicImageBrush.h"
#include "Fonts/CompositeFont.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "MoviePlayer.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

class FYohakuLoadingModule : public IModuleInterface
{
    void StartupModule() override
    {
        if (!IsMoviePlayerEnabled() || FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("NoSplash")))
            return;
        if (auto *Player = GetMoviePlayer())
            PrepareHandle = Player->OnPrepareLoadingScreen().AddRaw(this, &FYohakuLoadingModule::PrepareLoadingScreen);
    }

    void ShutdownModule() override
    {
        if (auto *Player = GetMoviePlayer(); Player && PrepareHandle.IsValid())
            Player->OnPrepareLoadingScreen().Remove(PrepareHandle);
    }

    void PrepareLoadingScreen()
    {
        // MoviePlayer paints in the engine's game window and hands that same window to the editor.
        const FString Content = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
        const FString Path = Content / TEXT("Splash/Loading.jpg");
        if (!IFileManager::Get().FileExists(*Path))
            return;
        if (!Artwork)
            Artwork = MakeShared<FSlateDynamicImageBrush>(FName(*Path), FVector2D(960, 640));

        const FLinearColor Ink = FLinearColor::FromSRGBColor(FColor(34, 41, 32));
        auto Fonts = MakeShared<FCompositeFont>();
        for (const TCHAR *Weight : {TEXT("Regular"), TEXT("SemiBold")})
            Fonts->DefaultTypeface.Fonts.Emplace(FName(Weight),
                Content / TEXT("Slate/Fonts") / (FString(TEXT("NotoSansJP-")) + Weight + TEXT(".ttf")),
                EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
        const auto Bold = [&Fonts](int32 Size) { return FSlateFontInfo(Fonts, Size, FName(TEXT("SemiBold"))); };
        FLoadingScreenAttributes Screen;
        Screen.WidgetLoadingScreen = SNew(SOverlay).Clipping(EWidgetClipping::ClipToBoundsAlways) +
            SOverlay::Slot()
            [SNew(SScaleBox).Stretch(EStretch::ScaleToFill).HAlign(HAlign_Left).VAlign(VAlign_Center)
                [SNew(SImage).Image(Artwork.Get())]] +
            SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(56, 20)
            [SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
                [SNew(SVerticalBox) +
                 SVerticalBox::Slot().AutoHeight()
                     [SNew(STextBlock).Text(NSLOCTEXT("YohakuLoading", "TitleJa", "余白"))
                         .Font(Bold(24)).ColorAndOpacity(Ink)] +
                 SVerticalBox::Slot().AutoHeight()
                     [SNew(STextBlock).Text(NSLOCTEXT("YohakuLoading", "Title", "YOHAKU"))
                         .Font(Bold(60)).ColorAndOpacity(Ink)] +
                 SVerticalBox::Slot().AutoHeight().Padding(0, 24, 0, 0)
                     [SNew(SHorizontalBox) +
                      SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                          [SNew(SCircularThrobber).Radius(7).NumPieces(6).ColorAndOpacity(Ink)] +
                      SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                          [SNew(STextBlock).Text(NSLOCTEXT("YohakuLoading", "Loading", "エディタを読み込んでいます"))
                              .Font(FSlateFontInfo(Fonts, 15, FName(TEXT("Regular")))).ColorAndOpacity(Ink)]]]];
        GetMoviePlayer()->SetupLoadingScreen(Screen);
    }

    FDelegateHandle PrepareHandle;
    TSharedPtr<FSlateDynamicImageBrush> Artwork;
};

IMPLEMENT_MODULE(FYohakuLoadingModule, YohakuLoading)
