#include "Arrangement.h"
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
constexpr double GridMm = 100.0;       // Passage() works on a 100mm lattice; the walking check here uses the very same lattice
constexpr double StorageFrontMm = 600.0; // section 3, condition 4
constexpr double TvBoardFrontMm = 300.0; // ADR-044 11.2: the user accepts a narrow space in front of a TV board
constexpr double PlanDistanceMm = 500.0; // plans differ when the furniture moves 500mm or more on average
constexpr double PointsPerRule = 10.0;   // a rule that is fully satisfied (or fully violated) is worth +-10 points before its weight

double Dot(const FV &A, const FV &B) { return A.X * B.X + A.Y * B.Y; }
double Cross(const FV &A, const FV &B) { return A.X * B.Y - A.Y * B.X; }
FV Rotated(const FV &V, double Dyaw) // the same rotation that Yaw applies to an item (Footprint(): world = X + c*x + s*y, Z - s*x + c*y)
{
    const double C = FMath::Cos(Dyaw), S = FMath::Sin(Dyaw);
    return FV(C * V.X + S * V.Y, -S * V.X + C * V.Y);
}
double WrapAngle(double A)
{
    A = FMath::Fmod(A, UE_DOUBLE_TWO_PI);
    if (A > UE_DOUBLE_PI) A -= UE_DOUBLE_TWO_PI;
    if (A < -UE_DOUBLE_PI) A += UE_DOUBLE_TWO_PI;
    return A;
}
double Clamp01(double V) { return FMath::Clamp(V, 0.0, 1.0); }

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

struct FRng // small deterministic generator, so a seed gives the same plans on every machine
{
    uint64 S;
    explicit FRng(uint64 Seed) : S(Seed * 0x9E3779B97F4A7C15ull + 0x1234567ull) { for (int32 I = 0; I < 4; ++I) Next(); }
    uint64 Next()
    {
        S ^= S >> 12;
        S ^= S << 25;
        S ^= S >> 27;
        return S * 0x2545F4914F6CDD1Dull;
    }
    double U() { return double(Next() >> 11) * (1.0 / 9007199254740992.0); }
    int32 I(int32 N) { return N <= 1 ? 0 : int32(U() * N) % N; }
    double Range(double A, double B) { return A + (B - A) * U(); }
};

bool IsSeat(EFurnitureCategory C) { return C == EFurnitureCategory::Sofa || C == EFurnitureCategory::Armchair || C == EFurnitureCategory::Chair || C == EFurnitureCategory::Stool; }
bool IsLightingRule(const FString &Key) { return Key == TEXT("pendant_over_table") || Key == TEXT("light_colour_temp") || Key == TEXT("light_wall_wash"); }
bool IsStorage(EFurnitureCategory C) { return C == EFurnitureCategory::Cabinet || C == EFurnitureCategory::Wardrobe || C == EFurnitureCategory::TvBoard; }
bool IsWalkTarget(EFurnitureCategory C) { return IsSeat(C) || C == EFurnitureCategory::Bed || C == EFurnitureCategory::Desk; }
FString ReasonFrom(const FArrangePlan &Plan);

// ---------------------------------------------------------------- 2. the model
struct FPose
{
    double X = 0, Z = 0, Yaw = 0;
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
    EFurnitureCategory Cat() const { return M[0].Cat; }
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

class FPlanner
{
  public:
    FPlanner(const FScene &S, const FRoom &R, const FFurnitureProfiles *P, const FArrangementSettings &St) : Scene(S), Room(R), Profiles(P), Settings(St) {}
    bool Init(FString &Why, bool bAllowNoMovable = false);
    void Describe(TArray<FArrangeGroupInfo> &Out) const;
    FArrangeResult Run(const FArrangeOptions &O);

  private:
    const FScene &Scene;
    const FRoom &Room;
    const FFurnitureProfiles *Profiles;
    const FArrangementSettings &Settings;
    bool bLights = false; // section 12: "照明も提案する"

    // room
    TArray<FEdge> Edges;
    FV BBoxMin, BBoxMax, Centroid;
    double Diagonal = 1;
    TArray<FBoxO> HardFixed; // columns, door swing areas, free-standing walls: nothing may overlap them
    TArray<FDoor> Doors;
    TArray<FWindow> Windows;
    TArray<FGroup> Groups;
    TArray<int32> MovableGroups;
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
    TArray<TArray<uint8>> Waived;           // [door][world member index of a fixed target]: unreachable even without the movable furniture

    // rules
    TArray<FString> RuleKeys;
    struct FRuleIndex { int32 tidiness = 0, focal_visible = 0, balance = 0, tall_near_door = 0, window_low = 0, window_sightline = 0, no_back_to_door = 0,
        circulation = 0, conversation_distance = 0, coffee_table = 0, clearances = 0, tv_glare = 0, desk_window = 0, colour_repeat = 0; } Ix;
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
    struct FViolationParts { double Room = 0, Fixed = 0, Pair = 0, Storage = 0, Reach = 0; FString Worst; };
    double Violation(const TArray<FW> &W, bool bReach, int32 *Unreachable, int32 *Pairs, FViolationParts *Parts = nullptr) const;
    int32 CellIndex(int32 I, int32 J) const { return (J - J0) * NX + (I - I0); }
    FV CellPoint(int32 Cell) const { return FV(GridOrigin.X + (I0 + Cell % NX) * GridMm, GridOrigin.Y + (J0 + Cell / NX) * GridMm); }
    int32 NearestCell(const FV &P) const;
    bool StaticCellOk(const FV &P, double Radius, const TArray<FBoxO> &Boxes) const;
    void StampDynamic(const TArray<FW> &W, bool bMovableOnly) const;
    void Flood(int32 StartCell, bool bNarrow, TArray<int32> &Reached) const;
    bool TargetReached(const FBoxO &Target, int32 Stamp) const;
    void CountReach(const TArray<FW> &W, bool bNarrow, int32 &Unreachable, int32 &Pairs) const;
    void Soft(const TArray<FW> &W, bool bNarrow, int32 NarrowFailed, int32 NarrowPairs, FSoftOut &Out) const;
    // section 12: the lights of the room for one arrangement (proposed when bPropose), and the three lighting rules scored on them
    void ApplyLights(const TArray<FPose> &Poses, bool bPropose, FArrangePlan &Plan) const;
    double DistanceToWallFace(const FV &P) const;
    FEnergy Energy(const TArray<FPose> &Poses, const TArray<TArray<FPose>> *AvoidPlans);
    void Breakdown(const TArray<FPose> &Poses, FArrangePlan &Plan) const;
    void MakePoses(const TArray<FPose> &Poses, FArrangePlan &Plan) const;
    FString ReasonOf(const FArrangePlan &Plan) const;
    double PlanDistance(const TArray<FPose> &A, const TArray<FPose> &B) const;
    bool VerifyPlan(const TArray<FPose> &Poses, FString &Why) const;

    // proposals
    FPose FacePose(int32 G, FV At, FV Dir) const;
    bool ProposeWall(int32 G, FRng &R, FPose &Out) const;
    bool ProposeFree(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const;
    bool ProposeRelation(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const;
    bool ProposeAny(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const;
    void ApplyMove(TArray<FPose> &Cur, FRng &R) const;
    void FollowSatellites(const TArray<FPose> &Old, TArray<FPose> &New, int32 Anchor) const;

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
    if (MovableGroups.IsEmpty() && !bAllowNoMovable)
    {
        Why = TEXT("動かせる家具がありません");
        return false;
    }

    // --- walking lattice
    FV GlobalMin = Scene.Rooms[0].Min();
    for (const FRoom &R : Scene.Rooms) GlobalMin = FV(FMath::Min(GlobalMin.X, R.Min().X), FMath::Min(GlobalMin.Y, R.Min().Y));
    GridOrigin = GlobalMin;
    I0 = FMath::FloorToInt((BBoxMin.X - GlobalMin.X) / GridMm);
    J0 = FMath::FloorToInt((BBoxMin.Y - GlobalMin.Y) / GridMm);
    NX = FMath::CeilToInt((BBoxMax.X - GlobalMin.X) / GridMm) - I0 + 1;
    NY = FMath::CeilToInt((BBoxMax.Y - GlobalMin.Y) / GridMm) - J0 + 1;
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
    const double R450 = WalkWidthMm / 2 + GridMm * .708, R600 = WalkSoftWidthMm / 2 + GridMm * .708;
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
    RuleKeys.Reset();
    for (const FArrangementRuleInfo &Info : ArrangementRuleInfos()) RuleKeys.Add(Info.Key);
    auto Find = [&](const TCHAR *Key) { const int32 I = RuleKeys.IndexOfByKey(FString(Key)); check(I != INDEX_NONE); return I; };
    Ix.tidiness = Find(TEXT("tidiness"));
    Ix.focal_visible = Find(TEXT("focal_visible"));
    Ix.balance = Find(TEXT("balance"));
    Ix.tall_near_door = Find(TEXT("tall_near_door"));
    Ix.window_low = Find(TEXT("window_low"));
    Ix.window_sightline = Find(TEXT("window_sightline"));
    Ix.no_back_to_door = Find(TEXT("no_back_to_door"));
    Ix.circulation = Find(TEXT("circulation"));
    Ix.conversation_distance = Find(TEXT("conversation_distance"));
    Ix.coffee_table = Find(TEXT("coffee_table"));
    Ix.clearances = Find(TEXT("clearances"));
    Ix.tv_glare = Find(TEXT("tv_glare"));
    Ix.desk_window = Find(TEXT("desk_window"));
    Ix.colour_repeat = Find(TEXT("colour_repeat"));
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
// ADR-044 section 11.1: a chair or stool may overlap a dining table or desk by up to half of the chair's depth (it tucks
// under the top). Nothing else may overlap.
bool IsTuckSeat(EFurnitureCategory C) { return C == EFurnitureCategory::Chair || C == EFurnitureCategory::Stool; }
bool IsTuckTop(EFurnitureCategory C) { return C == EFurnitureCategory::DiningTable || C == EFurnitureCategory::Desk; }
double TuckAllowanceMm(const FW &A, const FW &B)
{
    if (!A.bBase || !B.bBase) return 0;
    // Penetration() counts the 1mm gap as overlap too, so exactly half the depth is allowed as well.
    if (IsTuckSeat(A.Cat) && IsTuckTop(B.Cat)) return A.M->SY / 2 + GapMm;
    if (IsTuckSeat(B.Cat) && IsTuckTop(A.Cat)) return B.M->SY / 2 + GapMm;
    return 0;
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
            if (Rv > 0 && Parts) P.Worst += A.M->Name + TEXT(" out of room; ");
            for (const FBoxO &F : HardFixed)
            {
                const double Pn = Penetration(A.Box, F, GapMm); // conditions 1 and 2: columns, free walls, door swings
                V += Pn, P.Fixed += Pn;
                if (Pn > 0 && Parts) P.Worst += A.M->Name + FString::Printf(TEXT(" in column/door swing (%.0f); "), Pn);
            }
        }
        for (int32 J = I + 1; J < N; ++J)
        {
            const FW &B = W[J];
            if (A.Group == B.Group || (!A.bMovable && !B.bMovable)) continue;
            double Pn = Penetration(A.Box, B.Box, GapMm); // condition 1: furniture against furniture
            Pn = FMath::Max(0.0, Pn - TuckAllowanceMm(A, B)); // ADR-044 11.1: a chair or stool may tuck under a dining table or desk
            V += Pn, P.Pair += Pn;
            if (Pn > 0 && Parts) P.Worst += A.M->Name + TEXT(" overlaps ") + B.M->Name + FString::Printf(TEXT(" (%.0f); "), Pn);
        }
        if (A.bBase && IsStorage(A.Cat))
        {
            // condition 4: nothing stands in front of a storage door (600mm; a TV board 300mm, ADR-044 11.2)
            const double Fs = A.M->bFrontPositiveY ? 1.0 : -1.0;
            const double Front = A.Cat == EFurnitureCategory::TvBoard ? TvBoardFrontMm : StorageFrontMm;
            FBoxO Region = A.Box;
            Region.C = A.Box.C + A.Box.Ey * (Fs * (A.M->SY / 2 + Front / 2));
            Region.Hy = Front / 2;
            Region.Z0 = 0, Region.Z1 = 2500;
            for (int32 J = 0; J < N; ++J)
            {
                if (W[J].Group == A.Group || (!A.bMovable && !W[J].bMovable)) continue;
                const double Pn = Penetration(Region, W[J].Box, -1.0); // a millimetre of tolerance on the front distance
                V += Pn, P.Storage += Pn;
                if (Pn > 0 && Parts) P.Worst += A.M->Name + TEXT(" front blocked by ") + W[J].M->Name + FString::Printf(TEXT(" (%.0f); "), Pn);
            }
        }
    }
    if (bReach && V <= 0)
    {
        int32 Un = 0, Pr = 0;
        CountReach(W, false, Un, Pr); // condition 3
        if (Unreachable) *Unreachable = Un;
        if (Pairs) *Pairs = Pr;
        V += 300.0 * Un, P.Reach += 300.0 * Un;
    }
    return V;
}

int32 FPlanner::NearestCell(const FV &P) const
{
    const int32 I = FMath::RoundToInt((P.X - GridOrigin.X) / GridMm), J = FMath::RoundToInt((P.Y - GridOrigin.Y) / GridMm);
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
    const double R450 = WalkWidthMm / 2 + GridMm * .708, R600 = WalkSoftWidthMm / 2 + GridMm * .708;
    for (const FW &M : W)
    {
        if (bMovableOnly && !M.bMovable) continue;
        if (M.Box.Z0 >= 1800 || M.Box.Z1 <= 0) continue;
        FV Corners[4];
        M.Box.Corners(Corners);
        FV Lo = Corners[0], Hi = Corners[0];
        for (const FV &C : Corners) Lo = FV(FMath::Min(Lo.X, C.X), FMath::Min(Lo.Y, C.Y)), Hi = FV(FMath::Max(Hi.X, C.X), FMath::Max(Hi.Y, C.Y));
        const int32 Ia = FMath::Max(I0, FMath::FloorToInt((Lo.X - R600 - GridOrigin.X) / GridMm)), Ib = FMath::Min(I0 + NX - 1, FMath::CeilToInt((Hi.X + R600 - GridOrigin.X) / GridMm));
        const int32 Ja = FMath::Max(J0, FMath::FloorToInt((Lo.Y - R600 - GridOrigin.Y) / GridMm)), Jb = FMath::Min(J0 + NY - 1, FMath::CeilToInt((Hi.Y + R600 - GridOrigin.Y) / GridMm));
        for (int32 J = Ja; J <= Jb; ++J)
            for (int32 I = Ia; I <= Ib; ++I)
            {
                const double D = DistanceToBox(FV(GridOrigin.X + I * GridMm, GridOrigin.Y + J * GridMm), M.Box);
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
        const int32 Next[4] = {X > 0 ? At - 1 : -1, X < NX - 1 ? At + 1 : -1, Y > 0 ? At - NX : -1, Y < NY - 1 ? At + NX : -1};
        for (const int32 C : Next)
            if (C >= 0 && Mark[C] != MarkNow && Ok[C] && !(Dyn[C] & Bit))
            {
                Mark[C] = MarkNow;
                Queue.Add(C);
            }
    }
}
// "In front of" a seat, bed or desk: some reached cell within 600mm of the box.
bool FPlanner::TargetReached(const FBoxO &Target, int32 Stamp) const
{
    FV Corners[4];
    Target.Corners(Corners);
    FV Lo = Corners[0], Hi = Corners[0];
    for (const FV &C : Corners) Lo = FV(FMath::Min(Lo.X, C.X), FMath::Min(Lo.Y, C.Y)), Hi = FV(FMath::Max(Hi.X, C.X), FMath::Max(Hi.Y, C.Y));
    const double Reach = 600;
    const int32 Ia = FMath::Max(I0, FMath::FloorToInt((Lo.X - Reach - GridOrigin.X) / GridMm)), Ib = FMath::Min(I0 + NX - 1, FMath::CeilToInt((Hi.X + Reach - GridOrigin.X) / GridMm));
    const int32 Ja = FMath::Max(J0, FMath::FloorToInt((Lo.Y - Reach - GridOrigin.Y) / GridMm)), Jb = FMath::Min(J0 + NY - 1, FMath::CeilToInt((Hi.Y + Reach - GridOrigin.Y) / GridMm));
    for (int32 J = Ja; J <= Jb; ++J)
        for (int32 I = Ia; I <= Ib; ++I)
            if (Mark[CellIndex(I, J)] == Stamp && DistanceToBox(FV(GridOrigin.X + I * GridMm, GridOrigin.Y + J * GridMm), Target) <= Reach) return true;
    return false;
}
// Condition 3: from every usable door, every seat / bed / desk can be walked up to with a 450mm wide path.
// With bNarrow the same is asked at 600mm (used by the rule "clearances").
void FPlanner::CountReach(const TArray<FW> &W, bool bNarrow, int32 &Unreachable, int32 &Pairs) const
{
    Unreachable = Pairs = 0;
    StampDynamic(W, true);
    TArray<int32> Reached;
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

    // The TV and the seats that watch it (used by "clearances" and "tv_glare"): a seat watches when the TV is within 60 degrees of its
    // front and the seat is in front of the screen.
    int32 Tv = INDEX_NONE;
    for (int32 I = 0; I < NW && Tv == INDEX_NONE; ++I)
        if (W[I].Cat == EFurnitureCategory::Tv) Tv = I;
    TArray<int32, TInlineAllocator<8>> Viewers;
    if (Tv != INDEX_NONE)
        for (int32 I = 0; I < NW; ++I)
            if (W[I].bBase && (W[I].Cat == EFurnitureCategory::Sofa || W[I].Cat == EFurnitureCategory::Armchair || W[I].Cat == EFurnitureCategory::Chair))
            {
                const FV To = W[Tv].C() - W[I].C();
                const double L = To.Size();
                if (L > 1 && Dot(W[I].Front, To / L) > 0.5 && Dot(W[Tv].Front, -To / L) > 0.2) Viewers.Add(I);
            }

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
        E.Energy = -40.0 - 0.3 * E.Violation;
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
        const double Yaw = WrapAngle(M.M->Yaw0 + (Poses[M.Group].Yaw - Groups[M.Group].M[0].Yaw0));
        It.Yaw = Yaw;
        Plan.Poses.Add(It);
    }
    Plan.Notes = Notes;
}

// The one-sentence reason: the two rules that earned the most points, each with a fixed phrase.
FString FPlanner::ReasonOf(const FArrangePlan &Plan) const { return ReasonFrom(Plan); }
FString ReasonFrom(const FArrangePlan &Plan)
{
    struct FPhrase { const TCHAR *Key, *Text; };
    static const FPhrase Phrases[] = {
        {TEXT("tidiness"), TEXT("家具が壁や互いに沿って整っています")},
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
bool IsLoungeSeat(EFurnitureCategory C) { return C == EFurnitureCategory::Sofa || C == EFurnitureCategory::Armchair; }
bool IsRestPlace(EFurnitureCategory C) { return IsLoungeSeat(C) || C == EFurnitureCategory::Bed; }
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
        if (Edges[I].bBuilt && Edges[I].L >= M.SX + 2 * WallInsetMm) Usable.Add(I), Total += Edges[I].L;
    if (Usable.IsEmpty()) return false;
    double Pick = R.U() * Total;
    int32 Chosen = Usable[0];
    for (const int32 I : Usable)
    {
        if (Pick < Edges[I].L) { Chosen = I; break; }
        Pick -= Edges[I].L;
    }
    const FEdge &E = Edges[Chosen];
    const double Lo = M.SX / 2 + WallInsetMm, Hi = E.L - M.SX / 2 - WallInsetMm;
    double S;
    const double Mode = R.U();
    if (Mode < 0.15) S = Lo;
    else if (Mode < 0.30) S = Hi;
    else if (Mode < 0.45 && !Windows.IsEmpty())
    {
        // beside a window on this wall, or centred on a window
        const FWindow &Wn = Windows[R.I(Windows.Num())];
        const double Wc = Dot(Wn.Centre - E.A, E.T);
        S = Wc + R.Range(-1, 1) * (Wn.Width / 2 + M.SX / 2 + 150);
    }
    else S = Lo + FMath::RoundToDouble(R.Range(0, Hi - Lo) / GridMm) * GridMm;
    S = FMath::Clamp(S, Lo, Hi);
    const FV At = E.A + E.T * S + E.N * (WallInsetMm + M.SY / 2);
    Out = FacePose(G, At, E.N);
    return true;
}
bool FPlanner::ProposeFree(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const
{
    const FMember &M = Groups[G].M[0];
    const double X = GridMm * FMath::RoundToDouble(R.Range(BBoxMin.X + FMath::Max(M.SX, M.SY) / 2, BBoxMax.X - FMath::Max(M.SX, M.SY) / 2) / GridMm);
    const double Z = GridMm * FMath::RoundToDouble(R.Range(BBoxMin.Y + FMath::Max(M.SX, M.SY) / 2, BBoxMax.Y - FMath::Max(M.SX, M.SY) / 2) / GridMm);
    const double Mode = R.U();
    if (Mode < 0.5)
    {
        const double Yaw = (R.I(4)) * UE_DOUBLE_PI / 2;
        Out = {X, Z, Yaw};
    }
    else
    {
        // turn toward the middle of the group it belongs with: the nearest table / sofa group, else the room's centre
        FV Centre = Centroid;
        double Best = TNumericLimits<double>::Max();
        for (const int32 O : MovableGroups)
        {
            if (O == G) continue;
            const EFurnitureCategory C = Groups[O].Cat();
            if (C != EFurnitureCategory::DiningTable && C != EFurnitureCategory::CoffeeTable && C != EFurnitureCategory::Sofa) continue;
            const double D = FV(Cur[O].X - X, Cur[O].Z - Z).Size();
            if (D < Best) Best = D, Centre = FV(Cur[O].X, Cur[O].Z);
        }
        const FV Dir = (Centre - FV(X, Z)).GetSafeNormal();
        Out = FacePose(G, FV(X, Z), Dir.IsNearlyZero() ? FV(0, 1) : Dir);
    }
    return true;
}
// Placement types of section 11: around the TV board / TV, in front of the sofa, around the dining table.
bool FPlanner::ProposeRelation(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const
{
    const FMember &M = Groups[G].M[0];
    auto Others = [&](std::initializer_list<EFurnitureCategory> Cats) {
        TArray<int32> L;
        for (int32 O = 0; O < Groups.Num(); ++O)
            if (O != G && std::find(Cats.begin(), Cats.end(), Groups[O].Cat()) != Cats.end()) L.Add(O);
        return L;
    };
    auto FrontOf = [&](int32 O, const FPose &P) { return FV(FMath::Sin(P.Yaw), FMath::Cos(P.Yaw)) * (Groups[O].M[0].bFrontPositiveY ? 1.0 : -1.0); };
    auto PoseOf = [&](int32 O) { return Groups[O].bMovable ? Cur[O] : Groups[O].Init; };
    switch (M.Cat)
    {
    case EFurnitureCategory::Sofa:
    case EFurnitureCategory::Armchair:
    {
        // stage 2 "ソファ・センターテーブル・テレビ": in front of the TV (or TV board), facing it, 1.8-3.2m away
        const TArray<int32> Tvs = Others({EFurnitureCategory::Tv, EFurnitureCategory::TvBoard});
        if (Tvs.IsEmpty()) return false;
        const int32 T = Tvs[R.I(Tvs.Num())];
        const FPose P = PoseOf(T);
        const FV F = FrontOf(T, P), Side(-F.Y, F.X);
        const FV At = FV(P.X, P.Z) + F * R.Range(1800, 3200) + Side * (R.I(5) - 2) * 250.0;
        Out = FacePose(G, At, -F);
        return true;
    }
    case EFurnitureCategory::CoffeeTable:
    {
        const TArray<int32> Sofas = Others({EFurnitureCategory::Sofa});
        if (Sofas.IsEmpty()) return false;
        const int32 S = Sofas[R.I(Sofas.Num())];
        const FPose P = PoseOf(S);
        const FV F = FrontOf(S, P);
        const bool bQuarter = R.U() < 0.3;
        const double Turn = (R.I(2) * UE_DOUBLE_PI) + (bQuarter ? UE_DOUBLE_PI / 2 : 0);
        const double Yaw = P.Yaw + Turn;
        const double Depth = bQuarter ? M.SX : M.SY;
        const double Gap = R.Range(380, 470);
        const FV At = FV(P.X, P.Z) + F * (Groups[S].M[0].SY / 2 + Gap + Depth / 2);
        Out = {At.X, At.Y, Yaw};
        return true;
    }
    case EFurnitureCategory::Chair:
    case EFurnitureCategory::Stool:
    {
        const TArray<int32> Tables = Others({EFurnitureCategory::DiningTable, EFurnitureCategory::Desk});
        if (Tables.IsEmpty()) return false;
        const int32 T = Tables[R.I(Tables.Num())];
        const FPose P = PoseOf(T);
        const FMember &TM = Groups[T].M[0];
        const double Side = R.I(4);
        const FV Ex(FMath::Cos(P.Yaw), -FMath::Sin(P.Yaw)), Ey(FMath::Sin(P.Yaw), FMath::Cos(P.Yaw));
        const FV Normal = Side == 0 ? Ey : Side == 1 ? -Ey : Side == 2 ? Ex : -Ex;
        const FV Slide = Side < 2 ? Ex : Ey;
        const double HalfN = Side < 2 ? TM.SY / 2 : TM.SX / 2, HalfS = Side < 2 ? TM.SX / 2 : TM.SY / 2;
        const double Lat = R.Range(-1, 1) * FMath::Max(0.0, HalfS - 200);
        const FV At = FV(P.X, P.Z) + Normal * (HalfN + R.Range(30, 150) + M.SY / 2) + Slide * Lat;
        Out = FacePose(G, At, -Normal);
        return true;
    }
    case EFurnitureCategory::Desk:
    {
        if (Windows.IsEmpty() || Edges.IsEmpty()) return false;
        // next to a window, back to the wall that carries it
        const FWindow &Wn = Windows[R.I(Windows.Num())];
        const FEdge *Best = nullptr;
        double BestD = TNumericLimits<double>::Max();
        for (const FEdge &E : Edges)
        {
            const double D = FMath::Abs(Dot(Wn.Centre - E.A, E.N));
            const double Along = Dot(Wn.Centre - E.A, E.T);
            if (E.bBuilt && D < BestD && Along >= 0 && Along <= E.L) BestD = D, Best = &E;
        }
        if (!Best) return false;
        const double Sign = R.U() < 0.5 ? -1 : 1;
        const double S = FMath::Clamp(Dot(Wn.Centre - Best->A, Best->T) + Sign * (Wn.Width / 2 + M.SX / 2 + R.Range(50, 400)), M.SX / 2 + WallInsetMm, Best->L - M.SX / 2 - WallInsetMm);
        Out = FacePose(G, Best->A + Best->T * S + Best->N * (WallInsetMm + M.SY / 2), Best->N);
        return true;
    }
    default:
        return false;
    }
}
bool FPlanner::ProposeAny(int32 G, const TArray<FPose> &Cur, FRng &R, FPose &Out) const
{
    const FMember &M = Groups[G].M[0];
    const bool bWallOnly = M.Place == EFurniturePlacement::Wall || IsStorage(M.Cat) || M.Cat == EFurnitureCategory::Bed;
    const double U = R.U();
    if (bWallOnly)
        return ProposeWall(G, R, Out) || ProposeFree(G, Cur, R, Out);
    if (M.Place == EFurniturePlacement::Free)
    {
        if (U < 0.45 && ProposeRelation(G, Cur, R, Out)) return true;
        return ProposeFree(G, Cur, R, Out);
    }
    if (U < 0.35 && ProposeRelation(G, Cur, R, Out)) return true;
    if (U < 0.65 && ProposeWall(G, R, Out)) return true;
    return ProposeFree(G, Cur, R, Out);
}
// A table (or sofa) carries the chairs (or coffee table) next to it when it moves.
void FPlanner::FollowSatellites(const TArray<FPose> &Old, TArray<FPose> &New, int32 Anchor) const
{
    const EFurnitureCategory C = Groups[Anchor].Cat();
    if (C != EFurnitureCategory::DiningTable && C != EFurnitureCategory::Sofa) return;
    const double Dy = New[Anchor].Yaw - Old[Anchor].Yaw;
    const FMember &AM = Groups[Anchor].M[0];
    const double Near = FMath::Sqrt(AM.SX * AM.SX + AM.SY * AM.SY) / 2 + 900;
    for (const int32 S : MovableGroups)
    {
        if (S == Anchor) continue;
        const EFurnitureCategory SC = Groups[S].Cat();
        const bool bSatellite = C == EFurnitureCategory::DiningTable ? (SC == EFurnitureCategory::Chair || SC == EFurnitureCategory::Stool) : SC == EFurnitureCategory::CoffeeTable;
        if (!bSatellite) continue;
        const FV Rel = FV(Old[S].X - Old[Anchor].X, Old[S].Z - Old[Anchor].Z);
        if (Rel.Size() > Near) continue;
        const FV P = FV(New[Anchor].X, New[Anchor].Z) + Rotated(Rel, Dy);
        New[S] = {P.X, P.Y, Old[S].Yaw + Dy};
    }
}
void FPlanner::ApplyMove(TArray<FPose> &Cur, FRng &R) const
{
    const int32 G = MovableGroups[R.I(MovableGroups.Num())];
    const TArray<FPose> Old = Cur;
    const double U = R.U();
    if (U < 0.25)
    {
        // small nudge, sometimes with a quarter turn
        Cur[G].X += (R.I(5) - 2) * GridMm;
        Cur[G].Z += (R.I(5) - 2) * GridMm;
        if (R.U() < 0.15) Cur[G].Yaw += (R.U() < 0.5 ? 1 : -1) * UE_DOUBLE_PI / 2;
        return;
    }
    FPose P;
    if (!ProposeAny(G, Cur, R, P)) return;
    Cur[G] = P;
    if (R.U() < 0.6) FollowSatellites(Old, Cur, G);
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
    // ADR-044 11.1: chair/stool against dining table/desk is judged by the planner's own tuck limit (half the chair's depth).
    TMap<FGuid, EFurnitureCategory> CategoryOf;
    {
        TArray<FW> W0;
        World(Poses, W0);
        for (const FW &F : W0)
            if (F.bBase && F.M && Scene.Items.IsValidIndex(F.M->ItemIndex)) CategoryOf.Add(Scene.Items[F.M->ItemIndex].Id, F.Cat);
    }
    for (const FWarning &W : After)
    {
        const bool bMine = Moved.Contains(W.First) || Moved.Contains(W.Second);
        if (!bMine) continue;
        const EFurnitureCategory *CA = CategoryOf.Find(W.First), *CB = W.Second.IsValid() ? CategoryOf.Find(W.Second) : nullptr;
        if (CA && CB && ((IsTuckSeat(*CA) && IsTuckTop(*CB)) || (IsTuckSeat(*CB) && IsTuckTop(*CA)))) continue;
        const bool bOld = Before.ContainsByPredicate([&](const FWarning &B) { return B.First == W.First && B.Second == W.Second && B.Message == W.Message; });
        if (bOld && Moved.Contains(W.First) && Moved.Contains(W.Second)) continue; // a piece and the piece on it, both moved together
        Why = W.Message;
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
                const FPassageResult R = Passage(Applied, Doors[D].Start, C.Value, WalkWidthMm);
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

FArrangeResult FPlanner::Run(const FArrangeOptions &Opt)
{
    FArrangeResult Result;
    const double Started = FPlatformTime::Seconds();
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
            Result.Notes.Add(FString::Printf(TEXT("今の配置が守れていない条件: 壁%.0f 固定物%.0f 家具同士%.0f 収納の前%.0f 通り道%.0f / %s"), Parts.Room, Parts.Fixed, Parts.Pair, Parts.Storage, Parts.Reach, *Parts.Worst));
        Breakdown(Init, Result.Current);
        MakePoses(Init, Result.Current);
        ApplyLights(Init, false, Result.Current);
        Result.Current.Reason = ReasonOf(Result.Current);
    }

    const int32 N = MovableGroups.Num();
    const int32 MaxPlans = FMath::Clamp(Opt.Plans, 1, 3);
    const int32 MinRounds = Opt.Restarts > 0 ? Opt.Restarts : 6;
    const int32 MaxRounds = MinRounds + 10;
    const int32 Iterations = Opt.Iterations > 0 ? Opt.Iterations : FMath::Clamp(1100 * N, 2500, 14000);
    FRng Rng(Opt.Seed);

    struct FCandidate { TArray<FPose> Poses; double Soft; };
    TArray<FCandidate> Pool;
    // One simulated annealing run: a random move of one piece (or a table with its chairs), accepted by the usual rule.
    // Every best kept arrangement of the run, at each quarter and at the end, goes to the pool.
    auto Anneal = [&](TArray<FPose> Cur, int32 Iter, const TArray<TArray<FPose>> *Avoid, double T0) {
        FEnergy EC = Energy(Cur, Avoid);
        double BestSoft = -1e18;
        TArray<FPose> Best;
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
            }
            if ((It + 1) % Quarter == 0) { Snapshot(); }
        }
        Snapshot();
    };
    auto Randomised = [&]() {
        TArray<FPose> S = Init;
        for (int32 Pass = 0; Pass < 2; ++Pass)
            for (const int32 G : MovableGroups)
            {
                FPose P;
                if (ProposeAny(G, S, Rng, P)) S[G] = P;
            }
        return S;
    };
    // a good kept arrangement found so far, with one to three pieces placed anew
    auto Kicked = [&]() {
        if (Pool.IsEmpty()) return Randomised();
        Pool.Sort([](const FCandidate &A, const FCandidate &B) { return A.Soft > B.Soft; });
        TArray<FPose> S = Pool[Rng.I(FMath::Min(Pool.Num(), 5))].Poses;
        for (int32 K = 1 + Rng.I(3); K > 0; --K)
        {
            const int32 G = MovableGroups[Rng.I(MovableGroups.Num())];
            FPose P;
            if (ProposeAny(G, S, Rng, P)) S[G] = P;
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
    for (int32 Round = 0; Round < MaxRounds; ++Round)
    {
        const bool bExtra = Round >= MinRounds;
        const bool bAvoid = bExtra && !Taken.IsEmpty();
        TArray<FPose> Start = Round == 0 ? Init : (Round % 2 == 1 ? Kicked() : Randomised());
        Anneal(Start, Iterations, bAvoid ? &Taken : nullptr, Round == 0 || Round % 2 == 1 ? 3.0 : 6.0);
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
        Plan.Reason = ReasonOf(Plan);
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
        Least = FString::Printf(TEXT(" | least violation %.0f: walls %.0f fixed %.0f pairs %.0f storage %.0f reach %.0f / %s"), LeastViolation, Parts.Room, Parts.Fixed, Parts.Pair, Parts.Storage, Parts.Reach, *Parts.Worst);
    }
    Result.Diagnostics = Least + FString::Printf(TEXT("valid snapshots %d, refused by the existing checks %d (%s), %.2f s"), PoolSeen, Refused, *FirstWhy, FPlatformTime::Seconds() - Started);
    return Result;
}
} // namespace

FVector2D FurnitureFront(const FItem &Item, bool bFrontPositiveY)
{
    // Footprint() puts the item's local +Y axis at (sin Yaw, cos Yaw).
    const double Fs = bFrontPositiveY ? 1.0 : -1.0;
    return FVector2D(FMath::Sin(Item.Yaw), FMath::Cos(Item.Yaw)) * Fs;
}

FArrangeResult ArrangeRoom(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings,
                           const FArrangeOptions &Options)
{
    FArrangeResult Result;
    const FRoom *Room = Scene.Room(RoomId);
    if (!Room) { Result.Message = TEXT("部屋が見つかりません"); return Result; }
    FPlanner Planner(Scene, *Room, Profiles, Settings);
    FString Why;
    if (!Planner.Init(Why)) { Result.Message = Why; return Result; }
    return Planner.Run(Options);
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
