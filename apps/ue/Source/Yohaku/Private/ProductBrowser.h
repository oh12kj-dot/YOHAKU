#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
class FProductResearch;
class SWebBrowser;
class SEditableTextBox;
using FProductBrowserResearch = TSharedPtr<FProductResearch, ESPMode::ThreadSafe>;
// A browser inside YOHAKU for FLYMEe and unico only. The user opens a product page like in any browser and
// adds it: FLYMEe goes through the normal product fetch; unico (which refuses non-browser clients) is read from
// the page the browser loaded. Other sites are not opened.
class SProductBrowser : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SProductBrowser) {}
    SLATE_ARGUMENT(FProductBrowserResearch, Research)
    SLATE_ARGUMENT(FString, InitialUrl)
    SLATE_EVENT(FSimpleDelegate, OnClose)
    // A product was handed to the research panel (fetching or read).
    SLATE_EVENT(FSimpleDelegate, OnImported)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args);
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnMouseButtonDown(const FGeometry &, const FPointerEvent &) override { return FReply::Handled(); }
    virtual FReply OnMouseWheel(const FGeometry &, const FPointerEvent &) override { return FReply::Handled(); }
    // Hosts the browser may show as a page (https only).
    static bool AllowedPage(const FString &Url);
    // For the browser smoke test and status display.
    bool IsPageLoaded() const { return bLoaded; }
    bool CanImport() const;
    bool IsReading() const { return bReading; }
    void ImportNow() { Import(); }
    const FString &LastStatus() const { return Status; }
    const FString &PageUrl() const { return CurrentUrl; }

  private:
    void Go(const FString &Url);
    void Import();
    TSharedPtr<FProductResearch, ESPMode::ThreadSafe> Research;
    TSharedPtr<SWebBrowser> Browser;
    TSharedPtr<SEditableTextBox> Address;
    FSimpleDelegate CloseAction, ImportedAction;
    FString CurrentUrl, Status;
    bool bReading = false, bLoaded = false;
};
