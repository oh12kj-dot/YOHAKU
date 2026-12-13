#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
class ARoomController;
class SRoomEditor : public SCompoundWidget
{
  public:
    SLATE_BEGIN_ARGS(SRoomEditor)
    {
    }
    SLATE_ARGUMENT(TWeakObjectPtr<ARoomController>, Controller) SLATE_END_ARGS() void Construct(const FArguments &Args);
    FBox2D CameraCanvasRect() const;
    void RefreshModelCatalog();
    // The in-app product browser lives only while it is open (Chromium is not started otherwise).
    void ShowProductBrowser(const FString &Url);
    void HideProductBrowser();
    TSharedPtr<class SProductBrowser> ProductBrowser() const { return Browser; }
    virtual int32 OnPaint(const FPaintArgs &, const FGeometry &, const FSlateRect &, FSlateWindowElementList &, int32,
                          const FWidgetStyle &, bool) const override;

  private:
    TWeakObjectPtr<ARoomController> Controller;
    void PaintGuides(const FGeometry &, FSlateWindowElementList &, int32 Layer, TFunctionRef<bool(FVector2D, FVector2f &)> Project,
                     TFunctionRef<void(const TArray<FVector2D> &, FLinearColor, bool)> Draw) const;
    TSharedPtr<class SWrapBox> FurnitureWrap, TextModelWrap;
    // Top-centre generation cards, measured so the failure card stacks below them.
    TSharedPtr<class SBox> ProgressCard, ReadyCard, BrowserHost;
    TSharedPtr<class SProductBrowser> Browser;
    // おすすめ配置 (ADR-044 section 11, 2-2): the rule settings screen scrolls to the rule it was opened for.
    TSharedPtr<class SScrollBox> ArrangeRulesScroll;
    TMap<FString, TSharedPtr<class SWidget>> ArrangeRuleRows;
    EActiveTimerReturnType PollArrangement(double, float);
    int32 Category = 0, BuildTab = 0, FurnitureTab = 0; // FurnitureTab: 0 products/own, 1 generated from words
    bool bCatalogOpen = true, bFloorPalette = true, bShowWarnings = false;
    void ChooseCategory(int32);
    bool InspectorVisible() const;
    TSharedRef<SWidget> CategoryButton(int32 Index, bool Compact);
    TSharedRef<SWidget> BuildRoomInspector();
    TSharedRef<SWidget> BuildFurnitureInspector();
    TSharedRef<SWidget> BuildOpeningInspector();
    TSharedRef<SWidget> BuildColumnInspector();
    TSharedRef<SWidget> BuildLightInspector();
    TSharedRef<SWidget> BuildWarnings();
    TSharedRef<SWidget> BuildTopLeftBar();
    TSharedRef<SWidget> BuildTopRightBar();
    TSharedRef<SWidget> BuildBottomDock();
    TSharedRef<SWidget> BuildCompactDock();
    TSharedRef<SWidget> BuildInspectorCard();
    TSharedRef<SWidget> BuildChrome(TSharedRef<SWidget> Left, TSharedRef<SWidget> Right, TSharedRef<SWidget> Dock,
                                    TSharedRef<SWidget> CompactDock, TSharedRef<SWidget> Context);
    TSharedRef<SWidget> BuildCatalog(int32);
};
