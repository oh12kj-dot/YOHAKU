#pragma once
#include "ArrangementRules.h"
#include "FurnitureProfile.h"
#include "SceneDocument.h"

// ADR-044 section 11, part 2-1: the "今ある家具" mode of the arrangement recommendation. A pure function of the scene,
// the furniture profiles and the rule settings; no screen, no AI, no file access. One room at a time: the unlocked
// furniture of that room is moved and turned, everything else (locked furniture, columns, doors, windows, lights) stays.
namespace Yohaku
{
enum class ERuleState : uint8
{
    Scored,    // counted in the total
    Off,       // the user switched the rule off ("オフ")
    Unchanged, // not changed by moving furniture around ("このモードでは変わりません")
    NoTarget   // on, but the room has nothing it applies to (no door, no TV, ...): 0 points
};
struct FRuleScore
{
    FString Key;
    ERuleState State = ERuleState::Off;
    double Points = 0; // 0 unless Scored; the Points of all rules add up to the plan's Total
};
struct FArrangePlan
{
    // Every moved item (the unlocked furniture and the items stacked on it) with its new X, Z, Yaw. RoomId is the room's.
    TArray<FItem> Poses;
    double Total = 0;
    TArray<FRuleScore> Breakdown; // one row per rule of ADR-044 section 2.1, in table order
    FString Reason;               // one sentence made from the top rows of the breakdown
    TArray<FString> Notes;        // e.g. "家具の情報がありません: <name>"
    // ADR-044 section 12: the lights of the room after the plan. ChangedLights are existing lights with their new state (position,
    // colour temperature, pendant length), AddedLights are new ones (at most one). Both are empty when lights are not proposed.
    TArray<FLight> ChangedLights;
    TArray<FLight> AddedLights;
    // The room's lights as the plan leaves them (for the picture of the plan and for the breakdown of the lighting rules).
    TArray<FLight> RoomLights;
    FString LightSummary; // e.g. "照明: ペンダントをテーブルの真上へ、色温度を2灯変更"; empty when nothing changes
};
struct FArrangeOptions
{
    uint32 Seed = 1;       // the same seed gives the same plans
    int32 Restarts = 0;    // 0 = chosen from the number of movable furniture
    int32 Iterations = 0;  // per restart; 0 = chosen from the number of movable furniture
    // Section 12 ("照明も提案する"): also propose the lights of the room (colour temperature by use, the pendant over the dining table,
    // a light that washes a wall) and score the three lighting rules. false: furniture only, exactly the result of stage 2.
    bool bLights = false;
};
struct FArrangeResult
{
    bool bOk = false;       // false: the room is unknown or has nothing movable (Message says why)
    FString Message;
    TArray<FGuid> MovableItemIds; // the items that are moved (base items; stacked ones follow them)
    int32 FixedItemCount = 0;     // locked or unsupported-stack items kept as obstacles
    FArrangePlan Current;         // the present arrangement scored the same way
    bool bCurrentValid = false;   // the present arrangement satisfies the must-keep conditions of section 3
    TArray<FArrangePlan> Plans;   // best first, mutually different (mean movement of the furniture differs by 500mm or more)
    TArray<FString> Notes;
    int32 Evaluations = 0;
    FString Diagnostics; // for logs and tests: how many valid candidates were found and why candidates were refused
};

// Direction (unit, in scene X/Z) the front of an item faces: the item's local +Y (photo models) or -Y (text models) mapped through Yaw
// exactly as Footprint() maps it.
YOHAKUCORE_API FVector2D FurnitureFront(const FItem &Item, bool bFrontPositiveY);
YOHAKUCORE_API FArrangeResult ArrangeRoom(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles,
                                          const FArrangementSettings &Settings, const FArrangeOptions &Options = FArrangeOptions());
// The edit that applies a plan: ArrangeFurniture with the plan's poses and light changes.
YOHAKUCORE_API FEdit ArrangementEdit(const FArrangePlan &Plan);
// The scene with the plan's light changes (not the furniture poses) applied: what the 3D preview shows for the lights.
YOHAKUCORE_API void ApplyArrangementLights(FScene &Scene, const FArrangePlan &Plan);
// The wall-washing light of section 12 is "within 600mm of a wall": distance from a point of the room to the nearest wall face (mm).
constexpr double ArrangeWallLightReachMm = 600.0;
} // namespace Yohaku
