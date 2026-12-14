#include "Arrangement.h"
#include "ArrangementStyle.h"
#include "SceneMath.h"
#include "DeterministicRng.h"
#include "FurnitureSupport.h"
#include "HAL/PlatformTime.h"

// ADR-044 section 11, part 2-1. Layout of this file:
//   1. small 2D geometry (oriented boxes in scene X/Z, millimetres)
//   2. the room model (walls, doors, windows, fixed obstacles, walking grid) and the movable groups
//   3. the must-keep conditions (section 3) as a violation measure, and the walking check
//   4. the scored rules of section 2.1 (every score is documented where it is computed)
//   5. the search (simulated annealing from several starts) and the choice of three different plans
namespace Yohaku
{
namespace
{
using FV = FVector2D;
constexpr double GapMm = 1.0;       // furniture keeps at least this distance from furniture/columns, so rounding in Apply() never creates an overlap
constexpr double WallFaceMm = 50.0; // walls are 100mm thick, centred on the room outline (SceneGeometry / WallGaps)
constexpr double WallInsetMm = WallFaceMm + 0.5; // flush against the wall face, with half a millimetre for rounding
constexpr double WalkWidthMm = 450.0;   // section 3, condition 3 (the existing path check is called with this width)
constexpr double WalkSoftWidthMm = 600.0; // rule "clearances": passages narrower than this lose points
constexpr double GridMm = 100.0;       // the grid the pieces are moved on
constexpr double WalkSlackMm = 3.0;    // a diagonal step between two lattice points can lose up to 3mm of clearance in the middle
constexpr double WalkGridMm = 50.0;    // the walking lattice (section 16.3: a point is free when its true clearance is at least half the width; 8-neighbour steps)
constexpr double StorageFrontMm = 600.0; // section 3, condition 4
constexpr double TvBoardFrontMm = 300.0; // ADR-044 11.2: the user accepts a narrow space in front of a TV board
constexpr double TuckMinTableMm = 550.0;   // ADR-044 section 15: a chair goes under a table only when the top is at least this high (550mm, section 15 condition 1 as amended by the user)
// EXPERIMENTS ONLY: one condition scaled or switched off (FArrangeRelax); ArrangeRoom sets it for the duration of one call. The default is the ADR.
// The experiment switches and the small-room relaxations (FArrangeOptions::Relax) are state of each planner (ADR-046: no global, so that
// planners can run side by side); TuckMinOf gives the table height under which nothing is tucked for one set of them.
double TuckMinOf(const FArrangeRelax &R) { return R.bNoTuckHeight ? 0.0 : TuckMinTableMm; }
constexpr double TuckFacingDot = 0.7;      // ... and only facing it (dot product of the chair's front and the direction to the table's centre)
constexpr double TuckBackShare = 0.45;     // ... and its rear (backrest) 45% of the depth stays out of the table
constexpr double FrontTolMm = 0.45;       // the clear space in front of a piece may be short by this much (the plan checker counts overlaps deeper than 0.5mm)
constexpr double ViewFacingDot = 0.9;     // section 16.2 (12): the sofa faces the TV when its front points at the TV within about 25 degrees...
constexpr double ViewTvFacingDot = 0.5;   // ...and the TV's front points back at the sofa within 60 degrees
constexpr double ViewLowMm = 400.0;       // pieces up to this height may stand in the viewing range
constexpr double SeatFrontMm = 600.0;      // section 15: clear space in front of a sofa or armchair
constexpr double ApplianceFrontMm = 600.0; // section 15: clear space in front of an appliance, 900mm when it is 1200mm wide or more
constexpr double ApplianceWideMm = 1200.0;
constexpr double ApplianceWideFrontMm = 900.0;
constexpr double BedSideMm = 500.0;        // ADR-044 section 15.2 (5): free width beside one long side of a bed
constexpr double DeskFrontMm = 750.0;      // (5): free depth in front of a desk
constexpr double DiningChairBackMm = 300.0; // (5): free depth behind a dining chair
constexpr double ChairTableReachMm = 600.0; // (6): a chair needs a table or desk within this distance in front of it
constexpr double ChairWallMm = 300.0;       // (6): a chair or armchair may not face a wall within this distance
constexpr double TallMm = 1200.0;           // (8): furniture at least this tall is thought to tip over (towards its front, by its height)
constexpr double DoorFrontMm = 600.0;       // (8): the space in front of a door that a tipping piece may not reach
constexpr double TuckMm = 125.0;           // ADR-044 section 16: a chair stands 125mm under a table of 550mm or more (100-150mm)
constexpr double TuckFlatMm = -5.0;        // ... and 5mm clear of a lower one
constexpr double ChairSideMinGapMm = 40.0; // chairs of one side keep this much between them (capacity of a side = floor(length / (width + 40)))
constexpr double ArmchairGapMm = 100.0;    // an armchair beside the coffee table
constexpr double SideTableGapMm = 30.0;    // a side table beside a sofa or a bed
constexpr int32 RelaxDistances = 5;
constexpr double TvDistanceMm[RelaxDistances] = {1500.0, 1800.0, 2200.0, 2600.0, 3000.0}; // from the front of the sofa to the front of the TV board (1500-3000)
constexpr double CoffeeGapMm[2] = {400.0, 450.0};                                         // from the front of the sofa to the coffee table (400-450)
constexpr double ExitWindowFrontMm = 900; // ADR-046 section 4.2: clear in front of a walk-through window (rooms over ArrangeSmallRoomM2)
constexpr double PlanDistanceMm = 500.0; // plans differ when the furniture moves 500mm or more on average
constexpr double PointsPerRule = 10.0;   // a rule that is fully satisfied (or fully violated) is worth +-10 points before its weight

double Dot(const FV &A, const FV &B) { return A.X * B.X + A.Y * B.Y; }
double Cross(const FV &A, const FV &B) { return A.X * B.Y - A.Y * B.X; }
FV Rotated(const FV &V, double Dyaw) // the same rotation that Yaw applies to an item (Footprint(): world = X + c*x + s*y, Z - s*x + c*y)
{
    const double C = FMath::Cos(Dyaw), S = FMath::Sin(Dyaw);
    return FV(C * V.X + S * V.Y, -S * V.X + C * V.Y);
}

// ---------------------------------------------------------------- 1. geometry
struct FBoxO // oriented box in plan with a height range
{
    FV C, Ex, Ey;
    double Hx = 0, Hy = 0, Z0 = 0, Z1 = 0;
    FV Local(const FV &P) const { const FV D = P - C; return FV(Dot(D, Ex), Dot(D, Ey)); }
    void Corners(FV Out[4]) const
    {
        Out[0] = C - Ex * Hx - Ey * Hy;
        Out[1] = C + Ex * Hx - Ey * Hy;
        Out[2] = C + Ex * Hx + Ey * Hy;
        Out[3] = C - Ex * Hx + Ey * Hy;
    }
};
// Same axes as Footprint(): local x -> (cos, -sin), local y -> (sin, cos).
FBoxO MakeBox(double X, double Z, double Yaw, double SizeX, double SizeY, double Base, double Height)
{
    const double C = FMath::Cos(Yaw), S = FMath::Sin(Yaw);
    FBoxO B;
    B.C = FV(X, Z);
    B.Ex = FV(C, -S);
    B.Ey = FV(S, C);
    B.Hx = SizeX / 2;
    B.Hy = SizeY / 2;
    B.Z0 = Base;
    B.Z1 = Base + Height;
    return B;
}
// Depth (mm) by which A and B overlap once each is grown by Gap/2... i.e. how far they are from keeping Gap apart; 0 when they keep it.
// Boxes at different heights do not touch each other.
double Penetration(const FBoxO &A, const FBoxO &B, double Gap)
{
    if (A.Z1 <= B.Z0 + 0.5 || B.Z1 <= A.Z0 + 0.5) return 0;
    const FV D = B.C - A.C;
    double Best = TNumericLimits<double>::Max();
    const FV Axes[4] = {A.Ex, A.Ey, B.Ex, B.Ey};
    for (const FV &Axis : Axes)
    {
        const double Dist = FMath::Abs(Dot(D, Axis));
        const double Ra = A.Hx * FMath::Abs(Dot(Axis, A.Ex)) + A.Hy * FMath::Abs(Dot(Axis, A.Ey));
        const double Rb = B.Hx * FMath::Abs(Dot(Axis, B.Ex)) + B.Hy * FMath::Abs(Dot(Axis, B.Ey));
        const double Overlap = Ra + Rb + Gap - Dist;
        if (Overlap <= 1e-3) return 0; // touching within a thousandth of a millimetre is touching
        Best = FMath::Min(Best, Overlap);
    }
    return Best;
}
// How far a convex quadrilateral Q (corners in order) and a box overlap in plan (the smallest shift that separates them); 0 when apart. Heights are ignored.
double PenetrationPoly(const FV Q[4], const FBoxO &B)
{
    FV Bc[4];
    B.Corners(Bc);
    double Best = TNumericLimits<double>::Max();
    auto Test = [&](const FV &Axis) {
        double QLo = TNumericLimits<double>::Max(), QHi = -QLo, BLo = QLo, BHi = -QLo;
        for (int32 K = 0; K < 4; ++K)
        {
            const double Dq = Dot(Q[K], Axis), Db = Dot(Bc[K], Axis);
            QLo = FMath::Min(QLo, Dq), QHi = FMath::Max(QHi, Dq), BLo = FMath::Min(BLo, Db), BHi = FMath::Max(BHi, Db);
        }
        Best = FMath::Min(Best, FMath::Min(QHi, BHi) - FMath::Max(QLo, BLo));
        return Best > 1e-3;
    };
    for (int32 K = 0; K < 4; ++K)
    {
        const FV E = Q[(K + 1) % 4] - Q[K];
        if (E.SizeSquared() > 1e-9 && !Test(FV(-E.Y, E.X).GetSafeNormal())) return 0;
    }
    if (!Test(B.Ex) || !Test(B.Ey)) return 0;
    return Best;
}
double PointRectDistance(const FV &P, double Hx, double Hy)
{
    const double Dx = FMath::Max(FMath::Abs(P.X) - Hx, 0.0), Dy = FMath::Max(FMath::Abs(P.Y) - Hy, 0.0);
    return FMath::Sqrt(Dx * Dx + Dy * Dy);
}
double DistanceToBox(const FV &P, const FBoxO &B) { return PointRectDistance(B.Local(P), B.Hx, B.Hy); }
bool InsideBox(const FV &P, const FBoxO &B) { return DistanceToBox(P, B) <= 0; }
double SegmentPointDistance(const FV &P, const FV &A, const FV &B)
{
    const FV D = B - A;
    const double L2 = Dot(D, D);
    const double T = L2 > 1e-9 ? FMath::Clamp(Dot(P - A, D) / L2, 0.0, 1.0) : 0.0;
    return (P - (A + D * T)).Size();
}
// Liang-Barsky: does segment a-b (in the box's local frame) touch the rectangle [-hx,hx] x [-hy,hy]?
bool SegmentHitsRect(const FV &A, const FV &B, double Hx, double Hy)
{
    double T0 = 0, T1 = 1;
    const FV D = B - A;
    const double P[4] = {-D.X, D.X, -D.Y, D.Y};
    const double Q[4] = {A.X + Hx, Hx - A.X, A.Y + Hy, Hy - A.Y};
    for (int32 I = 0; I < 4; ++I)
    {
        if (FMath::Abs(P[I]) < 1e-12)
        {
            if (Q[I] < 0) return false;
            continue;
        }
        const double R = Q[I] / P[I];
        if (P[I] < 0) { if (R > T1) return false; T0 = FMath::Max(T0, R); }
        else { if (R < T0) return false; T1 = FMath::Min(T1, R); }
    }
    return true;
}
bool SegmentHitsBox(const FV &A, const FV &B, const FBoxO &Box) { return SegmentHitsRect(Box.Local(A), Box.Local(B), Box.Hx, Box.Hy); }
// Shortest distance between segment a-b and a box (0 when they touch).
double SegmentBoxDistance(const FV &A, const FV &B, const FBoxO &Box)
{
    const FV La = Box.Local(A), Lb = Box.Local(B);
    if (SegmentHitsRect(La, Lb, Box.Hx, Box.Hy)) return 0;
    double M = FMath::Min(PointRectDistance(La, Box.Hx, Box.Hy), PointRectDistance(Lb, Box.Hx, Box.Hy));
    for (const FV &Corner : {FV(-Box.Hx, -Box.Hy), FV(Box.Hx, -Box.Hy), FV(Box.Hx, Box.Hy), FV(-Box.Hx, Box.Hy)})
        M = FMath::Min(M, SegmentPointDistance(Corner, La, Lb));
    return M;
}
double Pearson(const TArray<double> &X, const TArray<double> &Y, bool &bOk)
{
    const int32 N = X.Num();
    bOk = false;
    if (N < 3) return 0;
    double Mx = 0, My = 0;
    for (int32 I = 0; I < N; ++I) { Mx += X[I]; My += Y[I]; }
    Mx /= N, My /= N;
    double Sxy = 0, Sxx = 0, Syy = 0;
    for (int32 I = 0; I < N; ++I)
    {
        Sxy += (X[I] - Mx) * (Y[I] - My);
        Sxx += (X[I] - Mx) * (X[I] - Mx);
        Syy += (Y[I] - My) * (Y[I] - My);
    }
    if (Sxx < 1e-6 || Syy < 1e-6) return 0;
    bOk = true;
    return Sxy / FMath::Sqrt(Sxx * Syy);
}


bool IsSeat(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bSeat; }
bool IsLightingRule(const FString &Key) { return Key == TEXT("pendant_over_table") || Key == TEXT("light_colour_temp") || Key == TEXT("light_wall_wash"); }
bool IsStorage(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bStorage; }
bool IsWalkTarget(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bWalkTarget; }
FString ReasonFrom(const FArrangePlan &Plan);

// ---------------------------------------------------------------- 2. the model
struct FPose
{
    double X = 0, Z = 0, Yaw = 0;
    int32 Var = 0; // the discrete choice of the group the piece anchors (distance, side, order ...), ADR-044 section 16
};
struct FMember
{
    int32 ItemIndex = INDEX_NONE;
    EFurnitureCategory Cat = EFurnitureCategory::Other;
    EFurniturePlacement Place = EFurniturePlacement::Either;
    bool bFrontPositiveY = true, bProfile = false, bColour = false;
    double SX = 0, SY = 0, H = 0, Base = 0;
    double X0 = 0, Z0 = 0, Yaw0 = 0;
    FVector Lab = FVector::ZeroVector;
    FString Name;
};
struct FGroup // a base item and what stands on it; moves as one rigid body
{
    TArray<FMember> M; // M[0] is the base
    bool bMovable = false;
    FPose Init;
    int32 Cluster = INDEX_NONE;
    double HalfW = 0, Back = 0; // how far the whole group reaches sideways and behind the base's back (what stands on the base can be wider or deeper)
    EFurnitureCategory Cat() const { return M[0].Cat; }
};
// ADR-044 section 16: furniture is placed as groups with a fixed layout inside, found by moving only the anchor.
enum class EClusterKind : uint8 { Relax, Dine, Sleep, Work, WallSingle, FreeSingle };
struct FCluster
{
    EClusterKind Kind = EClusterKind::FreeSingle;
    int32 Anchor = INDEX_NONE;                 // the group whose pose is searched
    bool bAnchorFixed = false;                 // the anchor is locked: only Var is searched
    bool bWall = false;                        // the anchor stands with its back against a wall
    bool bMovable = false;
    int32 Seat = INDEX_NONE, Board = INDEX_NONE, Coffee = INDEX_NONE, Side = INDEX_NONE; // relax (Side: also sleep)
    TArray<int32> Arms;                        // armchairs of a relax group
    TArray<int32> Seats;                       // the chairs of a dine group, the chair of a work group
    int32 NumVars = 1;
};
struct FW // a member in the world for one candidate arrangement
{
    const FMember *M = nullptr;
    FBoxO Box;
    FV Front;
    double Top = 0;
    int32 Group = 0;
    bool bBase = false, bMovable = false;
    EFurnitureCategory Cat = EFurnitureCategory::Other;
    FV C() const { return Box.C; }
};
struct FEdge
{
    FV A, B, T, N; // T along the edge, N toward the room's inside
    double L = 0;
    bool bBuilt = false;
};
struct FDoor
{
    FV Centre, Inward, Eye; // Eye: a standing point just inside the door
    FV Start;               // lattice point the walking check starts from
    double Width = 800;
    int32 StartCell = -1, StartCell600 = -1;
    bool bUsable = false;   // a person can stand inside the door (nothing but walls and fixed things is in the way)
};
struct FWindow
{
    FV Centre, Inward;
    double Width = 1000, Sill = 900, Height = 1000;
    bool bExit = false; // a full-height sliding window (balcony): people walk through it
};

// ADR-046 section 5: the layout types of the composed planner (living L1-L6, bedroom B1-B4, work W1-W2, dining D1-D3)
enum class ELayoutType : uint8 { None, L1, L2, L3, L4, L5, L6, B1, B2, B3, B4, W1, W2, D1, D2, D3 };
// one start of the composed planner: a layout type on a reference wall (or window), where along it, mirrored or not
struct FLayoutSeed
{
    ELayoutType Type = ELayoutType::None;
    int32 Edge = INDEX_NONE, Window = INDEX_NONE;
    double At = 0;   // along the reference wall (mm from its first corner)
    int32 Var = 0;   // the Var of the main group (side of the side table and armchairs, order of the chairs)
    int32 Mode = 0;  // a choice of the type (L1: 0 the sofa at 2200mm, 1 its back against the wall opposite; L2: 0 against the wall, 1 free ...)
    bool bApart = false; // B4: the desk goes as far from the bed as it can
};
struct FComposedCandidate
{
    TArray<FPose> Poses;
    FLayoutSeed Seed;
    ELayoutType Seen = ELayoutType::None; // the type read from the finished arrangement
    FArrangePlan Plan;
};

struct FRuleVal;
class FPlanner
{
  public:
    // bInSeatAnchored (ADR-046, the composed planner): the sofa anchors its group and the TV board stands as a wall piece of its own
    FPlanner(const FScene &S, const FRoom &R, const FFurnitureProfiles *P, const FArrangementSettings &St, const FArrangeRelax &InRelax = FArrangeRelax(),
             bool bInSeatAnchored = false)
        : Scene(S), Room(R), Profiles(P), Settings(St), Relax(InRelax), bSeatAnchored(bInSeatAnchored) {}
    bool Init(FString &Why, bool bAllowNoMovable = false);
    void Describe(TArray<FArrangeGroupInfo> &Out) const;
    FArrangeResult Run(const FArrangeOptions &O);
    // The present arrangement scored the way the plans are, the movable and fixed pieces and the notes (the first part of Run).
    void Present(const FArrangeOptions &O, FArrangeResult &Result);
    // ADR-046 section 5: up to O.Plans plans of the composed planner in Result.Plans, best first, each confirmed by VerifyPlan. Seeds stop at
    // Deadline (FPlatformTime::Seconds()). Plans of another planner of the same room (Classic) can be judged the same way with Judge.
    void Compose(const FArrangeOptions &O, double Deadline, FArrangeResult &Result);
    void Judge(const FArrangeOptions &O, FArrangePlan &Plan) const;

  private:
    const FScene &Scene;
    const FRoom &Room;
    const FFurnitureProfiles *Profiles;
    const FArrangementSettings &Settings;
    bool bLights = false; // section 12: "照明も提案する"
    const FArrangeRelax Relax; // the conditions of this planner (FArrangeOptions::Relax); was a global (GRelax) until ADR-046
    const bool bSeatAnchored;
    double TuckMin() const { return TuckMinOf(Relax); }

    // room
    TArray<FEdge> Edges;
    FV BBoxMin, BBoxMax, Centroid;
    double Diagonal = 1;
    TArray<FBoxO> HardFixed; // columns, door swing areas, free-standing walls: nothing may overlap them
    TArray<FDoor> Doors;
    TArray<FWindow> Windows;
    TArray<FGroup> Groups;
    TArray<int32> MovableGroups;
    TArray<FCluster> Clusters;
    TArray<int32> MovableClusters;
    TArray<FV> Dirs; // the directions a piece may face: along the walls (and along the axes when no wall is built)
    TArray<FString> Notes;
    int32 FixedCount = 0;
    int32 Evaluations = 0;
    double LeastViolation = TNumericLimits<double>::Max(); // the least-violating arrangement seen, for the diagnostics when nothing valid is found
    TArray<FPose> LeastPoses;

    // walking lattice (the lattice of Passage(): origin = lowest corner of all rooms, 100mm)
    FV GridOrigin;
    int32 I0 = 0, J0 = 0, NX = 0, NY = 0;
    TArray<uint8> StaticOk450, StaticOk600; // 1 = a person of that width can stand there, given walls, columns, doors and fixed furniture
    mutable TArray<uint8> Dyn;              // per evaluation: bit0 blocked at 450, bit1 blocked at 600 by movable furniture
    mutable TArray<int32> Mark, Queue;
    mutable int32 MarkNow = 0;
    TArray<TSet<int32>> WaivedX;            // [door][extra target key]: the same for the targets of condition 7
    TArray<FBoxO> DoorZones;                // door swings and the 600mm in front of each openable door (condition 8)
    bool bRoomHasTable = false;             // a dining table or desk is in the room (condition 6)
    TArray<TArray<uint8>> Waived;           // [door][world member index of a fixed target]: unreachable even without the movable furniture

    // rules
    TArray<FString> RuleKeys;
    struct FRuleIndex { int32 tidiness = 0, focal_visible = 0, balance = 0, tall_near_door = 0, window_low = 0, window_sightline = 0, no_back_to_door = 0,
        circulation = 0, conversation_distance = 0, coffee_table = 0, clearances = 0, tv_glare = 0, desk_window = 0, colour_repeat = 0, facing_coherence = 0, kitchen_dining = 0, fridge_door = 0; } Ix;
    mutable TArray<FW> Scratch;

    struct FEnergy
    {
        double Energy = 0, Soft = 0, Violation = 0;
        bool bValid = false;
    };
    struct FSoftOut
    {
        double Points[40];
        double Raw[40];
        uint8 State[40];
        double Total = 0;
    };

    // helpers
    FMember MakeMember(int32 ItemIndex, FString *NoteOut) const;
    void Place(const FGroup &G, const FPose &P, int32 GroupIndex, TArray<FW> &Out) const;
    void World(const TArray<FPose> &Poses, TArray<FW> &Out) const;
    double RoomViolation(const FBoxO &B) const;
    // 2026-12-13 review, item 1: every broken condition as one row (which condition, which piece, what is in the way, how much, how much space it needs),
    // so the screen can say it in Japanese. Worst keeps the English summary for the logs.
    enum class ECond : uint8 { Room, Fixed, Pair, Storage, TvBoardFront, Seat, Appliance, BedSide, DeskFront, ChairBack, ChairFacing, ArmchairWall, Tip, Reach, View, RugDoor, ExitWindow };
    struct FViolationItem
    {
        ECond Cond = ECond::Pair;
        FString Name, Other;
        double Amount = 0, NeedMm = 0;
    };
    struct FViolationParts { double Room = 0, Fixed = 0, Pair = 0, Storage = 0, Seat = 0, Use = 0, Tip = 0, Reach = 0, View = 0, Exit = 0; FString Worst; TArray<FViolationItem> Items; };
    static FString ConditionName(ECond C);
    // The broken conditions as Japanese sentences, the largest first (the same condition of the same piece once), at most Max of them.
    static TArray<FString> ProblemSentences(const FViolationParts &P, int32 Max);
    // The conditions that keep the room from getting a plan (from the least-violating arrangement seen), as hints for the screen.
    static TArray<FString> HintSentences(const FViolationParts &P);
    // ADR-044 section 15.2: conditions 5, 6 and 8 (space to use, chairs with somewhere to go, tipping furniture)
    double SpaceViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const;
    int32 ChairTarget(const TArray<FW> &W, int32 Chair) const;
    // ADR-044 section 16.2, condition 12: the viewing range from the sofa (the armchair when there is no sofa) to the TV it faces stays clear
    double ViewViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const;
    // ADR-046 section 4.2: the walk-through windows that must keep min(900, width) of their width clear for 900mm (rooms over 20 m2; not the
    // windows the fixed pieces alone block). ExitWindowGap is the widest clear stretch in front of one window, given the pieces of W.
    TArray<int32> HardExitWindows;
    double ExitWindowGap(const FWindow &Wn, const TArray<FW> &W, bool bFixedOnly, FString *Blocker) const;
    double ExitWindowViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const;
    // condition 7: more places that must be walked to
    struct FExtra
    {
        FBoxO Box;
        double Reach = 300;
        int32 Key = 0, Door = -1;
        bool bFixedOwner = true;
    };
    void ExtraTargets(const TArray<FW> &W, TArray<FExtra> &Out) const;
    double Violation(const TArray<FW> &W, bool bReach, int32 *Unreachable, int32 *Pairs, FViolationParts *Parts = nullptr) const;
    int32 CellIndex(int32 I, int32 J) const { return (J - J0) * NX + (I - I0); }
    FV CellPoint(int32 Cell) const { return FV(GridOrigin.X + (I0 + Cell % NX) * WalkGridMm, GridOrigin.Y + (J0 + Cell / NX) * WalkGridMm); }
    int32 NearestCell(const FV &P) const;
    bool StaticCellOk(const FV &P, double Radius, const TArray<FBoxO> &Boxes) const;
    void StampDynamic(const TArray<FW> &W, bool bMovableOnly) const;
    void Flood(int32 StartCell, bool bNarrow, TArray<int32> &Reached) const;
    bool TargetReached(const FBoxO &Target, int32 Stamp, double Reach = 600) const;
    void CountReach(const TArray<FW> &W, bool bNarrow, int32 &Unreachable, int32 &Pairs) const;
    void Soft(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FSoftOut &Out) const;
    // Soft's rules, one function each (were 17 inline blocks in one 626-line body).
    void RuleTidiness(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleFocalVisible(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleBalance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleTallNearDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleWindowLow(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleWindowSightline(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleNoBackToDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleCirculation(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleConversationDistance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleCoffeeTable(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleClearances(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv, const TArray<int32, TInlineAllocator<8>> &Viewers) const;
    void RuleTvGlare(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv, const TArray<int32, TInlineAllocator<8>> &Viewers) const;
    void RuleDeskWindow(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleColourRepeat(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleFacingCoherence(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv) const;
    void RuleKitchenDiningDistance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void RuleFridgeDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const;
    void ComputeTvAndViewers(const TArray<FW> &W, int32 &Tv, TArray<int32, TInlineAllocator<8>> &Viewers) const;
    // section 12: the lights of the room for one arrangement (proposed when bPropose), and the three lighting rules scored on them
    void ApplyLights(const TArray<FPose> &Poses, bool bPropose, FArrangePlan &Plan) const;
    double DistanceToWallFace(const FV &P) const;
    FEnergy Energy(const TArray<FPose> &Poses, const TArray<TArray<FPose>> *AvoidPlans);
    void Breakdown(const TArray<FPose> &Poses, FArrangePlan &Plan) const;
    void MakePoses(const TArray<FPose> &Poses, FArrangePlan &Plan) const;
    double PlanDistance(const TArray<FPose> &A, const TArray<FPose> &B) const;
    bool VerifyPlan(const TArray<FPose> &Poses, FString &Why) const;

    // proposals
    FPose FacePose(int32 G, FV At, FV Dir) const;
    bool ProposeWall(int32 G, FRng &R, FPose &Out) const;
    bool ProposeFloat(int32 G, FRng &R, FPose &Out, bool bFaceCentre) const;
    void ApplyMove(TArray<FPose> &Cur, FRng &R) const;
    // groups (section 16)
    FV FrontDir(int32 G, double Yaw) const;
    FV MemberCentre(int32 G, int32 K, const FPose &P) const;
    int32 TvMember(int32 G) const;
    void TableCapacity(int32 Table, double ChairWidth, int32 &Long, int32 &Short) const;
    bool BackAgainstWall(int32 G, const FPose &P) const;
    void BuildClusters();
    TArray<int32> Dependents(const FCluster &C) const;
    void BuildPoses(int32 CI, TArray<FPose> &P) const;
    void ProposeCluster(int32 CI, TArray<FPose> &P, FRng &R) const;
    void ApplyMoveTo(int32 CI, TArray<FPose> &Cur, FRng &R) const;

    // the composed planner (ADR-046 section 5)
    int32 TvGroup = INDEX_NONE; // the TV board (or a TV standing alone) a sofa may face
    double RayToWall(const FV &P, const FV &D, double MinDot, bool bAnyEdge) const;
    double BackGap(int32 G, const FPose &Q) const;
    TArray<int32> WallOrder(double MinLength) const;
    FPose WallPose(int32 G, const FEdge &E, double At) const;
    int32 RelaxVar(const FCluster &C, int32 Gap, const FV &Side, const FV &Front) const;
    void ComposeSeeds(int32 MainCI, TArray<FLayoutSeed> &Out) const;
    bool PlaceSeed(int32 MainCI, const FLayoutSeed &S, TArray<FPose> &P, TArray<int32> &MainGroups, FV &ShiftDir) const;
    double PartialViolation(const TArray<FPose> &P, const TArray<uint8> &Placed, double *SoftOut) const;
    void PlaceRest(const TArray<int32> &MainGroups, const FLayoutSeed &S, int32 MainCI, TArray<FPose> &P, FRng &R) const;
    bool Repair(TArray<FPose> &P, const TArray<int32> &MainGroups, const FV &ShiftDir, bool bShiftMain, FRng &R, double Deadline);
    ELayoutType Classify(const TArray<FPose> &P, int32 MainCI) const;
    bool PosesOf(const FArrangePlan &Plan, TArray<FPose> &Out) const;
    int32 MainCluster() const;
};

FMember FPlanner::MakeMember(int32 ItemIndex, FString *NoteOut) const
{
    const FItem &It = Scene.Items[ItemIndex];
    const FAsset &A = *Scene.Asset(It.AssetId);
    FMember M;
    M.ItemIndex = ItemIndex;
    M.SX = A.Size.X, M.SY = A.Size.Y, M.H = A.Size.Z, M.Base = It.BaseHeight;
    M.X0 = It.X, M.Z0 = It.Z, M.Yaw0 = It.Yaw;
    M.Name = A.Name.IsEmpty() ? A.Id : A.Name;
    // Without a profile: kind other, placement either, front by the stage 1 rule (text models face -Y).
    M.bFrontPositiveY = !It.AssetId.StartsWith(TEXT("text-"));
    const FFurnitureProfile *P = Profiles ? Profiles->Find(A.Id, A.ManifestHash) : nullptr;
    if (P)
    {
        M.bProfile = true;
        M.Cat = P->Category;
        M.Place = P->Placement;
        M.bFrontPositiveY = P->bFrontPositiveY;
        if (P->Colours.Num() > 0)
        {
            const FFurnitureColour *Best = &P->Colours[0];
            for (const FFurnitureColour &C : P->Colours)
                if (C.Share > Best->Share) Best = &C;
            M.bColour = true;
            M.Lab = FVector(Best->L, Best->A, Best->B);
        }
    }
    else if (NoteOut)
        *NoteOut = TEXT("家具の情報がありません: ") + M.Name;
    return M;
}

bool FPlanner::Init(FString &Why, bool bAllowNoMovable)
{
    // --- room outline
    const int32 N = Room.Polygon.Num();
    BBoxMin = Room.Min(), BBoxMax = Room.Max();
    Diagonal = FMath::Max((BBoxMax - BBoxMin).Size(), 1.0);
    double A2 = 0;
    FV Cg(0, 0);
    for (int32 I = 0; I < N; ++I)
    {
        const FV P = Room.Polygon[I], Q = Room.Polygon[(I + 1) % N];
        const double Cr = Cross(P, Q);
        A2 += Cr;
        Cg += (P + Q) * Cr;
        FEdge E;
        E.A = P, E.B = Q, E.L = (Q - P).Size();
        E.T = E.L > 1e-6 ? (Q - P) / E.L : FV(1, 0);
        E.N = FV(-E.T.Y, E.T.X);
        if (!PointInRoom(Room, (P + Q) / 2 + E.N * 15, false)) E.N = -E.N;
        E.bBuilt = Room.Walls.IsValidIndex(I) && Room.Walls[I].bBuilt;
        Edges.Add(E);
    }
    Centroid = FMath::Abs(A2) > 1e-6 ? Cg / (3 * A2) : (BBoxMin + BBoxMax) / 2;

    // --- fixed obstacles that are not furniture
    const double Pad = 1500;
    auto NearRoom = [&](const FV &P) { return P.X > BBoxMin.X - Pad && P.X < BBoxMax.X + Pad && P.Y > BBoxMin.Y - Pad && P.Y < BBoxMax.Y + Pad; };
    for (const FColumn &C : Scene.Columns)
        if (C.RoomId == Room.Id) HardFixed.Add(MakeBox(C.X, C.Z, C.Yaw, C.Width, C.Depth, 0, C.Height));
    TArray<FBoxO> Leaves; // opened door leaves, the way Passage() models them
    const TArray<FWallSegment> Ws = Walls(Scene);
    for (const FWallSegment &W : Ws)
        if (!W.RoomId.IsValid() && (NearRoom(W.A) || NearRoom(W.B))) // a free-standing wall
        {
            const FV D = W.B - W.A;
            if (D.Size() < 1) continue;
            const FBoxO B = MakeBox((W.A.X + W.B.X) / 2, (W.A.Y + W.B.Y) / 2, -FMath::Atan2(D.Y, D.X), D.Size(), 100, 0, W.Height);
            HardFixed.Add(B);
        }
    for (const FOpening &O : Scene.Openings)
    {
        const FWallSegment *Primary = Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == O.WallId; });
        if (!Primary) continue;
        const FWallSegment *Mine = Primary->RoomId == Room.Id ? Primary : Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == O.OtherWallId && W.RoomId == Room.Id; });
        if (!Mine) continue;
        double Offset = 0;
        if (!OpeningOnWall(Scene, O, *Mine, Offset)) continue;
        const FV Tm = (Mine->B - Mine->A).GetSafeNormal();
        FV Nm(-Tm.Y, Tm.X);
        if (!PointInRoom(Room, (Mine->A + Mine->B) / 2 + Nm * 15, false)) Nm = -Nm;
        const FV Centre = Mine->A + Tm * (Offset + O.Width / 2);
        if (O.Kind == EOpeningKind::Window)
        {
            FWindow Wn;
            Wn.Centre = Centre, Wn.Inward = Nm, Wn.Width = O.Width, Wn.Sill = O.Sill, Wn.Height = O.Height;
            Wn.bExit = O.WindowType == EWindowType::SlidingFullHeight || (O.Sill <= 100 && O.Height >= 1800);
            Windows.Add(Wn);
            continue;
        }
        // door swing: the same square sweep that Warnings() reports ("ドア開閉スペースへの侵入候補"), taken from the opening's own wall
        const FV T = (Primary->B - Primary->A).GetSafeNormal(), Np = FV(-T.Y, T.X) * (O.SwingInward ? 1. : -1.);
        if (O.DoorType != EDoorType::Sliding)
        {
            const bool bPair = O.DoorType == EDoorType::Closet;
            const double Leaf = bPair ? O.Width / 2 : O.Width;
            for (const bool AtEnd : bPair ? TArray<bool>{false, true} : TArray<bool>{O.HingeAtEnd})
            {
                const FV H = Primary->A + T * (O.Offset + (AtEnd ? O.Width : 0));
                const FV Along = T * (AtEnd ? -1. : 1.);
                const FV C = H + (Along + Np) * Leaf / 2;
                HardFixed.Add(MakeBox(C.X, C.Y, -FMath::Atan2(Along.Y, Along.X), Leaf, Leaf, 0, O.Height));
                DoorZones.Add(MakeBox(C.X, C.Y, -FMath::Atan2(Along.Y, Along.X), Leaf, Leaf, 0, 2500));
            }
        }
        if (O.DoorType == EDoorType::Hinged || O.DoorType == EDoorType::Entrance)
        {
            const FV Hinge = Primary->A + T * (O.Offset + (O.HingeAtEnd ? O.Width : 0));
            const FV C = Hinge + Np * O.Width / 2;
            Leaves.Add(MakeBox(C.X, C.Y, -FMath::Atan2(Np.Y, Np.X), O.Width, 40, 0, O.Height));
        }
        if (IsOpenableDoor(O))
        {
            FDoor D;
            D.Centre = Centre, D.Inward = Nm, D.Width = O.Width;
            D.Eye = Centre + Nm * 300;
            Doors.Add(D);
            const FV Fc = Centre + Nm * (WallFaceMm + DoorFrontMm / 2);
            DoorZones.Add(MakeBox(Fc.X, Fc.Y, -FMath::Atan2(Tm.Y, Tm.X), O.Width, DoorFrontMm, 0, 2500));
        }
    }

    // --- furniture: movable groups and fixed ones
    TArray<int32> InRoom;
    for (int32 I = 0; I < Scene.Items.Num(); ++I)
        if (Scene.Items[I].RoomId == Room.Id && Scene.Asset(Scene.Items[I].AssetId)) InRoom.Add(I);
    // Support: who stands on whom. Parent[k] = index into InRoom of the item below, INDEX_NONE when none or unknown.
    TArray<int32> Parent;
    Parent.Init(INDEX_NONE, InRoom.Num());
    TArray<uint8> Fixed;
    Fixed.Init(0, InRoom.Num());
    for (int32 K = 0; K < InRoom.Num(); ++K)
    {
        const FItem &U = Scene.Items[InRoom[K]];
        if (U.bPositionLocked) Fixed[K] = 1;
        if (U.BaseHeight <= 0) continue;
        for (int32 L = 0; L < InRoom.Num() && Parent[K] == INDEX_NONE; ++L)
            if (L != K && FurnitureSupports(Scene, Scene.Items[InRoom[L]], U, *Scene.Asset(U.AssetId))) Parent[K] = L;
        if (Parent[K] == INDEX_NONE)
        {
            // Nothing is known to hold it: it and everything that could be under it stay where they are.
            Fixed[K] = 1;
            const FBoxO UBox = MakeBox(U.X, U.Z, U.Yaw, Scene.Asset(U.AssetId)->Size.X, Scene.Asset(U.AssetId)->Size.Y, 0, 1);
            for (int32 L = 0; L < InRoom.Num(); ++L)
            {
                const FItem &Lo = Scene.Items[InRoom[L]];
                const FAsset &LA = *Scene.Asset(Lo.AssetId);
                if (L != K && Lo.BaseHeight + LA.Size.Z <= U.BaseHeight + 1 &&
                    Penetration(UBox, MakeBox(Lo.X, Lo.Z, Lo.Yaw, LA.Size.X, LA.Size.Y, 0, 1), 0) > 0)
                    Fixed[L] = 1;
            }
        }
    }
    auto RootOf = [&](int32 K) {
        int32 R = K, Guard = 0;
        while (Parent[R] != INDEX_NONE && Guard++ < 16) R = Parent[R];
        return R;
    };
    // A stacked item is fixed when its root is, and a root is fixed when anything on it is.
    for (int32 K = 0; K < InRoom.Num(); ++K)
        if (Fixed[K]) Fixed[RootOf(K)] = 1;
    for (int32 K = 0; K < InRoom.Num(); ++K)
        if (Fixed[RootOf(K)]) Fixed[K] = 1;
    TMap<int32, int32> GroupOfRoot;
    for (int32 K = 0; K < InRoom.Num(); ++K)
    {
        if (Parent[K] != INDEX_NONE && RootOf(K) == K) continue;
        if (Parent[K] != INDEX_NONE) continue;
        FGroup G;
        FString Note;
        G.M.Add(MakeMember(InRoom[K], &Note));
        if (!Note.IsEmpty()) Notes.Add(Note);
        G.bMovable = !Fixed[K];
        G.Init = {Scene.Items[InRoom[K]].X, Scene.Items[InRoom[K]].Z, Scene.Items[InRoom[K]].Yaw};
        GroupOfRoot.Add(K, Groups.Add(G));
    }
    for (int32 K = 0; K < InRoom.Num(); ++K)
        if (Parent[K] != INDEX_NONE)
        {
            const int32 *Gi = GroupOfRoot.Find(RootOf(K));
            if (!Gi) continue; // a chain that does not end on the floor: cannot happen for a supported item
            FString Note;
            Groups[*Gi].M.Add(MakeMember(InRoom[K], &Note));
            if (!Note.IsEmpty()) Notes.Add(Note);
        }
    for (int32 G = 0; G < Groups.Num(); ++G)
    {
        if (Groups[G].bMovable) MovableGroups.Add(G);
        else FixedCount += Groups[G].M.Num();
    }
    BuildClusters();
    if (MovableGroups.IsEmpty() && !bAllowNoMovable)
    {
        Why = TEXT("動かせる家具がありません");
        return false;
    }

    // --- walking lattice
    FV GlobalMin = Scene.Rooms[0].Min();
    for (const FRoom &R : Scene.Rooms) GlobalMin = FV(FMath::Min(GlobalMin.X, R.Min().X), FMath::Min(GlobalMin.Y, R.Min().Y));
    GridOrigin = GlobalMin;
    I0 = FMath::FloorToInt((BBoxMin.X - GlobalMin.X) / WalkGridMm);
    J0 = FMath::FloorToInt((BBoxMin.Y - GlobalMin.Y) / WalkGridMm);
    NX = FMath::CeilToInt((BBoxMax.X - GlobalMin.X) / WalkGridMm) - I0 + 1;
    NY = FMath::CeilToInt((BBoxMax.Y - GlobalMin.Y) / WalkGridMm) - J0 + 1;
    StaticOk450.Init(0, NX * NY);
    StaticOk600.Init(0, NX * NY);
    Dyn.Init(0, NX * NY);
    Mark.Init(0, NX * NY);
    // Passage() walks around columns, free walls, the opened door leaves and furniture; the door swing squares are not obstacles for it.
    TArray<FBoxO> StaticBoxes;
    for (const FColumn &C : Scene.Columns)
        if (C.RoomId == Room.Id) StaticBoxes.Add(MakeBox(C.X, C.Z, C.Yaw, C.Width, C.Depth, 0, C.Height));
    for (const FWallSegment &W : Ws)
        if (!W.RoomId.IsValid() && (NearRoom(W.A) || NearRoom(W.B)))
        {
            const FV D = W.B - W.A;
            if (D.Size() >= 1) StaticBoxes.Add(MakeBox((W.A.X + W.B.X) / 2, (W.A.Y + W.B.Y) / 2, -FMath::Atan2(D.Y, D.X), D.Size(), 100, 0, W.Height));
        }
    for (const FBoxO &B : Leaves) StaticBoxes.Add(B);
    // fixed furniture is a static walking obstacle too
    {
        TArray<FPose> Init;
        for (const FGroup &G : Groups) Init.Add(G.Init);
        TArray<FW> W;
        World(Init, W);
        for (const FW &M : W)
            if (!M.bMovable && M.Box.Z0 < 1800 && M.Box.Z1 > 0) StaticBoxes.Add(M.Box);
    }
    const double R450 = WalkWidthMm * Relax.Walk / 2 + WalkSlackMm, R600 = WalkSoftWidthMm / 2 + WalkSlackMm;
    for (int32 J = 0; J < NY; ++J)
        for (int32 I = 0; I < NX; ++I)
        {
            const FV P = CellPoint(J * NX + I);
            StaticOk450[J * NX + I] = StaticCellOk(P, R450, StaticBoxes);
            StaticOk600[J * NX + I] = StaticCellOk(P, R600, StaticBoxes);
        }
    for (FDoor &D : Doors)
        for (const double Dist : {400., 500., 600., 800., 1000.})
        {
            const FV P = D.Centre + D.Inward * Dist;
            const int32 Cell = NearestCell(P);
            if (Cell >= 0 && StaticOk450[Cell])
            {
                D.StartCell = Cell;
                D.Start = CellPoint(Cell);
                D.StartCell600 = StaticOk600[Cell] ? Cell : -1;
                D.bUsable = true;
                break;
            }
        }
    for (const FDoor &D : Doors)
        if (!D.bUsable) Notes.Add(TEXT("入口の前に立つ余裕がないため、歩いて行ける検査から除きました"));

    // targets that cannot be reached even with every movable piece removed are not asked of the plans
    {
        TArray<FPose> Init;
        for (const FGroup &G : Groups) Init.Add(G.Init);
        TArray<FW> W;
        World(Init, W);
        // ADR-046 section 4.2: the walk-through windows that must be kept clear (a room over 20 m2; not a window the locked pieces alone block)
        HardExitWindows.Reset();
        if (!Relax.bNoExitWindow && RoomFloorAreaM2(Room) > ArrangeSmallRoomM2)
            for (int32 I = 0; I < Windows.Num(); ++I)
                if (Windows[I].bExit && ExitWindowGap(Windows[I], W, true, nullptr) >= FMath::Min(ExitWindowFrontMm, Windows[I].Width)) HardExitWindows.Add(I);
        Waived.SetNum(Doors.Num());
        for (int32 D = 0; D < Doors.Num(); ++D)
        {
            Waived[D].Init(0, W.Num());
            if (!Doors[D].bUsable) continue;
            TArray<int32> Reached;
            Dyn.Init(0, NX * NY); // no movable furniture
            Flood(Doors[D].StartCell, false, Reached);
            const int32 Stamp = MarkNow;
            for (int32 K = 0; K < W.Num(); ++K)
                if (!W[K].bMovable && IsWalkTarget(W[K].Cat) && !TargetReached(W[K].Box, Stamp))
                {
                    Waived[D][K] = 1;
                    Notes.Add(TEXT("今の配置の固定された家具では届かない席・ベッド・机があります: ") + W[K].M->Name);
                }
        }
    }
    // condition 6: chairs need a table or desk; without any in the room the condition cannot be kept, so it is shown instead
    for (const FGroup &G : Groups)
        for (const FMember &M : G.M) bRoomHasTable |= M.Cat == EFurnitureCategory::DiningTable || M.Cat == EFurnitureCategory::Desk;
    if (!bRoomHasTable)
        for (const FGroup &G : Groups)
            if (G.Cat() == EFurnitureCategory::Chair) { Notes.Add(TEXT("テーブル・机がない部屋の椅子は、行き先の条件を満たせません")); break; }
    // condition 7: targets that cannot be reached with every movable piece removed are not asked of the plans
    {
        TArray<FPose> Init;
        for (const FGroup &G : Groups) Init.Add(G.Init);
        TArray<FW> W;
        World(Init, W);
        TArray<FExtra> X;
        ExtraTargets(W, X);
        WaivedX.SetNum(Doors.Num());
        for (int32 D = 0; D < Doors.Num(); ++D)
        {
            if (!Doors[D].bUsable) continue;
            TArray<int32> Reached;
            Dyn.Init(0, NX * NY);
            Flood(Doors[D].StartCell, false, Reached);
            const int32 Stamp = MarkNow;
            for (const FExtra &T : X)
                if (T.bFixedOwner && !TargetReached(T.Box, Stamp, T.Reach)) WaivedX[D].Add(T.Key);
        }
    }
    RuleKeys.Reset();
    for (const FArrangementRuleInfo &Info : ArrangementRuleInfos()) RuleKeys.Add(Info.Key);
    // One pass over the rule table assigns every Soft() slot (was 17 IndexOfByKey finds).
    int32 Found = 0;
    for (int32 I = 0; I < RuleKeys.Num(); ++I)
    {
        const FString &Key = RuleKeys[I];
        if (Key == TEXT("tidiness")) Ix.tidiness = I;
        else if (Key == TEXT("focal_visible")) Ix.focal_visible = I;
        else if (Key == TEXT("balance")) Ix.balance = I;
        else if (Key == TEXT("tall_near_door")) Ix.tall_near_door = I;
        else if (Key == TEXT("window_low")) Ix.window_low = I;
        else if (Key == TEXT("window_sightline")) Ix.window_sightline = I;
        else if (Key == TEXT("no_back_to_door")) Ix.no_back_to_door = I;
        else if (Key == TEXT("circulation")) Ix.circulation = I;
        else if (Key == TEXT("conversation_distance")) Ix.conversation_distance = I;
        else if (Key == TEXT("coffee_table")) Ix.coffee_table = I;
        else if (Key == TEXT("clearances")) Ix.clearances = I;
        else if (Key == TEXT("tv_glare")) Ix.tv_glare = I;
        else if (Key == TEXT("desk_window")) Ix.desk_window = I;
        else if (Key == TEXT("colour_repeat")) Ix.colour_repeat = I;
        else if (Key == TEXT("facing_coherence")) Ix.facing_coherence = I;
        else if (Key == TEXT("kitchen_dining_distance")) Ix.kitchen_dining = I;
        else if (Key == TEXT("fridge_door")) Ix.fridge_door = I;
        else continue;
        ++Found;
    }
    check(Found == 17);
    return true;
}

void FPlanner::Describe(TArray<FArrangeGroupInfo> &Out) const
{
    for (const FGroup &G : Groups)
    {
        FArrangeGroupInfo Info;
        Info.bMovable = G.bMovable;
        for (const FMember &M : G.M) Info.MemberIds.Add(Scene.Items[M.ItemIndex].Id);
        Info.BaseId = Info.MemberIds[0];
        Out.Add(Info);
    }
}
void FPlanner::Place(const FGroup &G, const FPose &P, int32 GroupIndex, TArray<FW> &Out) const
{
    const FMember &Base = G.M[0];
    const double Dy = P.Yaw - Base.Yaw0;
    for (int32 K = 0; K < G.M.Num(); ++K)
    {
        const FMember &M = G.M[K];
        const FV Rel = Rotated(FV(M.X0 - Base.X0, M.Z0 - Base.Z0), Dy);
        const double Yaw = M.Yaw0 + Dy;
        FW W;
        W.M = &M;
        W.Box = MakeBox(P.X + Rel.X, P.Z + Rel.Y, Yaw, M.SX, M.SY, M.Base, M.H);
        W.Front = W.Box.Ey * (M.bFrontPositiveY ? 1.0 : -1.0);
        W.Top = M.Base + M.H;
        W.Group = GroupIndex;
        W.bBase = K == 0;
        W.bMovable = G.bMovable;
        W.Cat = M.Cat;
        Out.Add(W);
    }
}
void FPlanner::World(const TArray<FPose> &Poses, TArray<FW> &Out) const
{
    Out.Reset();
    for (int32 G = 0; G < Groups.Num(); ++G) Place(Groups[G], Poses[G], G, Out);
}

// ---------------------------------------------------------------- 3. must-keep conditions
// ADR-044 section 15 (replaces 11.1): how far (mm) a chair or stool may overlap a dining table or desk. A chair tucks in only
// when the table top is at least 550mm high, the chair faces the table (dot >= 0.7) and the rear 45% of its depth (the backrest
// side) stays out of the table; the front 55% may then overlap freely. A stool has no front: it keeps the old limit of half its depth.
bool IsTuckSeat(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bTuckSeat; }
bool IsTuckTop(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bTuckTop; }
double TuckAllowanceMm(const FW &A, const FW &B, double TuckMinMm)
{
    if (!A.bBase || !B.bBase) return 0;
    const FW *Seat = IsTuckSeat(A.Cat) && IsTuckTop(B.Cat) ? &A : (IsTuckSeat(B.Cat) && IsTuckTop(A.Cat) ? &B : nullptr);
    if (!Seat) return 0;
    const FW &Top = Seat == &A ? B : A;
    if (Top.Box.Z1 < TuckMinMm) return 0; // a low table: nothing goes under it
    if (Seat->Cat == EFurnitureCategory::Stool) return Seat->M->SY / 2 + GapMm; // Penetration() counts the 1mm gap as overlap too
    const FV ToTable = Top.Box.C - Seat->Box.C;
    if (ToTable.SizeSquared() > 1e-9 && Dot(Seat->Front, ToTable.GetSafeNormal()) < TuckFacingDot) return 0; // not facing the table
    FBoxO Rear = Seat->Box; // the backrest side: the rear 45% of the chair's depth
    Rear.Hy = Seat->Box.Hy * TuckBackShare;
    Rear.C = Seat->Box.C - Seat->Front * (Seat->Box.Hy - Rear.Hy);
    if (Penetration(Rear, Top.Box, 0.0) > 0) return 0; // the backrest is in the table
    return 1e9; // only the front 55% of the chair reaches into the table
}
// ADR-044 section 15: what may stand in front of a sofa / armchair (a low table, a side table, a lamp, a plant, a rug) and an appliance (a rug).
bool IsFrontPermitted(EFurnitureCategory Owner, EFurnitureCategory Other)
{
    if (Other == EFurnitureCategory::Rug) return true;
    if (Owner == EFurnitureCategory::Appliance) return false;
    return Other == EFurnitureCategory::CoffeeTable || Other == EFurnitureCategory::SideTable || Other == EFurnitureCategory::Lamp || Other == EFurnitureCategory::Plant;
}
// A strip of Depth mm in front of a piece (from its front face), Width mm wide, over the whole height.
FBoxO FrontBoxOf(const FW &A, double Depth, double Width)
{
    FBoxO R = A.Box;
    R.C = A.Box.C + A.Front * (A.Box.Hy + Depth / 2);
    R.Hx = Width / 2, R.Hy = Depth / 2, R.Z0 = 0, R.Z1 = 2500;
    return R;
}
FBoxO BackBoxOf(const FW &A, double Depth, double Width)
{
    FBoxO R = A.Box;
    R.C = A.Box.C - A.Front * (A.Box.Hy + Depth / 2);
    R.Hx = Width / 2, R.Hy = Depth / 2, R.Z0 = 0, R.Z1 = 2500;
    return R;
}
// ADR-044 section 3, condition 1 (furniture and walls/columns do not overlap): how far (mm) a box sticks out of the room,
// measured to the inner face of the walls. Corners outside the outline count extra.
double FPlanner::RoomViolation(const FBoxO &B) const
{
    FV Corners[4];
    B.Corners(Corners);
    double V = 0;
    for (const FV &C : Corners)
        if (!PointInRoom(Room, C, true))
        {
            double D = TNumericLimits<double>::Max();
            for (const FEdge &E : Edges) D = FMath::Min(D, SegmentPointDistance(C, E.A, E.B));
            V += 50 + D;
        }
    if (V > 0) return V;
    for (const FEdge &E : Edges)
    {
        const double Inset = E.bBuilt ? WallInsetMm : 0.5;
        const double D = SegmentBoxDistance(E.A, E.B, B);
        if (D < Inset - 1e-3) V += Inset - D;
    }
    return V;
}

// Everything section 3 asks for, as one number of millimetres (0 = all kept). Conditions among fixed things only are
// not counted: nothing the plan does can change them.
double FPlanner::Violation(const TArray<FW> &W, bool bReach, int32 *Unreachable, int32 *Pairs, FViolationParts *Parts) const
{
    double V = 0;
    FViolationParts Local;
    FViolationParts &P = Parts ? *Parts : Local;
    const int32 N = W.Num();
    for (int32 I = 0; I < N; ++I)
    {
        const FW &A = W[I];
        if (A.bMovable)
        {
            const double Rv = RoomViolation(A.Box); // condition 1: walls
            V += Rv, P.Room += Rv;
            if (Rv > 0 && Parts) P.Worst += A.M->Name + TEXT(" out of room; "), P.Items.Add({ECond::Room, A.M->Name, FString(), Rv, 0});
            for (const FBoxO &F : HardFixed)
            {
                const double Pn = Penetration(A.Box, F, GapMm); // conditions 1 and 2: columns, free walls, door swings
                V += Pn, P.Fixed += Pn;
                // ADR-046 section 4.1: a rug in a door swing is a condition of its own name (never relaxed, like the swings of every piece)
                if (Pn > 0 && Parts) P.Worst += A.M->Name + FString::Printf(TEXT(" in column/door swing (%.0f); "), Pn), P.Items.Add({A.Cat == EFurnitureCategory::Rug ? ECond::RugDoor : ECond::Fixed, A.M->Name, FString(), Pn, 0});
            }
        }
        for (int32 J = I + 1; J < N; ++J)
        {
            const FW &B = W[J];
            if (A.Group == B.Group || (!A.bMovable && !B.bMovable)) continue;
            double Pn = Penetration(A.Box, B.Box, GapMm); // condition 1: furniture against furniture
            Pn = FMath::Max(0.0, Pn - TuckAllowanceMm(A, B, TuckMin())); // ADR-044 section 15: a chair may tuck under a dining table or desk only facing it, backrest side clear
            V += Pn, P.Pair += Pn;
            if (Pn > 0 && Parts) P.Worst += A.M->Name + TEXT(" overlaps ") + B.M->Name + FString::Printf(TEXT(" (%.0f); "), Pn), P.Items.Add({ECond::Pair, A.M->Name, B.M->Name, Pn, 0});
        }
        if (A.bBase && IsStorage(A.Cat))
        {
            // condition 4: nothing stands in front of a storage door (600mm; a TV board 300mm, ADR-044 11.2)
            const double Fs = A.M->bFrontPositiveY ? 1.0 : -1.0;
            const double Front = A.Cat == EFurnitureCategory::TvBoard ? TvBoardFrontMm * Relax.TvBoard : StorageFrontMm * Relax.Storage;
            FBoxO Region = A.Box;
            Region.C = A.Box.C + A.Box.Ey * (Fs * (A.M->SY / 2 + Front / 2));
            Region.Hy = Front / 2;
            Region.Z0 = 0, Region.Z1 = 2500;
            for (int32 J = 0; J < N; ++J)
            {
                if (W[J].Group == A.Group || (!A.bMovable && !W[J].bMovable)) continue;
                const double Pn = Penetration(Region, W[J].Box, -FrontTolMm); // a fraction of a millimetre of tolerance on the front distance
                V += Pn, P.Storage += Pn;
                if (Pn > 0 && Parts)
                    P.Worst += A.M->Name + TEXT(" front blocked by ") + W[J].M->Name + FString::Printf(TEXT(" (%.0f); "), Pn),
                        P.Items.Add({A.Cat == EFurnitureCategory::TvBoard ? ECond::TvBoardFront : ECond::Storage, A.M->Name, W[J].M->Name, Pn, Front});
            }
        }
        if (A.bBase && (A.Cat == EFurnitureCategory::Sofa || A.Cat == EFurnitureCategory::Armchair || A.Cat == EFurnitureCategory::Appliance))
        {
            // ADR-044 section 15: clear space in front of a sofa / armchair (600mm) and of an appliance (900mm from 1200mm wide, else 600mm)
            const double Fs = A.M->bFrontPositiveY ? 1.0 : -1.0;
            const double Front = A.Cat == EFurnitureCategory::Appliance ? (A.M->SX >= ApplianceWideMm ? ApplianceWideFrontMm : ApplianceFrontMm) * Relax.Appliance : SeatFrontMm * Relax.Seat;
            FBoxO Region = A.Box;
            Region.C = A.Box.C + A.Box.Ey * (Fs * (A.M->SY / 2 + Front / 2));
            Region.Hy = Front / 2;
            Region.Z0 = 0, Region.Z1 = 2500;
            for (int32 J = 0; J < N; ++J)
            {
                if (W[J].Group == A.Group || (!A.bMovable && !W[J].bMovable) || IsFrontPermitted(A.Cat, W[J].Cat)) continue;
                if (A.Cat != EFurnitureCategory::Appliance && W[J].bBase && W[J].Cat == EFurnitureCategory::DiningTable && W[J].Box.Z1 < TuckMin()) continue; // a table under 550mm is a low table (section 16)
                const double Pn = Penetration(Region, W[J].Box, -FrontTolMm);
                V += Pn, P.Seat += Pn;
                if (Pn > 0 && Parts)
                    P.Worst += A.M->Name + TEXT(" front occupied by ") + W[J].M->Name + FString::Printf(TEXT(" (%.0f); "), Pn),
                        P.Items.Add({A.Cat == EFurnitureCategory::Appliance ? ECond::Appliance : ECond::Seat, A.M->Name, W[J].M->Name, Pn, Front});
            }
        }
    }
    V += SpaceViolation(W, P, Parts != nullptr);
    V += ViewViolation(W, P, Parts != nullptr);
    V += ExitWindowViolation(W, P, Parts != nullptr);
    if (bReach && V <= 0)
    {
        int32 Un = 0, Pr = 0;
        CountReach(W, false, Un, Pr); // condition 3
        if (Unreachable) *Unreachable = Un;
        if (Pairs) *Pairs = Pr;
        V += 300.0 * Un, P.Reach += 300.0 * Un;
        if (Un > 0 && Parts) P.Items.Add({ECond::Reach, FString(), FString(), 300.0 * Un, WalkWidthMm * Relax.Walk});
    }
    return V;
}

// The chair's destination (ADR-044 15.2 (6)): the dining table or desk within 600mm in front of it that it faces (dot >= 0.7).
int32 FPlanner::ChairTarget(const TArray<FW> &W, int32 Chair) const
{
    const FW &A = W[Chair];
    const FBoxO R = FrontBoxOf(A, ChairTableReachMm, A.M->SX);
    int32 Best = INDEX_NONE;
    double BestD = TNumericLimits<double>::Max();
    for (int32 J = 0; J < W.Num(); ++J)
    {
        const FW &T = W[J];
        if (!T.bBase || !IsTuckTop(T.Cat) || Penetration(R, T.Box, -1.0) <= 0) continue;
        const FV To = T.Box.C - A.Box.C;
        if (To.SizeSquared() > 1e-9 && Dot(A.Front, To.GetSafeNormal()) < TuckFacingDot) continue;
        if (To.Size() < BestD) BestD = To.Size(), Best = J;
    }
    return Best;
}
// ADR-044 section 16.2 condition 12: the quadrilateral joining the two ends of the front edge of a sofa (an armchair when the room has no sofa) and the two
// ends of the screen of the TV it faces holds nothing but a coffee table, a rug, a low table (under 550mm) and pieces up to 400mm high.
FString FPlanner::ConditionName(ECond C)
{
    switch (C)
    {
    case ECond::Room: return TEXT("壁の内側に収まる");
    case ECond::Fixed: return TEXT("柱やドアの開く範囲と重ならない");
    case ECond::Pair: return TEXT("家具同士が重ならない");
    case ECond::Storage: return TEXT("収納の前の空き");
    case ECond::TvBoardFront: return TEXT("テレビ台の前の空き");
    case ECond::Seat: return TEXT("ソファ・椅子の前の空き");
    case ECond::Appliance: return TEXT("家電の前の空き");
    case ECond::BedSide: return TEXT("ベッドの横の空き");
    case ECond::DeskFront: return TEXT("机の前の空き");
    case ECond::ChairBack: return TEXT("椅子を引く空き");
    case ECond::ChairFacing: return TEXT("椅子の向き（テーブルに向かう・壁を向かない）");
    case ECond::ArmchairWall: return TEXT("椅子と壁の間");
    case ECond::Tip: return TEXT("背の高い家具が倒れる範囲");
    case ECond::Reach: return TEXT("入口から歩いて行ける通り道");
    case ECond::View: return TEXT("テレビを見る範囲");
    case ECond::RugDoor: return TEXT("ラグがドアの開く範囲に掛からない");
    case ECond::ExitWindow: return TEXT("掃き出し窓の前の空き");
    }
    return FString();
}

TArray<FString> FPlanner::ProblemSentences(const FViolationParts &P, int32 Max)
{
    // the same condition of the same pieces once, with the amounts added up; the largest first
    TArray<FViolationItem> Rows;
    for (const FViolationItem &It : P.Items)
    {
        FViolationItem *Same = Rows.FindByPredicate([&](const FViolationItem &R) { return R.Cond == It.Cond && R.Name == It.Name && R.Other == It.Other; });
        if (Same) Same->Amount += It.Amount;
        else Rows.Add(It);
    }
    Rows.StableSort([](const FViolationItem &A, const FViolationItem &B) { return A.Amount > B.Amount; });
    TArray<FString> Out;
    for (const FViolationItem &R : Rows)
    {
        if (Out.Num() >= Max) break;
        const FString Need = FString::Printf(TEXT("%.0fmm"), R.NeedMm);
        FString Line;
        switch (R.Cond)
        {
        case ECond::Room: Line = R.Name + TEXT("が壁からはみ出しています"); break;
        case ECond::Fixed: Line = R.Name + TEXT("が柱やドアの開く範囲に重なっています"); break;
        case ECond::Pair: Line = R.Name + TEXT("と") + R.Other + TEXT("が重なっています"); break;
        case ECond::Storage:
        case ECond::TvBoardFront:
        case ECond::Seat:
        case ECond::Appliance: Line = R.Name + TEXT("の前の空き（") + Need + TEXT("）に") + R.Other + TEXT("があります"); break;
        case ECond::BedSide: Line = R.Name + TEXT("の横に") + Need + TEXT("の空きがありません"); break;
        case ECond::DeskFront: Line = R.Name + TEXT("の前に") + Need + TEXT("の空きがありません"); break;
        case ECond::ChairBack: Line = R.Name + TEXT("の後ろに椅子を引く空き（") + Need + TEXT("）がありません"); break;
        case ECond::ChairFacing: Line = R.Name + TEXT("が向かうテーブルがないか、前の壁まで") + Need + TEXT("ありません"); break;
        case ECond::ArmchairWall: Line = R.Name + TEXT("の前の壁まで") + Need + TEXT("ありません"); break;
        case ECond::Tip: Line = R.Name + TEXT("が倒れたとき、ベッド・ソファ・ドアにかかります"); break;
        case ECond::Reach: Line = TEXT("入口から歩いて行けない家具があります（通り道の幅") + Need + TEXT("）"); break;
        case ECond::View: Line = R.Other + TEXT("が、") + R.Name + TEXT("からテレビを見る範囲に入っています"); break;
        case ECond::RugDoor: Line = R.Name + TEXT("（ラグ）がドアの開く範囲か柱に掛かっています"); break;
        case ECond::ExitWindow: Line = TEXT("掃き出し窓の前（奥行900mm、幅") + Need + TEXT("）に") + R.Name + TEXT("があります"); break;
        }
        Out.Add(Line);
    }
    return Out;
}

TArray<FString> FPlanner::HintSentences(const FViolationParts &P)
{
    // the two conditions that are broken the most in the closest arrangement found, with the pieces they concern
    struct FSum { ECond Cond; double Amount = 0; TArray<FString> Names; };
    TArray<FSum> Sums;
    for (const FViolationItem &It : P.Items)
    {
        FSum *S = Sums.FindByPredicate([&](const FSum &X) { return X.Cond == It.Cond; });
        if (!S) S = &Sums.Add_GetRef({It.Cond});
        S->Amount += It.Amount;
        if (!It.Name.IsEmpty()) S->Names.AddUnique(It.Name);
        if (!It.Other.IsEmpty()) S->Names.AddUnique(It.Other);
    }
    Sums.StableSort([](const FSum &A, const FSum &B) { return A.Amount > B.Amount; });
    TArray<FString> Out;
    for (int32 I = 0; I < Sums.Num() && I < 2; ++I)
    {
        TArray<FString> Names = Sums[I].Names;
        if (Names.Num() > 3) Names.SetNum(3);
        Out.Add(TEXT("足りない条件: ") + ConditionName(Sums[I].Cond) + (Names.IsEmpty() ? FString() : TEXT("（") + FString::Join(Names, TEXT("・")) + TEXT("）")));
    }
    if (!Out.IsEmpty())
        Out.Add(TEXT("関係する家具のロックを外す、「使わない」にする、または「もう一度計算」で別の探し方を試すと、案が出ることがあります"));
    return Out;
}

// ADR-046 section 4.2. The strip in front of the window: along its width, from the wall face (50mm inside the outline) 900mm into the room. Each
// piece (rugs aside) that reaches into it blocks the stretch of the width it covers there; the widest stretch left is the gap.
double FPlanner::ExitWindowGap(const FWindow &Wn, const TArray<FW> &W, bool bFixedOnly, FString *Blocker) const
{
    const FV T(-Wn.Inward.Y, Wn.Inward.X);
    const double Half = Wn.Width / 2, D0 = WallFaceMm, D1 = WallFaceMm + ExitWindowFrontMm;
    TArray<TPair<double, double>> Spans;
    double Biggest = 0;
    auto AddBox = [&](const FBoxO &B, const FString *Name) {
        FV Cs[4];
        B.Corners(Cs);
        TArray<FV, TInlineAllocator<12>> Poly;
        for (const FV &C : Cs) Poly.Add(FV(Dot(C - Wn.Centre, T), Dot(C - Wn.Centre, Wn.Inward)));
        // clip to the strip: along <= Half, along >= -Half, depth <= D1, depth >= D0 (Sutherland-Hodgman, as tools/check_arrangement.py)
        for (int32 Side = 0; Side < 4 && Poly.Num() > 0; ++Side)
        {
            const int32 Axis = Side < 2 ? 0 : 1;
            const double Lim = Side == 0 ? Half : Side == 1 ? -Half : Side == 2 ? D1 : D0;
            const bool bBelow = Side == 0 || Side == 2;
            TArray<FV, TInlineAllocator<12>> In = Poly;
            Poly.Reset();
            for (int32 I = 0; I < In.Num(); ++I)
            {
                const FV &Pa = In[I], &Pb = In[(I + 1) % In.Num()];
                const double A = Axis == 0 ? Pa.X : Pa.Y, Bv = Axis == 0 ? Pb.X : Pb.Y;
                const bool bAin = bBelow ? A <= Lim : A >= Lim, bBin = bBelow ? Bv <= Lim : Bv >= Lim;
                if (bAin) Poly.Add(Pa);
                if (bAin != bBin) Poly.Add(Pa + (Pb - Pa) * ((Lim - A) / (Bv - A)));
            }
        }
        if (Poly.Num() < 3) return;
        double Lo = TNumericLimits<double>::Max(), Hi = -TNumericLimits<double>::Max();
        for (const FV &Q : Poly) Lo = FMath::Min(Lo, Q.X), Hi = FMath::Max(Hi, Q.X);
        if (Hi - Lo <= 1.0) return;
        Spans.Add({Lo, Hi});
        if (Name && Blocker && Hi - Lo > Biggest) Biggest = Hi - Lo, *Blocker = *Name;
    };
    for (const FW &M : W)
        if (M.Cat != EFurnitureCategory::Rug && (!bFixedOnly || !M.bMovable)) AddBox(M.Box, &M.M->Name);
    Spans.Sort([](const TPair<double, double> &A, const TPair<double, double> &B) { return A.Key < B.Key; });
    double Best = 0, At = -Half;
    for (const TPair<double, double> &S : Spans)
    {
        if (S.Key > At) Best = FMath::Max(Best, S.Key - At);
        At = FMath::Max(At, S.Value);
    }
    return FMath::Max(Best, Half - At);
}
double FPlanner::ExitWindowViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const
{
    double V = 0;
    for (const int32 I : HardExitWindows)
    {
        const FWindow &Wn = Windows[I];
        const double Need = FMath::Min(ExitWindowFrontMm, Wn.Width);
        FString Blocker;
        const double Gap = ExitWindowGap(Wn, W, false, bNotes ? &Blocker : nullptr);
        if (Gap >= Need) continue;
        V += Need - Gap, P.Exit += Need - Gap;
        if (bNotes) P.Worst += Blocker + TEXT(" in front of a walk-through window; "), P.Items.Add({ECond::ExitWindow, Blocker, FString(), Need - Gap, Need});
    }
    return V;
}

double FPlanner::ViewViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const
{
    if (Relax.bNoView) return 0;
    const int32 N = W.Num();
    int32 Tv = INDEX_NONE;
    bool bSofa = false;
    for (int32 I = 0; I < N; ++I)
    {
        if (W[I].Cat == EFurnitureCategory::Tv && Tv == INDEX_NONE) Tv = I;
        if (W[I].bBase && W[I].Cat == EFurnitureCategory::Sofa) bSofa = true;
    }
    if (Tv == INDEX_NONE) return 0;
    const FW &T = W[Tv];
    double V = 0;
    for (int32 I = 0; I < N; ++I)
    {
        const FW &S = W[I];
        if (!S.bBase || S.Cat != (bSofa ? EFurnitureCategory::Sofa : EFurnitureCategory::Armchair)) continue;
        const FV To = T.C() - S.C();
        const double L = To.Size();
        if (L < 1 || Dot(S.Front, To / L) < ViewFacingDot || Dot(T.Front, -To / L) < ViewTvFacingDot) continue;
        const FV Sf = S.C() + S.Front * S.Box.Hy, Tf = T.C() + T.Front * T.Box.Hy;
        const FV Sr = S.Box.Ex * S.Box.Hx; // half the seat's width; the screen's half width is taken along the same side
        const FV Tr = T.Box.Ex * (Dot(T.Box.Ex, S.Box.Ex) < 0 ? -T.Box.Hx : T.Box.Hx);
        const FV Q[4] = {Sf - Sr, Sf + Sr, Tf + Tr, Tf - Tr};
        for (int32 J = 0; J < N; ++J)
        {
            const FW &B = W[J];
            if (J == I || J == Tv || B.Group == T.Group) continue;
            if (B.Cat == EFurnitureCategory::Rug || B.Cat == EFurnitureCategory::CoffeeTable || B.Box.Z1 <= ViewLowMm) continue;
            if (B.bBase && B.Cat == EFurnitureCategory::DiningTable && B.Box.Z1 < TuckMin()) continue; // a low table
            if (!S.bMovable && !B.bMovable && !T.bMovable) continue;
            const double Pn = FMath::Max(0.0, PenetrationPoly(Q, B.Box) - 1.0);
            V += Pn, P.View += Pn;
            if (Pn > 0 && bNotes) P.Worst += B.M->Name + TEXT(" stands in the viewing range of ") + S.M->Name + FString::Printf(TEXT(" (%.0f); "), Pn), P.Items.Add({ECond::View, S.M->Name, B.M->Name, Pn, 0});
        }
    }
    return V;
}
// ADR-044 section 15.2 conditions 5 (space to use), 6 (chairs with somewhere to go) and 8 (tipping furniture), in millimetres.
double FPlanner::SpaceViolation(const TArray<FW> &W, FViolationParts &P, bool bNotes) const
{
    const int32 N = W.Num();
    double V = 0;
    // what stands in the region: Mov from movable pieces, Cst from fixed pieces and (when asked) the walls
    auto Scan = [&](const FBoxO &R, const FW &A, bool bIgnoreSeats, bool bRoom, double &Mov, double &Cst) {
        Mov = Cst = 0;
        for (int32 J = 0; J < N; ++J)
        {
            const FW &B = W[J];
            if (B.Group == A.Group || B.Cat == EFurnitureCategory::Rug || (bIgnoreSeats && IsTuckSeat(B.Cat))) continue;
            const double Pn = Penetration(R, B.Box, -1.0);
            (B.bMovable ? Mov : Cst) += Pn;
        }
        if (bRoom) Cst += RoomViolation(R);
    };
    auto Cost = [](const FW &A, double Mov, double Cst) { return A.bMovable ? Mov + Cst : Mov; };
    auto Note = [&](const FW &A, const TCHAR *What, double Amount, ECond Cond, double NeedMm) {
        if (bNotes && Amount > 0) P.Worst += A.M->Name + What + FString::Printf(TEXT(" (%.0f); "), Amount), P.Items.Add({Cond, A.M->Name, FString(), Amount, NeedMm});
    };
    for (int32 I = 0; I < N; ++I)
    {
        const FW &A = W[I];
        if (!A.bBase) continue;
        double Mov = 0, Cst = 0;
        if (A.Cat == EFurnitureCategory::Bed)
        {
            // (5) one long side keeps 500mm free over the bed's length
            const bool bLongX = A.M->SX >= A.M->SY;
            double Best = TNumericLimits<double>::Max();
            for (const double Side : {-1.0, 1.0})
            {
                FBoxO R = A.Box;
                R.Z0 = 0, R.Z1 = 2500;
                if (bLongX) R.C = A.Box.C + A.Box.Ey * (Side * (A.Box.Hy + BedSideMm * Relax.BedSide / 2)), R.Hy = BedSideMm * Relax.BedSide / 2;
                else R.C = A.Box.C + A.Box.Ex * (Side * (A.Box.Hx + BedSideMm * Relax.BedSide / 2)), R.Hx = BedSideMm * Relax.BedSide / 2;
                Scan(R, A, false, true, Mov, Cst);
                const double C = A.bMovable ? Mov + Cst : (Cst > 0 ? TNumericLimits<double>::Max() : Mov);
                Best = FMath::Min(Best, C);
            }
            if (Best < TNumericLimits<double>::Max()) V += Best, P.Use += Best, Note(A, TEXT(" has no free side"), Best, ECond::BedSide, BedSideMm * Relax.BedSide);
        }
        else if (A.Cat == EFurnitureCategory::Desk)
        {
            // (5) 750mm in front of a desk; its chairs may stand there
            Scan(FrontBoxOf(A, DeskFrontMm * Relax.DeskFront, A.M->SX), A, true, true, Mov, Cst);
            const double C = Cost(A, Mov, Cst);
            V += C, P.Use += C, Note(A, TEXT(" desk front blocked"), C, ECond::DeskFront, DeskFrontMm * Relax.DeskFront);
        }
        else if (A.Cat == EFurnitureCategory::Chair)
        {
            const int32 Tg = ChairTarget(W, I);
            if (Tg != INDEX_NONE && W[Tg].Cat == EFurnitureCategory::DiningTable)
            {
                // (5) 300mm free behind a dining chair
                Scan(BackBoxOf(A, DiningChairBackMm * Relax.ChairBack, A.M->SX), A, false, true, Mov, Cst);
                const double C = Cost(A, Mov, Cst);
                V += C, P.Use += C, Note(A, TEXT(" no room to pull back"), C, ECond::ChairBack, DiningChairBackMm * Relax.ChairBack);
            }
            if (A.bMovable)
            {
                // (6) a chair with nowhere to go, or facing a wall
                double C = 0;
                if (Tg == INDEX_NONE && bRoomHasTable && !Relax.bNoChairNeedsTable) C += 300;
                C += RoomViolation(FrontBoxOf(A, ChairWallMm * Relax.ChairWall, A.M->SX));
                V += C, P.Use += C, Note(A, TEXT(" chair has no table to face / faces a wall"), C, ECond::ChairFacing, ChairWallMm * Relax.ChairWall);
            }
        }
        else if (A.Cat == EFurnitureCategory::Armchair && A.bMovable)
        {
            const double C = RoomViolation(FrontBoxOf(A, ChairWallMm * Relax.ChairWall, A.M->SX)); // (6) not facing a wall
            V += C, P.Use += C, Note(A, TEXT(" armchair faces a wall"), C, ECond::ArmchairWall, ChairWallMm * Relax.ChairWall);
        }
        if (!Relax.bNoTip && A.M->H >= TallMm && A.M->Base <= 0)
        {
            // (8) the zone it covers when it tips forwards (as long as it is tall): not over a bed / sofa / armchair, a door swing or the space before a door
            const FBoxO Zone = FrontBoxOf(A, A.M->H, A.M->SX);
            double C = 0;
            for (int32 J = 0; J < N; ++J)
            {
                const FW &B = W[J];
                if (!B.bBase || B.Group == A.Group || (B.Cat != EFurnitureCategory::Bed && B.Cat != EFurnitureCategory::Sofa && B.Cat != EFurnitureCategory::Armchair)) continue;
                if (!A.bMovable && !B.bMovable) continue;
                C += Penetration(Zone, B.Box, 0.0);
            }
            if (A.bMovable)
                for (const FBoxO &Dz : DoorZones) C += Penetration(Zone, Dz, 0.0);
            V += C, P.Tip += C, Note(A, TEXT(" tips onto a bed/sofa/door"), C, ECond::Tip, 0);
        }
    }
    return V;
}

int32 FPlanner::NearestCell(const FV &P) const
{
    const int32 I = FMath::RoundToInt((P.X - GridOrigin.X) / WalkGridMm), J = FMath::RoundToInt((P.Y - GridOrigin.Y) / WalkGridMm);
    if (I < I0 || I >= I0 + NX || J < J0 || J >= J0 + NY) return -1;
    return CellIndex(I, J);
}
// Free(P) of Passage(), restricted to this room: inside the outline, 50mm + radius from the walls, radius from boxes.
bool FPlanner::StaticCellOk(const FV &P, double Radius, const TArray<FBoxO> &Boxes) const
{
    if (!PointInRoom(Room, P, true)) return false;
    for (const FEdge &E : Edges)
        if (E.bBuilt && SegmentPointDistance(P, E.A, E.B) < Radius + WallFaceMm) return false;
    for (const FBoxO &B : Boxes)
        if (DistanceToBox(P, B) < Radius) return false;
    return true;
}
void FPlanner::StampDynamic(const TArray<FW> &W, bool bMovableOnly) const
{
    FMemory::Memzero(Dyn.GetData(), Dyn.Num());
    const double R450 = WalkWidthMm * Relax.Walk / 2 + WalkSlackMm, R600 = WalkSoftWidthMm / 2 + WalkSlackMm;
    for (const FW &M : W)
    {
        if (bMovableOnly && !M.bMovable) continue;
        if (M.Box.Z0 >= 1800 || M.Box.Z1 <= 0) continue;
        FV Corners[4];
        M.Box.Corners(Corners);
        FV Lo = Corners[0], Hi = Corners[0];
        for (const FV &C : Corners) Lo = FV(FMath::Min(Lo.X, C.X), FMath::Min(Lo.Y, C.Y)), Hi = FV(FMath::Max(Hi.X, C.X), FMath::Max(Hi.Y, C.Y));
        const int32 Ia = FMath::Max(I0, FMath::FloorToInt((Lo.X - R600 - GridOrigin.X) / WalkGridMm)), Ib = FMath::Min(I0 + NX - 1, FMath::CeilToInt((Hi.X + R600 - GridOrigin.X) / WalkGridMm));
        const int32 Ja = FMath::Max(J0, FMath::FloorToInt((Lo.Y - R600 - GridOrigin.Y) / WalkGridMm)), Jb = FMath::Min(J0 + NY - 1, FMath::CeilToInt((Hi.Y + R600 - GridOrigin.Y) / WalkGridMm));
        for (int32 J = Ja; J <= Jb; ++J)
            for (int32 I = Ia; I <= Ib; ++I)
            {
                const double D = DistanceToBox(FV(GridOrigin.X + I * WalkGridMm, GridOrigin.Y + J * WalkGridMm), M.Box);
                uint8 &F = Dyn[CellIndex(I, J)];
                if (D < R450) F |= 1;
                if (D < R600) F |= 2;
            }
    }
}
// Breadth-first walk on the lattice from a door; the cells reached are marked with a fresh stamp.
void FPlanner::Flood(int32 StartCell, bool bNarrow, TArray<int32> &Reached) const
{
    Reached.Reset();
    ++MarkNow;
    const TArray<uint8> &Ok = bNarrow ? StaticOk600 : StaticOk450;
    const uint8 Bit = bNarrow ? 2 : 1;
    if (StartCell < 0 || !Ok[StartCell] || (Dyn[StartCell] & Bit)) return;
    Queue.Reset();
    Queue.Add(StartCell);
    Mark[StartCell] = MarkNow;
    for (int32 Head = 0; Head < Queue.Num(); ++Head)
    {
        const int32 At = Queue[Head];
        Reached.Add(At);
        const int32 X = At % NX, Y = At / NX;
        for (int32 Dy = -1; Dy <= 1; ++Dy)
            for (int32 Dx = -1; Dx <= 1; ++Dx)
            {
                const int32 Xn = X + Dx, Yn = Y + Dy;
                if ((!Dx && !Dy) || Xn < 0 || Yn < 0 || Xn >= NX || Yn >= NY) continue;
                const int32 C = Yn * NX + Xn;
                if (Mark[C] != MarkNow && Ok[C] && !(Dyn[C] & Bit))
                {
                    Mark[C] = MarkNow;
                    Queue.Add(C);
                }
            }
    }
}
// "In front of" a seat, bed or desk: some reached cell within 600mm of the box.
bool FPlanner::TargetReached(const FBoxO &Target, int32 Stamp, double Reach) const
{
    FV Corners[4];
    Target.Corners(Corners);
    FV Lo = Corners[0], Hi = Corners[0];
    for (const FV &C : Corners) Lo = FV(FMath::Min(Lo.X, C.X), FMath::Min(Lo.Y, C.Y)), Hi = FV(FMath::Max(Hi.X, C.X), FMath::Max(Hi.Y, C.Y));
    const int32 Ia = FMath::Max(I0, FMath::FloorToInt((Lo.X - Reach - GridOrigin.X) / WalkGridMm)), Ib = FMath::Min(I0 + NX - 1, FMath::CeilToInt((Hi.X + Reach - GridOrigin.X) / WalkGridMm));
    const int32 Ja = FMath::Max(J0, FMath::FloorToInt((Lo.Y - Reach - GridOrigin.Y) / WalkGridMm)), Jb = FMath::Min(J0 + NY - 1, FMath::CeilToInt((Hi.Y + Reach - GridOrigin.Y) / WalkGridMm));
    for (int32 J = Ja; J <= Jb; ++J)
        for (int32 I = Ia; I <= Ib; ++I)
            if (Mark[CellIndex(I, J)] == Stamp && DistanceToBox(FV(GridOrigin.X + I * WalkGridMm, GridOrigin.Y + J * WalkGridMm), Target) <= Reach) return true;
    return false;
}
// ADR-044 15.2 (7): the other doors, the windows people walk out of, and the fronts of appliances and storage.
void FPlanner::ExtraTargets(const TArray<FW> &W, TArray<FExtra> &Out) const
{
    Out.Reset();
    if (Relax.bNoExtraReach) return;
    for (int32 D = 0; D < Doors.Num(); ++D)
        if (Doors[D].bUsable)
        {
            FExtra T;
            T.Box = MakeBox(Doors[D].Eye.X, Doors[D].Eye.Y, 0, 100, 100, 0, 2000);
            T.Reach = 300, T.Key = D, T.Door = D;
            Out.Add(T);
        }
    for (int32 I = 0; I < Windows.Num(); ++I)
        if (Windows[I].bExit)
        {
            const FV Tn(-Windows[I].Inward.Y, Windows[I].Inward.X);
            const FV C = Windows[I].Centre + Windows[I].Inward * (WallFaceMm + 100);
            FExtra T;
            T.Box = MakeBox(C.X, C.Y, -FMath::Atan2(Tn.Y, Tn.X), Windows[I].Width, 200, 0, 2000);
            T.Reach = 300, T.Key = 100 + I;
            Out.Add(T);
        }
    for (int32 K = 0; K < W.Num(); ++K)
        if (W[K].bBase && (W[K].Cat == EFurnitureCategory::Appliance || IsStorage(W[K].Cat)))
        {
            FExtra T;
            T.Box = FrontBoxOf(W[K], 100, W[K].M->SX);
            T.Reach = 400, T.Key = 1000 + K, T.bFixedOwner = !W[K].bMovable;
            Out.Add(T);
        }
}
// Condition 3: from every usable door, every seat / bed / desk can be walked up to with a 450mm wide path.
// With bNarrow the same is asked at 600mm (used by the rule "clearances").
void FPlanner::CountReach(const TArray<FW> &W, bool bNarrow, int32 &Unreachable, int32 &Pairs) const
{
    Unreachable = Pairs = 0;
    StampDynamic(W, true);
    TArray<int32> Reached;
    TArray<FExtra> Extra;
    if (!bNarrow) ExtraTargets(W, Extra);
    for (int32 D = 0; D < Doors.Num(); ++D)
    {
        if (!Doors[D].bUsable || (bNarrow && Doors[D].StartCell600 < 0)) continue;
        Flood(bNarrow ? Doors[D].StartCell600 : Doors[D].StartCell, bNarrow, Reached);
        const int32 Stamp = MarkNow;
        for (int32 K = 0; K < W.Num(); ++K)
        {
            if (!IsWalkTarget(W[K].Cat) || (Waived[D].IsValidIndex(K) && Waived[D][K])) continue;
            ++Pairs;
            if (!TargetReached(W[K].Box, Stamp)) ++Unreachable;
        }
        if (!bNarrow)
        {
            // ADR-044 15.2 (7)
            for (const FExtra &T : Extra)
            {
                if (T.Door == D || (T.Door >= 0 && T.Door < D) || (WaivedX.IsValidIndex(D) && WaivedX[D].Contains(T.Key))) continue;
                ++Pairs;
                if (!TargetReached(T.Box, Stamp, T.Reach)) ++Unreachable;
            }
        }
    }
}

// ---------------------------------------------------------------- 4. scored rules
struct FRuleVal
{
    bool bApplies = false;
    double Q = 0; // -1 .. +1 ; points = 10 * weight * Q
};

// All the rules read the same world list.
void FPlanner::Soft(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FSoftOut &Out) const
{
    const int32 NR = RuleKeys.Num();
    FRuleVal Val[40];
    const int32 NW = W.Num();
    int32 Tv = INDEX_NONE;
    TArray<int32, TInlineAllocator<8>> Viewers;

    RuleTidiness(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleFocalVisible(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleBalance(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleTallNearDoor(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleWindowLow(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleWindowSightline(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleNoBackToDoor(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleCirculation(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleConversationDistance(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleCoffeeTable(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    ComputeTvAndViewers(W, Tv, Viewers);
    RuleClearances(W, bNarrow, NarrowFailed, NarrowPairs, Val, Tv, Viewers);
    RuleTvGlare(W, bNarrow, NarrowFailed, NarrowPairs, Val, Tv, Viewers);
    RuleDeskWindow(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleColourRepeat(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleFacingCoherence(W, bNarrow, NarrowFailed, NarrowPairs, Val, Tv);
    RuleKitchenDiningDistance(W, bNarrow, NarrowFailed, NarrowPairs, Val);
    RuleFridgeDoor(W, bNarrow, NarrowFailed, NarrowPairs, Val);

    // ---- assemble: off rules are not counted, rules that this stage does not change stay at 0, weights multiply.
    Out.Total = 0;
    for (int32 I = 0; I < NR; ++I)
    {
        const FArrangementRuleInfo &Info = ArrangementRuleInfos()[I];
        Out.Points[I] = 0;
        Out.Raw[I] = 0;
        if (!Settings.IsOn(Info.Key)) { Out.State[I] = uint8(ERuleState::Off); continue; }
        // The three lighting rules are scored by ApplyLights() once the furniture is placed (section 12), not by the search.
        if (!Info.bUsedInStage2 || IsLightingRule(Info.Key)) { Out.State[I] = uint8(ERuleState::Unchanged); continue; }
        if (!Val[I].bApplies) { Out.State[I] = uint8(ERuleState::NoTarget); continue; }
        Out.State[I] = uint8(ERuleState::Scored);
        Out.Raw[I] = PointsPerRule * Val[I].Q + 0.0;
        Out.Points[I] = Out.Raw[I] * Settings.EffectiveWeight(Info.Key) + 0.0; // + 0.0 turns -0.0 into 0.0
        Out.Total += Out.Points[I];
    }
}

void FPlanner::RuleTidiness(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- tidiness  (ADR-044 2.1 "整理（壁・家具同士の揃え、向き、まとまり）", research: Merrell et al. 2011)
// Mean of these 0..1 components over the movable-or-not base furniture of the room:
//   a. the item's axes are parallel to the nearest wall (full within 1.5 degrees, none beyond 15);
//   b. wall furniture (placement wall, or storage/bed/TV board): its back is against a wall (full within 50mm of the
//      wall face, none at 350mm), facing into the room;
//   c. chairs and stools: next to a dining table or desk (gap <= 100mm, none at 600mm) and turned to it;
//   d. a coffee table or a sofa is centred on what it relates to (the sofa for the table, the TV for the sofa): full within 100mm, none at 500mm.
{
    double Sum = 0;
    int32 Count = 0;
    for (int32 I = 0; I < NW; ++I)
    {
        const FW &A = W[I];
        if (!A.bBase) continue;
        const FEdge *Near = nullptr;
        double NearD = TNumericLimits<double>::Max();
        for (const FEdge &E : Edges)
            if (E.bBuilt)
            {
                const double D = SegmentBoxDistance(E.A, E.B, A.Box);
                if (D < NearD) NearD = D, Near = &E;
            }
        if (Near)
        {
            const double Ang = FMath::Fmod(FMath::Abs(FMath::Atan2(A.Box.Ex.Y, A.Box.Ex.X) - FMath::Atan2(Near->T.Y, Near->T.X)), UE_DOUBLE_PI / 2);
            const double D = FMath::Min(Ang, UE_DOUBLE_PI / 2 - Ang) * 180.0 / UE_DOUBLE_PI;
            Sum += D < 1.5 ? 1.0 : Clamp01(1 - (D - 1.5) / 13.5);
            ++Count;
        }
        if (A.M->Place == EFurniturePlacement::Wall || IsStorage(A.Cat) || A.Cat == EFurnitureCategory::Bed)
        {
            double Best = 0;
            const FV BackC = A.C() - A.Front * (A.M->SY / 2);
            for (const FEdge &E : Edges)
            {
                if (!E.bBuilt || Dot(A.Front, E.N) < 0.95) continue;
                const double Along = Dot(BackC - E.A, E.T), Gap = Dot(BackC - E.A, E.N) - WallFaceMm;
                if (Along < -1 || Along > E.L + 1 || Gap < -5) continue;
                Best = FMath::Max(Best, Clamp01(1 - (Gap - 0) / 350.0));
            }
            Sum += Best;
            ++Count;
        }
        if (A.Cat == EFurnitureCategory::Chair || A.Cat == EFurnitureCategory::Stool)
        {
            double Best = 0;
            bool bAny = false;
            for (const FW &T : W)
                if (T.Cat == EFurnitureCategory::DiningTable || T.Cat == EFurnitureCategory::Desk)
                {
                    bAny = true;
                    const double Gap = DistanceToBox(A.C(), T.Box) - A.M->SY / 2;
                    const FV To = (T.C() - A.C()).GetSafeNormal();
                    const double Prox = Clamp01(1 - (Gap - 100) / 500.0), Face = Clamp01((Dot(A.Front, To) - 0.3) / 0.5);
                    Best = FMath::Max(Best, Prox * Face);
                }
            if (bAny) { Sum += Best; ++Count; }
        }
        if (A.Cat == EFurnitureCategory::CoffeeTable || A.Cat == EFurnitureCategory::Sofa)
        {
            const bool bTable = A.Cat == EFurnitureCategory::CoffeeTable;
            double Best = -1;
            for (const FW &T : W)
            {
                if (bTable ? T.Cat != EFurnitureCategory::Sofa : (T.Cat != EFurnitureCategory::Tv && T.Cat != EFurnitureCategory::TvBoard)) continue;
                // the relation is the one where the item lies in front of T (the table in front of the sofa) or T in front of the item (the sofa faces the TV)
                const FV Rel = A.C() - T.C();
                const FV Lead = bTable ? T.Front : A.Front;
                const FV Lat(-Lead.Y, Lead.X);
                const double Along = bTable ? Dot(Rel, T.Front) : -Dot(Rel, A.Front);
                if (Along <= 0) continue;
                Best = FMath::Max(Best, Clamp01(1 - (FMath::Abs(Dot(Rel, Lat)) - 100) / 400.0));
            }
            if (Best >= 0) { Sum += Best; ++Count; }
        }
    }
    if (Count > 0) Val[Ix.tidiness] = {true, 2 * Sum / Count - 1}; // 0..1 mapped to -1..+1: half-aligned furniture earns nothing
}
}

void FPlanner::RuleFocalVisible(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- focal_visible  (2.1 "主役を入口から見える位置に", rule of thumb)
// The focal piece is the bed, else the TV (or TV board), else the sofa, else the biggest piece. For each door (averaged): the share of
// 3 sight lines from a person just inside the door to the piece that no piece taller than 1200mm blocks, times
// 0.6 + 0.4 * how much the piece faces the door.
if (!Doors.IsEmpty())
{
    int32 Focal = INDEX_NONE;
    for (const EFurnitureCategory Pref : {EFurnitureCategory::Bed, EFurnitureCategory::Tv, EFurnitureCategory::TvBoard, EFurnitureCategory::Sofa})
    {
        for (int32 I = 0; I < NW && Focal == INDEX_NONE; ++I)
            if (W[I].Cat == Pref) Focal = I;
        if (Focal != INDEX_NONE) break;
    }
    if (Focal == INDEX_NONE)
    {
        double Area = 0;
        for (int32 I = 0; I < NW; ++I)
            if (W[I].bBase && W[I].M->SX * W[I].M->SY > Area) Area = W[I].M->SX * W[I].M->SY, Focal = I;
    }
    if (Focal != INDEX_NONE)
    {
        const FW &F = W[Focal];
        double Sum = 0;
        for (const FDoor &D : Doors)
        {
            int32 Seen = 0;
            for (const double Off : {-0.3, 0.0, 0.3})
            {
                const FV P = F.C() + F.Box.Ex * (Off * F.M->SX);
                bool bBlocked = false;
                for (int32 I = 0; I < NW && !bBlocked; ++I)
                    if (W[I].Group != F.Group && W[I].Top > 1200 && SegmentHitsBox(D.Eye, P, W[I].Box)) bBlocked = true;
                Seen += !bBlocked;
            }
            const double Facing = Clamp01(Dot(F.Front, (D.Eye - F.C()).GetSafeNormal()));
            Sum += (Seen / 3.0) * (0.6 + 0.4 * Facing);
        }
        Val[Ix.focal_visible] = {true, 2 * (Sum / Doors.Num()) - 1};
    }
}
}

void FPlanner::RuleBalance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- balance  (2.1 "重さのつり合い", rule of thumb)
// Visual weight of a piece = floor area (m2) * (0.5 + height/2000mm). q = 1 - (distance from the weighted centre of all pieces to the
// room's centre) / (20% of the room's diagonal), floored at -1.
if (NW >= 2)
{
    double Wt = 0;
    FV Com(0, 0);
    for (const FW &M : W)
    {
        if (M.Cat == EFurnitureCategory::Rug) continue;
        const double V = (M.M->SX * M.M->SY / 1e6) * (0.5 + M.M->H / 2000.0);
        Wt += V;
        Com += M.C() * V;
    }
    if (Wt > 0)
    {
        Com /= Wt;
        Val[Ix.balance] = {true, FMath::Clamp(1 - (Com - Centroid).Size() / (0.2 * Diagonal), -1.0, 1.0)};
    }
}
}

void FPlanner::RuleTallNearDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- tall_near_door  (2.1 "背の高い家具は入口側に、奥ほど低く", rule of thumb)
// Correlation (Pearson) between a piece's height and its closeness to the doors (mean distance to the door centres, negated), over all
// upright pieces of 300mm or more. +1 = the tallest are nearest the door. Needs a door and 3 pieces of different height.
if (!Doors.IsEmpty())
{
    TArray<double> H, D;
    for (const FW &M : W)
        if (M.bBase && M.Cat != EFurnitureCategory::Rug && M.Top >= 300)
        {
            double Mean = 0;
            for (const FDoor &Dr : Doors) Mean += (M.C() - Dr.Centre).Size();
            H.Add(M.Top);
            D.Add(-Mean / Doors.Num());
        }
    bool bOk = false;
    const double R = Pearson(H, D, bOk);
    if (bOk) Val[Ix.tall_near_door] = {true, R};
}
}

void FPlanner::RuleWindowLow(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- window_low  (2.1 "窓の前は窓の下端より低い家具だけ", rule of thumb; also section 3: a blocked window only lowers the score)
// In front of each window (its width, 500mm deep) the share of the area covered by furniture taller than the window's lower edge
// (rugs excepted), averaged over windows; q = -share.
if (!Windows.IsEmpty())
{
    double Sum = 0;
    for (const FWindow &Wn : Windows)
    {
        const FV T(-Wn.Inward.Y, Wn.Inward.X);
        int32 Hit = 0, Total = 0;
        for (int32 U = 0; U < 8; ++U)
            for (int32 V = 0; V < 3; ++V)
            {
                const FV P = Wn.Centre + T * ((U + 0.5) / 8.0 - 0.5) * Wn.Width + Wn.Inward * (WallFaceMm + (V + 0.5) / 3.0 * 500.0);
                ++Total;
                for (const FW &M : W)
                    if (M.Cat != EFurnitureCategory::Rug && M.Top > Wn.Sill + 1 && InsideBox(P, M.Box)) { ++Hit; break; }
            }
        Sum += double(Hit) / Total;
    }
    Val[Ix.window_low] = {true, -Sum / Windows.Num()};
}
}

void FPlanner::RuleWindowSightline(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- window_sightline  (2.1 "入口から窓への視線の抜け", research: Oberfeld & Hecht 2011 / prospect-refuge literature)
// From each door's standing point to 5 points across each window, the share of sight lines not blocked by a piece taller than 1100mm.
// q = 2 * share - 1 (all clear = +1, all blocked = -1), averaged over door/window pairs.
if (!Doors.IsEmpty() && !Windows.IsEmpty())
{
    double Sum = 0;
    int32 Pairs = 0;
    for (const FDoor &D : Doors)
        for (const FWindow &Wn : Windows)
        {
            const FV T(-Wn.Inward.Y, Wn.Inward.X);
            int32 Clear = 0;
            for (int32 K = 0; K < 5; ++K)
            {
                const FV P = Wn.Centre + Wn.Inward * 60 + T * ((K - 2) / 4.0 * 0.8 * Wn.Width);
                bool bBlocked = false;
                for (int32 I = 0; I < NW && !bBlocked; ++I)
                    if (W[I].Top > 1100 && SegmentHitsBox(D.Eye, P, W[I].Box)) bBlocked = true;
                Clear += !bBlocked;
            }
            Sum += Clear / 5.0;
            ++Pairs;
        }
    Val[Ix.window_sightline] = {true, 2 * (Sum / Pairs) - 1};
}
}

void FPlanner::RuleNoBackToDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- no_back_to_door  (2.1 "入口に背を向けない席", rule of thumb)
// For each sofa/armchair/chair and each door: p = how far the seat turns its back to the door, p = clamp((-cos - 0.3) / 0.7) with
// cos = (the seat's front direction) . (direction from the seat to the door); 0 unless the back is turned clearly away.
// q = -mean(p) over seats and doors.
if (!Doors.IsEmpty())
{
    double Sum = 0;
    int32 Seats = 0;
    for (const FW &S : W)
        if (S.Cat == EFurnitureCategory::Sofa || S.Cat == EFurnitureCategory::Armchair || S.Cat == EFurnitureCategory::Chair)
        {
            double P = 0;
            for (const FDoor &D : Doors) P += Clamp01((-Dot(S.Front, (D.Centre - S.C()).GetSafeNormal()) - 0.3) / 0.7);
            Sum += P / Doors.Num();
            ++Seats;
        }
    if (Seats > 0) Val[Ix.no_back_to_door] = {true, -Sum / Seats};
}
}

void FPlanner::RuleCirculation(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- circulation  (2.1 "通り道で団らんの場所を横切らない", rule of thumb)
// Walking lines: door to door, and door to each balcony-type window. Gathering places: the bounding rectangle of the sofas, armchairs
// and coffee tables, and that of the dining table and its chairs. q = -min(1, 2 * mean over lines of the share of the line inside a place).
{
    TArray<TPair<FV, FV>> Lines;
    for (int32 A = 0; A < Doors.Num(); ++A)
    {
        for (int32 B = A + 1; B < Doors.Num(); ++B) Lines.Add({Doors[A].Eye, Doors[B].Eye});
        for (const FWindow &Wn : Windows)
            if (Wn.bExit) Lines.Add({Doors[A].Eye, Wn.Centre + Wn.Inward * 400});
    }
    auto Rectangle = [&](std::initializer_list<EFurnitureCategory> Cats, FV &Lo, FV &Hi) {
        bool bAny = false;
        for (const FW &M : W)
            if (M.bBase && (Cats.size() == 0 || std::find(Cats.begin(), Cats.end(), M.Cat) != Cats.end()))
            {
                FV Corners[4];
                M.Box.Corners(Corners);
                for (const FV &C : Corners)
                {
                    if (!bAny) Lo = Hi = C;
                    bAny = true;
                    Lo = FV(FMath::Min(Lo.X, C.X), FMath::Min(Lo.Y, C.Y)), Hi = FV(FMath::Max(Hi.X, C.X), FMath::Max(Hi.Y, C.Y));
                }
            }
        return bAny;
    };
    FV Lo1, Hi1, Lo2, Hi2;
    const bool bLiving = Rectangle({EFurnitureCategory::Sofa, EFurnitureCategory::Armchair, EFurnitureCategory::CoffeeTable}, Lo1, Hi1);
    const bool bDining = Rectangle({EFurnitureCategory::DiningTable, EFurnitureCategory::Chair, EFurnitureCategory::Stool}, Lo2, Hi2);
    if (!Lines.IsEmpty() && (bLiving || bDining))
    {
        double Sum = 0;
        for (const auto &L : Lines)
        {
            int32 In = 0;
            for (int32 K = 0; K < 24; ++K)
            {
                const FV P = FMath::Lerp(L.Key, L.Value, (K + 0.5) / 24.0);
                const bool b1 = bLiving && P.X >= Lo1.X && P.X <= Hi1.X && P.Y >= Lo1.Y && P.Y <= Hi1.Y;
                const bool b2 = bDining && P.X >= Lo2.X && P.X <= Hi2.X && P.Y >= Lo2.Y && P.Y <= Hi2.Y;
                In += (b1 || b2);
            }
            Sum += In / 24.0;
        }
        Val[Ix.circulation] = {true, -FMath::Min(1.0, 2 * Sum / Lines.Num())};
    }
}
}

void FPlanner::RuleConversationDistance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- conversation_distance  (2.1 "会話の距離", rule of thumb from prior studies)
// Every pair of seats that face each other (each within 60 degrees of the line to the other): 1 when the centres are 1.2-2.4m apart,
// falling linearly to 0 at 0.6m and 3.6m. q = 2 * mean - 1.
{
    double Sum = 0;
    int32 Pairs = 0;
    for (int32 A = 0; A < NW; ++A)
        for (int32 B = A + 1; B < NW; ++B)
        {
            if (!IsSeat(W[A].Cat) || !IsSeat(W[B].Cat) || !W[A].bBase || !W[B].bBase) continue;
            const FV D = W[B].C() - W[A].C();
            const double L = D.Size();
            if (L < 1) continue;
            if (Dot(W[A].Front, D / L) < 0.5 || Dot(W[B].Front, -D / L) < 0.5) continue;
            Sum += L < 1200 ? Clamp01((L - 600) / 600) : L <= 2400 ? 1.0 : Clamp01((3600 - L) / 1200);
            ++Pairs;
        }
    if (Pairs > 0) Val[Ix.conversation_distance] = {true, 2 * Sum / Pairs - 1};
}
}

void FPlanner::RuleCoffeeTable(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- coffee_table  (2.1 "センターテーブルは幅がソファの約2/3、ソファから40〜45cm", rule of thumb)
// For each coffee table, the sofa it lies in front of: gap = distance between the sofa's front edge and the table's near edge, 1 when
// 400-450mm, falling to 0 at 150mm and 750mm; width = the table's extent along the sofa's width over the sofa's width, 1 at 2/3,
// falling to 0 at 1/3 and 1. score = 0.65 * gap + 0.35 * width; a table in front of no sofa scores 0. q = 2 * mean - 1.
{
    double Sum = 0;
    int32 Tables = 0;
    bool bSofa = false;
    for (const FW &S : W) bSofa |= S.Cat == EFurnitureCategory::Sofa;
    for (const FW &T : W)
    {
        if (T.Cat != EFurnitureCategory::CoffeeTable || !T.bBase) continue;
        ++Tables;
        double Best = 0, BestAlong = TNumericLimits<double>::Max();
        for (const FW &S : W)
        {
            if (S.Cat != EFurnitureCategory::Sofa) continue;
            const FV Rel = T.C() - S.C();
            const double Along = Dot(Rel, S.Front), Lat = Dot(Rel, S.Box.Ex);
            if (Along <= 0 || FMath::Abs(Lat) > S.M->SX / 2 + 300 || Along >= BestAlong) continue;
            BestAlong = Along;
            const double HalfAlong = T.Box.Hx * FMath::Abs(Dot(T.Box.Ex, S.Front)) + T.Box.Hy * FMath::Abs(Dot(T.Box.Ey, S.Front));
            const double HalfLat = T.Box.Hx * FMath::Abs(Dot(T.Box.Ex, S.Box.Ex)) + T.Box.Hy * FMath::Abs(Dot(T.Box.Ey, S.Box.Ex));
            const double Gap = Along - S.M->SY / 2 - HalfAlong;
            const double GapScore = Gap < 400 ? Clamp01((Gap - 150) / 250) : Gap <= 450 ? 1.0 : Clamp01((750 - Gap) / 300);
            const double Ratio = 2 * HalfLat / S.M->SX;
            const double WidthScore = Ratio < 2.0 / 3 ? Clamp01((Ratio - 1.0 / 3) / (1.0 / 3)) : Clamp01((1.0 - Ratio) / (1.0 / 3));
            Best = 0.65 * GapScore + 0.35 * WidthScore;
        }
        Sum += Best;
    }
    if (Tables > 0 && bSofa) Val[Ix.coffee_table] = {true, 2 * Sum / Tables - 1};
}
}

void FPlanner::RuleClearances(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv, const TArray<int32, TInlineAllocator<8>> &Viewers) const
{
    const int32 NW = W.Num();
// ---- clearances  (2.1 "通路の幅・テレビとの距離・椅子を引く余裕": passage width and TV distance; the chair pull-out room is not scored in this stage)
// TV part: screen height H = min(TV height, width * 9/16); the best viewing seat scores 1 between 2.5H and 3.5H (the aim is 3H), falling
// linearly to 0 at 1.0H and 6.0H; no watching seat = 0.
// Passage part: the share of (door, seat/bed/desk) pairs that cannot be reached with a 600mm wide path (condition 3 only asks for 450mm).
// q = TV part - passage part (whichever exist), kept within -1..+1.
{
    bool bAny = false;
    double Q = 0;
    if (Tv != INDEX_NONE)
    {
        bool bSeat = false;
        for (const FW &S : W) bSeat |= S.bBase && IsSeat(S.Cat);
        if (bSeat)
        {
            const double H = FMath::Min(W[Tv].M->H, W[Tv].M->SX * 9.0 / 16.0);
            double Best = 0;
            for (const int32 I : Viewers)
            {
                const double D = (W[Tv].C() - W[I].C()).Size() / H;
                Best = FMath::Max(Best, D < 2.5 ? Clamp01((D - 1.0) / 1.5) : D <= 3.5 ? 1.0 : Clamp01((6.0 - D) / 2.5));
            }
            Q += Best;
            bAny = true;
        }
    }
    if (bNarrow && NarrowPairs > 0)
    {
        Q -= double(NarrowFailed) / NarrowPairs;
        bAny = true;
    }
    if (bAny) Val[Ix.clearances] = {true, FMath::Clamp(Q, -1.0, 1.0)};
}
}

void FPlanner::RuleTvGlare(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv, const TArray<int32, TInlineAllocator<8>> &Viewers) const
{
    const int32 NW = W.Num();
// ---- tv_glare  (2.1 "テレビの画面に窓を映さない", rule of thumb; decided from window, TV and seat positions only, not the sun)
// For each watching seat: the direction in which the screen mirrors the room (seat -> screen reflected about the screen's normal);
// a window in front of the screen within 25 degrees of that direction is a glare, scored 1 - angle/25. The worst window counts for a
// seat; q = -mean over seats.
if (Tv != INDEX_NONE && !Viewers.IsEmpty() && !Windows.IsEmpty())
{
    double Sum = 0;
    for (const int32 S : Viewers)
    {
        const FV N = W[Tv].Front;
        const FV V = (W[S].C() - W[Tv].C()).GetSafeNormal();
        const FV Mirror = N * (2 * Dot(V, N)) - V;
        double Worst = 0;
        for (const FWindow &Wn : Windows)
        {
            const FV U = (Wn.Centre - W[Tv].C()).GetSafeNormal();
            if (Dot(U, N) <= 0) continue;
            const double Ang = FMath::Acos(FMath::Clamp(Dot(U, Mirror), -1.0, 1.0)) * 180.0 / UE_DOUBLE_PI;
            Worst = FMath::Max(Worst, Clamp01(1 - Ang / 25.0));
        }
        Sum += Worst;
    }
    Val[Ix.tv_glare] = {true, -Sum / Viewers.Num()};
}
}

void FPlanner::RuleDeskWindow(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- desk_window  (2.1 "机は窓の横（利き手と反対側から光）", rule of thumb)
// The person sits in front of the desk looking at it. For the nearest window: c = cosine between the direction to the window and the
// person's left (right-handed) or right (left-handed) side, clamped to -0.5..1; times closeness (1 within 1.5m, 0 at 3m); times 0.3 when
// the window is straight ahead (glare on the work surface). q = mean over desks.
if (!Windows.IsEmpty())
{
    double Sum = 0;
    int32 Desks = 0;
    for (const FW &D : W)
    {
        if (D.Cat != EFurnitureCategory::Desk || !D.bBase) continue;
        ++Desks;
        const FV User = D.C() + D.Front * (D.M->SY / 2 + 400);
        const FV Gaze = -D.Front;
        const FV Left(Gaze.Y, -Gaze.X); // looking along +X in this plan, the left hand points to -Z (scene Z is the screen's right when looking along +X)
        const FV Side = Settings.Hand == EHandedness::Right ? Left : -Left;
        double Best = -0.5;
        double BestDist = TNumericLimits<double>::Max();
        for (const FWindow &Wn : Windows)
        {
            const FV To = Wn.Centre - User;
            const double L = To.Size();
            if (L < 1 || L >= BestDist) continue;
            BestDist = L;
            const FV U = To / L;
            const double C = FMath::Clamp(Dot(U, Side), -0.5, 1.0);
            Best = C * Clamp01(1 - (L - 1500) / 1500.0) * (Dot(U, Gaze) > 0.8 ? 0.3 : 1.0);
        }
        Sum += Best;
    }
    if (Desks > 0) Val[Ix.desk_window] = {true, Sum / Desks};
}
}

void FPlanner::RuleColourRepeat(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- colour_repeat  (2.1 "同じ色を2〜3か所で繰り返す", rule of thumb; stage 2 scores the spread of the placement only)
// Pieces with a known main colour are grouped when their Lab colours are within 18. For each group of 2 or more: spread = mean distance
// between its pieces over 40% of the room's diagonal (at most 1); groups of 4 or more count half. q = 2 * mean - 1.
{
    TArray<int32> Col;
    for (int32 I = 0; I < NW; ++I)
        if (W[I].bBase && W[I].M->bColour) Col.Add(I);
    if (Col.Num() >= 2)
    {
        TArray<int32> Class;
        Class.Init(-1, Col.Num());
        int32 Classes = 0;
        for (int32 A = 0; A < Col.Num(); ++A)
        {
            if (Class[A] >= 0) continue;
            Class[A] = Classes;
            for (int32 B = A + 1; B < Col.Num(); ++B)
                if (Class[B] < 0 && FVector::Dist(W[Col[A]].M->Lab, W[Col[B]].M->Lab) < 18) Class[B] = Classes;
            ++Classes;
        }
        double Sum = 0;
        int32 Used = 0;
        for (int32 C = 0; C < Classes; ++C)
        {
            TArray<int32> Members;
            for (int32 A = 0; A < Col.Num(); ++A)
                if (Class[A] == C) Members.Add(Col[A]);
            if (Members.Num() < 2) continue;
            double D = 0;
            int32 Pairs = 0;
            for (int32 A = 0; A < Members.Num(); ++A)
                for (int32 B = A + 1; B < Members.Num(); ++B) D += (W[Members[A]].C() - W[Members[B]].C()).Size(), ++Pairs;
            const double Spread = Clamp01(D / Pairs / (0.4 * Diagonal));
            Sum += Members.Num() > 3 ? 0.5 * Spread : Spread;
            ++Used;
        }
        Val[Ix.colour_repeat] = {true, Used > 0 ? 2 * Sum / Used - 1 : -1.0};
    }
}
}

void FPlanner::RuleFacingCoherence(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val, int32 Tv) const
{
    const int32 NW = W.Num();
// ---- facing_coherence  (ADR-044 15.2 (9), rule of thumb)
// Checks, each 0 (fine) or 1 (not): every sofa / armchair faces the TV (when there is one) or else the nearest coffee table (within
// 60 degrees); no sofa / armchair looks at a wall within 1m; the sofa, coffee table and TV board form one group (centres within 2.5m).
// q = -(failed checks) / (checks), 0 .. -1.
{
    double Failed = 0;
    int32 Checks = 0;
    bool bSeats = false;
    for (int32 I = 0; I < NW; ++I)
    {
        if (!W[I].bBase || (W[I].Cat != EFurnitureCategory::Sofa && W[I].Cat != EFurnitureCategory::Armchair)) continue;
        bSeats = true;
        int32 Tg = Tv;
        if (Tg == INDEX_NONE)
        {
            double Best = TNumericLimits<double>::Max();
            for (int32 J = 0; J < NW; ++J)
                if (W[J].bBase && W[J].Cat == EFurnitureCategory::CoffeeTable && (W[J].C() - W[I].C()).Size() < Best) Best = (W[J].C() - W[I].C()).Size(), Tg = J;
        }
        if (Tg != INDEX_NONE)
        {
            Failed += Dot(W[I].Front, (W[Tg].C() - W[I].C()).GetSafeNormal()) < 0.5;
            ++Checks;
        }
        Failed += RoomViolation(FrontBoxOf(W[I], 1000, W[I].M->SX)) > 0;
        ++Checks;
    }
    int32 SofaI = INDEX_NONE, CoffeeI = INDEX_NONE, BoardI = INDEX_NONE;
    for (int32 I = 0; I < NW; ++I)
    {
        if (!W[I].bBase) continue;
        if (W[I].Cat == EFurnitureCategory::Sofa && SofaI == INDEX_NONE) SofaI = I;
        if (W[I].Cat == EFurnitureCategory::CoffeeTable && CoffeeI == INDEX_NONE) CoffeeI = I;
        if (W[I].Cat == EFurnitureCategory::TvBoard && BoardI == INDEX_NONE) BoardI = I;
    }
    if (SofaI != INDEX_NONE && CoffeeI != INDEX_NONE && BoardI != INDEX_NONE)
    {
        const double Far = FMath::Max3((W[SofaI].C() - W[CoffeeI].C()).Size(), (W[SofaI].C() - W[BoardI].C()).Size(), (W[CoffeeI].C() - W[BoardI].C()).Size());
        Failed += Far > 2500;
        ++Checks;
    }
    if (bSeats && Checks > 0) Val[Ix.facing_coherence] = {true, -Failed / Checks};
}
}

void FPlanner::RuleKitchenDiningDistance(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- kitchen_dining_distance  (ADR-044 15.2 (10), rule of thumb)
// From the middle of the front of each appliance 1200mm wide or more (a kitchen) to the nearest edge of the nearest dining table:
// +1 within 900-2500mm, falling linearly to -1 at 0 and at 5000mm. q = mean over such appliances.
{
    double Sum = 0;
    int32 Count = 0;
    bool bTable = false;
    for (const FW &T : W) bTable |= T.bBase && T.Cat == EFurnitureCategory::DiningTable;
    if (bTable)
        for (const FW &A : W)
        {
            if (!A.bBase || A.Cat != EFurnitureCategory::Appliance || A.M->SX < ApplianceWideMm) continue;
            const FV Mid = A.Box.C + A.Front * A.Box.Hy;
            double D = TNumericLimits<double>::Max();
            for (const FW &T : W)
                if (T.bBase && T.Cat == EFurnitureCategory::DiningTable) D = FMath::Min(D, DistanceToBox(Mid, T.Box));
            Sum += D < 900 ? FMath::Max(-1.0, 1.0 - 2 * (900 - D) / 900) : D <= 2500 ? 1.0 : FMath::Max(-1.0, 1.0 - 2 * (D - 2500) / 2500);
            ++Count;
        }
    if (Count > 0) Val[Ix.kitchen_dining] = {true, Sum / Count};
}
}

void FPlanner::RuleFridgeDoor(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FRuleVal *Val) const
{
    const int32 NW = W.Num();
// ---- fridge_door  (ADR-044 15.2 (11), rule of thumb)
// A refrigerator (an appliance whose name has 冷蔵庫 / refrigerator / fridge) keeps 100mm free at each side (the hinge side is
// not known); q = -(blocked sides) / 2, averaged over refrigerators.
{
    double Sum = 0;
    int32 Count = 0;
    for (const FW &A : W)
    {
        if (!A.bBase || A.Cat != EFurnitureCategory::Appliance) continue;
        const FString Low = A.M->Name.ToLower();
        if (!(Low.Contains(TEXT("fridge")) || Low.Contains(TEXT("refrigerator")) || A.M->Name.Contains(TEXT("冷蔵庫")))) continue;
        int32 Blocked = 0;
        for (const double Side : {-1.0, 1.0})
        {
            FBoxO R = A.Box;
            R.C = A.Box.C + A.Box.Ex * (Side * (A.Box.Hx + 50));
            R.Hx = 50, R.Z0 = 0, R.Z1 = 2500;
            bool bHit = RoomViolation(R) > 0;
            for (const FW &B : W)
                if (!bHit && B.Group != A.Group && B.Cat != EFurnitureCategory::Rug && Penetration(R, B.Box, -1.0) > 0) bHit = true;
            Blocked += bHit;
        }
        Sum -= Blocked / 2.0;
        ++Count;
    }
    if (Count > 0) Val[Ix.fridge_door] = {true, Sum / Count};
}
}

void FPlanner::ComputeTvAndViewers(const TArray<FW> &W, int32 &Tv, TArray<int32, TInlineAllocator<8>> &Viewers) const
{
    const int32 NW = W.Num();
// The TV and the seats that watch it (used by "clearances" and "tv_glare"): a seat watches when the TV is within 60 degrees of its
// front and the seat is in front of the screen.
for (int32 I = 0; I < NW && Tv == INDEX_NONE; ++I)
    if (W[I].Cat == EFurnitureCategory::Tv) Tv = I;
if (Tv != INDEX_NONE)
    for (int32 I = 0; I < NW; ++I)
        if (W[I].bBase && (W[I].Cat == EFurnitureCategory::Sofa || W[I].Cat == EFurnitureCategory::Armchair || W[I].Cat == EFurnitureCategory::Chair))
        {
            const FV To = W[Tv].C() - W[I].C();
            const double L = To.Size();
            if (L > 1 && Dot(W[I].Front, To / L) > 0.5 && Dot(W[Tv].Front, -To / L) > 0.2) Viewers.Add(I);
        }
}
FPlanner::FEnergy FPlanner::Energy(const TArray<FPose> &Poses, const TArray<TArray<FPose>> *AvoidPlans)
{
    ++Evaluations;
    World(Poses, Scratch);
    FEnergy E;
    int32 Un = 0, Pr = 0;
    E.Violation = Violation(Scratch, true, &Un, &Pr);
    if (AvoidPlans)
        for (const TArray<FPose> &Other : *AvoidPlans)
        {
            const double D = PlanDistance(Poses, Other);
            if (D < PlanDistanceMm) E.Violation += (PlanDistanceMm - D) * 0.5 + 1;
        }
    E.bValid = E.Violation <= 0;
    if (!AvoidPlans && E.Violation < LeastViolation) LeastViolation = E.Violation, LeastPoses = Poses;
    if (!E.bValid)
    {
        // Not worth scoring: a state that breaks section 3 only has to get closer to keeping it. The offset keeps every kept state
        // above every broken one (the scores of a kept state do not go below about -40 in practice).
        E.Energy = -40.0 - 0.3 * E.Violation - 3.0 * FMath::Sqrt(E.Violation); // the root keeps a pull towards zero when only a fraction of a millimetre is left
        return E;
    }
    int32 Failed = 0, Pairs = 0;
    CountReach(Scratch, true, Failed, Pairs);
    FSoftOut Out;
    Soft(Scratch, true, Failed, Pairs, Out);
    E.Soft = Out.Total;
    E.Energy = E.Soft;
    return E;
}

void FPlanner::Breakdown(const TArray<FPose> &Poses, FArrangePlan &Plan) const
{
    TArray<FW> W;
    World(Poses, W);
    int32 Failed = 0, Pairs = 0;
    CountReach(W, true, Failed, Pairs);
    FSoftOut Out;
    Soft(W, true, Failed, Pairs, Out);
    Plan.Breakdown.Reset();
    Plan.Total = 0;
    for (int32 I = 0; I < RuleKeys.Num(); ++I)
    {
        FRuleScore S;
        S.Key = RuleKeys[I];
        S.State = ERuleState(Out.State[I]);
        S.Points = Out.Points[I];
        S.Raw = Out.Raw[I];
        S.Weight = Settings.EffectiveWeight(S.Key);
        Plan.Total += S.Points;
        Plan.Breakdown.Add(S);
    }
}
void FPlanner::MakePoses(const TArray<FPose> &Poses, FArrangePlan &Plan) const
{
    TArray<FW> W;
    World(Poses, W);
    Plan.Poses.Reset();
    for (const FW &M : W)
    {
        if (!M.bMovable) continue;
        FItem It = Scene.Items[M.M->ItemIndex];
        It.X = Normalize(M.Box.C.X);
        It.Z = Normalize(M.Box.C.Y);
        const double Yaw = WrapPi(M.M->Yaw0 + (Poses[M.Group].Yaw - Groups[M.Group].M[0].Yaw0));
        It.Yaw = Yaw;
        Plan.Poses.Add(It);
    }
    Plan.Notes = Notes;
}

// The one-sentence reason: the two rules that earned the most points, each with a fixed phrase.
FString ReasonFrom(const FArrangePlan &Plan)
{
    struct FPhrase { const TCHAR *Key, *Text; };
    static const FPhrase Phrases[] = {
        {TEXT("tidiness"), TEXT("家具が壁や互いに沿って整っています")},
        {TEXT("facing_coherence"), TEXT("ソファの向きとまとまりが整っています")},
        {TEXT("kitchen_dining_distance"), TEXT("キッチンとダイニングテーブルの距離がちょうどよいです")},
        {TEXT("fridge_door"), TEXT("冷蔵庫の扉の横が空いています")},
        {TEXT("focal_visible"), TEXT("入口から主役の家具が見えます")},
        {TEXT("balance"), TEXT("家具の重さが部屋の中心に向けてつり合っています")},
        {TEXT("tall_near_door"), TEXT("背の高い家具が入口側にあります")},
        {TEXT("window_low"), TEXT("窓の前をふさいでいません")},
        {TEXT("window_sightline"), TEXT("入口から窓まで視線が通ります")},
        {TEXT("no_back_to_door"), TEXT("入口に背を向ける席がありません")},
        {TEXT("circulation"), TEXT("出入りの通り道が団らんの場所を横切りません")},
        {TEXT("conversation_distance"), TEXT("向かい合う席の距離がちょうどよいです")},
        {TEXT("coffee_table"), TEXT("センターテーブルの大きさと距離がちょうどよいです")},
        {TEXT("tv_glare"), TEXT("テレビの画面に窓が映りません")},
        {TEXT("desk_window"), TEXT("机が窓の横にあり、手元に光が入ります")},
        {TEXT("colour_repeat"), TEXT("同じ色の家具が離れた場所にあります")},
        {TEXT("clearances"), TEXT("通路が広く、テレビから座る位置までの距離がちょうどよいです")},
        {TEXT("pendant_over_table"), TEXT("ペンダントがテーブルの真上にあります")},
        {TEXT("light_colour_temp"), TEXT("照明の色温度が使い方に合っています")},
        {TEXT("light_wall_wash"), TEXT("壁を照らす光があります")},
        {TEXT("hue_harmony"), TEXT("家具の色相がそろい、明るさに差があります")},
        {TEXT("one_off"), TEXT("主役の1点だけ色を外しています")},
        {TEXT("colour_ratio"), TEXT("色の割合が60:30:10に近いです")},
        {TEXT("wood_tones"), TEXT("木の色が2〜3種類に収まっています")},
        {TEXT("colour_material_limits"), TEXT("色と素材の数が多すぎません")},
        {TEXT("floor_third"), TEXT("家具が床の1/3以内に収まっています")},
        {TEXT("legs_preferred"), TEXT("脚のある家具が多く、床が見えます")},
        {TEXT("height_align"), TEXT("家具の高さがそろっています")},
        {TEXT("height_variety"), TEXT("家具の高さに変化があります")},
        {TEXT("round_furniture"), TEXT("丸い家具が1つあります")},
        {TEXT("plants"), TEXT("観葉植物があります")},
    };
    TArray<const FRuleScore *> Top;
    for (const FRuleScore &S : Plan.Breakdown)
        if (S.State == ERuleState::Scored && S.Points > 0.05) Top.Add(&S);
    Top.Sort([](const FRuleScore &A, const FRuleScore &B) { return A.Points > B.Points; });
    FString Out;
    int32 N = 0;
    for (const FRuleScore *S : Top)
        for (const FPhrase &P : Phrases)
            if (S->Key == P.Key && N < 2)
            {
                Out += (N ? TEXT("。") : TEXT("")) + FString(P.Text);
                ++N;
            }
    return N ? Out + TEXT("。") : FString(TEXT("必ず守る条件を満たす配置です。"));
}

double FPlanner::PlanDistance(const TArray<FPose> &A, const TArray<FPose> &B) const
{
    double Sum = 0;
    for (const int32 G : MovableGroups) Sum += FV(A[G].X - B[G].X, A[G].Z - B[G].Z).Size();
    return Sum / FMath::Max(1, MovableGroups.Num());
}

// ---------------------------------------------------------------- 4b. lights (ADR-044 section 12)
double FPlanner::DistanceToWallFace(const FV &P) const
{
    double D = TNumericLimits<double>::Max();
    for (const FEdge &E : Edges) D = FMath::Min(D, SegmentPointDistance(P, E.A, E.B));
    return D - WallFaceMm;
}

namespace
{
constexpr double LightNearMm = 1500;       // a light this close to a seat, the bed or a desk follows its use
constexpr double RestKelvin = 2700, DeskKelvin = 4000, CeilingRestKelvin = 3000;
constexpr double PendantAboveTopMm = 700;  // bottom of the pendant above the table top; 650..750 is the contract, the middle is aimed at
constexpr double WallLampFromWallMm = 300, WallLampHeightMm = 1200, WallLampLumens = 400, WallLampKelvin = 2700, WallLampSeatMm = 1500;
bool IsLoungeSeat(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bLoungeSeat; }
bool IsRestPlace(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bRestPlace; }
bool IsDeskCat(EFurnitureCategory C) { return C == EFurnitureCategory::Desk; }
} // namespace

// The lights of the room for the arrangement Poses. Without bPropose the room's lights stay as they are (the present arrangement,
// or "照明も提案する" off); the rows of the lighting rules are only scored when lights are proposed (bLights) and the rule is on.
void FPlanner::ApplyLights(const TArray<FPose> &Poses, bool bPropose, FArrangePlan &Plan) const
{
    TArray<FW> W;
    World(Poses, W);
    TArray<FLight> Lights; // the room's lights, switches excluded (a switch is not a light)
    for (const FLight &L : Scene.Lights)
        if (L.RoomId == Room.Id && !L.bSwitch) Lights.Add(L);
    const TArray<FLight> Original = Lights;
    Plan.ChangedLights.Reset();
    Plan.AddedLights.Reset();
    Plan.LightSummary.Reset();

    const auto Near = [&](const FV &P, bool (*Pred)(EFurnitureCategory)) {
        double D = TNumericLimits<double>::Max();
        for (const FW &M : W)
            if (Pred(M.Cat)) D = FMath::Min(D, DistanceToBox(P, M.Box));
        return D;
    };
    const auto Has = [&](bool (*Pred)(EFurnitureCategory)) {
        for (const FW &M : W)
            if (Pred(M.Cat)) return true;
        return false;
    };
    // Colour temperature a light should have for what is near it (0: not decided by use, so it is left alone).
    const auto TargetKelvin = [&](const FLight &L) -> double {
        if (L.bCeiling && !L.bPendant) // the ceiling light of the room
        {
            if (Has(IsRestPlace)) return CeilingRestKelvin;
            if (Has(IsDeskCat)) return DeskKelvin;
            return 0;
        }
        const FV P(L.X, L.Z);
        const double Rest = Near(P, IsRestPlace), Desk = Near(P, IsDeskCat);
        if (Rest <= LightNearMm && (Desk > LightNearMm || Rest <= Desk)) return RestKelvin;
        if (Desk <= LightNearMm) return DeskKelvin;
        return 0;
    };
    // The pendant and the dining table that are closest to each other (the pendant that is moved over the table).
    struct FPair
    {
        int32 Light = INDEX_NONE;
        const FW *Table = nullptr;
        double Distance = 0;
    };
    const auto ClosestPendant = [&](const TArray<FLight> &In) {
        FPair Best;
        Best.Distance = TNumericLimits<double>::Max();
        for (int32 I = 0; I < In.Num(); ++I)
        {
            if (!(In[I].bCeiling && In[I].bPendant)) continue;
            for (const FW &M : W)
                if (M.Cat == EFurnitureCategory::DiningTable && M.bBase)
                {
                    const double D = (FV(In[I].X, In[I].Z) - M.Box.C).Size();
                    if (D < Best.Distance)
                    {
                        Best.Light = I;
                        Best.Table = &M;
                        Best.Distance = D;
                    }
                }
        }
        return Best;
    };
    const auto IsWallLight = [&](const FLight &L) { return DistanceToWallFace(FV(L.X, L.Z)) <= ArrangeWallLightReachMm; };

    if (bPropose)
    {
        // 1. the pendant over the middle of the dining table, its bottom 700mm above the table top
        if (Settings.IsOn(TEXT("pendant_over_table")))
        {
            const FPair Pair = ClosestPendant(Lights);
            if (Pair.Light != INDEX_NONE && PointInRoom(Room, Pair.Table->Box.C, false))
            {
                FLight &L = Lights[Pair.Light];
                const FLight Before = L;
                const double Want = FMath::RoundToDouble(Room.Height - Pair.Table->Box.Z1 - PendantAboveTopMm);
                L.X = Normalize(Pair.Table->Box.C.X);
                L.Z = Normalize(Pair.Table->Box.C.Y);
                L.PendantDropMm = FMath::Clamp(Want, FMath::Max(MinPendantDrop, MinimumPendantDropFor(L)), MaxPendantDrop);
                if (L.X == Before.X && L.Z == Before.Z && LightPendantDrop(L) == LightPendantDrop(Before)) L = Before; // already right: no change at all
            }
        }
        // 2. colour temperature by use
        if (Settings.IsOn(TEXT("light_colour_temp")))
            for (FLight &L : Lights)
            {
                const double K = TargetKelvin(L);
                if (K > 0) L.Temperature = K;
            }
        // 3. a light that washes a wall: when no light is within 600mm of a wall, a floor lamp in a corner beside a seat
        if (Settings.IsOn(TEXT("light_wall_wash")) && !Lights.IsEmpty() && Scene.Lights.Num() < 64 && Has(IsLoungeSeat) &&
            !Lights.ContainsByPredicate(IsWallLight))
        {
            bool bFound = false;
            double BestCost = 0;
            FV BestAt;
            for (const FEdge &E : Edges)
                for (double At = 0; At <= E.L + 0.5; At += 50.0)
                {
                    const FV P = E.A + E.T * FMath::Min(At, E.L) + E.N * (WallFaceMm + WallLampFromWallMm);
                    if (!PointInRoom(Room, P, false) || DistanceToWallFace(P) < WallLampFromWallMm - 1.0) continue;
                    bool bFree = true;
                    for (const FW &M : W) bFree &= DistanceToBox(P, M.Box) >= 100.0;
                    for (const FBoxO &B : HardFixed) bFree &= DistanceToBox(P, B) >= 100.0;
                    for (const FDoor &D : Doors) bFree &= (P - D.Centre).Size() >= D.Width / 2 + 300.0;
                    for (const FLight &L : Scene.Lights)
                        if (L.RoomId == Room.Id && L.bSwitch) bFree &= FV(L.X - P.X, L.Z - P.Y).Size() >= 300.0;
                    for (const FLight &L : Lights) bFree &= FV(L.X - P.X, L.Z - P.Y).Size() >= 300.0;
                    if (!bFree) continue;
                    // beside a seat: near it, and not out in front of it
                    double Seat = TNumericLimits<double>::Max(), Penalty = 0;
                    for (const FW &M : W)
                        if (IsLoungeSeat(M.Cat))
                        {
                            const double D = DistanceToBox(P, M.Box);
                            if (D < Seat)
                            {
                                Seat = D;
                                Penalty = Dot(P - M.Box.C, M.Front) > M.Box.Hy + 300.0 ? 1000.0 : 0.0;
                            }
                        }
                    if (Seat > WallLampSeatMm) continue;
                    double Corner = TNumericLimits<double>::Max();
                    for (const FEdge &V : Edges) Corner = FMath::Min(Corner, (P - V.A).Size());
                    const double Cost = Seat + 0.5 * Corner + Penalty;
                    if (!bFound || Cost < BestCost)
                    {
                        bFound = true;
                        BestCost = Cost;
                        BestAt = P;
                    }
                }
            if (bFound)
            {
                FLight N;
                N.RoomId = Room.Id;
                N.X = Normalize(BestAt.X);
                N.Z = Normalize(BestAt.Y);
                N.Height = WallLampHeightMm;
                N.Yaw = 0;
                N.Pitch = -90;
                N.Intensity = WallLampLumens;
                N.Temperature = WallLampKelvin;
                N.bArea = false;
                N.bCeiling = N.bPendant = N.bSwitch = false;
                N.bOn = true;
                // A made-up but repeatable id: the same plan always adds the same light.
                uint32 D = Room.Id.D ^ 0x4C414D50u;
                const auto Taken = [&](const FGuid &G) { return Scene.Lights.ContainsByPredicate([&](const FLight &L) { return L.Id == G; }); };
                do N.Id = FGuid(Room.Id.A ^ 0x57414C4Cu, Room.Id.B ^ uint32(FMath::RoundToInt(N.X)), Room.Id.C ^ uint32(FMath::RoundToInt(N.Z)), D++);
                while (Taken(N.Id));
                Plan.AddedLights.Add(N);
                Lights.Add(N);
            }
        }
        int32 Recoloured = 0;
        bool bMoved = false;
        for (const FLight &L : Lights)
        {
            const FLight *Old = Original.FindByPredicate([&](const FLight &O) { return O.Id == L.Id; });
            if (!Old || *Old == L) continue;
            Plan.ChangedLights.Add(L);
            if (Old->Temperature != L.Temperature) ++Recoloured;
            if (Old->X != L.X || Old->Z != L.Z) bMoved = true;
        }
        // a short account of what changes, for the card
        TArray<FString> Parts;
        if (bMoved) Parts.Add(TEXT("ペンダントをテーブルの真上へ"));
        if (Recoloured > 0) Parts.Add(FString::Printf(TEXT("色温度を%d灯変更"), Recoloured));
        if (!Plan.AddedLights.IsEmpty()) Parts.Add(TEXT("壁を照らす灯りを1つ追加"));
        if (!Parts.IsEmpty()) Plan.LightSummary = TEXT("照明: ") + FString::Join(Parts, TEXT("、"));
    }
    Plan.RoomLights = Lights;

    // The three lighting rules, scored on the lights as they now are.
    if (!bLights) return;
    const auto Put = [&](const TCHAR *Key, bool bApplies, double Q) {
        FRuleScore *S = Plan.Breakdown.FindByPredicate([&](const FRuleScore &R) { return R.Key == Key; });
        if (!S || S->State == ERuleState::Off) return;
        Plan.Total -= S->Points;
        S->State = bApplies ? ERuleState::Scored : ERuleState::NoTarget;
        S->Raw = bApplies ? PointsPerRule * Q + 0.0 : 0.0;
        S->Points = bApplies ? S->Raw * Settings.EffectiveWeight(Key) + 0.0 : 0.0;
        S->Weight = Settings.EffectiveWeight(Key);
        Plan.Total += S->Points;
    };
    {
        const FPair Pair = ClosestPendant(Lights);
        double Q = 0;
        if (Pair.Light != INDEX_NONE)
        {
            const FLight &L = Lights[Pair.Light];
            const double Gap = PendantBottomMm(L, Room.Height) - Pair.Table->Box.Z1;
            const double OutOfRange = Gap < 600 ? 600 - Gap : Gap > 800 ? Gap - 800 : 0;
            Q = Clamp01(1 - Pair.Distance / 600.0) + Clamp01(1 - OutOfRange / 300.0) - 1;
        }
        Put(TEXT("pendant_over_table"), Pair.Light != INDEX_NONE, Q);
    }
    {
        double Sum = 0;
        int32 Count = 0;
        for (const FLight &L : Lights)
        {
            const double K = TargetKelvin(L);
            if (K <= 0) continue;
            Sum += Clamp01(1 - FMath::Abs(L.Temperature - K) / 1000.0);
            ++Count;
        }
        Put(TEXT("light_colour_temp"), Count > 0, Count > 0 ? 2 * Sum / Count - 1 : 0.0);
    }
    {
        const bool bApplies = !Lights.IsEmpty() && Has(IsLoungeSeat);
        Put(TEXT("light_wall_wash"), bApplies, Lights.ContainsByPredicate(IsWallLight) ? 1.0 : -1.0);
    }
}

// ---------------------------------------------------------------- 5. search
FPose FPlanner::FacePose(int32 G, FV At, FV Dir) const
{
    const double Fs = Groups[G].M[0].bFrontPositiveY ? 1.0 : -1.0;
    return {At.X, At.Y, FMath::Atan2(Fs * Dir.X, Fs * Dir.Y)};
}
// Wall furniture: back against a wall (face of the wall + 2mm), front toward the room; slid along the wall.
bool FPlanner::ProposeWall(int32 G, FRng &R, FPose &Out) const
{
    TArray<int32> Usable;
    double Total = 0;
    const FMember &M = Groups[G].M[0];
    for (int32 I = 0; I < Edges.Num(); ++I)
        if (Edges[I].bBuilt && Edges[I].L >= 2 * Groups[G].HalfW + 2 * WallInsetMm) Usable.Add(I), Total += Edges[I].L;
    if (Usable.IsEmpty()) return false;
    double Pick = R.U() * Total;
    int32 Chosen = Usable[0];
    for (const int32 I : Usable)
    {
        if (Pick < Edges[I].L) { Chosen = I; break; }
        Pick -= Edges[I].L;
    }
    const FEdge &E = Edges[Chosen];
    const double HalfW = Groups[G].HalfW, Lo = HalfW + WallInsetMm, Hi = E.L - HalfW - WallInsetMm;
    double S;
    const double Mode = R.U();
    if (Mode < 0.15) S = Lo;
    else if (Mode < 0.30) S = Hi;
    else if (Mode < 0.45 && !Windows.IsEmpty())
    {
        // beside a window on this wall, or centred on a window
        const FWindow &Wn = Windows[R.I(Windows.Num())];
        const double Wc = Dot(Wn.Centre - E.A, E.T);
        S = Wc + R.Range(-1, 1) * (Wn.Width / 2 + HalfW + 150);
    }
    else S = Lo + FMath::RoundToDouble(R.Range(0, Hi - Lo) / GridMm) * GridMm;
    S = FMath::Clamp(S, Lo, Hi);
    const FV At = E.A + E.T * S + E.N * (WallInsetMm + Groups[G].Back); // the back of what stands on the base too is against the wall
    Out = FacePose(G, At, E.N);
    return true;
}
// ---------------------------------------------------------------- 5a. groups (ADR-044 section 16)
// The furniture of the room is placed as groups with a fixed layout inside ("relax": the TV board against a wall, the sofa facing it, the coffee
// table between them, armchairs beside the table; "dine": a table with chairs along its sides; "sleep": the bed with its head against a wall and
// a side table; "work": a desk against a wall and its chair) and singles (wall pieces with the back against a wall; the rest anywhere). Inside a
// group nothing is searched but a few discrete choices (Var); the search moves the anchor of each group, turned only along the walls.
FV FPlanner::FrontDir(int32 G, double Yaw) const { return FV(FMath::Sin(Yaw), FMath::Cos(Yaw)) * (Groups[G].M[0].bFrontPositiveY ? 1.0 : -1.0); }
FV FPlanner::MemberCentre(int32 G, int32 K, const FPose &P) const
{
    const FMember &Base = Groups[G].M[0], &M = Groups[G].M[K];
    const FV Rel = Rotated(FV(M.X0 - Base.X0, M.Z0 - Base.Z0), P.Yaw - Base.Yaw0);
    return FV(P.X + Rel.X, P.Z + Rel.Y);
}
int32 FPlanner::TvMember(int32 G) const
{
    for (int32 K = 1; K < Groups[G].M.Num(); ++K)
        if (Groups[G].M[K].Cat == EFurnitureCategory::Tv) return K;
    return 0;
}
// How many chairs of this width fit along each side of a table: long side, short side (two chairs keep ChairSideMinGapMm between them).
void FPlanner::TableCapacity(int32 Table, double ChairWidth, int32 &Long, int32 &Short) const
{
    const FMember &T = Groups[Table].M[0];
    const double L = FMath::Max(T.SX, T.SY), S = FMath::Min(T.SX, T.SY);
    Long = FMath::Max(0, FMath::FloorToInt(L / (ChairWidth + ChairSideMinGapMm)));
    Short = FMath::Max(0, FMath::FloorToInt(S / (ChairWidth + ChairSideMinGapMm)));
}
bool FPlanner::BackAgainstWall(int32 G, const FPose &P) const
{
    const FMember &M = Groups[G].M[0];
    const FV F = FrontDir(G, P.Yaw), B = FV(P.X, P.Z) - F * Groups[G].Back;
    for (const FEdge &E : Edges)
    {
        if (!E.bBuilt || Dot(F, E.N) < 0.999) continue;
        const double Along = Dot(B - E.A, E.T), Gap = Dot(B - E.A, E.N) - WallFaceMm;
        if (Along >= -1 && Along <= E.L + 1 && FMath::Abs(Gap) <= 1.0) return true;
    }
    return false;
}

void FPlanner::BuildClusters()
{
    for (FGroup &G : Groups)
    {
        const FMember &B = G.M[0];
        const double Fs = B.bFrontPositiveY ? 1.0 : -1.0;
        G.HalfW = B.SX / 2, G.Back = B.SY / 2;
        for (int32 K = 1; K < G.M.Num(); ++K)
        {
            const FMember &M = G.M[K];
            const FV L = Rotated(FV(M.X0 - B.X0, M.Z0 - B.Z0), -B.Yaw0); // in the base's own axes (x across, y front)
            const double D = M.Yaw0 - B.Yaw0, Ex = FMath::Abs(FMath::Cos(D)) * M.SX / 2 + FMath::Abs(FMath::Sin(D)) * M.SY / 2, Ey = FMath::Abs(FMath::Sin(D)) * M.SX / 2 + FMath::Abs(FMath::Cos(D)) * M.SY / 2;
            G.HalfW = FMath::Max(G.HalfW, FMath::Abs(L.X) + Ex);
            G.Back = FMath::Max(G.Back, -Fs * L.Y + Ey);
        }
    }
    Clusters.Reset();
    MovableClusters.Reset();
    Dirs.Reset();
    bool bAnyBuilt = false;
    for (const FEdge &E : Edges) bAnyBuilt |= E.bBuilt;
    const auto AddDir = [&](const FV &D) {
        for (const FV &E : Dirs)
            if (Dot(E, D) > 0.99999) return;
        Dirs.Add(D);
    };
    for (const FEdge &E : Edges)
        if (E.bBuilt || !bAnyBuilt)
        {
            AddDir(E.T), AddDir(-E.T), AddDir(E.N), AddDir(-E.N);
        }
    if (Dirs.IsEmpty()) Dirs = {FV(0, 1), FV(0, -1), FV(1, 0), FV(-1, 0)};

    const int32 NG = Groups.Num();
    TArray<uint8> Used;
    Used.Init(0, NG);
    using EC = EFurnitureCategory;
    const auto CatOf = [&](int32 G) { return Groups[G].Cat(); };
    const auto Mov = [&](int32 G) { return Groups[G].bMovable; };
    const auto IsLow = [&](int32 G) { return CatOf(G) == EC::DiningTable && Groups[G].M[0].H < TuckMin(); };
    const auto HasTv = [&](int32 G) { return TvMember(G) != 0; };

    // ---- sleeping: each bed with a side table
    {
        TArray<int32> Beds;
        for (int32 G = 0; G < NG; ++G)
            if (CatOf(G) == EC::Bed) Beds.Add(G);
        for (const int32 B : Beds)
        {
            Used[B] = 1;
            FCluster C;
            C.Kind = EClusterKind::Sleep;
            C.Anchor = B, C.bAnchorFixed = !Mov(B), C.bWall = true;
            for (int32 G = 0; G < NG && C.Side == INDEX_NONE; ++G)
                if (!Used[G] && Mov(G) && CatOf(G) == EC::SideTable) C.Side = G, Used[G] = 1;
            C.NumVars = C.Side != INDEX_NONE ? 2 : 1;
            Clusters.Add(C);
        }
    }
    // ---- relaxing
    {
        int32 Seat = INDEX_NONE, Board = INDEX_NONE;
        for (const EC Pref : {EC::Sofa, EC::Armchair})
            for (const bool bLocked : {true, false})
                for (int32 G = 0; G < NG && Seat == INDEX_NONE; ++G)
                    if (!Used[G] && CatOf(G) == Pref && Mov(G) != bLocked) Seat = G;
        for (int32 Pass = 0; Pass < 3 && Board == INDEX_NONE; ++Pass)
            for (int32 G = 0; G < NG && Board == INDEX_NONE; ++G)
            {
                if (Used[G] || (CatOf(G) != EC::TvBoard && CatOf(G) != EC::Tv)) continue;
                if (Pass == 0 ? !Mov(G) : Pass == 1 ? HasTv(G) : true) Board = G;
            }
        TvGroup = Board;
        if (Seat != INDEX_NONE)
        {
            FCluster C;
            C.Kind = EClusterKind::Relax;
            C.Seat = Seat;
            Used[Seat] = 1;
            const bool bSeatMov = Mov(Seat), bBoardMov = Board != INDEX_NONE && Mov(Board);
            // ADR-046 (the composed planner): the sofa anchors the group and the board stands alone, so the sofa can face something else than the TV
            if (bSeatAnchored) C.Anchor = Seat, C.bAnchorFixed = !bSeatMov;
            else if (Board != INDEX_NONE && !bBoardMov && bSeatMov) C.Board = Board, C.Anchor = Board, C.bAnchorFixed = true; // a locked board: the sofa is built from it
            else if (!bSeatMov) C.Anchor = Seat, C.bAnchorFixed = true;                                                  // a locked sofa: the board stays a wall piece of its own
            else if (Board != INDEX_NONE) C.Board = Board, C.Anchor = Board, C.bWall = true;
            else C.Anchor = Seat;
            if (C.Board != INDEX_NONE) Used[C.Board] = 1;
            if (C.Board != INDEX_NONE && C.Anchor == C.Board) // the board slides along its wall only as far as the sofa in front of the TV still fits between the walls
            {
                const FMember &Bm = Groups[C.Board].M[0];
                const int32 Tvm = TvMember(C.Board);
                const double Lat = Tvm ? FMath::Abs(Rotated(FV(Groups[C.Board].M[Tvm].X0 - Bm.X0, Groups[C.Board].M[Tvm].Z0 - Bm.Z0), -Bm.Yaw0).X) : 0.0;
                Groups[C.Board].HalfW = FMath::Max(Groups[C.Board].HalfW, Groups[Seat].M[0].SX / 2 + Lat);
            }
            for (int32 G = 0; G < NG && C.Coffee == INDEX_NONE; ++G)
                if (!Used[G] && Mov(G) && CatOf(G) == EC::CoffeeTable) C.Coffee = G, Used[G] = 1;
            for (int32 G = 0; G < NG && C.Coffee == INDEX_NONE; ++G)
                if (!Used[G] && Mov(G) && IsLow(G)) C.Coffee = G, Used[G] = 1; // a table under 550mm cannot take a chair under it: it is the low table
            for (int32 G = 0; G < NG && C.Arms.Num() < 2 && C.Coffee != INDEX_NONE; ++G) // armchairs stand beside the coffee table; without one they stand alone
                if (!Used[G] && Mov(G) && CatOf(G) == EC::Armchair) C.Arms.Add(G), Used[G] = 1;
            for (int32 G = 0; G < NG && C.Side == INDEX_NONE; ++G)
                if (!Used[G] && Mov(G) && CatOf(G) == EC::SideTable) C.Side = G, Used[G] = 1;
            C.NumVars = (C.Board != INDEX_NONE ? RelaxDistances + 1 : 1) * (C.Coffee != INDEX_NONE ? 2 : 1) * (!C.Arms.IsEmpty() || C.Side != INDEX_NONE ? 2 : 1);
            Clusters.Add(C);
        }
    }
    // ---- eating and working: chairs go to the desks near them first, then to the tables with room (the most free places first)
    {
        TArray<int32> Tables, Desks, Chairs;
        for (int32 G = 0; G < NG; ++G)
        {
            if (Used[G]) continue;
            if (CatOf(G) == EC::DiningTable) Tables.Add(G);
            else if (CatOf(G) == EC::Desk) Desks.Add(G);
            else if ((CatOf(G) == EC::Chair || CatOf(G) == EC::Stool) && Mov(G)) Chairs.Add(G);
        }
        TMap<int32, TArray<int32>> SeatsOf;
        for (const int32 D : Desks)
        {
            int32 Best = INDEX_NONE;
            double BestD = 1500;
            for (const int32 C : Chairs)
                if (CatOf(C) == EC::Chair)
                {
                    const double Dist = FV(Groups[C].Init.X - Groups[D].Init.X, Groups[C].Init.Z - Groups[D].Init.Z).Size();
                    if (Dist < BestD) BestD = Dist, Best = C;
                }
            if (Best != INDEX_NONE) SeatsOf.FindOrAdd(D).Add(Best), Chairs.Remove(Best);
        }
        double ChairW = 450;
        for (const int32 C : Chairs) ChairW = FMath::Max(ChairW, Groups[C].M[0].SX);
        TMap<int32, int32> Free;
        for (const int32 T : Tables)
        {
            int32 Lg, Sh;
            TableCapacity(T, ChairW, Lg, Sh);
            Free.Add(T, 2 * Lg + 2 * Sh);
        }
        for (const int32 C : Chairs)
        {
            int32 Best = INDEX_NONE;
            for (const int32 T : Tables)
                if (Free[T] > 0 && (Best == INDEX_NONE || Free[T] > Free[Best])) Best = T;
            if (Best != INDEX_NONE)
            {
                SeatsOf.FindOrAdd(Best).Add(C);
                --Free[Best];
                continue;
            }
            int32 Desk = INDEX_NONE;
            for (const int32 D : Desks)
                if (!SeatsOf.Contains(D) && CatOf(C) == EC::Chair) Desk = D;
            if (Desk != INDEX_NONE) { SeatsOf.FindOrAdd(Desk).Add(C); continue; }
            // no place left at any table: the chair stays where it is (a room without any table or desk keeps its chairs movable as singles)
            bool bAnyTop = false;
            for (const FGroup &Other : Groups) bAnyTop |= Other.Cat() == EC::DiningTable || Other.Cat() == EC::Desk;
            if (!bAnyTop) continue;
            Groups[C].bMovable = false;
            FixedCount += Groups[C].M.Num();
            Notes.Add(TEXT("テーブルに付けられる数を超えた椅子は、動かさずに残します: ") + Groups[C].M[0].Name);
        }
        for (const int32 T : Tables)
        {
            Used[T] = 1;
            FCluster C;
            C.Kind = EClusterKind::Dine;
            C.Anchor = T, C.bAnchorFixed = !Mov(T);
            if (const TArray<int32> *S = SeatsOf.Find(T)) C.Seats = *S;
            for (const int32 S : C.Seats) Used[S] = 1;
            C.NumVars = C.Seats.Num() > 1 ? 4 : 1;
            Clusters.Add(C);
        }
        for (const int32 D : Desks)
        {
            Used[D] = 1;
            FCluster C;
            C.Kind = EClusterKind::Work;
            C.Anchor = D, C.bAnchorFixed = !Mov(D), C.bWall = true;
            if (const TArray<int32> *S = SeatsOf.Find(D)) C.Seats = *S;
            for (const int32 S : C.Seats) Used[S] = 1;
            Clusters.Add(C);
        }
    }
    // ---- everything else stands alone: wall pieces with the back against a wall, the rest anywhere
    for (int32 G = 0; G < NG; ++G)
    {
        if (Used[G] || !Mov(G)) continue;
        const EC Cat = CatOf(G);
        FCluster C;
        C.Anchor = G;
        if (Groups[G].M[0].Place == EFurniturePlacement::Wall || IsStorage(Cat) || Cat == EC::Appliance || Cat == EC::OpenShelf || Cat == EC::Tv)
        {
            C.Kind = EClusterKind::WallSingle;
            C.bWall = true;
        }
        else C.Kind = EClusterKind::FreeSingle;
        Clusters.Add(C);
    }
    // the clusters the search moves, and the groups that move with them
    for (FCluster &C : Clusters)
    {
        TArray<int32> Members = {C.Anchor};
        Members.Append(Dependents(C));
        C.bMovable = false;
        for (const int32 M : Members) C.bMovable |= Mov(M);
        for (const int32 M : Dependents(C)) Groups[M].Cluster = int32(&C - Clusters.GetData());
        Groups[C.Anchor].Cluster = int32(&C - Clusters.GetData());
    }
    for (int32 I = 0; I < Clusters.Num(); ++I)
        if (Clusters[I].bMovable && (!Clusters[I].bAnchorFixed || Clusters[I].NumVars > 1 || !Dependents(Clusters[I]).IsEmpty())) MovableClusters.Add(I);
    MovableGroups.Reset();
    for (int32 G = 0; G < NG; ++G)
        if (Groups[G].bMovable) MovableGroups.Add(G);
}

TArray<int32> FPlanner::Dependents(const FCluster &C) const
{
    TArray<int32> Out;
    const auto Add = [&](int32 G) { if (G != INDEX_NONE && G != C.Anchor && Groups[G].bMovable) Out.AddUnique(G); };
    Add(C.Seat), Add(C.Board), Add(C.Coffee), Add(C.Side);
    for (const int32 G : C.Arms) Add(G);
    for (const int32 G : C.Seats) Add(G);
    return Out;
}

// Places the dependents of cluster CI from the pose of its anchor (and its Var).
void FPlanner::BuildPoses(int32 CI, TArray<FPose> &P) const
{
    const FCluster &C = Clusters[CI];
    if (C.Kind == EClusterKind::WallSingle || C.Kind == EClusterKind::FreeSingle) return;
    const FPose A = P[C.Anchor];
    const FV AC(A.X, A.Z);
    const auto Put = [&](int32 G, const FV &At, const FV &Dir) { if (Groups[G].bMovable) P[G] = FacePose(G, At, Dir); };
    switch (C.Kind)
    {
    case EClusterKind::Relax:
    {
        int32 V = A.Var;
        const int32 ND = C.Board != INDEX_NONE ? RelaxDistances + 1 : 1, NGap = C.Coffee != INDEX_NONE ? 2 : 1;
        const int32 IDist = V % ND;
        V /= ND;
        const int32 IGap = V % NGap;
        V /= NGap;
        double Dist = IDist < RelaxDistances ? TvDistanceMm[IDist] : 2200.0;
        const double Gap = CoffeeGapMm[IGap];
        const double SideSign = (V % 2) ? 1.0 : -1.0;
        const FMember &Sm = Groups[C.Seat].M[0];
        FV CS, FS; // the sofa
        if (C.Board != INDEX_NONE)
        {
            const FMember &Bm = Groups[C.Board].M[0];
            FV FB, CB;
            double Lat = 0; // the TV's place across the board
            if (C.Anchor == C.Board)
            {
                FB = FrontDir(C.Board, A.Yaw), CB = AC;
                if (IDist == RelaxDistances)
                {
                    // the last choice: the sofa's back against the wall opposite the board (as far as 1500-3000mm allows)
                    double Hit = TNumericLimits<double>::Max();
                    for (const FEdge &E : Edges)
                    {
                        const double Dn = Dot(FB, E.N);
                        if (!E.bBuilt || Dn > -0.99) continue;
                        const double T = Dot(E.A - CB, E.N) / Dn, Along = Dot(CB + FB * T - E.A, E.T);
                        if (T > 0 && Along >= 0 && Along <= E.L) Hit = FMath::Min(Hit, T - WallFaceMm / -Dn);
                    }
                    Dist = FMath::Clamp(Hit - 0.5 - Sm.SY - Bm.SY / 2, TvDistanceMm[0], TvDistanceMm[RelaxDistances - 1]);
                }
                Lat = Dot(MemberCentre(C.Board, TvMember(C.Board), A) - CB, FV(-FB.Y, FB.X));
                FS = -FB;
                CS = CB + FV(-FB.Y, FB.X) * Lat + FB * (Bm.SY / 2 + Dist + Sm.SY / 2);
                Put(C.Seat, CS, FS);
            }
            else
            {
                FS = FrontDir(C.Seat, A.Yaw), CS = AC;
                FB = -FS;
                const FPose Face = FacePose(C.Board, FV(0, 0), FB);
                Lat = Dot(Rotated(FV(Groups[C.Board].M[TvMember(C.Board)].X0 - Bm.X0, Groups[C.Board].M[TvMember(C.Board)].Z0 - Bm.Z0), Face.Yaw - Bm.Yaw0), FV(-FB.Y, FB.X));
                CB = CS - FV(-FB.Y, FB.X) * Lat - FB * (Bm.SY / 2 + Dist + Sm.SY / 2);
                Put(C.Board, CB, FB);
            }
        }
        else
        {
            FS = FrontDir(C.Seat, A.Yaw), CS = AC;
        }
        const FV WS(-FS.Y, FS.X);
        FV CRef = CS + FS * (Sm.SY / 2 + 1000);
        double HalfLat = 400;
        if (C.Coffee != INDEX_NONE)
        {
            const FMember &Cm = Groups[C.Coffee].M[0];
            const bool bLong = Cm.SX >= Cm.SY; // the long side runs along the sofa
            const double Depth = bLong ? Cm.SY : Cm.SX;
            HalfLat = bLong ? Cm.SX / 2 : Cm.SY / 2;
            CRef = CS + FS * (Sm.SY / 2 + Gap + Depth / 2);
            Put(C.Coffee, CRef, bLong ? FS : WS);
        }
        for (int32 K = 0; K < C.Arms.Num(); ++K)
        {
            const double S = K == 0 ? SideSign : -SideSign;
            const FMember &Am = Groups[C.Arms[K]].M[0];
            Put(C.Arms[K], CRef + WS * S * FMath::Max(HalfLat + ArmchairGapMm + Am.SY / 2, Sm.SX / 2 + Am.SY / 2 + 5.0), -WS * S); // beside the table, and clear of the 600mm in front of the sofa
        }
        if (C.Side != INDEX_NONE)
        {
            const FMember &Tm = Groups[C.Side].M[0];
            Put(C.Side, CS + WS * SideSign * (Sm.SX / 2 + Tm.SX / 2 + SideTableGapMm) - FS * (Sm.SY / 2 - Tm.SY / 2), FS);
        }
        break;
    }
    case EClusterKind::Dine:
    {
        const FMember &Tm = Groups[C.Anchor].M[0];
        const FV Ey = FrontDir(C.Anchor, A.Yaw) * 1.0, Ex(Ey.Y, -Ey.X); // the table's front axis and the axis across it (front +Y of the table is irrelevant for a table)
        // sides: 0 +Ey, 1 -Ey (length SX, half depth SY/2), 2 +Ex, 3 -Ex (length SY, half depth SX/2)
        const FV Normal[4] = {Ey, -Ey, Ex, -Ex};
        const double Len[4] = {Tm.SX, Tm.SX, Tm.SY, Tm.SY}, Half[4] = {Tm.SY / 2, Tm.SY / 2, Tm.SX / 2, Tm.SX / 2};
        const bool bLongOnY = Tm.SX >= Tm.SY; // the sides with normal +-Ey are the long ones
        int32 Order[4] = {0, 1, 2, 3};
        if (!bLongOnY) { Order[0] = 2, Order[1] = 3, Order[2] = 0, Order[3] = 1; }
        if (A.Var & 1) Swap(Order[0], Order[1]);
        if (A.Var & 2) Swap(Order[2], Order[3]);
        double ChairW = 450;
        for (const int32 S : C.Seats) ChairW = FMath::Max(ChairW, Groups[S].M[0].SX);
        int32 CapLong = 0, CapShort = 0;
        TableCapacity(C.Anchor, ChairW, CapLong, CapShort);
        int32 Count[4] = {0, 0, 0, 0};
        int32 Left = C.Seats.Num();
        const auto Fill = [&](int32 S0, int32 S1, int32 Cap) {
            while (Left > 0 && (Count[S0] < Cap || Count[S1] < Cap))
            {
                const int32 Pick = (Count[S0] <= Count[S1] && Count[S0] < Cap) || Count[S1] >= Cap ? S0 : S1;
                ++Count[Pick];
                --Left;
            }
        };
        Fill(Order[0], Order[1], CapLong);
        Fill(Order[2], Order[3], CapShort);
        int32 Next = 0;
        const bool bHigh = Tm.H >= TuckMin();
        for (int32 K = 0; K < 4; ++K)
        {
            const int32 S = Order[K], N = Count[S];
            for (int32 I = 0; I < N && Next < C.Seats.Num(); ++I, ++Next)
            {
                const int32 Chair = C.Seats[Next];
                const FMember &Cm = Groups[Chair].M[0];
                const double Pitch = N > 1 ? Len[S] / N : 0.0, Lat = (I - (N - 1) / 2.0) * Pitch;
                const FV T(-Normal[S].Y, Normal[S].X);
                Put(Chair, AC + Normal[S] * (Half[S] + Cm.SY / 2 - (bHigh ? TuckMm : TuckFlatMm)) + T * Lat, -Normal[S]);
            }
        }
        break;
    }
    case EClusterKind::Sleep:
    {
        if (C.Side == INDEX_NONE) break;
        const FMember &Bm = Groups[C.Anchor].M[0], &Tm = Groups[C.Side].M[0];
        const FV F = FrontDir(C.Anchor, A.Yaw), W(-F.Y, F.X);
        const double S = (A.Var & 1) ? 1.0 : -1.0;
        Put(C.Side, AC + W * S * (Bm.SX / 2 + Tm.SX / 2 + SideTableGapMm) - F * (Bm.SY / 2 - Tm.SY / 2), F);
        break;
    }
    case EClusterKind::Work:
    {
        const FMember &Dm = Groups[C.Anchor].M[0];
        const FV F = FrontDir(C.Anchor, A.Yaw);
        const bool bHigh = Dm.H >= TuckMin();
        for (const int32 S : C.Seats) Put(S, AC + F * (Dm.SY / 2 + Groups[S].M[0].SY / 2 - (bHigh ? TuckMm : TuckFlatMm)), -F);
        break;
    }
    default:
        break;
    }
}

// A floating pose on the 100mm lattice, turned along a wall (a seat towards the middle of the room).
bool FPlanner::ProposeFloat(int32 G, FRng &R, FPose &Out, bool bFaceCentre) const
{
    const FMember &M = Groups[G].M[0];
    const double Rad = FMath::Max(M.SX, M.SY) / 2;
    const double X = GridMm * FMath::RoundToDouble(R.Range(BBoxMin.X + Rad, BBoxMax.X - Rad) / GridMm);
    const double Z = GridMm * FMath::RoundToDouble(R.Range(BBoxMin.Y + Rad, BBoxMax.Y - Rad) / GridMm);
    FV Dir = Dirs[R.I(Dirs.Num())];
    if (bFaceCentre)
    {
        const FV To = (Centroid - FV(X, Z)).GetSafeNormal();
        double Best = -2;
        for (const FV &D : Dirs)
            if (Dot(D, To) > Best) Best = Dot(D, To), Dir = D;
    }
    Out = FacePose(G, FV(X, Z), Dir);
    return true;
}

// A new place for a whole cluster: the anchor against a wall or floating (by kind), a new Var; the dependents follow.
void FPlanner::ProposeCluster(int32 CI, TArray<FPose> &P, FRng &R) const
{
    const FCluster &C = Clusters[CI];
    const int32 Var = R.I(C.NumVars);
    if (C.bAnchorFixed)
    {
        P[C.Anchor] = Groups[C.Anchor].Init;
        P[C.Anchor].Var = Var;
        BuildPoses(CI, P);
        return;
    }
    const EFurnitureCategory Cat = Groups[C.Anchor].Cat();
    const bool bSeat = IsSeat(Cat);
    FPose A;
    bool bWall = C.bWall;
    if (!bWall)
    {
        double ToWall = 0.7;
        if (C.Kind == EClusterKind::Dine) ToWall = 0.0;
        else if (C.Kind == EClusterKind::Relax) ToWall = 0.55;
        else if (Cat == EFurnitureCategory::Plant || Cat == EFurnitureCategory::Lamp || Cat == EFurnitureCategory::Rug) ToWall = 0.25;
        bWall = R.U() < ToWall;
    }
    if (!(bWall && ProposeWall(C.Anchor, R, A))) ProposeFloat(C.Anchor, R, A, bSeat && C.Kind == EClusterKind::FreeSingle);
    A.Var = Var;
    P[C.Anchor] = A;
    BuildPoses(CI, P);
}
void FPlanner::ApplyMove(TArray<FPose> &Cur, FRng &R) const
{
    if (MovableClusters.IsEmpty()) return;
    ApplyMoveTo(MovableClusters[R.I(MovableClusters.Num())], Cur, R);
}
void FPlanner::ApplyMoveTo(int32 CI, TArray<FPose> &Cur, FRng &R) const
{
    const FCluster &C = Clusters[CI];
    if (C.bAnchorFixed)
    {
        ProposeCluster(CI, Cur, R);
        return;
    }
    FPose A = Cur[C.Anchor];
    const bool bOnWall = C.bWall || BackAgainstWall(C.Anchor, A);
    const double U = R.U();
    if (U < 0.3)
    {
        // nudge: along the wall for a piece against one, else in the plane; now and then by a few millimetres (two pieces that must clear each
        // other by 1mm cannot both stand on the 100mm lattice)
        static const double Fine[7] = {0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 25.0};
        const double Unit = R.U() < 0.5 ? Fine[R.I(7)] : GridMm;
        if (bOnWall)
        {
            const FV F = FrontDir(C.Anchor, A.Yaw), T(F.Y, -F.X);
            const double D = (R.I(7) - 3) * Unit;
            A.X += T.X * D, A.Z += T.Y * D;
        }
        else
            A.X += (R.I(5) - 2) * Unit, A.Z += (R.I(5) - 2) * Unit;
    }
    else if (U < 0.4 && C.NumVars > 1) A.Var = R.I(C.NumVars);
    else if (U < 0.5 && !bOnWall) A.Yaw += (R.U() < 0.5 ? 1 : -1) * UE_DOUBLE_PI / 2; // a quarter turn about the middle of the anchor
    else
    {
        ProposeCluster(CI, Cur, R);
        return;
    }
    Cur[C.Anchor] = A;
    BuildPoses(CI, Cur);
}

// The verdict of the existing checks on a finished plan: Warnings() for overlaps / door swings / columns / walls, and
// Passage() (450mm) from each usable door to each seat, bed and desk.
bool FPlanner::VerifyPlan(const TArray<FPose> &Poses, FString &Why) const
{
    FScene Applied = Scene;
    FArrangePlan Plan;
    MakePoses(Poses, Plan);
    for (const FItem &P : Plan.Poses)
    {
        FItem *It = Applied.Items.FindByPredicate([&](const FItem &I) { return I.Id == P.Id; });
        if (!It) continue;
        It->X = P.X, It->Z = P.Z, It->Yaw = P.Yaw;
    }
    TSet<FGuid> Moved;
    for (const FItem &P : Plan.Poses) Moved.Add(P.Id);
    // Warnings the scene already had (before anything moved) between a moved piece and its own stack are not blamed on the plan.
    const TArray<FWarning> Before = Warnings(Scene), After = Warnings(Applied);
    // ADR-044 section 15: chair/stool against dining table/desk is judged by the planner's own tuck rule.
    TArray<FW> W0;
    World(Poses, W0);
    TMap<FGuid, const FW *> WorldOf;
    for (const FW &F : W0)
        if (F.bBase && F.M && Scene.Items.IsValidIndex(F.M->ItemIndex)) WorldOf.Add(Scene.Items[F.M->ItemIndex].Id, &F);
    for (const FWarning &W : After)
    {
        const bool bMine = Moved.Contains(W.First) || Moved.Contains(W.Second);
        if (!bMine) continue;
        const FW *const *FA = WorldOf.Find(W.First), *const *FB = W.Second.IsValid() ? WorldOf.Find(W.Second) : nullptr;
        if (FA && FB && Penetration((*FA)->Box, (*FB)->Box, GapMm) - TuckAllowanceMm(**FA, **FB, TuckMin()) <= 0) continue;
        const bool bOld = Before.ContainsByPredicate([&](const FWarning &B) { return B.First == W.First && B.Second == W.Second && B.Message == W.Message; });
        if (bOld && Moved.Contains(W.First) && Moved.Contains(W.Second)) continue; // a piece and the piece on it, both moved together
        Why = W.Message + (FA ? TEXT(" [") + (*FA)->M->Name.Left(14) + TEXT("]") : FString());
        return false;
    }
    TArray<FW> W;
    World(Poses, W);
    StampDynamic(W, true);
    TArray<int32> Reached;
    for (int32 D = 0; D < Doors.Num(); ++D)
    {
        if (!Doors[D].bUsable) continue;
        Flood(Doors[D].StartCell, false, Reached); // the cells a person of 450mm can stand on and reach from this door
        for (int32 K = 0; K < W.Num(); ++K)
        {
            if (!IsWalkTarget(W[K].Cat) || Waived[D][K]) continue;
            // end points: reached lattice nodes within 600mm of the piece, nearest first; the first one Passage() accepts is enough
            bool bOk = false;
            TArray<TPair<double, FV>> Candidates;
            for (const int32 Cell : Reached)
            {
                const FV P = CellPoint(Cell);
                const double Dist = DistanceToBox(P, W[K].Box);
                if (Dist <= 600) Candidates.Add({Dist, P});
            }
            Candidates.Sort([](const TPair<double, FV> &A, const TPair<double, FV> &B) { return A.Key < B.Key; });
            int32 Tries = 0;
            FString LastMessage;
            for (const auto &C : Candidates)
            {
                if (Tries++ >= 40) break;
                const FPassageResult R = Passage(Applied, Doors[D].Start, C.Value, WalkWidthMm * Relax.Walk);
                if (R.bFound) { bOk = true; break; }
                LastMessage = FString::Printf(TEXT("door %d start (%.0f,%.0f) end (%.0f,%.0f): "), D, Doors[D].Start.X, Doors[D].Start.Y, C.Value.X, C.Value.Y) + R.Message;
                if (R.bValid && R.Path.IsEmpty() && R.Message.Contains(TEXT("始点"))) continue; // an end point that does not have room itself: try the next
            }
            if (!bOk)
            {
                Why = TEXT("歩いて行けません: ") + W[K].M->Name + FString::Printf(TEXT(" (%d candidates) "), Candidates.Num()) + LastMessage;
                return false;
            }
        }
    }
    return true;
}

void FPlanner::Present(const FArrangeOptions &Opt, FArrangeResult &Result)
{
    bLights = Opt.bLights;
    TArray<FPose> Init;
    for (const FGroup &G : Groups) Init.Add(G.Init);
    for (const int32 G : MovableGroups) Result.MovableItemIds.Add(Scene.Items[Groups[G].M[0].ItemIndex].Id);
    Result.FixedItemCount = FixedCount;
    Result.Notes = Notes;

    // The present arrangement, scored the same way.
    {
        World(Init, Scratch);
        FViolationParts Parts;
        Result.bCurrentValid = Violation(Scratch, true, nullptr, nullptr, &Parts) <= 0;
        if (!Result.bCurrentValid)
        {
            Result.Notes.Add(FString::Printf(TEXT("今の配置が守れていない条件: 壁%.0f 固定物%.0f 家具同士%.0f 収納の前%.0f 座る家具・家電の前%.0f 使う場所・椅子%.0f 転倒%.0f 通り道%.0f テレビを見る範囲%.0f"), Parts.Room, Parts.Fixed, Parts.Pair, Parts.Storage, Parts.Seat, Parts.Use, Parts.Tip, Parts.Reach, Parts.View));
            Result.CurrentProblems = ProblemSentences(Parts, 5);
            Result.Diagnostics = TEXT("current: ") + Parts.Worst + TEXT(" | ");
        }
        Breakdown(Init, Result.Current);
        MakePoses(Init, Result.Current);
        ApplyLights(Init, false, Result.Current);
        Result.Current.Reason = ReasonFrom(Result.Current);
    }
}

FArrangeResult FPlanner::Run(const FArrangeOptions &Opt)
{
    FArrangeResult Result;
    const double Started = FPlatformTime::Seconds();
    Present(Opt, Result);
    TArray<FPose> Init;
    for (const FGroup &G : Groups) Init.Add(G.Init);

    const int32 N = MovableClusters.Num();
    const int32 MaxPlans = FMath::Clamp(Opt.Plans, 1, 3);
    const int32 MinRounds = Opt.Restarts > 0 ? Opt.Restarts : 6;
    const int32 MaxRounds = MinRounds + 10;
    const int32 Iterations = Opt.Iterations > 0 ? Opt.Iterations : FMath::Clamp(1500 * N, 2500, 14000);
    FRng Rng(Opt.Seed);

    struct FCandidate { TArray<FPose> Poses; double Soft; };
    TArray<FCandidate> Pool;
    // One simulated annealing run: a random move of one piece (or a table with its chairs), accepted by the usual rule.
    // Every best kept arrangement of the run, at each quarter and at the end, goes to the pool.
    // A state that breaks a condition by a fraction of a millimetre is moved by fractions of a millimetre (the groups are rigid, so the search
    // moves them in steps of 100mm or a few millimetres; the last bit is found here): each group's anchor in eight directions, small steps first.
    auto Polish = [&](TArray<FPose> &S) {
        FEnergy E = Energy(S, nullptr);
        if (E.bValid) return true;
        static const double Steps[6] = {0.1, 0.25, 0.5, 1.0, 2.0, 5.0};
        for (int32 Pass = 0; Pass < 10; ++Pass)
        {
            bool bBetter = false;
            for (const int32 CI : MovableClusters)
            {
                const FCluster &C = Clusters[CI];
                if (C.bAnchorFixed) continue;
                for (const double Step : Steps)
                    for (int32 D = 0; D < 8; ++D)
                    {
                        const double Ang = D * UE_DOUBLE_PI / 4;
                        TArray<FPose> T = S;
                        T[C.Anchor].X += FMath::Cos(Ang) * Step, T[C.Anchor].Z += FMath::Sin(Ang) * Step;
                        BuildPoses(CI, T);
                        const FEnergy EN = Energy(T, nullptr);
                        if (EN.bValid || EN.Violation < E.Violation - 1e-9)
                        {
                            S = T, E = EN, bBetter = true;
                            if (E.bValid) return true;
                        }
                    }
            }
            if (!bBetter) break;
        }
        return false;
    };
    auto Anneal = [&](TArray<FPose> Cur, int32 Iter, const TArray<TArray<FPose>> *Avoid, double T0) {
        FEnergy EC = Energy(Cur, Avoid);
        double BestSoft = -1e18, NearV = 1e18;
        TArray<FPose> Best, Near;
        const int32 Quarter = FMath::Max(1, Iter / 4);
        auto Snapshot = [&]() { if (!Best.IsEmpty()) Pool.Add({Best, BestSoft}); };
        if (EC.bValid) BestSoft = EC.Soft, Best = Cur;
        for (int32 It = 0; It < Iter; ++It)
        {
            const double T = T0 * FMath::Pow(0.03 / T0, double(It) / FMath::Max(1, Iter - 1));
            TArray<FPose> Next = Cur;
            ApplyMove(Next, Rng);
            const FEnergy EN = Energy(Next, Avoid);
            if (EN.Energy >= EC.Energy || Rng.U() < FMath::Exp((EN.Energy - EC.Energy) / T))
            {
                Cur = Next;
                EC = EN;
                if (EC.bValid && EC.Soft > BestSoft) BestSoft = EC.Soft, Best = Cur;
                if (!EC.bValid && !Avoid && EC.Violation < NearV) NearV = EC.Violation, Near = Cur;
            }
            if ((It + 1) % Quarter == 0) { Snapshot(); }
        }
        if (Best.IsEmpty() && !Near.IsEmpty() && NearV < 4.0 && Polish(Near))
        {
            const FEnergy EP = Energy(Near, Avoid);
            if (EP.bValid) BestSoft = EP.Soft, Best = Near;
        }
        Snapshot();
    };
    auto Randomised = [&]() {
        TArray<FPose> S = Init;
        for (const int32 CI : MovableClusters) ProposeCluster(CI, S, Rng);
        return S;
    };
    // a good kept arrangement found so far, with one to three pieces placed anew
    auto Kicked = [&]() {
        if (Pool.IsEmpty()) return Randomised();
        Pool.Sort([](const FCandidate &A, const FCandidate &B) { return A.Soft > B.Soft; });
        TArray<FPose> S = Pool[Rng.I(FMath::Min(Pool.Num(), 5))].Poses;
        for (int32 K = 1 + Rng.I(3); K > 0; --K)
        {
            ProposeCluster(MovableClusters[Rng.I(MovableClusters.Num())], S, Rng);
        }
        return S;
    };

    // choose: best first, each at least 500mm (mean movement) from the ones already taken, and each confirmed by the existing checks
    TArray<TArray<FPose>> Taken;
    int32 Refused = 0, PoolSeen = 0;
    FString FirstWhy;
    auto TakeFromPool = [&]() {
        PoolSeen += Pool.Num();
        Pool.Sort([](const FCandidate &A, const FCandidate &B) { return A.Soft > B.Soft; });
        for (int32 I = 0; I < Pool.Num() && Taken.Num() < MaxPlans; ++I)
        {
            if (Opt.StopAtSeconds > 0 && FPlatformTime::Seconds() > Opt.StopAtSeconds + 0.3) break; // the checks of a large pool must not run past the deadline
            bool bFar = true;
            for (const TArray<FPose> &T : Taken) bFar &= PlanDistance(Pool[I].Poses, T) >= PlanDistanceMm;
            if (!bFar) continue;
            FString Why;
            if (!VerifyPlan(Pool[I].Poses, Why))
            {
                ++Refused;
                if (FirstWhy.IsEmpty()) FirstWhy = Why;
                Pool.RemoveAt(I--);
                continue;
            }
            Taken.Add(Pool[I].Poses);
            Pool.RemoveAt(I--);
        }
    };
    // Round 0 starts from the present arrangement; odd rounds from a good arrangement found so far with some pieces moved; even rounds from
    // scratch. After the minimum number of rounds, rounds go on (with a penalty for resembling the plans already chosen) until three are found.
    // the automatic search of the "今ある家具" mode (three plans asked for) goes on, up to 3.5 seconds, while it has found nothing at all
    const bool bPersist = Opt.Restarts <= 0 && Opt.Iterations <= 0 && MaxPlans >= 2;
    for (int32 Round = 0; Round < MaxRounds || (bPersist && Taken.IsEmpty() && Round < 100 && FPlatformTime::Seconds() - Started < Opt.PersistSeconds); ++Round)
    {
        if (Opt.StopAtSeconds > 0 && FPlatformTime::Seconds() > Opt.StopAtSeconds)
        {
            if (Round >= 1) TakeFromPool();
            break;
        }
        const bool bExtra = Round >= MinRounds;
        const bool bAvoid = bExtra && !Taken.IsEmpty();
        TArray<FPose> Start = Round % 2 == 1 ? Kicked() : Randomised();
        Anneal(Start, Iterations, bAvoid ? &Taken : nullptr, Round % 2 == 1 ? 3.0 : 6.0);
        if (Round >= MinRounds - 1)
        {
            TakeFromPool();
            if (Taken.Num() >= MaxPlans) break;
        }
    }
    for (const TArray<FPose> &P : Taken)
    {
        FArrangePlan Plan;
        Breakdown(P, Plan);
        MakePoses(P, Plan);
        ApplyLights(P, bLights, Plan);
        Plan.Reason = ReasonFrom(Plan);
        Plan.Engine = TEXT("classic"); // ADR-046: which planner made it (the look is judged only where the caller asks for it)
        Result.Plans.Add(Plan);
    }
    Result.Plans.Sort([](const FArrangePlan &A, const FArrangePlan &B) { return A.Total > B.Total; });
    Result.bOk = true;
    if (Result.Plans.IsEmpty()) Result.Message = TEXT("必ず守る条件を満たす配置が見つかりませんでした");
    else if (Result.Plans.Num() < MaxPlans) Result.Message = TEXT("互いに違う案が3つ見つかりませんでした");
    Result.Evaluations = Evaluations;
    FString Least;
    if (Result.Plans.IsEmpty() && !LeastPoses.IsEmpty())
    {
        World(LeastPoses, Scratch);
        FViolationParts Parts;
        Violation(Scratch, true, nullptr, nullptr, &Parts);
        Least += FString::Printf(TEXT(" | least violation %.2f: walls %.2f fixed %.2f pairs %.2f storage %.2f seat %.2f use %.2f reach %.2f view %.2f / %s"), LeastViolation, Parts.Room, Parts.Fixed, Parts.Pair, Parts.Storage, Parts.Seat, Parts.Use, Parts.Reach, Parts.View, *Parts.Worst);
        Result.Hints = HintSentences(Parts);
    }
    Result.Diagnostics += Least + FString::Printf(TEXT("valid snapshots %d, refused by the existing checks %d (%s), %.2f s"), PoolSeen, Refused, *FirstWhy, FPlatformTime::Seconds() - Started);
    return Result;
}

// ---------------------------------------------------------------- 5b. the composed planner (ADR-046 section 5)
// The furniture is not searched as a whole: the main group of the room (the sofa with what goes with it, else the bed, the desk, the dining table)
// is put down in the shape of a layout type, on a reference wall, at a few places along it, mirrored or not (the seeds). The other pieces are
// placed with the proposals of the search (against a wall or free), the best of a few tries each. The seed is then repaired: at most 400 moves,
// the main group only shifted as a whole (at most 300mm, keeping its shape), the other pieces placed anew or nudged, a move taken only when it
// breaks the conditions less; once nothing is broken, the moves left may only raise the points of the rules. The kept arrangements are judged by
// their look (ADR-046 section 3: S, the comfort C, J = S + 0.3 C + T), and three of different shapes are chosen (MMR).
const TCHAR *LayoutCode(ELayoutType T)
{
    static const TCHAR *const Codes[] = {TEXT(""),   TEXT("L1"), TEXT("L2"), TEXT("L3"), TEXT("L4"), TEXT("L5"), TEXT("L6"), TEXT("B1"),
                                         TEXT("B2"), TEXT("B3"), TEXT("B4"), TEXT("W1"), TEXT("W2"), TEXT("D1"), TEXT("D2"), TEXT("D3")};
    return Codes[int32(T)];
}
const TCHAR *LayoutTypeName(ELayoutType T)
{
    static const TCHAR *const Names[] = {TEXT(""),           TEXT("テレビ正対"), TEXT("窓向き"),     TEXT("L字"),       TEXT("対面"),
                                         TEXT("壁付けコンパクト"), TEXT("背中で仕切る"), TEXT("ベッドを壁の中央"), TEXT("角に寄せる"), TEXT("窓が見える"),
                                         TEXT("寝る場所と作業の場所を分ける"), TEXT("壁向き"), TEXT("窓の光を横から"), TEXT("中央"), TEXT("壁寄せ"), TEXT("窓辺")};
    return Names[int32(T)];
}
const TCHAR *LayoutSentence(ELayoutType T)
{
    static const TCHAR *const Sentences[] = {TEXT(""),
                                             TEXT("テレビに正対する配置です"),
                                             TEXT("窓に向かってくつろぐ配置です"),
                                             TEXT("L字に座る配置です"),
                                             TEXT("向かい合って座る配置です"),
                                             TEXT("壁に寄せて床を広く使う配置です"),
                                             TEXT("ソファの背中で場所を分ける配置です"),
                                             TEXT("ベッドを壁の中央に置く配置です"),
                                             TEXT("ベッドを角に寄せて床を広く使う配置です"),
                                             TEXT("ベッドから窓が見える配置です"),
                                             TEXT("寝る場所と作業する場所を分ける配置です"),
                                             TEXT("机を壁に向ける配置です"),
                                             TEXT("窓の光を横から受ける机の配置です"),
                                             TEXT("テーブルを部屋の中央に置く配置です"),
                                             TEXT("テーブルを壁に寄せる配置です"),
                                             TEXT("窓辺で食べる配置です")};
    return Sentences[int32(T)];
}
// "整っています" -> "整っていて": the first of two phrases joined by "、"
FString JoinForm(const FString &Phrase)
{
    static const TCHAR *const Ends[][2] = {{TEXT("ています"), TEXT("ていて")}, {TEXT("です"), TEXT("で")}, {TEXT("ります"), TEXT("り")},
                                           {TEXT("せます"), TEXT("せ")}, {TEXT("めます"), TEXT("め")}};
    for (const auto &E : Ends)
        if (Phrase.EndsWith(E[0])) return Phrase.LeftChop(FCString::Strlen(E[0])) + E[1];
    return Phrase;
}
// ADR-046 section 5.7: "<型の文>。<指標1>、<指標2>。" with the two metrics that add the most to S (w_k x (M_k - 0.5), only those above 0)
FString ComposedReason(ELayoutType Type, const FArrangePlan &Plan, bool bSelect)
{
    int32 First = INDEX_NONE, Second = INDEX_NONE;
    double V1 = 0, V2 = 0;
    for (int32 K = 0; K < Plan.Metrics.Num(); ++K)
    {
        if (Plan.Metrics[K] < 0) continue;
        const double V = StyleMetricWeight(K, bSelect) * (Plan.Metrics[K] - 0.5);
        if (V > V1 + 1e-12) Second = First, V2 = V1, First = K, V1 = V;
        else if (V > V2 + 1e-12) Second = K, V2 = V;
    }
    FString Out = Type != ELayoutType::None ? FString(LayoutSentence(Type)) + TEXT("。") : FString();
    if (First != INDEX_NONE && Second != INDEX_NONE) Out += JoinForm(StyleMetricPhrase(First)) + TEXT("、") + StyleMetricPhrase(Second) + TEXT("。");
    else if (First != INDEX_NONE) Out += StyleMetricPhrase(First) + TEXT("。");
    return Out.IsEmpty() ? ReasonFrom(Plan) : Out;
}
// The mean distance the pieces of two plans stand apart (the pieces both plans hold); a large number when they share none.
double PlanItemsDistance(const FArrangePlan &A, const FArrangePlan &B)
{
    double Sum = 0;
    int32 N = 0;
    for (const FItem &I : A.Poses)
        if (const FItem *J = B.Poses.FindByPredicate([&](const FItem &O) { return O.Id == I.Id; }))
            Sum += FV(I.X - J->X, I.Z - J->Z).Size(), ++N;
    return N > 0 ? Sum / N : TNumericLimits<double>::Max();
}

// Distance from P along D (unit) to the first wall face it meets (built walls; any edge of the outline when bAnyEdge, to its line).
// MinDot: only walls the ray meets at least this squarely (BuildPoses uses 0.99 for the wall opposite a TV board).
double FPlanner::RayToWall(const FV &P, const FV &D, double MinDot, bool bAnyEdge) const
{
    double Hit = TNumericLimits<double>::Max();
    for (const FEdge &E : Edges)
    {
        if (!E.bBuilt && !bAnyEdge) continue;
        const double Dn = Dot(D, E.N);
        if (Dn > -MinDot) continue;
        const double T = Dot(E.A - P, E.N) / Dn, Along = Dot(P + D * T - E.A, E.T);
        if (T > 0 && Along >= -1 && Along <= E.L + 1) Hit = FMath::Min(Hit, T - (E.bBuilt ? WallFaceMm / -Dn : 0.0));
    }
    return Hit;
}
// How far the back of group G (at pose Q) stands from the face of a built wall behind it and parallel to it (a large number when none is).
double FPlanner::BackGap(int32 G, const FPose &Q) const
{
    const FV F = FrontDir(G, Q.Yaw), B = FV(Q.X, Q.Z) - F * Groups[G].Back;
    double Best = TNumericLimits<double>::Max();
    for (const FEdge &E : Edges)
    {
        if (!E.bBuilt || Dot(F, E.N) < 0.99) continue;
        const double Along = Dot(B - E.A, E.T), Gap = Dot(B - E.A, E.N) - WallFaceMm;
        if (Along >= -1 && Along <= E.L + 1 && Gap > -1) Best = FMath::Min(Best, FMath::Max(0.0, Gap));
    }
    return Best;
}
// The built walls at least MinLength long, the longest first.
TArray<int32> FPlanner::WallOrder(double MinLength) const
{
    TArray<int32> Out;
    for (int32 I = 0; I < Edges.Num(); ++I)
        if (Edges[I].bBuilt && Edges[I].L >= MinLength) Out.Add(I);
    Out.StableSort([&](int32 A, int32 B) { return Edges[A].L > Edges[B].L; });
    return Out;
}
// Group G with its back against wall E (as ProposeWall puts it), At along the wall (kept inside the wall).
FPose FPlanner::WallPose(int32 G, const FEdge &E, double At) const
{
    const double Lo = Groups[G].HalfW + WallInsetMm, Hi = E.L - Groups[G].HalfW - WallInsetMm;
    const double S = Hi >= Lo ? FMath::Clamp(At, Lo, Hi) : E.L / 2;
    return FacePose(G, E.A + E.T * S + E.N * (WallInsetMm + Groups[G].Back), E.N);
}
// The Var of a relax group anchored at the sofa (no board in it): the coffee gap, and the side its side table and first armchair go to (Side, as
// seen from a sofa facing Front).
int32 FPlanner::RelaxVar(const FCluster &C, int32 Gap, const FV &Side, const FV &Front) const
{
    const int32 NGap = C.Coffee != INDEX_NONE ? 2 : 1;
    const bool bSides = !C.Arms.IsEmpty() || C.Side != INDEX_NONE;
    const FV WS(-Front.Y, Front.X);
    return FMath::Min(Gap, NGap - 1) + (bSides && Dot(WS, Side) > 0 ? NGap : 0);
}
int32 FPlanner::MainCluster() const
{
    for (const EClusterKind K : {EClusterKind::Relax, EClusterKind::Sleep, EClusterKind::Work, EClusterKind::Dine})
        for (int32 CI = 0; CI < Clusters.Num(); ++CI)
            if (Clusters[CI].Kind == K && Clusters[CI].bMovable) return CI;
    return INDEX_NONE;
}

// ADR-046 section 5.3: the seeds of the main group, the types interleaved (so that a seed cut short by the time still leaves several types).
void FPlanner::ComposeSeeds(int32 MainCI, TArray<FLayoutSeed> &Out) const
{
    using EL = ELayoutType;
    const FCluster &C = Clusters[MainCI];
    TArray<TArray<FLayoutSeed>> PerType;
    const auto Add = [&](int32 Slot, const FLayoutSeed &S) {
        if (PerType.Num() <= Slot) PerType.SetNum(Slot + 1);
        PerType[Slot].Add(S);
    };
    if (C.bAnchorFixed)
    {
        // a locked main piece: only the discrete choices of its group
        for (int32 V = 0; V < FMath::Min(C.NumVars, 8); ++V)
        {
            FLayoutSeed S;
            S.Var = V;
            Add(0, S);
        }
    }
    else
    {
        const int32 A = C.Anchor;
        const double Need = 2 * Groups[A].HalfW + 2 * WallInsetMm;
        const TArray<int32> Walls = WallOrder(Need);
        // the windows, the walk-through ones first, then the widest
        TArray<int32> Wins;
        for (int32 I = 0; I < Windows.Num(); ++I) Wins.Add(I);
        Wins.StableSort([&](int32 X, int32 Y) { return Windows[X].bExit != Windows[Y].bExit ? Windows[X].bExit : Windows[X].Width > Windows[Y].Width; });
        if (Wins.Num() > 2) Wins.SetNum(2);
        const auto Opposite = [&](const FV &Inward, const FV &From) {
            // the built wall a piece faces the window from (its inward normal is the window's outward one), nearest the window's middle
            int32 Best = INDEX_NONE;
            double BestD = TNumericLimits<double>::Max();
            for (const int32 E : WallOrder(Need))
            {
                if (Dot(Edges[E].N, -Inward) < 0.99) continue;
                const double Along = Dot(From - Edges[E].A, Edges[E].T);
                const double D = FMath::Abs(Along - Edges[E].L / 2);
                if (D < BestD) BestD = D, Best = E;
            }
            return Best;
        };
        switch (C.Kind)
        {
        case EClusterKind::Relax:
        {
            const bool bTv = TvGroup != INDEX_NONE;
            const bool bArms = !C.Arms.IsEmpty();
            for (int32 K = 0; K < FMath::Min(Walls.Num(), 4); ++K)
                for (int32 Mirror = 0; Mirror < 2; ++Mirror)
                {
                    const FEdge &E = Edges[Walls[K]];
                    FLayoutSeed S;
                    S.Edge = Walls[K], S.At = E.L / 2;
                    // L1 and L6: the sofa faces the TV on this wall (its front is -E.N); the others: its back against this wall
                    S.Var = RelaxVar(C, 0, Mirror ? E.T : -E.T, -E.N);
                    if (bTv)
                        for (int32 Mode = 0; Mode < 2; ++Mode)
                        {
                            S.Type = EL::L1, S.Mode = Mode;
                            if (!Groups[TvGroup].bMovable && K > 0) continue; // a locked TV: its own wall only (Edge is not used)
                            Add(0, S);
                        }
                    S.Mode = 0;
                    if (bTv && K < 3 && (Groups[TvGroup].bMovable || K == 0)) S.Type = EL::L6, Add(1, S);
                    S.Var = RelaxVar(C, 0, Mirror ? E.T : -E.T, E.N);
                    S.Type = EL::L5, Add(2, S);
                    if (bArms && K < 3) S.Type = EL::L4, Add(3, S);
                    if (bArms && K < 3)
                    {
                        // L3: the sofa near one end of the wall, its armchair on the room side
                        S.Type = EL::L3, S.At = Mirror ? E.L : 0.0;
                        S.Var = RelaxVar(C, 0, Mirror ? -E.T : E.T, E.N);
                        Add(4, S);
                    }
                }
            for (const int32 Wi : Wins)
                for (int32 Mode = 0; Mode < 2; ++Mode)
                    for (int32 Mirror = 0; Mirror < 2; ++Mirror)
                    {
                        FLayoutSeed S;
                        S.Type = EL::L2, S.Window = Wi, S.Mode = Mode;
                        S.Edge = Mode == 0 ? Opposite(Windows[Wi].Inward, Windows[Wi].Centre) : INDEX_NONE;
                        if (Mode == 0 && S.Edge == INDEX_NONE) continue;
                        const FV T(-Windows[Wi].Inward.Y, Windows[Wi].Inward.X);
                        S.Var = RelaxVar(C, 0, Mirror ? T : -T, -Windows[Wi].Inward);
                        if (S.Edge != INDEX_NONE) S.At = Dot(Windows[Wi].Centre - Edges[S.Edge].A, Edges[S.Edge].T);
                        Add(5, S);
                    }
            break;
        }
        case EClusterKind::Sleep:
        {
            bool bDesk = false;
            for (const FCluster &O : Clusters) bDesk |= O.Kind == EClusterKind::Work && O.bMovable;
            for (int32 K = 0; K < FMath::Min(Walls.Num(), 4); ++K)
            {
                const FEdge &E = Edges[Walls[K]];
                const FV W(-E.N.Y, E.N.X); // the side table goes to W * (Var & 1 ? 1 : -1)
                for (int32 Mirror = 0; Mirror < 2; ++Mirror)
                {
                    FLayoutSeed S;
                    S.Edge = Walls[K];
                    S.Type = EL::B1, S.At = E.L / 2, S.Var = C.NumVars > 1 ? Mirror : 0;
                    Add(0, S);
                    // B2: the bed in a corner, the side table on the room side
                    S.Type = EL::B2, S.At = Mirror ? E.L : 0.0;
                    S.Var = C.NumVars > 1 && Dot(W, Mirror ? -E.T : E.T) > 0 ? 1 : 0;
                    Add(1, S);
                    if (bDesk && K < 3) S.Type = EL::B4, S.bApart = true, Add(2, S);
                }
            }
            for (const int32 Wi : Wins)
                for (int32 Mirror = 0; Mirror < 2; ++Mirror)
                {
                    FLayoutSeed S;
                    S.Type = EL::B3, S.Window = Wi, S.Edge = Opposite(Windows[Wi].Inward, Windows[Wi].Centre), S.Var = C.NumVars > 1 ? Mirror : 0;
                    if (S.Edge == INDEX_NONE) continue;
                    S.At = Dot(Windows[Wi].Centre - Edges[S.Edge].A, Edges[S.Edge].T);
                    Add(3, S);
                }
            break;
        }
        case EClusterKind::Work:
        {
            for (int32 K = 0; K < FMath::Min(Walls.Num(), 4); ++K)
                for (int32 Pos = 0; Pos < 3; ++Pos)
                {
                    FLayoutSeed S;
                    S.Type = EL::W1, S.Edge = Walls[K], S.At = Pos == 0 ? Edges[Walls[K]].L / 2 : Pos == 1 ? 0.0 : Edges[Walls[K]].L;
                    Add(0, S);
                }
            for (const int32 Wi : Wins)
                for (const int32 E : Walls)
                {
                    if (FMath::Abs(Dot(Edges[E].N, Windows[Wi].Inward)) > 0.01) continue; // a wall square to the window's
                    FLayoutSeed S;
                    S.Type = EL::W2, S.Window = Wi, S.Edge = E;
                    const double Along = Dot(Windows[Wi].Centre - Edges[E].A, Edges[E].T);
                    S.At = Along < Edges[E].L / 2 ? 0.0 : Edges[E].L; // the end nearer the window
                    Add(1, S);
                }
            break;
        }
        case EClusterKind::Dine:
        {
            const int32 Vars[2] = {0, FMath::Min(3, C.NumVars - 1)};
            const TArray<int32> Any = WallOrder(1);
            for (int32 Dir = 0; Dir < 2 && !Any.IsEmpty(); ++Dir)
                for (int32 V = 0; V < 2; ++V)
                {
                    FLayoutSeed S;
                    S.Type = EL::D1, S.Edge = Any[0], S.Mode = Dir, S.Var = Vars[V];
                    Add(0, S);
                }
            const FMember &Tm = Groups[A].M[0];
            for (const int32 E : WallOrder(FMath::Min(Tm.SX, Tm.SY) + 2 * WallInsetMm))
            {
                if (PerType.Num() > 1 && PerType[1].Num() >= 6) break;
                for (int32 V = 0; V < 2; ++V)
                {
                    FLayoutSeed S;
                    S.Type = EL::D2, S.Edge = E, S.At = Edges[E].L / 2, S.Var = (V ? 2 : 0) & FMath::Max(0, C.NumVars - 1);
                    Add(1, S);
                }
            }
            for (const int32 Wi : Wins)
                for (int32 V = 0; V < 2; ++V)
                {
                    FLayoutSeed S;
                    S.Type = EL::D3, S.Window = Wi, S.Var = Vars[V];
                    Add(2, S);
                }
            break;
        }
        default:
            break;
        }
    }
    // interleave: the first of each type, then the second of each ...
    for (int32 Round = 0;; ++Round)
    {
        bool bAny = false;
        for (const TArray<FLayoutSeed> &L : PerType)
            if (L.IsValidIndex(Round)) Out.Add(L[Round]), bAny = true;
        if (!bAny) break;
    }
}

// Puts the main group down in the shape of the seed's type. MainGroups: the groups that keep their shape in the repair (the main group and, for
// L1 and L6, the TV board); ShiftDir: the direction the repair may shift them along (zero: any direction).
bool FPlanner::PlaceSeed(int32 MainCI, const FLayoutSeed &S, TArray<FPose> &P, TArray<int32> &MainGroups, FV &ShiftDir) const
{
    using EL = ELayoutType;
    const FCluster &C = Clusters[MainCI];
    MainGroups = {C.Anchor};
    MainGroups.Append(Dependents(C));
    ShiftDir = FV(0, 0);
    if (C.bAnchorFixed)
    {
        P[C.Anchor] = Groups[C.Anchor].Init;
        P[C.Anchor].Var = S.Var;
        BuildPoses(MainCI, P);
        return true;
    }
    const int32 A = C.Anchor;
    const FMember &Am = Groups[A].M[0];
    const FEdge *E = Edges.IsValidIndex(S.Edge) ? &Edges[S.Edge] : nullptr;
    const FWindow *Wn = Windows.IsValidIndex(S.Window) ? &Windows[S.Window] : nullptr;
    FPose Pose;
    switch (S.Type)
    {
    case EL::L1:
    case EL::L6:
    {
        // the board against the wall (a locked one where it is), the sofa facing the TV on it
        const int32 B = TvGroup;
        if (B == INDEX_NONE) return false;
        FPose Bp = Groups[B].Init;
        if (Groups[B].bMovable)
        {
            if (!E) return false;
            Bp = WallPose(B, *E, S.At);
            P[B] = Bp;
            MainGroups.AddUnique(B);
        }
        const FMember &Bm = Groups[B].M[0];
        const FV FB = FrontDir(B, Bp.Yaw), CB(Bp.X, Bp.Z), Across(-FB.Y, FB.X);
        const double Lat = Dot(MemberCentre(B, TvMember(B), Bp) - CB, Across);
        double Dist = TvDistanceMm[2]; // 2200mm from the front of the board to the front of the sofa
        if (S.Type == EL::L1 && S.Mode == 1)
        {
            // the sofa's back against the wall opposite the board (as BuildPoses' last choice)
            const double Hit = RayToWall(CB, FB, 0.99, false);
            if (Hit >= TNumericLimits<double>::Max()) return false;
            Dist = FMath::Clamp(Hit - 0.5 - Am.SY - Bm.SY / 2, TvDistanceMm[0], TvDistanceMm[RelaxDistances - 1]);
        }
        else if (S.Type == EL::L6)
        {
            // the sofa stands free with at least 900mm behind its back
            const double Depth = RayToWall(CB, FB, 1e-6, true);
            Dist = FMath::Min(TvDistanceMm[3], Depth - Bm.SY / 2 - Am.SY - 900.0);
            if (Dist < TvDistanceMm[0]) return false;
        }
        Pose = FacePose(A, CB + Across * Lat + FB * (Bm.SY / 2 + Dist + Am.SY / 2), -FB);
        ShiftDir = Across;
        break;
    }
    case EL::L2:
    {
        if (!Wn) return false;
        if (S.Mode == 0)
        {
            if (!E) return false;
            Pose = WallPose(A, *E, S.At);
            ShiftDir = E->T;
        }
        else Pose = FacePose(A, Wn->Centre + Wn->Inward * (WallFaceMm + 2000.0 + Am.SY / 2), -Wn->Inward);
        break;
    }
    case EL::L3:
    case EL::L4:
    case EL::L5:
    case EL::B1:
    case EL::B2:
    case EL::B3:
    case EL::B4:
    case EL::W1:
    case EL::W2:
    {
        if (!E) return false;
        Pose = WallPose(A, *E, S.At);
        ShiftDir = E->T;
        break;
    }
    case EL::D1:
    {
        if (!E) return false;
        Pose = FacePose(A, Centroid, S.Mode == 0 ? E->T : E->N);
        break;
    }
    case EL::D2:
    {
        // one short end of the table against the wall, the long sides free for the chairs
        if (!E) return false;
        const bool bLongX = Am.SX >= Am.SY;
        const double Long = FMath::Max(Am.SX, Am.SY), Half = FMath::Min(Am.SX, Am.SY) / 2 + WallInsetMm;
        const double At = E->L >= 2 * Half ? FMath::Clamp(S.At, Half, E->L - Half) : E->L / 2;
        Pose = FacePose(A, E->A + E->T * At + E->N * (WallInsetMm + Long / 2), bLongX ? E->T : E->N);
        ShiftDir = E->T;
        break;
    }
    case EL::D3:
    {
        // the long side along the window, a chair and its pull-out between the table and the window
        if (!Wn) return false;
        const FV T(-Wn->Inward.Y, Wn->Inward.X);
        const bool bLongX = Am.SX >= Am.SY;
        Pose = FacePose(A, Wn->Centre + Wn->Inward * (WallFaceMm + 750.0 + FMath::Min(Am.SX, Am.SY) / 2), bLongX ? Wn->Inward : T);
        break;
    }
    default:
        return false;
    }
    Pose.Var = S.Var;
    P[A] = Pose;
    BuildPoses(MainCI, P);
    if (S.Type == EL::L4)
    {
        // the first armchair across the coffee table, facing the sofa
        if (C.Arms.IsEmpty() || C.Coffee == INDEX_NONE) return false;
        const FV FS = FrontDir(A, Pose.Yaw);
        const FMember &Cm = Groups[C.Coffee].M[0], &Hm = Groups[C.Arms[0]].M[0];
        const double Depth = Cm.SX >= Cm.SY ? Cm.SY : Cm.SX;
        const FV CRef(P[C.Coffee].X, P[C.Coffee].Z);
        P[C.Arms[0]] = FacePose(C.Arms[0], CRef + FS * (Depth / 2 + CoffeeGapMm[1] + Hm.SY / 2), -FS);
    }
    return true;
}

// The must-keep conditions of the placed groups only (Placed[group]; the walking paths are not checked), with the points of the rules on them.
double FPlanner::PartialViolation(const TArray<FPose> &P, const TArray<uint8> &Placed, double *SoftOut) const
{
    TArray<FW> All, W;
    World(P, All);
    for (const FW &M : All)
        if (Placed[M.Group]) W.Add(M);
    const double V = Violation(W, false, nullptr, nullptr);
    if (SoftOut && V <= 0)
    {
        FSoftOut Out;
        Soft(W, false, 0, 0, Out);
        *SoftOut = Out.Total;
    }
    return V;
}

// The pieces that are not in the main group, with the proposals of the search: groups of furniture first, then the wall pieces (the largest
// first), then the free pieces (rugs last); each the best of a few tries (the fewest broken conditions, then the most points; B4: the desk as far
// from the bed as it can stand).
void FPlanner::PlaceRest(const TArray<int32> &MainGroups, const FLayoutSeed &S, int32 MainCI, TArray<FPose> &P, FRng &R) const
{
    TArray<uint8> Placed;
    Placed.Init(0, Groups.Num());
    for (int32 G = 0; G < Groups.Num(); ++G) Placed[G] = !Groups[G].bMovable || MainGroups.Contains(G);
    TArray<int32> Order;
    for (const int32 CI : MovableClusters)
        if (CI != MainCI && !MainGroups.Contains(Clusters[CI].Anchor)) Order.Add(CI);
    const auto Rank = [&](int32 CI) {
        const FCluster &C = Clusters[CI];
        if (C.Kind == EClusterKind::WallSingle) return 1;
        if (C.Kind == EClusterKind::FreeSingle) return Groups[C.Anchor].Cat() == EFurnitureCategory::Rug ? 3 : 2;
        return 0;
    };
    const auto Area = [&](int32 CI) { const FMember &M = Groups[Clusters[CI].Anchor].M[0]; return M.SX * M.SY; };
    Order.StableSort([&](int32 X, int32 Y) { return Rank(X) != Rank(Y) ? Rank(X) < Rank(Y) : Area(X) > Area(Y); });
    const bool bApart = S.bApart && MainCI != INDEX_NONE;
    const FV Bed = bApart ? FV(P[Clusters[MainCI].Anchor].X, P[Clusters[MainCI].Anchor].Z) : FV(0, 0);
    for (const int32 CI : Order)
    {
        const FCluster &C = Clusters[CI];
        TArray<int32> Members = {C.Anchor};
        Members.Append(Dependents(C));
        const bool bFar = bApart && C.Kind == EClusterKind::Work;
        TArray<FPose> Best;
        double BestV = TNumericLimits<double>::Max(), BestScore = -TNumericLimits<double>::Max();
        for (int32 K = 0; K < (bFar ? 16 : 8); ++K)
        {
            TArray<FPose> T = P;
            ProposeCluster(CI, T, R);
            for (const int32 G : Members) Placed[G] = 1;
            double Points = 0;
            const double V = PartialViolation(T, Placed, &Points);
            for (const int32 G : Members) Placed[G] = !Groups[G].bMovable;
            const double Score = bFar ? FV(T[C.Anchor].X - Bed.X, T[C.Anchor].Z - Bed.Y).Size() : Points;
            if (V < BestV - 1e-9 || (V <= BestV + 1e-9 && Score > BestScore)) BestV = V, BestScore = Score, Best = MoveTemp(T);
        }
        if (!Best.IsEmpty()) P = MoveTemp(Best);
        for (const int32 G : Members) Placed[G] = 1;
    }
}

// ADR-046 section 5.4. At most 400 moves; a move is taken only when it breaks the conditions less. The main group is only shifted as a whole
// (ShiftDir, at most 300mm from where the seed put it); the other pieces are placed anew or nudged. A state a fraction of a millimetre short is
// polished as in Run. Once nothing is broken, the moves left (at most 120) are taken only when they keep everything and raise the points.
bool FPlanner::Repair(TArray<FPose> &P, const TArray<int32> &MainGroups, const FV &ShiftDir, bool bShiftMain, FRng &R, double Deadline)
{
    constexpr int32 MaxMoves = 400;
    static const double Steps[5] = {10.0, 25.0, 50.0, 100.0, 200.0};
    TArray<int32> Others;
    for (const int32 CI : MovableClusters)
        if (!MainGroups.Contains(Clusters[CI].Anchor)) Others.Add(CI);
    bShiftMain &= !MainGroups.IsEmpty();
    const bool bAlong = ShiftDir.SizeSquared() > 0.5;
    const auto Shift = [&](TArray<FPose> &T, const FV &Delta) {
        for (const int32 G : MainGroups)
            if (Groups[G].bMovable) T[G].X += Delta.X, T[G].Z += Delta.Y;
    };
    FEnergy E = Energy(P, nullptr);
    FV Offset(0, 0);
    int32 Moves = 0;
    while (!E.bValid && Moves < MaxMoves && FPlatformTime::Seconds() < Deadline)
    {
        ++Moves;
        TArray<FPose> T = P;
        FV Next = Offset;
        if (bShiftMain && (Others.IsEmpty() || R.U() < 0.3))
        {
            const double D = Steps[R.I(5)];
            FV Delta;
            if (bAlong) Delta = ShiftDir * (R.U() < 0.5 ? D : -D);
            else
            {
                const double Ang = R.I(8) * UE_DOUBLE_PI / 4;
                Delta = FV(FMath::Cos(Ang), FMath::Sin(Ang)) * D;
            }
            Next = Offset + Delta;
            if (Next.Size() > 300.0 + 1e-6) continue;
            Shift(T, Delta);
        }
        else if (!Others.IsEmpty())
        {
            const int32 CI = Others[R.I(Others.Num())];
            if (R.U() < 0.6) ProposeCluster(CI, T, R);
            else ApplyMoveTo(CI, T, R);
        }
        else break;
        const FEnergy EN = Energy(T, nullptr);
        if (EN.bValid || EN.Violation < E.Violation - 1e-9) P = MoveTemp(T), E = EN, Offset = Next;
    }
    if (!E.bValid && E.Violation < 4.0)
    {
        static const double Fine[4] = {0.5, 1.0, 2.0, 5.0};
        for (int32 Pass = 0; Pass < 2 && !E.bValid && FPlatformTime::Seconds() < Deadline; ++Pass)
        {
            bool bBetter = false;
            for (int32 K = -1; K < Others.Num() && !E.bValid; ++K) // -1: the main group as a whole
            {
                if (K < 0 ? !bShiftMain : Clusters[Others[K]].bAnchorFixed) continue;
                for (const double Step : Fine)
                    for (int32 D = 0; D < 8 && !E.bValid; ++D)
                    {
                        const double Ang = D * UE_DOUBLE_PI / 4;
                        const FV Delta(FMath::Cos(Ang) * Step, FMath::Sin(Ang) * Step);
                        TArray<FPose> T = P;
                        if (K < 0) Shift(T, Delta);
                        else
                        {
                            const int32 A = Clusters[Others[K]].Anchor;
                            T[A].X += Delta.X, T[A].Z += Delta.Y;
                            BuildPoses(Others[K], T);
                        }
                        const FEnergy EN = Energy(T, nullptr);
                        if (EN.bValid || EN.Violation < E.Violation - 1e-9) P = MoveTemp(T), E = EN, bBetter = true;
                    }
            }
            if (!bBetter) break;
        }
    }
    if (!E.bValid) return false;
    const int32 Improve = FMath::Min(MaxMoves - Moves, 120);
    for (int32 K = 0; K < Improve && !Others.IsEmpty() && FPlatformTime::Seconds() < Deadline; ++K)
    {
        TArray<FPose> T = P;
        const int32 CI = Others[R.I(Others.Num())];
        if (R.U() < 0.5) ProposeCluster(CI, T, R);
        else ApplyMoveTo(CI, T, R);
        const FEnergy EN = Energy(T, nullptr);
        if (EN.bValid && EN.Soft > E.Soft + 1e-9) P = MoveTemp(T), E = EN;
    }
    return true;
}

// ADR-046 section 5.5: the type read from a finished arrangement (the repair may have changed the shape of the seed). In order: living
// L6 > L4 > L3 > L1 > L2 > L5, bedroom B4 > B2 > B3 > B1, work W2 > W1, dining D3 > D2 > D1; None when nothing fits.
ELayoutType FPlanner::Classify(const TArray<FPose> &P, int32 MainCI) const
{
    using EL = ELayoutType;
    using EC = EFurnitureCategory;
    if (MainCI == INDEX_NONE) return EL::None;
    const FCluster &C = Clusters[MainCI];
    const int32 A = C.Anchor;
    const FV CA(P[A].X, P[A].Z), FA = FrontDir(A, P[A].Yaw), WA(-FA.Y, FA.X);
    switch (C.Kind)
    {
    case EClusterKind::Relax:
    {
        if (BackGap(A, P[A]) > 300 && RayToWall(CA - FA * Groups[A].Back, -FA, 1e-6, true) >= 700) return EL::L6;
        bool bSquare = false;
        for (int32 G = 0; G < Groups.Num(); ++G)
        {
            if (G == A || (Groups[G].Cat() != EC::Armchair && Groups[G].Cat() != EC::Sofa)) continue;
            const FV To = FV(P[G].X, P[G].Z) - CA, FG = FrontDir(G, P[G].Yaw);
            const double D = To.Size();
            if (D < 1) continue;
            if (Dot(FA, To / D) >= 0.9 && Dot(FG, -To / D) >= 0.9 && D <= 4000) return EL::L4;
            bSquare |= FMath::Abs(Dot(FG, FA)) <= 0.35 && D <= 2200;
        }
        if (bSquare) return EL::L3;
        if (TvGroup != INDEX_NONE)
        {
            const FV To = MemberCentre(TvGroup, TvMember(TvGroup), P[TvGroup]) - CA;
            if (To.Size() > 1 && Dot(FA, To.GetSafeNormal()) >= 0.9 && Dot(FrontDir(TvGroup, P[TvGroup].Yaw), -To.GetSafeNormal()) >= 0.7) return EL::L1;
        }
        for (const FWindow &Wn : Windows)
            if (Dot(FA, -Wn.Inward) >= 0.9 && FMath::Abs(Dot(Wn.Centre - CA, WA)) <= Wn.Width / 2 + 600) return EL::L2;
        return BackGap(A, P[A]) <= 300 ? EL::L5 : EL::None;
    }
    case EClusterKind::Sleep:
    {
        for (const FCluster &O : Clusters)
            if (O.Kind == EClusterKind::Work && FV(P[O.Anchor].X - CA.X, P[O.Anchor].Z - CA.Y).Size() >= 2000) return EL::B4;
        const FMember &Bm = Groups[A].M[0];
        for (const FEdge &E : Edges)
        {
            if (!E.bBuilt || FMath::Abs(Dot(WA, E.N)) < 0.99) continue;
            const double Gap = Dot(CA - E.N * (Bm.SX / 2) - E.A, E.N) - WallFaceMm, Along = Dot(CA - E.A, E.T);
            if (Gap > -1 && Gap <= 100 && Along >= 0 && Along <= E.L) return EL::B2;
        }
        for (const FWindow &Wn : Windows)
            if (Dot(FA, -Wn.Inward) >= 0.9) return EL::B3;
        return BackGap(A, P[A]) <= 100 ? EL::B1 : EL::None;
    }
    case EClusterKind::Work:
    {
        for (const FWindow &Wn : Windows)
            if (FMath::Abs(Dot(FA, Wn.Inward)) <= 0.2 && (Wn.Centre - CA).Size() <= 2500) return EL::W2;
        return BackGap(A, P[A]) <= 100 ? EL::W1 : EL::None;
    }
    case EClusterKind::Dine:
    {
        for (const FWindow &Wn : Windows)
        {
            const FV T(-Wn.Inward.Y, Wn.Inward.X);
            const double Depth = Dot(CA - Wn.Centre, Wn.Inward), Lat = Dot(CA - Wn.Centre, T);
            if (Depth > 0 && Depth <= 1600 && FMath::Abs(Lat) <= Wn.Width / 2 + 400) return EL::D3;
        }
        const FMember &Tm = Groups[A].M[0];
        const FBoxO Box = MakeBox(CA.X, CA.Y, P[A].Yaw, Tm.SX, Tm.SY, 0, Tm.H);
        FV Cs[4];
        Box.Corners(Cs);
        for (const FEdge &E : Edges)
        {
            if (!E.bBuilt) continue;
            for (const FV &Q : Cs)
            {
                const double Gap = Dot(Q - E.A, E.N) - WallFaceMm, Along = Dot(Q - E.A, E.T);
                if (Gap > -1 && Gap <= 150 && Along >= 0 && Along <= E.L) return EL::D2;
            }
        }
        return EL::D1;
    }
    default:
        return EL::None;
    }
}

// The poses of the groups of this planner in a plan (of this room, from any planner); false when the plan does not hold every movable piece.
bool FPlanner::PosesOf(const FArrangePlan &Plan, TArray<FPose> &Out) const
{
    Out.Reset();
    for (const FGroup &G : Groups) Out.Add(G.Init);
    for (int32 G = 0; G < Groups.Num(); ++G)
    {
        if (!Groups[G].bMovable) continue;
        const FGuid &Id = Scene.Items[Groups[G].M[0].ItemIndex].Id;
        const FItem *It = Plan.Poses.FindByPredicate([&](const FItem &I) { return I.Id == Id; });
        if (!It) return false;
        Out[G].X = It->X, Out[G].Z = It->Z, Out[G].Yaw = It->Yaw;
    }
    return true;
}

// ADR-046 section 3: the look of a plan of this room (S, C, J, M1..M11) with the furniture and lights where the plan puts them, and its type.
void FPlanner::Judge(const FArrangeOptions &O, FArrangePlan &Plan) const
{
    JudgePlanStyle(Scene, Room, Profiles, O.bStyleSelect, O.StyleTarget, Plan);
    TArray<FPose> Poses;
    if (!PosesOf(Plan, Poses)) return;
    const ELayoutType Seen = Classify(Poses, MainCluster());
    Plan.Layout = LayoutCode(Seen);
    Plan.LayoutName = LayoutTypeName(Seen);
}

void FPlanner::Compose(const FArrangeOptions &Opt, double Deadline, FArrangeResult &Result)
{
    const double Started = FPlatformTime::Seconds();
    Present(Opt, Result);
    Judge(Opt, Result.Current);
    const int32 MaxPlans = FMath::Clamp(Opt.Plans, 1, 3);
    TArray<FPose> Init;
    for (const FGroup &G : Groups) Init.Add(G.Init);
    const int32 MainCI = MainCluster();
    TArray<FLayoutSeed> Seeds;
    if (MainCI != INDEX_NONE) ComposeSeeds(MainCI, Seeds);
    if (Seeds.IsEmpty())
        for (int32 K = 0; K < 6; ++K) Seeds.AddDefaulted(); // no main group, or no wall for it: every piece with the proposals of the search

    // the seeds, each with its own random stream (a seed gives the same arrangement whenever it runs)
    TArray<FComposedCandidate> Cands;
    int32 Tried = 0;
    for (int32 K = 0; K < Seeds.Num() && FPlatformTime::Seconds() < Deadline; ++K)
    {
        ++Tried;
        FRng R(Opt.Seed, 0xC0DE5EEDull + uint64(K));
        TArray<FPose> P = Init;
        TArray<int32> MainGroups;
        FV ShiftDir(0, 0);
        const bool bShaped = MainCI != INDEX_NONE && (Seeds[K].Type != ELayoutType::None || Clusters[MainCI].bAnchorFixed);
        if (bShaped && !PlaceSeed(MainCI, Seeds[K], P, MainGroups, ShiftDir)) continue;
        PlaceRest(MainGroups, Seeds[K], bShaped ? MainCI : INDEX_NONE, P, R);
        // the clock is looked at between seeds; inside one, only as a safety net (a seed takes about a tenth of a second at most)
        if (!Repair(P, MainGroups, ShiftDir, bShaped && !Clusters[MainCI].bAnchorFixed, R, Deadline + 1.0)) continue;
        FComposedCandidate C;
        C.Poses = MoveTemp(P);
        C.Seed = Seeds[K];
        Cands.Add(MoveTemp(C));
    }
    // the kept arrangements: the points of the rules, the lights, the look, the type read from them
    for (FComposedCandidate &C : Cands)
    {
        Breakdown(C.Poses, C.Plan);
        MakePoses(C.Poses, C.Plan);
        ApplyLights(C.Poses, bLights, C.Plan);
        Judge(Opt, C.Plan);
        C.Seen = Classify(C.Poses, MainCI);
        C.Plan.Engine = TEXT("composed");
        C.Plan.Layout = LayoutCode(C.Seen);
        C.Plan.LayoutName = LayoutTypeName(C.Seen);
        C.Plan.Reason = ComposedReason(C.Seen, C.Plan, Opt.bStyleSelect);
    }
    // ADR-046 section 5.6: past the comfort gate, the best J first, then the best 0.7 J - 0.3 (most similar), 500mm apart, two types at least.
    // The gate is max(0.6, best C - 0.15); a room of ArrangeSmallRoomM2 or less has no floor of 0.6, only best C - 0.15 (KJ, 2026-12-14: few
    // composed plans reach 0.6 in a small room, and the search that fills in gave plans below it anyway)
    double BestC = 0;
    for (const FComposedCandidate &C : Cands) BestC = FMath::Max(BestC, C.Plan.Comfort);
    const bool bSmallRoom = RoomFloorAreaM2(Room) <= ArrangeSmallRoomM2;
    const double Gate = bSmallRoom ? BestC - 0.15 : FMath::Max(0.6, BestC - 0.15);
    TArray<int32> Open;
    for (int32 I = 0; I < Cands.Num(); ++I)
        if (Cands[I].Plan.Comfort >= Gate - 1e-9) Open.Add(I);
    const int32 Passed = Open.Num();
    TArray<int32> Taken;
    int32 Refused = 0;
    FString FirstWhy;
    const auto Far = [&](int32 I) {
        for (const int32 T : Taken)
            if (PlanDistance(Cands[I].Poses, Cands[T].Poses) < PlanDistanceMm) return false;
        return true;
    };
    const auto Sim = [&](const FComposedCandidate &X, const FComposedCandidate &Y) {
        if (X.Seen == Y.Seen && X.Seen != ELayoutType::None) return X.Seed.Edge == Y.Seed.Edge ? 1.0 : 0.6;
        return FMath::Exp(-PlanDistance(X.Poses, Y.Poses) / 800.0);
    };
    while (Taken.Num() < MaxPlans && !Open.IsEmpty())
    {
        bool bOtherType = false;
        if (Taken.Num() == 2 && Cands[Taken[0]].Seen == Cands[Taken[1]].Seen)
            for (const int32 I : Open) bOtherType |= Cands[I].Seen != Cands[Taken[0]].Seen && Far(I);
        int32 Best = INDEX_NONE;
        double BestScore = -TNumericLimits<double>::Max();
        for (const int32 I : Open)
        {
            if (!Far(I) || (bOtherType && Cands[I].Seen == Cands[Taken[0]].Seen)) continue;
            double MaxSim = 0;
            for (const int32 T : Taken) MaxSim = FMath::Max(MaxSim, Sim(Cands[I], Cands[T]));
            const double Score = Taken.IsEmpty() ? Cands[I].Plan.Rank : 0.7 * Cands[I].Plan.Rank - 0.3 * MaxSim;
            if (Score > BestScore + 1e-12) BestScore = Score, Best = I;
        }
        if (Best == INDEX_NONE) break;
        Open.Remove(Best);
        FString Why;
        if (!VerifyPlan(Cands[Best].Poses, Why))
        {
            ++Refused;
            if (FirstWhy.IsEmpty()) FirstWhy = Why;
            continue;
        }
        Taken.Add(Best);
    }
    for (const int32 I : Taken) Result.Plans.Add(Cands[I].Plan);
    Result.bOk = true;
    Result.Evaluations = Evaluations;
    if (Result.Plans.IsEmpty()) Result.Message = TEXT("必ず守る条件を満たす配置が見つかりませんでした");
    else if (Result.Plans.Num() < MaxPlans) Result.Message = TEXT("互いに違う案が3つ見つかりませんでした");
    Result.Diagnostics += FString::Printf(TEXT("composed: %d of %d seeds, %d kept, %d past the comfort gate %.2f%s, refused by the existing checks %d (%s), %.2f s"),
                                          Tried, Seeds.Num(), Cands.Num(), Passed, Gate, bSmallRoom ? TEXT(" (small room, no floor)") : TEXT(""), Refused, *FirstWhy, FPlatformTime::Seconds() - Started);
}
} // namespace

FVector2D FurnitureFront(const FItem &Item, bool bFrontPositiveY)
{
    // Footprint() puts the item's local +Y axis at (sin Yaw, cos Yaw).
    const double Fs = bFrontPositiveY ? 1.0 : -1.0;
    return FVector2D(FMath::Sin(Item.Yaw), FMath::Cos(Item.Yaw)) * Fs;
}

namespace
{
// ADR-044 section 16.3: the roles of which a second piece may be taken out
const TCHAR *DuplicateRoleName(EFurnitureCategory Cat)
{
    switch (Cat)
    {
    case EFurnitureCategory::DiningTable: return TEXT("ダイニングテーブル");
    case EFurnitureCategory::TvBoard: return TEXT("テレビ台");
    case EFurnitureCategory::Sofa: return TEXT("ソファ");
    default: return nullptr;
    }
}
} // namespace

namespace
{
// One search with one set of conditions (Options.Relax): the room as it is, then (16.3) the variants without a duplicate piece.
FArrangeResult ArrangeRoomClassic(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                               const FArrangeOptions &Options)
{
    FArrangeResult Result;
    const FRoom *Room = Scene.Room(RoomId);
    if (!Room) { Result.Message = TEXT("部屋が見つかりません"); return Result; }
    FPlanner Planner(Scene, *Room, Profiles, Settings, Options.Relax);
    FString Why;
    if (!Planner.Init(Why)) { Result.Message = Why; return Result; }

    // Pieces that may be taken out: movable, not marked 必ず使う, and of a role another piece of the room has too.
    struct FDuplicate { FArrangeGroupInfo Group; EFurnitureCategory Cat = EFurnitureCategory::Other; FString Name; double Area = 0; };
    TArray<FDuplicate> Removable;
    if (Options.bRemoveDuplicates && Profiles)
    {
        TArray<FArrangeGroupInfo> Groups;
        Planner.Describe(Groups);
        TMap<EFurnitureCategory, int32> PerRole;
        TArray<FDuplicate> Movable;
        for (const FArrangeGroupInfo &G : Groups)
        {
            const FItem *It = Scene.Items.FindByPredicate([&](const FItem &I) { return I.Id == G.BaseId; });
            const FAsset *A = It ? Scene.Asset(It->AssetId) : nullptr;
            const FFurnitureProfile *P = A ? Profiles->Find(A->Id, A->ManifestHash) : nullptr;
            if (!P || !DuplicateRoleName(P->Category)) continue;
            PerRole.FindOrAdd(P->Category)++;
            if (!G.bMovable || Options.Choices.OfItem(G.BaseId) == EUseChoice::Must || Options.Choices.OfModel(A->Id) == EUseChoice::Must) continue;
            FDuplicate D;
            D.Group = G, D.Cat = P->Category, D.Name = A->Name.IsEmpty() ? A->Id : A->Name, D.Area = A->Size.X * A->Size.Y;
            Movable.Add(D);
        }
        for (const FDuplicate &D : Movable)
            if (PerRole[D.Cat] >= 2) Removable.Add(D);
        Removable.Sort([](const FDuplicate &A, const FDuplicate &B) { return A.Area > B.Area; }); // the bigger piece frees more room
        if (Removable.Num() > 4) Removable.SetNum(4);
    }
    if (Removable.IsEmpty()) return Planner.Run(Options);

    // 1. the room as it is (plans that take nothing out are preferred); 2. one variant per removable piece, with what is left of the time
    const double Started = FPlatformTime::Seconds();
    // 4.2 s and 2.4 s with the product value of PersistSeconds (3.5 s); shorter when the small-room fallback gives each step less time
    const double TotalSeconds = FMath::Min(4.2, Options.PersistSeconds + 0.7), FirstSeconds = FMath::Min(2.4, Options.PersistSeconds);
    FArrangeOptions First = Options;
    First.PersistSeconds = FMath::Min(Options.PersistSeconds, FirstSeconds);
    First.StopAtSeconds = Started + FirstSeconds;
    Result = Planner.Run(First);
    const int32 MaxPlans = FMath::Clamp(Options.Plans, 1, 3);
    if (!Result.bOk || Result.Plans.Num() >= MaxPlans) return Result;
    TArray<FArrangePlan> Taking;
    FString Variants;
    for (int32 V = 0; V < Removable.Num(); ++V)
    {
        const double Left = TotalSeconds - (FPlatformTime::Seconds() - Started);
        if (Left < 0.25) break;
        const FDuplicate &D = Removable[V];
        FScene Sub = Scene;
        Sub.Items.RemoveAll([&](const FItem &I) { return D.Group.MemberIds.Contains(I.Id); });
        const FRoom *SubRoom = Sub.Room(RoomId);
        if (!SubRoom) continue;
        FPlanner Variant(Sub, *SubRoom, Profiles, Settings, Options.Relax);
        FString VariantWhy;
        if (!Variant.Init(VariantWhy)) continue;
        FArrangeOptions O = Options;
        O.bRemoveDuplicates = false;
        O.PersistSeconds = Left;
        O.StopAtSeconds = FPlatformTime::Seconds() + Left / (Removable.Num() - V);
        const double V0 = FPlatformTime::Seconds();
        FArrangeResult R = Variant.Run(O);
        Variants += FString::Printf(TEXT(" [-%s %d plans %.2f s]"), *D.Name, R.Plans.Num(), FPlatformTime::Seconds() - V0);
        for (FArrangePlan &P : R.Plans)
        {
            P.RemovedItemIds = D.Group.MemberIds;
            FRemovedItem Gone;
            Gone.ItemId = D.Group.BaseId, Gone.Name = D.Name;
            Gone.Reason = FString(TEXT("役割が重なる：同じ役割の")) + DuplicateRoleName(D.Cat) + TEXT("があります");
            P.Removed = {Gone};
            Taking.Add(P);
        }
        if (Taking.Num() >= MaxPlans - Result.Plans.Num()) break; // enough
    }
    Taking.Sort([](const FArrangePlan &A, const FArrangePlan &B) { return A.Total > B.Total; });
    for (const FArrangePlan &P : Taking)
        if (Result.Plans.Num() < MaxPlans) Result.Plans.Add(P);
    if (Result.Plans.IsEmpty()) return Result;
    if (Result.Plans.Num() < MaxPlans) Result.Message = TEXT("互いに違う案が3つ見つかりませんでした");
    else Result.Message.Reset();
    Result.Diagnostics += Variants;
    return Result;
}
// ADR-046 section 5.8: the composed planner first (its seeds take at most ComposedSeconds, less when the search as a whole is given less time), then
// the search of ADR-044 fills in, with the time that is left, when fewer plans than asked for came out. Every plan's look is judged the same way.
FArrangeResult ArrangeRoomOnce(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                               const FArrangeOptions &Options)
{
    const FRoom *Room = Scene.Room(RoomId);
    if (Options.Engine != EArrangeEngine::Composed || !Room) return ArrangeRoomClassic(Scene, RoomId, Profiles, Settings, Options);
    const double Started = FPlatformTime::Seconds();
    const double Share = FMath::Clamp(Options.PersistSeconds / 3.5, 0.15, 1.0); // 3.5 s is the product value of PersistSeconds
    double Deadline = Started + Options.ComposedSeconds * Share;
    if (Options.StopAtSeconds > 0) Deadline = FMath::Min(Deadline, Started + FMath::Max(0.1, (Options.StopAtSeconds - Started) * 0.6));
    FPlanner Composer(Scene, *Room, Profiles, Settings, Options.Relax, true);
    FString Why;
    if (!Composer.Init(Why)) return ArrangeRoomClassic(Scene, RoomId, Profiles, Settings, Options);
    FArrangeResult Result;
    Composer.Compose(Options, Deadline, Result);
    const int32 MaxPlans = FMath::Clamp(Options.Plans, 1, 3);
    if (Result.Plans.Num() >= MaxPlans) return Result;

    // Classic fills in: the whole takes about PersistSeconds + 0.7 s (4.2 s with the product value), as the classic search with its variants did
    const double Spent = FPlatformTime::Seconds() - Started, Total = Options.PersistSeconds + 0.7 * Share;
    FArrangeOptions Fill = Options;
    Fill.Engine = EArrangeEngine::Classic;
    Fill.PersistSeconds = FMath::Clamp(Total - Spent - 0.5, 0.3, Options.PersistSeconds);
    Fill.StopAtSeconds = Started + FMath::Max(Spent + 0.3, Total - 0.5);
    if (Options.StopAtSeconds > 0) Fill.StopAtSeconds = FMath::Min(Fill.StopAtSeconds, Options.StopAtSeconds);
    FArrangeResult Classic = ArrangeRoomClassic(Scene, RoomId, Profiles, Settings, Fill);
    Result.Evaluations += Classic.Evaluations;
    Result.Diagnostics += TEXT(" | classic: ") + Classic.Diagnostics;
    for (FArrangePlan &P : Classic.Plans)
    {
        if (Result.Plans.Num() >= MaxPlans) break;
        bool bFar = true;
        for (const FArrangePlan &Q : Result.Plans) bFar &= PlanItemsDistance(P, Q) >= PlanDistanceMm;
        if (!bFar) continue;
        Composer.Judge(Options, P);
        Result.Plans.Add(MoveTemp(P));
    }
    if (Result.Plans.IsEmpty())
    {
        Result.Message = Classic.Message;
        Result.Hints = Classic.Hints;
    }
    else Result.Message = Result.Plans.Num() < MaxPlans ? FString(TEXT("互いに違う案が3つ見つかりませんでした")) : FString();
    return Result;
}
bool KeepsAll(const FArrangePlan &P) { return P.Removed.IsEmpty() && P.RemovedItemIds.IsEmpty(); }
} // namespace

double RoomFloorAreaM2(const FRoom &Room)
{
    double A = 0;
    const int32 N = Room.Polygon.Num();
    for (int32 I = 0; I < N; ++I)
    {
        const FVector2D &P = Room.Polygon[I], &Q = Room.Polygon[(I + 1) % N];
        A += P.X * Q.Y - Q.X * P.Y;
    }
    return FMath::Abs(A) / 2 / 1e6; // mm2 -> m2
}

FArrangeRelax ArrangeRelaxTier(int32 Tier)
{
    FArrangeRelax R;
    if (Tier <= 0) return R;
    if (Tier == 1)
    {
        R.Storage = 450.0 / StorageFrontMm, R.TvBoard = 200.0 / TvBoardFrontMm, R.ChairBack = 200.0 / DiningChairBackMm, R.ChairWall = 200.0 / ChairWallMm;
        return R;
    }
    R.Storage = 300.0 / StorageFrontMm, R.TvBoard = 150.0 / TvBoardFrontMm, R.ChairBack = 150.0 / DiningChairBackMm, R.ChairWall = 150.0 / ChairWallMm;
    R.bNoView = true;
    return R;
}

TArray<FString> ArrangeRelaxLabels(const FArrangeRelax &R)
{
    TArray<FString> Out;
    auto Distance = [&](const TCHAR *Name, double Base, double Scale) {
        if (Scale != 1) Out.Add(FString::Printf(TEXT("%s %.0f→%.0fmm"), Name, Base, Base * Scale));
    };
    Distance(TEXT("通り道の幅"), WalkWidthMm, R.Walk);
    Distance(TEXT("収納の前の空き"), StorageFrontMm, R.Storage);
    Distance(TEXT("テレビ台の前の空き"), TvBoardFrontMm, R.TvBoard);
    Distance(TEXT("ソファ・椅子の前の空き"), SeatFrontMm, R.Seat);
    Distance(TEXT("家電の前の空き"), ApplianceFrontMm, R.Appliance);
    Distance(TEXT("椅子を引く空き"), DiningChairBackMm, R.ChairBack);
    Distance(TEXT("ベッドの横の空き"), BedSideMm, R.BedSide);
    Distance(TEXT("机の前の空き"), DeskFrontMm, R.DeskFront);
    Distance(TEXT("椅子と壁の間"), ChairWallMm, R.ChairWall);
    if (R.bNoView) Out.Add(TEXT("テレビを見る範囲（ソファとテレビの間に物を置かない）を見ない"));
    if (R.bNoChairNeedsTable) Out.Add(TEXT("椅子が向かうテーブルを求めない"));
    if (R.bNoTip) Out.Add(TEXT("背の高い家具が倒れる範囲を見ない"));
    if (R.bNoTuckHeight) Out.Add(TEXT("椅子を入れるテーブルの高さを見ない"));
    if (R.bNoExtraReach) Out.Add(TEXT("ほかのドア・窓・家具の前まで歩けるかを見ない"));
    if (R.bNoExitWindow) Out.Add(TEXT("掃き出し窓の前の空き（900mm）を求めない")); // tools/check_arrangement.py relax_from reads this line
    return Out;
}

FArrangeResult ArrangeRoom(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                           const FArrangeOptions &Options)
{
    const FRoom *Room = Scene.Room(RoomId);
    if (!Options.bRelaxSmallRooms || !Options.Relax.IsDefault() || !Room || RoomFloorAreaM2(*Room) > ArrangeSmallRoomM2)
        return ArrangeRoomOnce(Scene, RoomId, Profiles, Settings, Options);
    // A small room. 1. the conditions of the ADR (a little less time than usual, so the steps below fit); 2. when no plan keeps all the furniture,
    // the same search with the conditions relaxed a little, then more (all the furniture is kept there: nothing is taken out to make room).
    const int32 MaxPlans = FMath::Clamp(Options.Plans, 1, 3);
    FArrangeOptions First = Options;
    First.PersistSeconds = FMath::Min(Options.PersistSeconds, 2.4);
    FArrangeResult Result = ArrangeRoomOnce(Scene, RoomId, Profiles, Settings, First);
    if (!Result.bOk || Result.Plans.ContainsByPredicate(KeepsAll)) return Result;
    for (int32 Tier = 1; Tier <= 2; ++Tier)
    {
        FArrangeOptions O = Options;
        O.Relax = ArrangeRelaxTier(Tier);
        O.bRemoveDuplicates = false;
        O.PersistSeconds = FMath::Min(Options.PersistSeconds, 1.0);
        O.StopAtSeconds = 0;
        FArrangeResult R = ArrangeRoomOnce(Scene, RoomId, Profiles, Settings, O);
        Result.Diagnostics += FString::Printf(TEXT(" | relaxed tier %d: %d plans"), Tier, R.Plans.Num());
        if (R.Plans.IsEmpty()) continue;
        const TArray<FString> Labels = ArrangeRelaxLabels(O.Relax);
        // the relaxed plans first (they keep every piece), then the strict plans that take a piece out; the present arrangement stays judged by the ADR
        TArray<FArrangePlan> Plans;
        for (FArrangePlan &P : R.Plans)
        {
            P.Relaxed = Labels;
            if (Plans.Num() < MaxPlans) Plans.Add(MoveTemp(P));
        }
        for (FArrangePlan &P : Result.Plans)
            if (Plans.Num() < MaxPlans) Plans.Add(MoveTemp(P));
        Result.Plans = MoveTemp(Plans);
        Result.RelaxTier = Tier;
        Result.Relaxed = Labels;
        Result.Hints.Reset();
        Result.Evaluations += R.Evaluations;
        Result.Message = Result.Plans.Num() < MaxPlans ? FString(TEXT("互いに違う案が3つ見つかりませんでした")) : FString();
        return Result;
    }
    return Result;
}

FString ArrangementReason(const FArrangePlan &Plan) { return ReasonFrom(Plan); }

bool InspectArrangeGroups(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                          TArray<FArrangeGroupInfo> &Out, FString &Why)
{
    Out.Reset();
    const FRoom *Room = Scene.Room(RoomId);
    if (!Room) { Why = TEXT("部屋が見つかりません"); return false; }
    FPlanner Planner(Scene, *Room, Profiles, Settings);
    if (!Planner.Init(Why, true)) return false;
    Planner.Describe(Out);
    return true;
}

FEdit ArrangementEdit(const FArrangePlan &Plan)
{
    FEdit E;
    E.Type = EEditType::ArrangeFurniture;
    E.AddedItems = Plan.AddedItems;
    E.AddedAssets = Plan.AddedAssets;
    E.RemovedItems = Plan.RemovedItemIds;
    E.FurniturePoses = Plan.Poses;
    E.LightPoses = Plan.ChangedLights;
    E.LightPoses.Append(Plan.AddedLights);
    return E;
}

void ApplyArrangementLights(FScene &Scene, const FArrangePlan &Plan)
{
    for (const FLight &L : Plan.ChangedLights)
        if (FLight *Existing = Scene.Lights.FindByPredicate([&](const FLight &O) { return O.Id == L.Id; })) *Existing = L;
    Scene.Lights.Append(Plan.AddedLights);
}
} // namespace Yohaku
