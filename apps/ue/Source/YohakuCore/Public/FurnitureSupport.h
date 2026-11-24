#pragma once
#include "SceneDocument.h"
namespace Yohaku
{
YOHAKUCORE_API bool FurnitureSupports(const FScene &, const FItem &Support, const FItem &Upper, const FAsset &UpperAsset);
YOHAKUCORE_API bool PreservesFurnitureSupport(const FScene &Before, const FScene &After, FString &Error);
YOHAKUCORE_API bool PickFurnitureTop(const FScene &, const FItem &Moving, FVector RayOriginMm, FVector RayDirection,
                                    FVector2D &Position, double &Height, FString &Name);
}
