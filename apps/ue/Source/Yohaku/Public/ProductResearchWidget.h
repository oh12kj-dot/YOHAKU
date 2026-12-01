#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "UObject/StrongObjectPtr.h"
#include "Styling/SlateBrush.h"
class FProductResearch;
using FProductResearchPtr = TSharedPtr<FProductResearch, ESPMode::ThreadSafe>;
class SProductResearch : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SProductResearch) {}
    SLATE_ARGUMENT(FProductResearchPtr, Research)
    SLATE_EVENT(FSimpleDelegate, OnClose)
    SLATE_EVENT(FSimpleDelegate, OnPlaceStudy)
    // Opens the in-app browser at a URL (empty: the browser's start page).
    DECLARE_DELEGATE_OneParam(FOnOpenBrowser, const FString &);
    SLATE_EVENT(FOnOpenBrowser, OnOpenBrowser)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args);
    virtual void Tick(const FGeometry&,double,float) override;
    virtual bool SupportsKeyboardFocus() const override { return true; }
    virtual FReply OnMouseButtonDown(const FGeometry &, const FPointerEvent &) override;
    virtual FReply OnMouseButtonUp(const FGeometry &, const FPointerEvent &) override { return FReply::Handled(); }
    virtual FReply OnMouseWheel(const FGeometry &, const FPointerEvent &) override { return FReply::Handled(); }
    virtual FReply OnKeyDown(const FGeometry &, const FKeyEvent &) override;

  private:
    FProductResearchPtr Research;
    FSimpleDelegate CloseAction;
    TStrongObjectPtr<UObject> ReferenceTexture;
    FSlateBrush ReferenceBrush;
    FString ReferenceId, ReferenceError;
    TSharedPtr<class SVerticalBox> QueueRows;
    TSharedPtr<class SVerticalBox> PhotoUseRows;
    TArray<TStrongObjectPtr<UObject>> PhotoUseTextures;
    TArray<TSharedPtr<FSlateBrush>> PhotoUseBrushes;
    uint64 QueueRevision = MAX_uint64;
};
