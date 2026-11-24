#pragma once
#include "CoreMinimal.h"
#include "SceneDocument.h"
#include "Widgets/SLeafWidget.h"
namespace Yohaku
{
struct FThumbnailTriangle
{
    FVector2f Points[3];
    FColor Color;
};
// Front-right, slightly-above view of a text-generated model's parts, drawn back to front with flat shading.
// Points are normalized: the drawing is centred in [0,1]^2 (y down) and its larger side spans 1.
TArray<FThumbnailTriangle> TextModelThumbnail(const FAsset &);
}
class STextModelThumbnail : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(STextModelThumbnail)
    {
    }
    SLATE_ARGUMENT(Yohaku::FAsset, Asset)
    SLATE_END_ARGS()
    void Construct(const FArguments &Args) { Triangles = Yohaku::TextModelThumbnail(Args._Asset); }
    virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(64, 64); }
    virtual int32 OnPaint(const FPaintArgs &, const FGeometry &, const FSlateRect &, FSlateWindowElementList &, int32,
                          const FWidgetStyle &, bool) const override;

  private:
    TArray<Yohaku::FThumbnailTriangle> Triangles;
};
