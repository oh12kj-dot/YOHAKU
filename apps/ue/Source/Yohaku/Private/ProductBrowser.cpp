#include "ProductBrowser.h"
#include "ProductResearch.h"
#include "ProductSource.h"
#include "RoomEditorStyle.h"
#include "AppLog.h"
#include "Async/Async.h"
#include "SWebBrowser.h"
#include "IWebBrowserWindow.h"
#include "Internationalization/Regex.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
const TCHAR *const FlymeeHome = TEXT("https://flymee.jp/");
const TCHAR *const UnicoHome = TEXT("https://www.unico-fan.co.jp/");
TSharedRef<SWidget> BarButton(const FString &Label, TFunction<void()> Action, TFunction<bool()> Enabled, bool bPrimary = false,
                              const FString &Hint = FString())
{
    return SNew(SButton)
        .ButtonStyle(bPrimary ? &YohakuUI::PrimaryButtonStyle() : &YohakuUI::EditorButtonStyle())
        .IsFocusable(false)
        .ContentPadding(FMargin(10, 6))
        .ToolTipText(FText::FromString(Hint))
        .IsEnabled_Lambda([Enabled]() { return Enabled(); })
        .OnClicked_Lambda([Action]() {
            Action();
            return FReply::Handled();
        })[SNew(STextBlock).Font(YohakuUI::Font(11, bPrimary)).ColorAndOpacity(bPrimary ? FSlateColor::UseForeground() : FSlateColor(YohakuUI::Ink))
               .Text(FText::FromString(Label))];
}
} // namespace

bool SProductBrowser::AllowedPage(const FString &Url)
{
    if (Url.Len() > 4096)
        return false;
    FRegexMatcher M(FRegexPattern(TEXT("^https://(?:www[.])?(?:flymee[.]jp|unico-fan[.]co[.]jp)(?:[/?#].*)?$")), Url);
    return (M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == Url.Len()) || Url == TEXT("about:blank");
}

void SProductBrowser::Construct(const FArguments &Args)
{
    Research = Args._Research;
    CloseAction = Args._OnClose;
    ImportedAction = Args._OnImported;
    CurrentUrl = AllowedPage(Args._InitialUrl) ? Args._InitialUrl : FString(FlymeeHome);
    auto CanImport = [this]() { return this->CanImport(); };
    ChildSlot
        [SNew(SBorder)
             .BorderImage(YohakuUI::PanelBrush())
             .BorderBackgroundColor(YohakuUI::Paper)
             .Padding(14)
                 [SNew(SVerticalBox) +
                  SVerticalBox::Slot().AutoHeight()
                      [SNew(SHorizontalBox) +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[BarButton(
                           TEXT("←"), [this]() { if (Browser) Browser->GoBack(); }, [this]() { return Browser && Browser->CanGoBack(); }, false, TEXT("戻る"))] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[BarButton(
                           TEXT("→"), [this]() { if (Browser) Browser->GoForward(); }, [this]() { return Browser && Browser->CanGoForward(); }, false, TEXT("進む"))] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[BarButton(
                           TEXT("再読み込み"), [this]() { if (Browser) Browser->Reload(); }, []() { return true; })] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[BarButton(
                           TEXT("FLYMEe"), [this]() { Go(FlymeeHome); }, []() { return true; }, false, TEXT("FLYMEeのトップを開く"))] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[BarButton(
                           TEXT("unico"), [this]() { Go(UnicoHome); }, []() { return true; }, false, TEXT("unicoのトップを開く"))] +
                       SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(0, 0, 10, 0)
                           [SAssignNew(Address, SEditableTextBox)
                                .Style(&YohakuUI::EditorTextBoxStyle())
                                .Font(YohakuUI::Font(11))
                                .Text_Lambda([this]() { return FText::FromString(CurrentUrl); })
                                .HintText(FText::FromString(TEXT("FLYMEe・unicoのページのURL")))
                                .OnTextCommitted_Lambda([this](const FText &T, ETextCommit::Type Type) {
                                    if (Type == ETextCommit::OnEnter) Go(T.ToString().TrimStartAndEnd());
                                })] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[BarButton(
                           TEXT("この商品を追加"), [this]() { Import(); }, CanImport, true,
                           TEXT("表示している商品ページから寸法・色・写真を読み取り、商品の画面に追加します"))] +
                       SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[BarButton(
                           TEXT("閉じる"), [this]() { CloseAction.ExecuteIfBound(); }, []() { return true; })]] +
                  SVerticalBox::Slot().AutoHeight().Padding(2, 8)
                      [SNew(STextBlock).Font(YohakuUI::Font(10)).ColorAndOpacity(YohakuUI::Muted).AutoWrapText(true).Text_Lambda([this, CanImport]() {
                          if (!Status.IsEmpty()) return FText::FromString(Status);
                          return FText::FromString(CanImport()
                              ? TEXT("商品ページです。「この商品を追加」で寸法・色・写真を読み取ります。")
                              : TEXT("FLYMEeかunicoで家具を探し、商品ページを開いてください。このブラウザでは2つのサイトだけを開けます。"));
                      })] +
                  SVerticalBox::Slot().FillHeight(1)
                      [SAssignNew(Browser, SWebBrowser)
                           .InitialURL(CurrentUrl)
                           .ShowControls(false)
                           .ShowAddressBar(false)
                           .ShowErrorMessage(true)
                           .BrowserFrameRate(30)
                           .OnUrlChanged_Lambda([this](const FText &Url) {
                               CurrentUrl = Url.ToString();
                               Status.Reset();
                           })
                           .OnLoadStarted_Lambda([this]() { bLoaded = false; })
                           .OnLoadCompleted_Lambda([this]() { bLoaded = true; })
                           .OnBeforeNavigation_Lambda([this](const FString &Url, const FWebNavigationRequest &Request) {
                               // Only the page itself is limited; images, fonts and embedded frames load as usual.
                               if (!Request.bIsMainFrame || AllowedPage(Url))
                                   return false;
                               Status = TEXT("このブラウザではFLYMEeとunicoのページだけを開けます。ほかのサイトは普段のブラウザでご覧ください。");
                               return true;
                           })
                           .OnBeforePopup_Lambda([this](FString Url, FString) {
                               // No extra windows: an allowed link opens here, anything else is ignored.
                               if (AllowedPage(Url) && Browser)
                                   Browser->LoadURL(Url);
                               return true;
                           })]]];
}

bool SProductBrowser::CanImport() const
{
    FString Canonical, Error;
    return !bReading && Research.IsValid() && !Research->IsFetching() && Yohaku::ValidateProductUrl(CurrentUrl, Canonical, Error);
}
void SProductBrowser::Go(const FString &Url)
{
    if (!Browser)
        return;
    FString Target = Url;
    if (!Target.StartsWith(TEXT("http")))
        Target = TEXT("https://") + Target;
    if (!AllowedPage(Target))
    {
        Status = TEXT("このブラウザではFLYMEeとunicoのページだけを開けます。");
        return;
    }
    Status.Reset();
    Browser->LoadURL(Target);
}

void SProductBrowser::Import()
{
    FString Canonical, Error;
    if (!Research.IsValid() || !Yohaku::ValidateProductUrl(CurrentUrl, Canonical, Error))
    {
        Status = Error;
        return;
    }
    if (!Yohaku::IsUnicoProductUrl(Canonical))
    {
        // FLYMEe accepts the app's own request: the proven fetch path with its checks and limits.
        Research->SetInput(Canonical);
        Research->Start();
        YohakuLog::Write(TEXT("browser"), TEXT("商品を追加（FLYMEe）: ") + Canonical);
        ImportedAction.ExecuteIfBound();
        return;
    }
    bReading = true;
    Status = TEXT("商品ページを読み取っています…");
    const FString RequestedUrl = CurrentUrl;
    const TWeakPtr<SWidget> Weak = AsShared();
    Browser->GetSource([Weak, this, Canonical, RequestedUrl](const FString &Source) {
        AsyncTask(ENamedThreads::GameThread, [Weak, this, Canonical, RequestedUrl, Source]() {
            if (!Weak.IsValid())
                return;
            bReading = false;
            if (CurrentUrl != RequestedUrl)
            {
                Status = TEXT("表示する仕様が変わりました。もう一度この商品を追加してください。");
                return;
            }
            FString Message;
            if (!Research->ImportPage(RequestedUrl, Source, Message))
            {
                Status = Message;
                YohakuLog::Write(TEXT("browser"), TEXT("商品を追加できません（unico）: ") + Canonical + TEXT("\n") + Message);
                return;
            }
            YohakuLog::Write(TEXT("browser"), TEXT("商品を追加（unico）: ") + Canonical);
            ImportedAction.ExecuteIfBound();
        });
    });
}
