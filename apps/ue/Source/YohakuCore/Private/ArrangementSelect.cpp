#include "Arrangement.h"
#include "SceneMath.h"
#include "DeterministicRng.h"
#include "ArrangementTaste.h"
#include "ArrangementStyle.h"
#include "FurnitureSupport.h"
#include "HAL/PlatformTime.h"

// ADR-044 section 13: the "家具も選ぶ" mode. Layout of this file:
//   1. names, colour helpers
//   2. the set rules (colour, material, floor, legs, round, plant, height) and the three types, scored on a list of furniture
//   3. the slots of each room use and the candidate sets
//   4. the calculation: candidate sets -> ArrangeRoom on a copy of the scene -> three plans, one per type where one fits
// ADR-046 (Opt.Arrange.Engine Composed): the sets are tried with the short search of ADR-044 as before; the picked sets are arranged by the composed
// planner in the longer pass at the end, and the look S of every plan (M10, M11 weighed as in this mode) counts like one more rule in their order.
namespace Yohaku
{
FString RoomUseName(ERoomUse Use)
{
    switch (Use)
    {
    case ERoomUse::Bedroom: return TEXT("寝室");
    case ERoomUse::Work: return TEXT("仕事部屋");
    case ERoomUse::Dining: return TEXT("ダイニング");
    case ERoomUse::LivingDining: return TEXT("リビングダイニング");
    default: return TEXT("リビング");
    }
}
FString SetTypeName(ESetType Type)
{
    switch (Type)
    {
    case ESetType::Align: return TEXT("揃える");
    case ESetType::OneOff: return TEXT("1点外し");
    case ESetType::Mix: return TEXT("ミックス");
    default: return TEXT("型なし");
    }
}

namespace
{
constexpr double PointsPerRule = 10.0; // the same worth of one fully satisfied rule as in Arrangement.cpp
constexpr int32 TopModels = 3;         // candidate models kept per slot
constexpr int32 MaxCombos = 400;       // candidate sets scored before any arrangement is made
constexpr int32 MaxArranged = 9;       // candidate sets that are really arranged

// ---------------------------------------------------------------- 1. names, colour
FString CategoryJa(EFurnitureCategory C)
{
    switch (C)
    {
    case EFurnitureCategory::Sofa: return TEXT("ソファ");
    case EFurnitureCategory::Armchair: return TEXT("アームチェア");
    case EFurnitureCategory::Chair: return TEXT("椅子");
    case EFurnitureCategory::Stool: return TEXT("スツール");
    case EFurnitureCategory::DiningTable: return TEXT("ダイニングテーブル");
    case EFurnitureCategory::CoffeeTable: return TEXT("センターテーブル");
    case EFurnitureCategory::SideTable: return TEXT("サイドテーブル");
    case EFurnitureCategory::Desk: return TEXT("机");
    case EFurnitureCategory::TvBoard: return TEXT("テレビ台");
    case EFurnitureCategory::Tv: return TEXT("テレビ");
    case EFurnitureCategory::OpenShelf: return TEXT("棚");
    case EFurnitureCategory::Cabinet: return TEXT("収納");
    case EFurnitureCategory::Wardrobe: return TEXT("クローゼット");
    case EFurnitureCategory::Bed: return TEXT("ベッド");
    case EFurnitureCategory::Lamp: return TEXT("照明");
    case EFurnitureCategory::Plant: return TEXT("観葉植物");
    case EFurnitureCategory::Rug: return TEXT("ラグ");
    case EFurnitureCategory::Appliance: return TEXT("家電");
    default: return TEXT("その他");
    }
}
// sRGB hex (RRGGBB) to CIE Lab (D65), the space of the furniture profiles.
FVector LabOfRgb(double R8, double G8, double B8)
{
    auto Lin = [](double V) { V /= 255.0; return V <= 0.04045 ? V / 12.92 : FMath::Pow((V + 0.055) / 1.055, 2.4); };
    const double R = Lin(R8), G = Lin(G8), B = Lin(B8);
    const double X = (0.4124564 * R + 0.3575761 * G + 0.1804375 * B) / 0.95047, Y = 0.2126729 * R + 0.7151522 * G + 0.0721750 * B,
                 Z = (0.0193339 * R + 0.1191920 * G + 0.9503041 * B) / 1.08883;
    auto F = [](double T) { return T > 0.008856 ? FMath::Pow(T, 1.0 / 3.0) : 7.787 * T + 16.0 / 116.0; };
    return FVector(116 * F(Y) - 16, 500 * (F(X) - F(Y)), 200 * (F(Y) - F(Z)));
}
FVector LabOfHex(uint32 Rgb) { return LabOfRgb((Rgb >> 16) & 255, (Rgb >> 8) & 255, Rgb & 255); }
// The finishes of the room (the order of SceneProjection::Finish). The material files are not read here: these are the colours the
// finishes are made after, which is all the colour rules need.
FVector FloorLab(int32 Finish)
{
    static const uint32 Floors[] = {0xC49A6C, 0x5C4033, 0xD9C7A7, 0x9A9A98}; // Oak, Walnut, WhiteOak, Stone
    return LabOfHex(Floors[FMath::Clamp(Finish, 0, 3)]);
}
bool FloorIsWood(int32 Finish) { return FMath::Clamp(Finish, 0, 3) <= 2; }
FVector WallLab(int32 Finish)
{
    static const uint32 Walls[] = {0xF3EBD8, 0xA9B79C, 0xC48B6B, 0xF5F5F2, 0x5E6B78}; // Ivory, Sage, Clay, Chalk, Slate
    return LabOfHex(Walls[FMath::Clamp(Finish, 0, 4)]);
}
double DeltaE(const FVector &A, const FVector &B) { return (A - B).Size(); }
double Chroma(const FVector &Lab) { return FMath::Sqrt(Lab.Y * Lab.Y + Lab.Z * Lab.Z); }
double HueDeg(const FVector &Lab) { return FMath::RadiansToDegrees(FMath::Atan2(Lab.Z, Lab.Y)); }
double HueDistance(double A, double B)
{
    const double D = FMath::Fmod(FMath::Abs(A - B), 360.0);
    return D > 180 ? 360 - D : D;
}
// The name of a model as the cards show it: the product name without the colour / generation notes after " / ", on one line.
FString ShortName(const FAsset &A)
{
    FString N = A.Name.IsEmpty() ? A.Id : A.Name;
    N = N.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" "));
    int32 Cut = INDEX_NONE;
    if (N.FindChar(TEXT('/'), Cut) && Cut > 0) N = N.Left(Cut);
    N.TrimStartAndEndInline();
    return N.IsEmpty() ? A.Id : N;
}
constexpr double ChromaticMin = 10.0; // below this chroma a colour is neutral (white, grey, black) and has no hue

// ---------------------------------------------------------------- 2. set rules
struct FSetUnit
{
    EFurnitureCategory Cat = EFurnitureCategory::Other;
    double W = 0, D = 0, H = 0;
    bool bProfile = false, bColour = false, bLegs = false, bRound = false;
    TArray<FFurnitureColour> Colours;
    FVector Primary = FVector(60, 0, 0);
    double Hue = 0;
    bool bChromatic = false;
    TArray<FString> Materials;
    FString Taste;
    FString Name;
    double Area() const { return W * D; }
};
bool HasRoundName(const FString &Name)
{
    for (const TCHAR *K : {TEXT("丸"), TEXT("円"), TEXT("ラウンド"), TEXT("round"), TEXT("Round"), TEXT("ROUND"), TEXT("circle")})
        if (Name.Contains(K)) return true;
    return false;
}
FSetUnit MakeSetUnit(const FAsset &A, const FFurnitureProfile *P)
{
    FSetUnit U;
    U.W = A.Size.X, U.D = A.Size.Y, U.H = A.Size.Z;
    U.Name = ShortName(A);
    U.bRound = HasRoundName(A.Name);
    for (const FTextPart &Part : A.TextParts) // a cylinder as wide as the piece is a round top
        if (Part.Shape == TEXT("cylinder") && Part.LocalRenderSize.X >= 0.8 * A.Size.X && FMath::Abs(Part.LocalRenderSize.X - Part.LocalRenderSize.Y) < 0.05 * Part.LocalRenderSize.X)
            U.bRound = true;
    if (!P) return U;
    U.bProfile = true;
    U.Cat = P->Category;
    U.bLegs = P->bHasLegs;
    U.Colours = P->Colours;
    U.Materials = P->Materials;
    if (!P->Tastes.IsEmpty())
    {
        const FFurnitureTaste *Best = &P->Tastes[0];
        for (const FFurnitureTaste &T : P->Tastes)
            if (T.Confidence > Best->Confidence) Best = &T;
        U.Taste = Best->Name;
    }
    if (!P->Colours.IsEmpty())
    {
        const FFurnitureColour *Best = &P->Colours[0];
        for (const FFurnitureColour &C : P->Colours)
            if (C.Share > Best->Share) Best = &C;
        U.bColour = true;
        U.Primary = FVector(Best->L, Best->A, Best->B);
        U.bChromatic = Chroma(U.Primary) >= ChromaticMin;
        U.Hue = HueDeg(U.Primary);
    }
    return U;
}

struct FRoomCtx
{
    double FloorArea = 1;
    FVector FloorColour = FVector(60, 0, 0);
    bool bFloorWood = false;
    TArray<TPair<FVector, double>> Walls; // colour, wall area
    bool bPlantAvailable = false, bRoundAvailable = false;
};
FRoomCtx MakeCtx(const FRoom &Room)
{
    FRoomCtx C;
    C.FloorArea = FMath::Max(PolygonArea2D(Room.Polygon), 1.0);
    C.FloorColour = FloorLab(Room.FloorFinish);
    C.bFloorWood = FloorIsWood(Room.FloorFinish);
    for (int32 I = 0; I < Room.Polygon.Num(); ++I)
    {
        const double L = FVector2D::Distance(Room.Polygon[I], Room.Polygon[(I + 1) % Room.Polygon.Num()]);
        const int32 Finish = Room.Walls.IsValidIndex(I) ? Room.Walls[I].Finish : 0;
        C.Walls.Add({WallLab(Finish), L * Room.Height});
    }
    return C;
}

// The ten rules that depend on which furniture the room holds (ArrangementRuleIsSetRule), plus whether the set fits each type.
struct FSetRow
{
    const TCHAR *Key;
    ERuleState State = ERuleState::NoTarget;
    double Q = 0;
};
constexpr int32 NumSetRules = 12; // the ten set rules of section 13, height_variety, and 好み（学習）(section 14)
struct FSetEval
{
    FSetRow Rows[NumSetRules];
    TArray<double> Feat; // the look features of the set (TasteFeatureNames order), section 14
    bool bFits[4] = {true, false, false, false}; // by ESetType
    int32 FocalUnit = INDEX_NONE;                // the piece of the 1点外し type
    double HueClose = 1;
};
// Set-rule indices in SetKeys order (membership lives in FArrangementRuleInfo::bSetRule;
// this enum names the positions EvalSet writes to, replacing magic Put(0..11) indices).
enum ESetRule : int32
{
    SRHueHarmony,
    SROneOff,
    SRColourRatio,
    SRWoodTones,
    SRColourMaterialLimits,
    SRFloorThird,
    SRLegsPreferred,
    SRRoundFurniture,
    SRPlants,
    SRHeightAlign,
    SRHeightVariety,
    SRTasteLearned,
};
// The one ordered set-rule key list; EvalSet/SetPoints index Rows by ESetRule above.
const TCHAR *SetKeys[NumSetRules] = {TEXT("hue_harmony"), TEXT("one_off"), TEXT("colour_ratio"), TEXT("wood_tones"), TEXT("colour_material_limits"), TEXT("floor_third"),
                                     TEXT("legs_preferred"), TEXT("round_furniture"), TEXT("plants"), TEXT("height_align"), TEXT("height_variety"), TEXT("taste_learned")};
static_assert(SRTasteLearned == NumSetRules - 1, "ESetRule must cover SetKeys exactly");

// Resultant length of the hues (1: all the same hue, 0: spread all around), weighted.
double HueCloseness(const TArray<const FSetUnit *> &Us, int32 Skip, double *MeanHue)
{
    double X = 0, Y = 0, W = 0;
    for (int32 I = 0; I < Us.Num(); ++I)
    {
        if (I == Skip || !Us[I]->bChromatic) continue;
        const double Weight = FMath::Max(Us[I]->Area(), 1.0), A = FMath::DegreesToRadians(Us[I]->Hue);
        X += Weight * FMath::Cos(A), Y += Weight * FMath::Sin(A), W += Weight;
    }
    if (W <= 0) { if (MeanHue) *MeanHue = 0; return 1; }
    if (MeanHue) *MeanHue = FMath::RadiansToDegrees(FMath::Atan2(Y, X));
    return FMath::Sqrt(X * X + Y * Y) / W;
}
struct FCluster { FVector Lab; double Mass; };
void AddToCluster(TArray<FCluster> &Cs, const FVector &Lab, double Mass, double Threshold)
{
    for (FCluster &C : Cs)
        if (DeltaE(C.Lab, Lab) < Threshold)
        {
            C.Lab = (C.Lab * C.Mass + Lab * Mass) / FMath::Max(C.Mass + Mass, 1e-9);
            C.Mass += Mass;
            return;
        }
    Cs.Add({Lab, Mass});
}
bool IsHeightFurniture(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bHeightFurniture; }
bool CanHaveLegs(EFurnitureCategory C) { return FurnitureCategoryTraits(C).bCanHaveLegs; }

// Section 14: the look features of a set of furniture (the order of TasteFeatureNames()).
TArray<double> SetFeatures(const TArray<const FSetUnit *> &Us, const FRoomCtx &Ctx)
{
    const TArray<FString> &Vocabulary = TasteVocabulary();
    TArray<double> F;
    F.Init(0.0, TasteFeatureNames().Num());
    if (Us.IsEmpty()) return F;
    const double N = Us.Num();
    double L = 0, Sat = 0, Area = 0;
    int32 Coloured = 0, Wood = 0, Legs = 0;
    for (const FSetUnit *U : Us)
    {
        const int32 T = Vocabulary.IndexOfByKey(U->Taste);
        if (T != INDEX_NONE) F[T] += 1.0 / N;
        if (U->bColour) ++Coloured, L += Clamp01(U->Primary.X / 100.0), Sat += Clamp01(Chroma(U->Primary) / 80.0);
        Wood += U->Materials.Contains(TEXT("wood"));
        Legs += U->bProfile && U->bLegs;
        Area += U->Area();
    }
    const int32 Base = Vocabulary.Num();
    F[Base] = Coloured > 0 ? L / Coloured : 0.5;
    F[Base + 1] = Coloured > 0 ? Sat / Coloured : 0.0;
    F[Base + 2] = Wood / N;
    F[Base + 3] = Legs / N;
    F[Base + 4] = Clamp01(Area / Ctx.FloorArea);
    return F;
}

// Q of each rule in -1..1 (the same scale as the rules of the "今ある家具" mode: a rule gives 10 x weight x Q points).
// Settings and Base (the mean features of the candidate sets of this run) are for the learned rule of section 14; Base null: the set is its own baseline.
void EvalSet(const TArray<const FSetUnit *> &Us, const FRoomCtx &Ctx, FSetEval &Out, const FArrangementSettings &Settings, const TArray<double> *Base)
{
    for (int32 K = 0; K < NumSetRules; ++K) Out.Rows[K] = {SetKeys[K], ERuleState::NoTarget, 0};
    Out.Feat = SetFeatures(Us, Ctx);
    if (Settings.HasTaste())
    {
        const TArray<FString> &Names = TasteFeatureNames();
        double Sum = 0;
        for (int32 F = 0; F < Names.Num(); ++F)
        {
            const double *V = Settings.TasteWeight.Find(Names[F]);
            if (V) Sum += *V * (Out.Feat[F] - (Base && Base->IsValidIndex(F) ? (*Base)[F] : Out.Feat[F]));
        }
        Out.Rows[SRTasteLearned] = {SetKeys[SRTasteLearned], ERuleState::Scored, FMath::Clamp(Sum, -1.0, 1.0)};
    }
    Out.bFits[1] = Out.bFits[2] = Out.bFits[3] = false;
    Out.FocalUnit = INDEX_NONE;
    Out.HueClose = 1;
    const auto Put = [&](int32 K, double Q) { Out.Rows[K].State = ERuleState::Scored; Out.Rows[K].Q = FMath::Clamp(Q, -1.0, 1.0); };
    TArray<int32> Coloured;
    for (int32 I = 0; I < Us.Num(); ++I)
        if (Us[I]->bColour) Coloured.Add(I);

    // hue_harmony (research: Schloss & Palmer 2011): hues close together, lightness apart
    const double HueClose = HueCloseness(Us, INDEX_NONE, nullptr);
    Out.HueClose = HueClose;
    if (Coloured.Num() >= 2)
    {
        double Mean = 0;
        for (const int32 I : Coloured) Mean += Us[I]->Primary.X;
        Mean /= Coloured.Num();
        double Var = 0;
        for (const int32 I : Coloured) Var += FMath::Square(Us[I]->Primary.X - Mean);
        const double Spread = Clamp01(FMath::Sqrt(Var / Coloured.Num()) / 14.0);
        Put(SRHueHarmony, 2 * (0.6 * HueClose + 0.4 * Spread) - 1);
        Out.bFits[1] = HueClose >= 0.85;
    }
    // one_off: one chromatic piece with a hue far from the others, which stay together
    {
        TArray<int32> Chromatic;
        for (int32 I = 0; I < Us.Num(); ++I)
            if (Us[I]->bChromatic) Chromatic.Add(I);
        if (Chromatic.Num() >= 3)
        {
            double BestDiff = -1, BestClose = 0;
            int32 Best = INDEX_NONE;
            for (const int32 I : Chromatic)
            {
                double Mean = 0;
                const double Close = HueCloseness(Us, I, &Mean);
                const double Diff = HueDistance(Us[I]->Hue, Mean);
                if (Diff > BestDiff) BestDiff = Diff, BestClose = Close, Best = I;
            }
            Put(SROneOff, 2 * (0.5 * BestClose + 0.5 * Clamp01((BestDiff - 30) / 90.0)) - 1);
            Out.FocalUnit = Best;
            Out.bFits[2] = BestClose >= 0.8 && BestDiff >= 60;
        }
    }
    // colour_ratio (rule of thumb 60:30:10): the three biggest colour masses of walls, floor and furniture
    if (!Coloured.IsEmpty())
    {
        TArray<FCluster> Cs;
        AddToCluster(Cs, Ctx.FloorColour, Ctx.FloorArea, 18);
        for (const auto &Wall : Ctx.Walls) AddToCluster(Cs, Wall.Key, Wall.Value * 0.5, 18);
        for (const int32 I : Coloured)
        {
            const FSetUnit &U = *Us[I];
            const double Visible = U.W * U.D + U.H * (U.W + U.D);
            for (const FFurnitureColour &C : U.Colours) AddToCluster(Cs, FVector(C.L, C.A, C.B), Visible * C.Share, 18);
        }
        Cs.Sort([](const FCluster &A, const FCluster &B) { return A.Mass > B.Mass; });
        double Sum = 0;
        for (int32 I = 0; I < FMath::Min(3, Cs.Num()); ++I) Sum += Cs[I].Mass;
        const double Target[3] = {0.6, 0.3, 0.1};
        double L1 = 0;
        for (int32 I = 0; I < 3; ++I) L1 += FMath::Abs((I < Cs.Num() ? Cs[I].Mass / Sum : 0.0) - Target[I]);
        Put(SRColourRatio, 1 - L1 / 0.6);
    }
    // wood_tones: two or three wood colours, apart in lightness
    {
        TArray<FCluster> Wood;
        if (Ctx.bFloorWood) AddToCluster(Wood, Ctx.FloorColour, 1, 14);
        for (const int32 I : Coloured)
            if (Us[I]->Materials.Contains(TEXT("wood"))) AddToCluster(Wood, Us[I]->Primary, 1, 14);
        const int32 N = Wood.Num();
        bool bAnyFurniture = false;
        for (const int32 I : Coloured) bAnyFurniture |= Us[I]->Materials.Contains(TEXT("wood"));
        if (N > 0 && bAnyFurniture)
        {
            if (N > 3) Put(SRWoodTones, 0.2 - 0.6 * (N - 3));
            else if (N == 1) Put(SRWoodTones, 0.8);
            else
            {
                double MinDL = 1e9;
                for (int32 A = 0; A < N; ++A)
                    for (int32 B = A + 1; B < N; ++B) MinDL = FMath::Min(MinDL, FMath::Abs(Wood[A].Lab.X - Wood[B].Lab.X));
                Put(SRWoodTones, 0.5 + 0.5 * Clamp01(MinDL / 10.0));
            }
        }
    }
    // colour_material_limits: at most 5 colours and 4 materials in the room
    if (!Coloured.IsEmpty())
    {
        TArray<FCluster> Cs;
        AddToCluster(Cs, Ctx.FloorColour, 1, 20);
        AddToCluster(Cs, Ctx.Walls.IsEmpty() ? FVector(95, 0, 5) : Ctx.Walls[0].Key, 1, 20);
        TSet<FString> Materials;
        for (const int32 I : Coloured)
        {
            for (const FFurnitureColour &C : Us[I]->Colours)
                if (C.Share >= 0.15) AddToCluster(Cs, FVector(C.L, C.A, C.B), 1, 20);
            for (const FString &M : Us[I]->Materials)
                if (M != TEXT("other")) Materials.Add(M);
        }
        const int32 NC = Cs.Num(), NM = Materials.Num();
        const int32 Excess = FMath::Max(0, NC - 5) + FMath::Max(0, NM - 4);
        Put(SRColourMaterialLimits, Excess == 0 ? FMath::Max(0.2, 1 - 0.08 * (NC - 1) - 0.08 * FMath::Max(NM - 1, 0)) : 0.2 - 0.4 * Excess);
    }
    // floor_third: furniture covers at most a third of the floor
    {
        double Area = 0;
        for (const FSetUnit *U : Us) Area += U->Area();
        const double Ratio = Area / Ctx.FloorArea;
        Put(SRFloorThird, Ratio <= 1.0 / 3.0 ? 1.0 : 1 - (Ratio - 1.0 / 3.0) / (1.0 / 6.0) * 2);
    }
    // legs_preferred: legs let the floor show
    {
        int32 N = 0, Legs = 0;
        for (const FSetUnit *U : Us)
            if (U->bProfile && CanHaveLegs(U->Cat)) ++N, Legs += U->bLegs;
        if (N > 0) Put(SRLegsPreferred, 2.0 * Legs / N - 1);
    }
    // round_furniture / plants: one round piece, a plant (only asked for when one could be added)
    {
        int32 Round = 0, Plants = 0;
        for (const FSetUnit *U : Us)
        {
            Round += U->bRound && (U->Cat == EFurnitureCategory::DiningTable || U->Cat == EFurnitureCategory::CoffeeTable || U->Cat == EFurnitureCategory::SideTable || U->Cat == EFurnitureCategory::Stool || U->Cat == EFurnitureCategory::Rug);
            Plants += U->Cat == EFurnitureCategory::Plant;
        }
        if (Round > 0) Put(SRRoundFurniture, Round == 1 ? 1.0 : 0.2);
        else if (Ctx.bRoundAvailable) Put(SRRoundFurniture, -1.0);
        if (Plants > 0) Put(SRPlants, 1.0);
        else if (Ctx.bPlantAvailable) Put(SRPlants, -1.0);
    }
    // height_align / height_variety (opposite rules): the spread of the heights of the pieces
    {
        TArray<double> Hs;
        for (const FSetUnit *U : Us)
            if (U->bProfile && IsHeightFurniture(U->Cat) && U->H > 0) Hs.Add(U->H);
        if (Hs.Num() >= 3)
        {
            double Mean = 0;
            for (const double H : Hs) Mean += H;
            Mean /= Hs.Num();
            double Var = 0;
            for (const double H : Hs) Var += FMath::Square(H - Mean);
            const double Cv = FMath::Sqrt(Var / Hs.Num()) / FMath::Max(Mean, 1.0);
            const double Align = FMath::Clamp(1 - 2 * Cv / 0.4, -1.0, 1.0);
            Put(SRHeightAlign, Align);
            Put(SRHeightVariety, -Align);
        }
    }
    // Mix: two tastes (each on two or more pieces) that share a colour or a material
    {
        TMap<FString, int32> Count;
        int32 WithTaste = 0;
        for (const FSetUnit *U : Us)
            if (!U->Taste.IsEmpty()) ++Count.FindOrAdd(U->Taste), ++WithTaste;
        TArray<TPair<FString, int32>> Sorted;
        for (const auto &P : Count) Sorted.Add({P.Key, P.Value});
        Sorted.Sort([](const TPair<FString, int32> &A, const TPair<FString, int32> &B) { return A.Value == B.Value ? A.Key < B.Key : A.Value > B.Value; });
        if (Sorted.Num() >= 2 && Sorted[1].Value >= 2 && Sorted[0].Value + Sorted[1].Value >= 0.7 * WithTaste)
        {
            bool bCommonMaterial = false;
            TMap<FString, int32> Mat;
            int32 WithMat = 0;
            for (const FSetUnit *U : Us)
                if (!U->Materials.IsEmpty()) { ++WithMat; for (const FString &M : U->Materials) ++Mat.FindOrAdd(M); }
            for (const auto &P : Mat) bCommonMaterial |= P.Key != TEXT("other") && WithMat > 0 && P.Value >= 0.75 * WithMat;
            Out.bFits[3] = bCommonMaterial || HueClose >= 0.7;
        }
    }
}

// The points of the set rules of one type. Off rules and rules that do not apply give 0; one_off counts for its type only.
double SetPoints(const FSetEval &E, ESetType Type, const FArrangementSettings &S, FRuleScore *Rows /*optional, NumSetRules of them in SetKeys order*/)
{
    double Sum = 0;
    for (int32 K = 0; K < NumSetRules; ++K)
    {
        FRuleScore R;
        R.Key = SetKeys[K];
        R.Weight = S.EffectiveWeight(R.Key);
        if (!S.IsOn(R.Key)) R.State = ERuleState::Off;
        else if (E.Rows[K].State != ERuleState::Scored || (K == 1 && Type != ESetType::OneOff)) R.State = ERuleState::NoTarget;
        else
        {
            R.State = ERuleState::Scored;
            R.Raw = PointsPerRule * E.Rows[K].Q + 0.0;
            R.Points = R.Raw * S.EffectiveWeight(R.Key) + 0.0;
            Sum += R.Points;
        }
        if (Rows) Rows[K] = R;
    }
    return Sum;
}

// ---------------------------------------------------------------- 3. slots
struct FSlot
{
    FString Name;
    TArray<EFurnitureCategory> Cats;
    int32 Min = 0, Max = 1;
    bool bDining = false; // the dining table with its chairs, counted together
};
using EC = EFurnitureCategory;
TArray<FSlot> SlotsOf(ERoomUse Use, bool bSofaPossible)
{
    TArray<FSlot> S;
    const auto Add = [&](const TCHAR *Name, std::initializer_list<EC> Cats, int32 Min, int32 Max) { FSlot X; X.Name = Name; X.Cats = TArray<EC>(Cats); X.Min = Min; X.Max = Max; S.Add(X); };
    // Shared blocks (the living seating was previously re-typed verbatim for LivingDining; the plant+lamp tail recurs in four uses).
    const auto AddLivingSeating = [&]() {
        if (bSofaPossible) { Add(TEXT("ソファ"), {EC::Sofa}, 1, 1); Add(TEXT("アームチェア"), {EC::Armchair}, 0, 1); }
        else Add(TEXT("アームチェア"), {EC::Armchair}, 2, 2); // no sofa to be had: two armchairs instead
        Add(TEXT("センターテーブル"), {EC::CoffeeTable}, 0, 1);
        Add(TEXT("テレビ台"), {EC::TvBoard}, 0, 1);
    };
    const auto AddDining = [&]() {
        FSlot Dining;
        Dining.Name = TEXT("ダイニングテーブルと椅子");
        Dining.Cats = {EC::DiningTable, EC::Chair};
        Dining.Min = 1, Dining.Max = 7; // one table and two to six chairs
        Dining.bDining = true;
        S.Add(Dining);
    };
    const auto AddPlantLamp = [&]() { Add(TEXT("観葉植物"), {EC::Plant}, 0, 1); Add(TEXT("照明"), {EC::Lamp}, 0, 1); };
    switch (Use)
    {
    case ERoomUse::Living:
        AddLivingSeating();
        Add(TEXT("棚・収納"), {EC::OpenShelf, EC::Cabinet}, 0, 2);
        AddPlantLamp();
        break;
    case ERoomUse::Bedroom:
        Add(TEXT("ベッド"), {EC::Bed}, 1, 1);
        Add(TEXT("サイドテーブル"), {EC::SideTable}, 0, 2);
        Add(TEXT("クローゼット・収納"), {EC::Wardrobe, EC::Cabinet}, 0, 2);
        AddPlantLamp();
        break;
    case ERoomUse::Work:
        Add(TEXT("机"), {EC::Desk}, 1, 1);
        Add(TEXT("椅子"), {EC::Chair}, 1, 1);
        Add(TEXT("棚・収納"), {EC::OpenShelf, EC::Cabinet}, 0, 2);
        AddPlantLamp();
        break;
    case ERoomUse::LivingDining:
        // the living room's slots and the dining slot; the shelf / cabinet slot is shared (0..2 in all), plant and lamp once
        AddLivingSeating();
        AddDining();
        Add(TEXT("棚・収納"), {EC::OpenShelf, EC::Cabinet}, 0, 2);
        AddPlantLamp();
        break;
    default:
        AddDining();
        Add(TEXT("収納"), {EC::Cabinet}, 0, 1);
        Add(TEXT("観葉植物"), {EC::Plant}, 0, 1);
        break;
    }
    return S;
}
bool InAnyUse(EC C) { return FurnitureCategoryTraits(C).bInAnyUse; }
int32 DiningChairs(double TableWidthMm) { return FMath::Clamp(2 * FMath::FloorToInt(TableWidthMm / 600.0), 2, 6); }


// One piece the sets are made of: a piece of the room (a group of the planner: the base and what stands on it) or a library model to be added.
struct FUnit
{
    bool bExisting = false, bMovable = false;
    bool bTv = false; // a TV board, a TV, or a board with a TV on it (ADR-044 section 16)
    FGuid ItemId;
    TArray<FGuid> Members; // existing: the base first, then what stands on it
    FString AssetId;
    const FAsset *Asset = nullptr;
    const FFurnitureProfile *Prof = nullptr;
    FSetUnit S;
    EUseChoice Choice = EUseChoice::Auto;
    double Fit = 0;
    EC Cat() const { return S.Cat; }
};

// A candidate set: the units (existing movable ones that stay, and library ones to add; a library index may repeat for copies), sorted.
struct FCombo
{
    TArray<int32> Units;
    TMap<int32, FString> Dropped; // existing units this set had to give up, with the reason
    FString Key() const
    {
        FString K;
        for (const int32 U : Units) K += FString::Printf(TEXT("%d,"), U);
        return K;
    }
};
struct FEvaluated
{
    FCombo Combo;
    bool bOk = false;
    FArrangePlan Plan; // from ArrangeRoom: poses (of existing and added pieces), lights, the breakdown of the placement rules
    TArray<FString> Notes;
    FSetEval Eval;
    double SetPts[4] = {0, 0, 0, 0}; // set points by ESetType
    TArray<FItem> Added;             // the pieces to add (as made by Realise, before they are placed)
    TArray<FString> AddedNames;
    TArray<FGuid> RemovedIds;
    TArray<FAsset> NewAssets;
};

class FSelector
{
  public:
    FSelector(const FScene &S, const FRoom &R, const FFurnitureProfiles *P, const FArrangementSettings &St, const FSelectOptions &O)
        : Scene(S), Room(R), Profiles(P), Settings(St), Opt(O), Started(FPlatformTime::Seconds()) {}
    FArrangeResult Run();

  private:
    const FScene &Scene;
    const FRoom &Room;
    const FFurnitureProfiles *Profiles;
    const FArrangementSettings &Settings;
    const FSelectOptions &Opt;
    const double Started;
    FRoomCtx Ctx;
    ERoomUse Use = ERoomUse::Living;
    TArray<FArrangeGroupInfo> Groups;
    TArray<FUnit> Units;
    int32 NumExisting = 0;
    TArray<FSlot> Slots;
    TArray<int32> Kept;               // existing units that are always in the room: locked ones, the ones with no slot, and the forced ones with no slot
    TArray<TArray<int32>> Forced;     // per slot: movable existing or library units that must be in the set (必ず使う)
    TArray<TArray<int32>> Fixed;      // per slot: Kept units of the slot's categories (they count against the slot)
    TArray<const FAsset *> TvAssets;  // what can stand on a TV board, best first
    FArrangeResult Result;
    FArrangeResult Stage2Of; // the "今ある家具" result of the present arrangement (the present plan is scored again once the taste baseline is known)
    TArray<double> TasteBase; // section 14: the mean look features of the candidate sets of this run (empty until they are made)
    FString LastWhy; // why the last arrangement failed (for the diagnostics)
    bool bComposed = false; // ADR-046: Opt.Arrange.Engine is Composed
    FString StyleTarget;    // ADR-046 M11: the primary style nearest to the furniture of the room as it is (one for the whole run)

    double Elapsed() const { return FPlatformTime::Seconds() - Started; }
    void BuildUnits();
    void BuildSlots();
    double CandidateFit(const FUnit &U) const;
    TArray<TArray<int32>> OptionsFor(int32 SlotIndex) const;
    TArray<const FSetUnit *> SetOf(const FCombo &C) const;
    void Realise(const FCombo &C, FEvaluated &E, FScene &Hyp) const;
    // bFinal: the longer pass over the picked sets (the composed planner when bComposed); every other pass is the short search of ADR-044
    bool Arrange(FEvaluated &E, int32 Restarts, int32 Iterations, bool bLights, bool bFinal = false);
    // ADR-046: the look counted like one rule (PointsPerRule at S = 1, minus it at S = 0); 0 with the classic engine
    double LookPoints(const FArrangePlan &P) const { return bComposed && P.Style >= 0 ? PointsPerRule * 2.0 * (P.Style - 0.5) : 0.0; }
    void Repair(FCombo &C, const TCHAR *Why, bool bAllowRequired = false) const;
    FString RemovalReason(int32 UnitIndex, const FCombo &C) const;
    FArrangePlan Assemble(const FEvaluated &E, ESetType Type) const;
    int32 SlotOfCat(EC C) const
    {
        for (int32 I = 0; I < Slots.Num(); ++I)
            if (Slots[I].Cats.Contains(C)) return I;
        return INDEX_NONE;
    }
    FArrangePlan CurrentPlan(const FArrangeResult &Stage2) const;
};

double FSelector::CandidateFit(const FUnit &U) const
{
    // Stand-alone liking of a candidate before the sets are scored (to cut the candidates of a slot down to a few): near the floor's hue, apart
    // from it in lightness, legs; a hair of preference for what is already in the room so that ties keep the room as it is.
    double Fit = 0;
    if (U.S.bColour)
    {
        const double HueSim = U.S.bChromatic && Chroma(Ctx.FloorColour) >= ChromaticMin ? 1 - HueDistance(U.S.Hue, HueDeg(Ctx.FloorColour)) / 180.0 : 0.7;
        Fit += 0.5 * HueSim + 0.3 * Clamp01(FMath::Abs(U.S.Primary.X - Ctx.FloorColour.X) / 40.0);
    }
    if (U.S.bLegs && Settings.IsOn(TEXT("legs_preferred"))) Fit += 0.15;
    if (U.bExisting) Fit += 0.02;
    return Fit;
}

void FSelector::BuildUnits()
{
    for (const FArrangeGroupInfo &G : Groups)
    {
        const FItem *It = Scene.Items.FindByPredicate([&](const FItem &I) { return I.Id == G.BaseId; });
        const FAsset *A = It ? Scene.Asset(It->AssetId) : nullptr;
        if (!A) continue;
        FUnit U;
        U.bExisting = true;
        U.bMovable = G.bMovable;
        U.ItemId = G.BaseId;
        U.Members = G.MemberIds;
        U.AssetId = A->Id;
        U.Asset = A;
        U.Prof = Profiles ? Profiles->Find(A->Id, A->ManifestHash) : nullptr;
        U.S = MakeSetUnit(*A, U.Prof);
        U.Choice = Opt.Choices.OfItem(G.BaseId);
        if (U.Choice == EUseChoice::Auto) U.Choice = Opt.Choices.OfModel(A->Id);
        // a choice made on a piece standing on the base (the TV on its board) is a choice for the whole group
        for (int32 K = 1; K < G.MemberIds.Num(); ++K)
        {
            const EUseChoice Sub = Opt.Choices.OfItem(G.MemberIds[K]);
            if (Sub == EUseChoice::Must || (Sub == EUseChoice::Never && U.Choice != EUseChoice::Must)) U.Choice = Sub;
            const FItem *Up = Scene.Items.FindByPredicate([&](const FItem &I) { return I.Id == G.MemberIds[K]; });
            const FAsset *UA = Up ? Scene.Asset(Up->AssetId) : nullptr;
            const FFurnitureProfile *UP = UA && Profiles ? Profiles->Find(UA->Id, UA->ManifestHash) : nullptr;
            if (UP && UP->Category == EC::Tv) U.bTv = true;
            if (UP && UP->Category == EC::Tv && Opt.Choices.OfItem(Up->Id) != EUseChoice::Never && Opt.Choices.OfModel(UA->Id) != EUseChoice::Never && !TvAssets.Contains(UA)) TvAssets.Add(UA);
        }
        if (!U.bMovable) U.Choice = EUseChoice::Auto; // a locked piece stays whatever the choice says
        U.bTv |= U.Cat() == EC::TvBoard || U.Cat() == EC::Tv;
        Units.Add(U);
    }
    NumExisting = Units.Num();
    // the library: one prototype per model (a model of the layout that is under another version is left out)
    for (const FAsset &A : Opt.Library)
    {
        const FAsset *Have = Scene.Asset(A.Id);
        if (Have && Have->ManifestHash != A.ManifestHash) continue;
        FUnit U;
        U.AssetId = A.Id;
        U.Asset = &A;
        U.Prof = Profiles ? Profiles->Find(A.Id, A.ManifestHash) : nullptr;
        U.S = MakeSetUnit(A, U.Prof);
        U.Choice = Opt.Choices.OfModel(A.Id);
        if (U.Choice == EUseChoice::Never || !U.Prof) continue; // without information a model cannot be fitted to a slot
        if (U.S.Cat == EC::Tv)
        {
            if (!TvAssets.ContainsByPredicate([&](const FAsset *X) { return X->Id == A.Id; })) TvAssets.Add(&A);
            continue; // TVs are put on boards, they are not units of a slot
        }
        Units.Add(U);
    }
    for (FUnit &U : Units) U.Fit = CandidateFit(U);
    // TVs: a "必ず使う" model first, then the TV the room had, then the library's (by the order they were found)
    TvAssets.StableSort([&](const FAsset &A, const FAsset &B) {
        return int32(Opt.Choices.OfModel(A.Id) == EUseChoice::Must) > int32(Opt.Choices.OfModel(B.Id) == EUseChoice::Must);
    });
}

void FSelector::BuildSlots()
{
    // a sofa is "possible" when the room has one or the library does (and none is marked 使わない)
    bool bSofa = false;
    for (const FUnit &U : Units) bSofa |= U.Cat() == EC::Sofa && U.Choice != EUseChoice::Never;
    Slots = SlotsOf(Use, bSofa);
    // ADR-044 section 16: a living room that has a TV (or a TV board) keeps one TV board, unless the TV or the board is marked 使わない
    if (Use == ERoomUse::Living || Use == ERoomUse::LivingDining)
    {
        bool bTv = false, bTvNever = false;
        for (int32 U = 0; U < NumExisting; ++U)
            if (Units[U].bTv)
            {
                bTv = true;
                bTvNever |= Units[U].bMovable && Units[U].Choice == EUseChoice::Never;
            }
        if (bTv && !bTvNever)
            for (FSlot &S : Slots)
                if (S.Cats.Contains(EC::TvBoard)) S.Min = 1;
    }
    Forced.SetNum(Slots.Num());
    Fixed.SetNum(Slots.Num());
    for (int32 U = 0; U < NumExisting; ++U)
    {
        FUnit &X = Units[U];
        const int32 S = SlotOfCat(X.Cat());
        if (!X.bMovable) { Kept.Add(U); if (S != INDEX_NONE) Fixed[S].Add(U); continue; }
        if (X.Choice == EUseChoice::Never) continue; // gone
        if (S == INDEX_NONE)
        {
            // no slot in this use: pieces that have none in any use stay (they are only moved); the others go unless 必ず使う
            if (!InAnyUse(X.Cat()) || X.Choice == EUseChoice::Must) Kept.Add(U);
            continue;
        }
        if (X.Choice == EUseChoice::Must) Forced[S].Add(U);
    }
    // 必ず使う on a model: one unit of the model, the room's own if there is one, else a copy from the library
    for (const auto &Pair : Opt.Choices.Models)
    {
        if (Pair.Value != EUseChoice::Must) continue;
        bool bPresent = false;
        for (const int32 K : Kept) bPresent |= Units[K].AssetId == Pair.Key;
        for (const TArray<int32> &F : Forced) for (const int32 K : F) bPresent |= Units[K].AssetId == Pair.Key;
        if (bPresent || TvAssets.ContainsByPredicate([&](const FAsset *A) { return A->Id == Pair.Key; })) continue; // a TV is put on a board when there is one
        int32 Have = INDEX_NONE;
        for (int32 U = 0; U < Units.Num() && Have == INDEX_NONE; ++U)
            if (Units[U].AssetId == Pair.Key && (!Units[U].bExisting || Units[U].bMovable) && Units[U].Choice != EUseChoice::Never) Have = U;
        if (Have == INDEX_NONE)
        {
            Result.SlotNotes.Add(FString::Printf(TEXT("「必ず使う」のモデルが使えません（家具の情報がないか、ライブラリにありません）: %s"), *Pair.Key));
            continue;
        }
        const int32 S = SlotOfCat(Units[Have].Cat());
        if (S == INDEX_NONE) Kept.Add(Have);
        else Forced[S].AddUnique(Have);
    }
}

// All the ways one slot can be filled, given the pieces that are in it anyway (fixed, and 必ず使う). Each option is a list of unit indices
// (library units repeat for copies). The forced pieces are added to every option.
TArray<TArray<int32>> FSelector::OptionsFor(int32 SlotIndex) const
{
    const FSlot &Slot = Slots[SlotIndex];
    const TArray<int32> &Forc = Forced[SlotIndex];
    TArray<TArray<int32>> Out;
    struct FModelGroup { FString AssetId; TArray<int32> Existing; int32 Library = INDEX_NONE; double Fit = 0; EC Cat = EC::Other; };
    TArray<FModelGroup> Models;
    for (int32 U = 0; U < Units.Num(); ++U)
    {
        const FUnit &X = Units[U];
        if (!Slot.Cats.Contains(X.Cat()) || X.Choice == EUseChoice::Never || Forc.Contains(U)) continue;
        if (X.bExisting && !X.bMovable) continue;
        FModelGroup *G = Models.FindByPredicate([&](const FModelGroup &M) { return M.AssetId == X.AssetId; });
        if (!G) { Models.AddDefaulted(); G = &Models.Last(); G->AssetId = X.AssetId; G->Cat = X.Cat(); }
        if (X.bExisting) G->Existing.Add(U);
        else G->Library = U;
        G->Fit = FMath::Max(G->Fit, X.Fit);
    }
    Models.Sort([](const FModelGroup &A, const FModelGroup &B) { return A.Fit == B.Fit ? A.AssetId < B.AssetId : A.Fit > B.Fit; });
    const auto Add = [&](TArray<int32> Option) {
        for (const int32 F : Forc) Option.Add(F);
        Option.Sort();
        Out.AddUnique(Option);
    };
    const auto TakeOfModel = [&](const FModelGroup &G, int32 Count, TArray<int32> &Into) {
        int32 N = 0;
        for (const int32 U : G.Existing) if (N < Count) Into.Add(U), ++N;
        while (N < Count && G.Library != INDEX_NONE) Into.Add(G.Library), ++N;
        return N == Count;
    };
    const int32 InSlot = Forc.Num() + Fixed[SlotIndex].Num();
    if (Slot.bDining)
    {
        // one table (fixed, forced, or chosen) and as many chairs as its width asks for
        int32 FixedChairs = 0;
        double Width = 0;
        for (const int32 F : Fixed[SlotIndex]) { FixedChairs += Units[F].Cat() == EC::Chair; if (Units[F].Cat() == EC::DiningTable) Width = Units[F].S.W; }
        for (const int32 F : Forc) { FixedChairs += Units[F].Cat() == EC::Chair; if (Units[F].Cat() == EC::DiningTable) Width = Units[F].S.W; }
        TArray<const FModelGroup *> Tables, Chairs;
        for (const FModelGroup &M : Models)
        {
            if (M.Cat == EC::DiningTable && Tables.Num() < TopModels) Tables.Add(&M);
            if (M.Cat == EC::Chair && Chairs.Num() < TopModels) Chairs.Add(&M);
        }
        const auto WithTable = [&](const TArray<int32> &TableUnits, double W) {
            const int32 N = FMath::Max(0, DiningChairs(W) - FixedChairs);
            for (const FModelGroup *C : Chairs)
            {
                TArray<int32> Option = TableUnits;
                if (TakeOfModel(*C, N, Option)) Add(Option);
            }
            // the chairs of the room as they are
            TArray<int32> Option = TableUnits;
            int32 Need = N;
            for (const FModelGroup &M : Models)
                if (M.Cat == EC::Chair) for (const int32 U : M.Existing) if (Need > 0) Option.Add(U), --Need;
            if (Need == 0) Add(Option);
            if (N == 0) Add(TableUnits);
        };
        if (Width > 0) WithTable({}, Width);
        else
            for (const FModelGroup *T : Tables)
            {
                TArray<int32> TableUnits;
                TakeOfModel(*T, 1, TableUnits);
                if (TableUnits.Num() == 1) WithTable(TableUnits, Units[TableUnits[0]].S.W);
            }
        return Out;
    }
    const int32 Min = FMath::Max(0, Slot.Min - InSlot), Max = FMath::Max(0, Slot.Max - InSlot);
    for (int32 Count = Min; Count <= Max; ++Count)
    {
        if (Count == 0) { Add({}); continue; }
        int32 Taken = 0;
        for (const FModelGroup &G : Models)
        {
            if (Taken++ >= TopModels) break;
            TArray<int32> Option;
            if (TakeOfModel(G, Count, Option)) Add(Option);
        }
        // what is there, whichever models
        TArray<int32> Existing;
        for (const FModelGroup &G : Models) for (const int32 U : G.Existing) if (Existing.Num() < Count) Existing.Add(U);
        if (Existing.Num() == Count) Add(Existing);
        // two different models (two shelves, two armchairs): the best two
        if (Count == 2 && Models.Num() >= 2)
        {
            TArray<int32> Two;
            TakeOfModel(Models[0], 1, Two);
            TakeOfModel(Models[1], 1, Two);
            if (Two.Num() == 2) Add(Two);
        }
    }
    return Out;
}

TArray<const FSetUnit *> FSelector::SetOf(const FCombo &C) const
{
    TArray<const FSetUnit *> Out;
    for (const int32 K : Kept) Out.Add(&Units[K].S);
    for (const int32 U : C.Units) Out.Add(&Units[U].S);
    return Out;
}

// The scene with the set's pieces: the groups that do not stay gone, the added pieces (at the room's centre until they are placed), a TV on
// each board that has none.
void FSelector::Realise(const FCombo &C, FEvaluated &E, FScene &Hyp) const
{
    Hyp = Scene;
    TSet<int32> In;
    for (const int32 K : Kept) In.Add(K);
    for (const int32 U : C.Units) In.Add(U);
    TSet<FGuid> Gone;
    for (int32 U = 0; U < NumExisting; ++U)
        if (Units[U].bMovable && !In.Contains(U))
            for (const FGuid &Id : Units[U].Members) Gone.Add(Id), E.RemovedIds.Add(Id);
    Hyp.Items.RemoveAll([&](const FItem &I) { return Gone.Contains(I.Id); });
    const FString Key = C.Key();
    const uint32 H1 = FCrc::StrCrc32(*Key), H2 = FCrc::StrCrc32(*(Key + TEXT("#")));
    int32 Serial = 0;
    FVector2D Centre(0, 0);
    for (const FVector2D &P : Room.Polygon) Centre += P;
    Centre /= FMath::Max(1, Room.Polygon.Num());
    const auto AddAsset = [&](const FAsset &A) {
        if (!Hyp.Asset(A.Id)) { Hyp.Assets.Add(A); E.NewAssets.Add(A); }
    };
    for (const int32 U : C.Units)
    {
        if (Units[U].bExisting) continue;
        FItem N;
        N.Id = FGuid(H1, H2, uint32(++Serial), 0x5E1EC7);
        N.RoomId = Room.Id;
        N.AssetId = Units[U].AssetId;
        N.X = Centre.X, N.Z = Centre.Y, N.Yaw = 0;
        AddAsset(*Units[U].Asset);
        Hyp.Items.Add(N);
        E.Added.Add(N);
        E.AddedNames.Add(Units[U].S.Name);
    }
    // a TV on each TV board that has none (on a locked board too: the TV is then fixed with it)
    if (!TvAssets.IsEmpty())
    {
        const TArray<FItem> Boards = Hyp.Items;
        for (const FItem &B : Boards)
        {
            const FAsset *BA = Hyp.Asset(B.AssetId);
            const FFurnitureProfile *BP = BA && Profiles ? Profiles->Find(BA->Id, BA->ManifestHash) : nullptr;
            if (!BP || BP->Category != EC::TvBoard || B.RoomId != Room.Id || B.BaseHeight > 0) continue;
            bool bHas = false;
            for (const FItem &Up : Hyp.Items)
            {
                const FAsset *UA = Hyp.Asset(Up.AssetId);
                const FFurnitureProfile *UP = UA && Profiles ? Profiles->Find(UA->Id, UA->ManifestHash) : nullptr;
                bHas |= UP && UP->Category == EC::Tv && Up.RoomId == B.RoomId && Up.BaseHeight > 0 && FurnitureSupports(Hyp, B, Up, *UA);
            }
            if (bHas) continue;
            for (const FAsset *TA : TvAssets)
            {
                const FFurnitureProfile *TP = Profiles ? Profiles->Find(TA->Id, TA->ManifestHash) : nullptr;
                FItem Tv;
                Tv.Id = FGuid(H1, H2, uint32(++Serial), 0x7E1E);
                Tv.RoomId = B.RoomId;
                Tv.AssetId = TA->Id;
                Tv.X = B.X, Tv.Z = B.Z;
                Tv.BaseHeight = B.BaseHeight + BA->Size.Z;
                const bool bBoardFront = BP->bFrontPositiveY, bTvFront = TP ? TP->bFrontPositiveY : !TA->Id.StartsWith(TEXT("text-"));
                Tv.Yaw = B.Yaw + (bBoardFront == bTvFront ? 0.0 : UE_DOUBLE_PI);
                const bool bHad = Hyp.Asset(TA->Id) != nullptr;
                if (!bHad) Hyp.Assets.Add(*TA);
                if (!FurnitureSupports(Hyp, B, Tv, *TA)) // too wide for this board: try the next TV
                {
                    if (!bHad) Hyp.Assets.Pop();
                    continue;
                }
                if (!bHad) E.NewAssets.Add(*TA);
                Hyp.Items.Add(Tv);
                E.Added.Add(Tv);
                E.AddedNames.Add(ShortName(*TA));
                break;
            }
        }
    }
}

bool FSelector::Arrange(FEvaluated &E, int32 Restarts, int32 Iterations, bool bLights, bool bFinal)
{
    // ADR-044 15.2 (6): a chair needs a table or desk to face. When the set has none, the room's own chairs go (the user's "必ず使う" ones stay).
    {
        bool bTable = false;
        for (int32 K = 0; K < Units.Num(); ++K)
        {
            const bool bIn = K < NumExisting ? (!Units[K].bMovable || Kept.Contains(K) || E.Combo.Units.Contains(K)) : E.Combo.Units.Contains(K);
            bTable |= bIn && (Units[K].Cat() == EC::DiningTable || Units[K].Cat() == EC::Desk);
        }
        if (!bTable)
            for (int32 I = E.Combo.Units.Num() - 1; I >= 0; --I)
            {
                const int32 U = E.Combo.Units[I];
                if (Units[U].Cat() != EC::Chair || Units[U].Choice == EUseChoice::Must) continue;
                if (Units[U].bExisting) E.Combo.Dropped.Add(U, TEXT("使うテーブルがない：椅子は、向かうテーブルか机がないと使えません"));
                E.Combo.Units.RemoveAt(I);
            }
    }
    FScene Hyp;
    FEvaluated Fresh;
    Realise(E.Combo, Fresh, Hyp);
    E.Added = Fresh.Added;
    E.AddedNames = Fresh.AddedNames;
    E.RemovedIds = Fresh.RemovedIds;
    E.NewAssets = Fresh.NewAssets;
    FArrangeOptions O = Opt.Arrange;
    O.Plans = 1;
    O.bLights = bLights;
    if (Restarts > 0) O.Restarts = Restarts;
    if (Iterations > 0) O.Iterations = Iterations;
    O.Engine = bFinal && bComposed ? EArrangeEngine::Composed : EArrangeEngine::Classic;
    O.bStyleSelect = true;
    O.StyleTarget = StyleTarget;
    if (O.Engine == EArrangeEngine::Composed) O.StopAtSeconds = Started + Opt.TimeBudgetSeconds * 0.95; // the seeds and a fill-in stay inside the budget
    const FArrangeResult R = ArrangeRoom(Hyp, Room.Id, Profiles, Settings, O);
    E.bOk = R.bOk && !R.Plans.IsEmpty();
    if (!E.bOk) { LastWhy = R.Message + TEXT(" | ") + R.Diagnostics; return false; }
    E.Plan = R.Plans[0];
    E.Notes = R.Notes;
    if (bComposed && E.Plan.Style < 0) JudgePlanStyle(Hyp, Room, Profiles, true, StyleTarget, E.Plan); // a plan of the short search
    return true;
}

// Give up the piece of the set that matters least (the largest one that is not required) and say why.
void FSelector::Repair(FCombo &C, const TCHAR *Why, bool bAllowRequired) const
{
    int32 Pick = INDEX_NONE;
    double Area = -1;
    for (int32 K = 0; K < C.Units.Num(); ++K)
    {
        const FUnit &U = Units[C.Units[K]];
        if (Forced.ContainsByPredicate([&](const TArray<int32> &F) { return F.Contains(C.Units[K]); })) continue;
        const int32 S = SlotOfCat(U.Cat());
        int32 Same = 0;
        for (const int32 O : C.Units) Same += S != INDEX_NONE && Slots[S].Cats.Contains(Units[O].Cat());
        if (!bAllowRequired && S != INDEX_NONE && Same + Fixed[S].Num() <= Slots[S].Min) continue; // the slot would be left short (unless nothing else is left to give up)
        if (U.S.Area() > Area) Area = U.S.Area(), Pick = K;
    }
    if (Pick == INDEX_NONE) return;
    if (Units[C.Units[Pick]].bExisting) C.Dropped.Add(C.Units[Pick], Why);
    C.Units.RemoveAt(Pick);
}

FString FSelector::RemovalReason(int32 UnitIndex, const FCombo &C) const
{
    const FUnit &U = Units[UnitIndex];
    if (U.Choice == EUseChoice::Never) return TEXT("使わない：「使わない」の指定です");
    if (const FString *Why = C.Dropped.Find(UnitIndex)) return *Why;
    const int32 S = SlotOfCat(U.Cat());
    if (S == INDEX_NONE) return TEXT("枠を超える：") + RoomUseName(Use) + TEXT("の枠に、この種類（") + CategoryJa(U.Cat()) + TEXT("）はありません");
    const FSlot &Slot = Slots[S];
    TArray<EC> Chosen; // categories of the slot that are in the room afterwards
    for (const int32 K : Kept) if (Slot.Cats.Contains(Units[K].Cat())) Chosen.Add(Units[K].Cat());
    for (const int32 K : C.Units) if (Slot.Cats.Contains(Units[K].Cat())) Chosen.Add(Units[K].Cat());
    int32 Same = 0, ExistingSame = 0;
    for (const EC K : Chosen) Same += K == U.Cat();
    for (int32 K = 0; K < NumExisting; ++K) ExistingSame += Units[K].bMovable && Units[K].Cat() == U.Cat() && Units[K].Choice != EUseChoice::Never;
    if (Slot.Cats.Num() > 1 && Same == 0 && !Chosen.IsEmpty() && !Slot.bDining)
        return TEXT("役割が重なる：同じ役割の") + CategoryJa(Chosen[0]) + TEXT("があります");
    if (Same > 0 && Same >= ExistingSame) return TEXT("色が合わない：全体の色と素材に合う別の") + CategoryJa(U.Cat()) + TEXT("にしました");
    if (Slot.bDining) return U.Cat() == EC::DiningTable ? FString(TEXT("枠を超える：ダイニングテーブルは1点までです")) : FString(TEXT("枠を超える：椅子は、テーブルの幅に合う数までです"));
    if (Chosen.IsEmpty() && Slot.Min == 0) return TEXT("色が合わない：置かないほうが全体の色と素材に合います（") + Slot.Name + TEXT("）");
    return FString::Printf(TEXT("枠を超える：%sは%d点までです"), *Slot.Name, Slot.Max);
}

FArrangePlan FSelector::Assemble(const FEvaluated &E, ESetType Type) const
{
    FArrangePlan P = E.Plan;
    P.bSelect = true;
    P.Type = Type;
    P.TypeName = SetTypeName(Type);
    P.Poses.Reset();
    P.AddedItems.Reset();
    P.AddedNames = E.AddedNames;
    TSet<FGuid> AddedIds;
    for (const FItem &A : E.Added) AddedIds.Add(A.Id);
    for (const FItem &Pose : E.Plan.Poses)
        if (!AddedIds.Contains(Pose.Id)) P.Poses.Add(Pose);
    // the added pieces in the order of E.Added (the names go with them), at the places the arrangement gave them
    for (const FItem &A : E.Added)
    {
        const FItem *Placed = E.Plan.Poses.FindByPredicate([&](const FItem &I) { return I.Id == A.Id; });
        P.AddedItems.Add(Placed ? *Placed : A);
    }
    P.AddedAssets = E.NewAssets;
    P.RemovedItemIds = E.RemovedIds;
    P.Removed.Reset();
    TSet<int32> In;
    for (const int32 K : Kept) In.Add(K);
    for (const int32 U : E.Combo.Units) In.Add(U);
    for (int32 U = 0; U < NumExisting; ++U)
    {
        if (!Units[U].bMovable || In.Contains(U)) continue;
        for (int32 K = 0; K < Units[U].Members.Num(); ++K)
        {
            const FItem *It = Scene.Items.FindByPredicate([&](const FItem &I) { return I.Id == Units[U].Members[K]; });
            const FAsset *A = It ? Scene.Asset(It->AssetId) : nullptr;
            FRemovedItem R;
            R.ItemId = Units[U].Members[K];
            R.Name = A ? ShortName(*A) : FString();
            R.Reason = K == 0 ? RemovalReason(U, E.Combo) : FString(TEXT("載っている台を外す：台と一緒に外します"));
            P.Removed.Add(R);
        }
    }
    // the set rules of the type, in place of the "このモードでは変わりません" rows
    FRuleScore Rows[NumSetRules];
    SetPoints(E.Eval, Type, Settings, Rows);
    P.Features = E.Eval.Feat;
    for (int32 K = 0; K < NumSetRules; ++K)
    {
        FRuleScore *Slot = P.Breakdown.FindByPredicate([&](const FRuleScore &S) { return S.Key == Rows[K].Key; });
        if (!Slot) continue;
        P.Total -= Slot->Points;
        *Slot = Rows[K];
        P.Total += Slot->Points;
    }
    RescorePlanStyle(P, true); // the learned taste (T) is one of the rows just replaced
    if (P.Engine != TEXT("composed")) P.Reason = ArrangementReason(P); // a composed plan keeps the reason that names its layout type
    return P;
}

// The present arrangement scored the way the plans are: the placement rules (from stage 2) and the set rules of the present set.
FArrangePlan FSelector::CurrentPlan(const FArrangeResult &Stage2) const
{
    FArrangePlan P = Stage2.Current;
    if (P.Breakdown.IsEmpty())
        for (const FArrangementRuleInfo &Info : ArrangementRuleInfos())
        {
            FRuleScore S;
            S.Key = Info.Key;
            S.State = Settings.IsOn(Info.Key) ? ERuleState::Unchanged : ERuleState::Off;
            P.Breakdown.Add(S);
        }
    TArray<FSetUnit> Present;
    for (const FItem &I : Scene.Items)
    {
        if (I.RoomId != Room.Id || I.BaseHeight > 0) continue;
        const FAsset *A = Scene.Asset(I.AssetId);
        if (A) Present.Add(MakeSetUnit(*A, Profiles ? Profiles->Find(A->Id, A->ManifestHash) : nullptr));
    }
    TArray<const FSetUnit *> Ptrs;
    for (const FSetUnit &U : Present) Ptrs.Add(&U);
    FSetEval Eval;
    EvalSet(Ptrs, Ctx, Eval, Settings, TasteBase.IsEmpty() ? nullptr : &TasteBase);
    FRuleScore Rows[NumSetRules];
    SetPoints(Eval, ESetType::None, Settings, Rows);
    P.Features = Eval.Feat;
    for (int32 K = 0; K < NumSetRules; ++K)
        if (FRuleScore *Slot = P.Breakdown.FindByPredicate([&](const FRuleScore &S) { return S.Key == Rows[K].Key; }))
        {
            P.Total -= Slot->Points;
            *Slot = Rows[K];
            P.Total += Slot->Points;
        }
    P.bSelect = true;
    P.Reason = ArrangementReason(P);
    if (bComposed) JudgePlanStyle(Scene, Room, Profiles, true, StyleTarget, P);
    return P;
}

FArrangeResult FSelector::Run()
{
    Result.bSelect = true;
    FString Why;
    if (!InspectArrangeGroups(Scene, Room.Id, Profiles, Settings, Groups, Why))
    {
        Result.Message = Why;
        return Result;
    }
    Use = Opt.bUseGiven ? Opt.Use : InferRoomUse(Scene, Room.Id, Profiles);
    Result.Use = Use;
    bComposed = Opt.Arrange.Engine == EArrangeEngine::Composed;
    if (bComposed) StyleTarget = StyleTargetOf(MakeStyleScene(Scene, Room, Profiles));
    Result.bUseInferred = !Opt.bUseGiven;
    Ctx = MakeCtx(Room);
    BuildUnits();
    for (const FUnit &U : Units)
    {
        Ctx.bPlantAvailable |= U.Cat() == EC::Plant && U.Choice != EUseChoice::Never && (!U.bExisting || U.bMovable);
        Ctx.bRoundAvailable |= U.S.bRound && U.Choice != EUseChoice::Never && (!U.bExisting || U.bMovable);
    }
    BuildSlots();
    for (int32 U = 0; U < NumExisting; ++U)
        if (Units[U].bMovable) Result.MovableItemIds.Add(Units[U].ItemId);
    for (const FArrangeGroupInfo &G : Groups)
        if (!G.bMovable) Result.FixedItemCount += G.MemberIds.Num();

    // The present arrangement, scored the way the plans are (only its score is needed, so the search is as short as it can be).
    {
        FArrangeOptions Quick = Opt.Arrange;
        Quick.Restarts = 1, Quick.Iterations = 8, Quick.Plans = 1;
        Quick.Engine = EArrangeEngine::Classic; // only the score of the present arrangement is needed
        const FArrangeResult Stage2 = ArrangeRoom(Scene, Room.Id, Profiles, Settings, Quick);
        Result.bCurrentValid = Stage2.bOk ? Stage2.bCurrentValid : true;
        Result.Notes = Stage2.Notes;
        Stage2Of = Stage2;
        Result.Current = CurrentPlan(Stage2);
    }

    // "必ず使う" that cannot all be in the room: no plan, the names are shown
    for (int32 S = 0; S < Slots.Num(); ++S)
    {
        if (Slots[S].bDining) continue; // open-ended (one table, two to six chairs): found out by the arrangement below
        for (int32 K = FMath::Max(Slots[S].Max - Fixed[S].Num(), 0); K < Forced[S].Num(); ++K) Result.UnfitMust.AddUnique(Units[Forced[S][K]].S.Name);
    }
    if (!Result.UnfitMust.IsEmpty())
    {
        Result.bOk = true;
        Result.Message = TEXT("「必ず使う」の家具が全部は入りません: ") + FString::Join(Result.UnfitMust, TEXT("、"));
        return Result;
    }

    // The slots: every way of filling each; the sets are their combinations.
    TArray<TArray<TArray<int32>>> Options;
    for (int32 S = 0; S < Slots.Num(); ++S)
    {
        TArray<TArray<int32>> O = OptionsFor(S);
        if (O.IsEmpty())
        {
            O.Add(Forced[S]);
            if (Slots[S].Min > Fixed[S].Num() + Forced[S].Num())
                Result.SlotNotes.Add(Slots[S].Name + TEXT("の候補がありません（「") + RoomUseName(Use) + TEXT("」に必要です）"));
        }
        Options.Add(O);
    }
    double Total = 1;
    for (const auto &O : Options) Total *= FMath::Max(1, O.Num());
    TArray<FCombo> Combos;
    TSet<FString> Seen;
    const auto Consider = [&](const TArray<int32> &Pick) {
        FCombo C;
        for (int32 S = 0; S < Slots.Num(); ++S) C.Units.Append(Options[S][Pick[S]]);
        C.Units.Sort();
        // the floor: furniture above a third of it is given up, the largest optional piece first
        for (int32 Round = 0; Round < 6 && Settings.IsOn(TEXT("floor_third")); ++Round)
        {
            double Area = 0;
            for (const int32 K : Kept) Area += Units[K].S.Area();
            for (const int32 U : C.Units) Area += Units[U].S.Area();
            if (Area <= Ctx.FloorArea / 3.0) break;
            const int32 Before = C.Units.Num();
            Repair(C, TEXT("床の1/3を超える：家具が床の1/3を超えるため"));
            if (C.Units.Num() == Before) break;
        }
        const FString Key = C.Key();
        if (Seen.Contains(Key)) return;
        Seen.Add(Key);
        Combos.Add(C);
    };
    FRng Rng(Opt.Arrange.Seed, 0x7777ull, true); // selector stream, preserved bit-exactly (see DeterministicRng.h)
    TArray<int32> Pick;
    Pick.Init(0, Slots.Num());
    if (Total <= MaxCombos)
    {
        for (;;) // every combination (an odometer over the options of the slots)
        {
            Consider(Pick);
            int32 S = 0;
            for (; S < Pick.Num(); ++S)
            {
                if (++Pick[S] < Options[S].Num()) break;
                Pick[S] = 0;
            }
            if (S == Pick.Num()) break;
        }
    }
    else
    {
        Consider(Pick); // the first option of each slot (the best by fit)
        for (int32 N = 0; N < MaxCombos * 3 && Combos.Num() < MaxCombos; ++N)
        {
            for (int32 S = 0; S < Pick.Num(); ++S) Pick[S] = Rng.I(Options[S].Num());
            Consider(Pick);
        }
    }
    Result.Diagnostics = FString::Printf(TEXT("use %s, slots %d, sets %d of %d"), *RoomUseName(Use), Slots.Num(), Combos.Num(), int32(Total));
    // Section 14: the baseline of the learned look rule is the mean of the candidate sets, so the rule only ranks the sets against each other
    if (Settings.HasTaste() && !Combos.IsEmpty())
    {
        TasteBase.Init(0.0, TasteFeatureNames().Num());
        for (const FCombo &C : Combos)
        {
            const TArray<double> F = SetFeatures(SetOf(C), Ctx);
            for (int32 I = 0; I < F.Num(); ++I) TasteBase[I] += F[I] / Combos.Num();
        }
        Result.Current = CurrentPlan(Stage2Of);
    }

    // Score the sets by the set rules, for each type
    struct FScored { int32 Index; FSetEval Eval; double Pts[4]; };
    TArray<FScored> Scored;
    for (int32 I = 0; I < Combos.Num(); ++I)
    {
        FScored S;
        S.Index = I;
        EvalSet(SetOf(Combos[I]), Ctx, S.Eval, Settings, TasteBase.IsEmpty() ? nullptr : &TasteBase);
        for (int32 T = 0; T < 4; ++T) S.Pts[T] = SetPoints(S.Eval, ESetType(T), Settings, nullptr);
        Scored.Add(S);
    }
    const auto Best = [&](const FScored &S) {
        double B = S.Pts[0];
        bool bAny = false;
        for (int32 T = 1; T < 4; ++T)
            if (S.Eval.bFits[T]) { B = bAny ? FMath::Max(B, S.Pts[T]) : S.Pts[T]; bAny = true; }
        return B;
    };
    // The sets that are arranged: the best of each type, and the best of all
    TArray<int32> Chosen;
    const auto TakeBest = [&](TFunctionRef<bool(const FScored &)> Pred, TFunctionRef<double(const FScored &)> Score, int32 N) {
        TArray<const FScored *> Cands;
        for (const FScored &S : Scored) if (Pred(S)) Cands.Add(&S);
        Cands.Sort([&](const FScored &A, const FScored &B) { const double SA = Score(A), SB = Score(B); return SA == SB ? A.Index < B.Index : SA > SB; });
        for (int32 K = 0; K < Cands.Num() && N > 0; ++K)
            if (!Chosen.Contains(Cands[K]->Index)) { Chosen.Add(Cands[K]->Index); --N; }
    };
    for (int32 Round = 0; Round < 2; ++Round)
    {
        for (int32 T = 1; T < 4; ++T)
            TakeBest([T](const FScored &S) { return S.Eval.bFits[T]; }, [T](const FScored &S) { return S.Pts[T]; }, 1);
        TakeBest([](const FScored &) { return true; }, Best, 1);
    }
    TakeBest([](const FScored &) { return true; }, Best, MaxArranged);
    while (Chosen.Num() > MaxArranged) Chosen.Pop();

    // Arrange them (a short search each), keeping the ones that can be arranged under section 3
    const int32 N = FMath::Max(1, Result.MovableItemIds.Num() + 3);
    const int32 QuickIter = FMath::Clamp(450 * N, 1500, 4500);
    TArray<FEvaluated> Done;
    int32 Tried = 0;
    for (const int32 Ci : Chosen)
    {
        if (Tried >= 4 && Elapsed() > Opt.TimeBudgetSeconds * 0.5) break;
        ++Tried;
        FEvaluated E;
        E.Combo = Combos[Ci];
        for (int32 Attempt = 0; Attempt < 4; ++Attempt)
        {
            E.Added.Reset(), E.AddedNames.Reset(), E.RemovedIds.Reset(), E.NewAssets.Reset();
            if (Arrange(E, 2, QuickIter, Opt.Arrange.bLights)) break;
            E.Added.Reset(), E.AddedNames.Reset(), E.RemovedIds.Reset(), E.NewAssets.Reset();
            if (Elapsed() < Opt.TimeBudgetSeconds * 0.6 && Arrange(E, 0, 0, Opt.Arrange.bLights)) break; // the full search of the "今ある家具" mode
            const int32 Before = E.Combo.Units.Num();
            Repair(E.Combo, TEXT("通路や窓をふさぐ：置くと通り道や窓をふさぐため"));
            if (E.Combo.Units.Num() == Before) Repair(E.Combo, TEXT("通路や窓をふさぐ：置くと通り道や窓をふさぐため"), true); // a required piece that does not fit the room goes too
            if (E.Combo.Units.Num() == Before) break;
        }
        if (!E.bOk) continue;
        EvalSet(SetOf(E.Combo), Ctx, E.Eval, Settings, TasteBase.IsEmpty() ? nullptr : &TasteBase);
        for (int32 T = 0; T < 4; ++T) E.SetPts[T] = SetPoints(E.Eval, ESetType(T), Settings, nullptr);
        for (int32 S = 0; S < Slots.Num(); ++S) // a required slot that the room could not hold
        {
            int32 Count = Fixed[S].Num();
            for (const int32 U : E.Combo.Units) Count += Slots[S].Cats.Contains(Units[U].Cat());
            const FString Note = Slots[S].Name + TEXT("は部屋に入らないため、案に含めていません");
            if (!Slots[S].bDining && Count < Slots[S].Min && !Result.SlotNotes.Contains(Note) && !Options[S].IsEmpty() && Options[S][0].Num() >= Slots[S].Min) Result.SlotNotes.Add(Note);
        }
        bool bDup = false;
        for (const FEvaluated &D : Done) bDup |= D.Combo.Key() == E.Combo.Key();
        if (!bDup) Done.Add(MoveTemp(E));
    }
    Result.Diagnostics += FString::Printf(TEXT(", arranged %d of %d, %.2f s"), Done.Num(), Chosen.Num(), Elapsed());
    if (Done.IsEmpty())
    {
        Result.Diagnostics += TEXT(" | last refusal: ") + LastWhy;
        // maybe the "必ず使う" pieces themselves do not fit: say which
        TArray<int32> Order;
        for (const TArray<int32> &F : Forced) Order.Append(F);
        Order.Sort([&](int32 A, int32 B) { return Units[A].S.Area() > Units[B].S.Area(); });
        FCombo Grow;
        for (const int32 U : Order)
        {
            FEvaluated T;
            T.Combo = Grow;
            T.Combo.Units.Add(U);
            T.Combo.Units.Sort();
            if (Arrange(T, 2, QuickIter, false)) Grow = T.Combo;
            else Result.UnfitMust.AddUnique(Units[U].S.Name);
        }
        Result.bOk = true;
        Result.Message = Result.UnfitMust.IsEmpty() ? FString(TEXT("必ず守る条件を満たす家具の組み合わせが見つかりませんでした"))
                                                    : TEXT("「必ず使う」の家具が全部は入りません: ") + FString::Join(Result.UnfitMust, TEXT("、"));
        return Result;
    }

    // One plan per type where a set fits; the types that no set fits are filled with the best of what is left (labelled by the type it fits, if any)
    struct FPicked { int32 Done; ESetType Type; };
    TArray<FPicked> Picks;
    const auto Final = [&](const FEvaluated &E, ESetType T) { return E.Plan.Total + E.SetPts[int32(T)] + LookPoints(E.Plan); };
    for (const ESetType T : {ESetType::Align, ESetType::OneOff, ESetType::Mix})
    {
        int32 Top = INDEX_NONE;
        for (int32 I = 0; I < Done.Num(); ++I)
        {
            if (!Done[I].Eval.bFits[int32(T)] || Picks.ContainsByPredicate([&](const FPicked &P) { return P.Done == I; })) continue;
            if (Top == INDEX_NONE || Final(Done[I], T) > Final(Done[Top], T)) Top = I;
        }
        if (Top != INDEX_NONE) Picks.Add({Top, T});
    }
    while (Picks.Num() < 3)
    {
        int32 Top = INDEX_NONE;
        ESetType TopType = ESetType::None;
        double TopScore = -1e18;
        for (int32 I = 0; I < Done.Num(); ++I)
        {
            if (Picks.ContainsByPredicate([&](const FPicked &P) { return P.Done == I; })) continue;
            ESetType T = ESetType::None;
            double Score = Final(Done[I], ESetType::None);
            for (const ESetType X : {ESetType::Align, ESetType::OneOff, ESetType::Mix})
                if (Done[I].Eval.bFits[int32(X)] && Final(Done[I], X) > Score) Score = Final(Done[I], X), T = X;
            if (Score > TopScore) TopScore = Score, Top = I, TopType = T;
        }
        if (Top == INDEX_NONE) break;
        Picks.Add({Top, TopType});
    }

    // The picked sets once more with a longer search (the same sets, so only the places can get better). ADR-046: the composed planner, whose
    // plan is taken when it ranks (J) at least as high as the plan of the short search.
    for (const FPicked &P : Picks)
    {
        if (Elapsed() > Opt.TimeBudgetSeconds * 0.85) break;
        FEvaluated Again;
        Again.Combo = Done[P.Done].Combo;
        if (Arrange(Again, Opt.Arrange.Restarts > 0 ? 0 : 4, 0, Opt.Arrange.bLights, true) &&
            (bComposed ? Again.Plan.Rank >= Done[P.Done].Plan.Rank : Again.Plan.Total >= Done[P.Done].Plan.Total))
        {
            Again.Eval = Done[P.Done].Eval;
            for (int32 T = 0; T < 4; ++T) Again.SetPts[T] = Done[P.Done].SetPts[T];
            Done[P.Done] = Again;
        }
    }
    for (const FPicked &P : Picks) Result.Plans.Add(Assemble(Done[P.Done], P.Type));
    Result.Plans.Sort([&](const FArrangePlan &A, const FArrangePlan &B) { return A.Total + LookPoints(A) > B.Total + LookPoints(B); });
    Result.bOk = true;
    if (Result.Plans.Num() < 3) Result.Message = TEXT("互いに違う案が3つ見つかりませんでした");
    if (!Picks.IsEmpty()) Result.Notes = Done[Picks[0].Done].Notes;
    Result.Diagnostics += FString::Printf(TEXT(", total %.2f s"), Elapsed());
    return Result;
}
} // namespace

ERoomUse InferRoomUse(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles)
{
    int32 Beds = 0, Desks = 0, Dining = 0, Relax = 0;
    for (const FItem &I : Scene.Items)
    {
        if (I.RoomId != RoomId || I.BaseHeight > 0) continue;
        const FAsset *A = Scene.Asset(I.AssetId);
        const FFurnitureProfile *P = A && Profiles ? Profiles->Find(A->Id, A->ManifestHash) : nullptr;
        if (!P) continue;
        Beds += P->Category == EC::Bed;
        Desks += P->Category == EC::Desk;
        Dining += P->Category == EC::DiningTable;
        Relax += P->Category == EC::Sofa || P->Category == EC::Armchair;
    }
    if (Beds > 0) return ERoomUse::Bedroom;
    if (Desks > 0 && Relax == 0) return ERoomUse::Work;
    if (Dining > 0 && Relax > 0) return ERoomUse::LivingDining;
    if (Dining > 0) return ERoomUse::Dining;
    return ERoomUse::Living;
}

FArrangeResult SelectAndArrange(const FScene &Scene, const FGuid &RoomId, const FFurnitureProfiles *Profiles, const FArrangementSettings &Settings, const FSelectOptions &Options)
{
    FArrangeResult Result;
    Result.bSelect = true;
    const FRoom *Room = Scene.Room(RoomId);
    if (!Room) { Result.Message = TEXT("部屋が見つかりません"); return Result; }
    FSelector Selector(Scene, *Room, Profiles, Settings, Options);
    return Selector.Run();
}
} // namespace Yohaku
