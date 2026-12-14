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
    // ADR-044 section 14: the points before the weight and the learned multiplier (10 x Q; 0 unless Scored). The learning compares these.
    double Raw = 0;
    // ADR-046: the weight the rule had (weight x learned multiplier) when the plan was made; the comfort gate C averages with it.
    double Weight = 0;
};
// ADR-044 section 13 ("家具も選ぶ"): the use of a room, the user's choice per piece of furniture / per model, and the three kinds of set.
enum class EUseChoice : uint8 { Auto, Must, Never }; // おまかせ, 必ず使う, 使わない
enum class ERoomUse : uint8 { Living, Bedroom, Work, Dining, LivingDining }; // LivingDining: リビングダイニング (the slots of both, the shared storage slot once)
enum class ESetType : uint8 { None, Align, OneOff, Mix }; // 型なし, 揃える, 1点外し, ミックス
YOHAKUCORE_API FString RoomUseName(ERoomUse Use);
YOHAKUCORE_API FString SetTypeName(ESetType Type);
struct FUseChoices
{
    TMap<FGuid, EUseChoice> Items;    // furniture of the layout (by item id)
    TMap<FString, EUseChoice> Models; // library models (by asset id)
    EUseChoice OfItem(const FGuid &Id) const { const EUseChoice *C = Items.Find(Id); return C ? *C : EUseChoice::Auto; }
    EUseChoice OfModel(const FString &Id) const { const EUseChoice *C = Models.Find(Id); return C ? *C : EUseChoice::Auto; }
};
struct FRemovedItem
{
    FGuid ItemId;
    FString Name;
    FString Reason; // one of the reasons of section 13: 枠を超える / 役割が重なる / 色が合わない / 床の1/3を超える / 通路や窓をふさぐ / 載っている台を外す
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
    // ADR-044 section 13 ("家具も選ぶ" mode; empty in the other mode): furniture the plan adds from the library (with its place), the assets of
    // those that the layout does not hold yet, and the furniture it takes out of the room (it stays in the library).
    TArray<FItem> AddedItems;
    TArray<FString> AddedNames; // parallel to AddedItems
    TArray<FAsset> AddedAssets;
    TArray<FGuid> RemovedItemIds;
    TArray<FRemovedItem> Removed; // the removed pieces that were chosen (not the ones that go with a removed base), with the reason
    ESetType Type = ESetType::None;
    FString TypeName;
    bool bSelect = false;
    // ADR-044 section 14 ("家具も選ぶ" mode; empty in the other): the values of the plan's furniture set for the learned taste features, in the order of
    // TasteFeatureNames(). The learning compares them between plans.
    TArray<double> Features;
    // 2026-12-13 (small rooms): the must-keep conditions this plan was allowed to break a little, one line each ("収納の前の空き 600→450mm").
    // Empty for a plan that keeps every condition of the ADR.
    TArray<FString> Relaxed;
    // ADR-046: which planner made the plan ("composed" or "classic"), the layout type seen in it ("L1" ..., empty when none) and its Japanese name,
    // the primary style the look was judged against, the look S, the comfort C, the rank J = S + 0.3 C + T (S and C are -1 when not judged), and
    // M1..M11 (-1 where not measured). Total and Breakdown stay the points of the rules, as before.
    FString Engine, Layout, LayoutName, StyleTarget;
    double Style = -1, Comfort = -1, Rank = 0;
    TArray<double> Metrics;
};
// ADR-046: the planner. Classic: the search of ADR-044 (simulated annealing on the rule points). Composed: layout types fitted to the room, repaired
// to keep every condition, ranked by the look and the comfort gate, three of different types (Classic fills in when it finds fewer than three).
enum class EArrangeEngine : uint8 { Classic, Composed };
// EXPERIMENTS ONLY (never set by the application): scales or switches off ONE condition of ADR-044 sections 3, 15, 15.2 and 16.2 to see which ones keep a
// room from getting plans. The defaults reproduce the values of the ADR exactly. A distance is multiplied by its scale (0.5 = half).
struct FArrangeRelax
{
    double Walk = 1;        // condition 3: the width of the path to a seat / bed / desk (450mm)
    double Storage = 1;     // condition 4: the free space in front of a storage door (600mm)
    double TvBoard = 1;     // ... in front of a TV board (300mm)
    double Seat = 1;        // 15: in front of a sofa / armchair (600mm)
    double Appliance = 1;   // 15: in front of an appliance (600 / 900mm)
    double ChairBack = 1;   // 15.2 (5): behind a dining chair (300mm)
    double BedSide = 1;     // 15.2 (5): beside a bed (500mm)
    double DeskFront = 1;   // 15.2 (5): in front of a desk (750mm)
    double ChairWall = 1;   // 15.2 (6): a chair / armchair may not face a wall within (300mm)
    bool bNoChairNeedsTable = false; // 15.2 (6): a chair needs a table or desk to face
    bool bNoTip = false;             // 15.2 (8): tall furniture may not tip onto a bed / sofa / door
    bool bNoView = false;            // 16.2 (12): the viewing range
    bool bNoTuckHeight = false;      // 15 (1): a chair tucks only under a table of 550mm or more
    bool bNoExtraReach = false;      // 15.2 (7): the doors / exit windows / fronts that must be walked to
    bool bNoExitWindow = false;      // ADR-046 4.2: 900mm in front of a walk-through window (rooms over 20 m2 only)
    bool IsDefault() const
    {
        return Walk == 1 && Storage == 1 && TvBoard == 1 && Seat == 1 && Appliance == 1 && ChairBack == 1 && BedSide == 1 && DeskFront == 1 && ChairWall == 1 &&
               !bNoChairNeedsTable && !bNoTip && !bNoView && !bNoTuckHeight && !bNoExtraReach && !bNoExitWindow;
    }
};
// 2026-12-13, decision of the user: in a small room, the conditions that most often keep it from getting a plan may be relaxed, in two steps, when the
// strict search finds no plan that keeps all the furniture. Never relaxed: overlaps, walls, columns, door swings, the 450mm path, tipping, the space in
// front of a sofa / appliance, beside a bed and in front of a desk.
constexpr double ArrangeSmallRoomM2 = 20.0; // a room of this floor area or less is small (about 12 tatami)
YOHAKUCORE_API FArrangeRelax ArrangeRelaxTier(int32 Tier); // 1: a little (storage 450, TV board 200, chair back 200, chair-wall 200); 2: more (300 / 150 / 150 / 150, no viewing range)
YOHAKUCORE_API TArray<FString> ArrangeRelaxLabels(const FArrangeRelax &Relax); // one Japanese line per relaxed condition, e.g. "収納の前の空き 600→450mm"
YOHAKUCORE_API double RoomFloorAreaM2(const FRoom &Room);
struct FArrangeOptions
{
    uint32 Seed = 1;       // the same seed gives the same plans
    int32 Restarts = 0;    // 0 = chosen from the number of movable furniture
    int32 Iterations = 0;  // per restart; 0 = chosen from the number of movable furniture
    // Section 12 ("照明も提案する"): also propose the lights of the room (colour temperature by use, the pendant over the dining table,
    // a light that washes a wall) and score the three lighting rules. false: furniture only, exactly the result of stage 2.
    bool bLights = false;
    int32 Plans = 3; // how many different plans to look for (section 13 asks for one per candidate set)
    // ADR-044 section 16.3 ("今ある家具"): plans may take out a piece whose role another piece of the room already has (a 2nd dining table, TV board, sofa)
    // when that is needed to find plans; never a locked piece or one marked 必ず使う (Choices). Plans that take nothing out come first.
    bool bRemoveDuplicates = false;
    double StopAtSeconds = 0; // internal: FPlatformTime::Seconds() after which no new search round starts (0 = none)
    double PersistSeconds = 3.5; // the automatic search goes on this long while it has found no plan at all (internal; 3.5 s is the product value)
    FUseChoices Choices;
    FArrangeRelax Relax; // experiments only
    // The small-room fallback above (the application sets it in the "今ある家具" mode; off by default so the tests see the conditions of the ADR).
    // Ignored when Relax is not the default (an experiment).
    bool bRelaxSmallRooms = false;
    // ADR-046. Classic by default so that the tests of ADR-044 keep seeing the search they were written for; the application asks for Composed.
    EArrangeEngine Engine = EArrangeEngine::Classic;
    bool bStyleSelect = false; // weigh the look as in "家具も選ぶ" (M10, M11); set by SelectAndArrange
    FString StyleTarget;       // the primary style to judge the look against; empty: the one nearest to the furniture of the scene
    double ComposedSeconds = 2.0; // the longest the composed seeds and repairs may take before Classic fills in (a safety net; normally all seeds are done)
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
    // Section 13: set in the "家具も選ぶ" mode.
    bool bSelect = false;
    ERoomUse Use = ERoomUse::Living;
    bool bUseInferred = false;       // the use was guessed from the furniture
    TArray<FString> UnfitMust;       // names of "必ず使う" furniture that cannot all fit: no plan is made
    TArray<FString> SlotNotes;       // e.g. "ベッドの候補がありません"
    // 2026-12-13 review, item 1: what the screen says, in Japanese.
    TArray<FString> CurrentProblems; // the conditions the present arrangement breaks, the largest first (at most 5)
    TArray<FString> Hints;           // no plan: the conditions that kept the room from getting one, and what may help
    int32 RelaxTier = 0;             // 0: every plan keeps the conditions of the ADR; 1 or 2: some plans come from the small-room fallback
    TArray<FString> Relaxed;         // the conditions relaxed for those plans (as FArrangePlan::Relaxed)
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
// Section 13. The unlocked furniture of a room as the planner sees it: each base piece with what stands on it.
struct FArrangeGroupInfo
{
    FGuid BaseId;
    TArray<FGuid> MemberIds; // BaseId first, then the pieces standing on it
    bool bMovable = false;   // false: locked (or not known to be supported) and kept as it is
};
YOHAKUCORE_API bool InspectArrangeGroups(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                                         TArray<FArrangeGroupInfo> &Out, FString &Why);
// The one-sentence reason made from the top rows of a breakdown (shared by both modes).
YOHAKUCORE_API FString ArrangementReason(const FArrangePlan &Plan);
// Section 13: what the room is for. Guessed from its furniture: a bed -> Bedroom, a desk and nothing to relax on -> Work, a dining table and no sofa -> Dining, a sofa or armchair together with a dining table -> LivingDining, else Living.
YOHAKUCORE_API ERoomUse InferRoomUse(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles);
struct FSelectOptions
{
    FArrangeOptions Arrange;
    bool bUseGiven = false; // false: the use is guessed (InferRoomUse)
    ERoomUse Use = ERoomUse::Living;
    FUseChoices Choices;
    TArray<FAsset> Library; // the models that may be added (all of the library the layout may use)
    double TimeBudgetSeconds = 9.0; // the whole calculation is kept inside this (section 13: 10 seconds)
};
// ADR-044 section 13: the "家具も選ぶ" mode. Chooses what the room holds (keeping locked furniture and the ones marked 必ず使う, never using the ones
// marked 使わない), arranges each candidate set with ArrangeRoom, and returns up to three plans (one per type 揃える / 1点外し / ミックス where one fits).
YOHAKUCORE_API FArrangeResult SelectAndArrange(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                                               const FSelectOptions &Options);
// The wall-washing light of section 12 is "within 600mm of a wall": distance from a point of the room to the nearest wall face (mm).
constexpr double ArrangeWallLightReachMm = 600.0;
} // namespace Yohaku
