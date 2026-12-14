#pragma once
#include "CoreMinimal.h"
#include "Arrangement.h"
#include "FurnitureProfile.h"
#include "SceneDocument.h"

// ADR-046 section 3: the look of one arrangement (M1..M11), the comfort gate C, the look S and the rank J = S + 0.3 C + T.
// tools/style_metrics.py computes the same numbers from the dump of the real-layout test with the same formulas (+-0.02 is a match), so a
// change here needs the same change there.
namespace Yohaku
{
constexpr int32 StyleMetricCount = 11;
// What the metrics read of one room with its furniture: the same values the real-layout test writes into its dump.
struct FStyleItem
{
    EFurnitureCategory Cat = EFurnitureCategory::Other;
    FVector2D C = FVector2D::ZeroVector;
    double Yaw = 0, SX = 0, SY = 0, H = 0, Base = 0;
    bool bFrontPositiveY = true, bLocked = false;
    TArray<FVector4> Labs;        // L, a, b, share (as in the furniture information)
    TMap<FString, double> Tastes; // taste word -> confidence
};
struct FStyleOpening
{
    FVector2D C = FVector2D::ZeroVector, N = FVector2D::ZeroVector, T = FVector2D::ZeroVector; // centre on the outline, into the room, along the wall
    double W = 0;
    bool bOpenable = true, bExit = false;
};
struct FStyleLight
{
    FVector2D C = FVector2D::ZeroVector;
    bool bPendant = false, bCeiling = false;
};
struct FStyleScene
{
    TArray<FVector2D> Polygon;
    TArray<bool> Built;
    double Height = 2400;
    TArray<FStyleOpening> Doors, Windows;
    TArray<FStyleItem> Items; // the room's items in the order of the scene
    TArray<FStyleLight> Lights;
    bool bFloorLab = false, bFloorWood = false;
    FVector FloorLab = FVector::ZeroVector;
    TArray<FVector4> Walls; // per built wall: L, a, b, length (mm)
};
struct FStyleScore
{
    double M[StyleMetricCount] = {0};
    bool bHas[StyleMetricCount] = {false};
    double S = 0.5, C = 1, T = 0, J = 0;
    FString Target;
};
YOHAKUCORE_API FStyleScene MakeStyleScene(const FScene &Scene, const FRoom &Room, const FFurnitureProfiles *Profiles);
// The primary style (natural_nordic, minimal, japanese) nearest to the tastes of the furniture, weighted by their look; natural_nordic when unknown.
YOHAKUCORE_API FString StyleTargetOf(const FStyleScene &Scene);
// bSelect: the weights and the rules of "家具も選ぶ". Target empty: StyleTargetOf(Scene). Rules: the plan's breakdown (with Weight filled in).
YOHAKUCORE_API FStyleScore ScoreStyle(const FStyleScene &Scene, bool bSelect, const FString &Target, const TArray<FRuleScore> &Rules);
YOHAKUCORE_API double StyleMetricWeight(int32 Metric, bool bSelect);
YOHAKUCORE_API FString StyleMetricPhrase(int32 Metric); // e.g. "左右の重さがつり合っています"
YOHAKUCORE_API void SetPlanStyle(FArrangePlan &Plan, const FStyleScore &Score);
// The look of a plan of Scene with the furniture and the lights where the plan puts them (the plan's pieces taken out are left out): S, C, J and
// M1..M11 into the plan. Its layout type is not read here (only the planner knows the groups).
YOHAKUCORE_API void JudgePlanStyle(const FScene &Scene, const FRoom &Room, const FFurnitureProfiles *Profiles, bool bSelect, const FString &Target,
                                   FArrangePlan &Plan);
// C, T and J once more from the plan's breakdown (after rows of it were replaced), S and the metrics kept; nothing when the plan has no look yet.
YOHAKUCORE_API void RescorePlanStyle(FArrangePlan &Plan, bool bSelect);
} // namespace Yohaku
