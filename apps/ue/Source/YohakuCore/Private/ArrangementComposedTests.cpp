#include "Arrangement.h"
#include "ArrangementStyle.h"
#include "FurnitureSupport.h"
#include "HAL/PlatformTime.h"
#include "ArrangementTestSupport.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace Yohaku;
using namespace Yohaku::ArrangementTestSupport;

// ADR-046: the composed planner (layout types fitted to the room, repaired to keep every condition, ranked by the look and the comfort gate), the
// two must-keep conditions it added, the search of ADR-044 filling in, the "家具も選ぶ" mode with the built-in sofa as a candidate, and the style
// metrics on small made-up rooms. Every name of this file is its own (a unity build puts it together with ArrangementTests.cpp and
// ArrangementSelectTests.cpp).
namespace
{
const TArray<FTestModel> &ComposedModels()
{
    static const TArray<FTestModel> M = {
        {TEXT("study-mv-cmp-sofa"), TEXT("sofa"), TEXT("either"), TEXT("+y"), 1800, 850, 800, TEXT("#6a7f98"), true, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-cmp-tvboard"), TEXT("tv_board"), TEXT("wall"), TEXT("+y"), 1400, 400, 450, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("text-cmp-tv"), TEXT("tv"), TEXT("either"), TEXT("-y"), 1000, 100, 600, TEXT("#202020"), false, TEXT(""), TEXT("plastic")},
        {TEXT("study-mv-cmp-coffee"), TEXT("coffee_table"), TEXT("free"), TEXT("+y"), 1000, 500, 400, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-dining"), TEXT("dining_table"), TEXT("free"), TEXT("+y"), 1200, 800, 720, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-chair"), TEXT("chair"), TEXT("free"), TEXT("+y"), 450, 450, 800, TEXT("#6a7f98"), true, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-cmp-cabinet"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 800, 400, 1800, TEXT("#d0d0d0"), false, TEXT("minimal"), TEXT("wood")},
        {TEXT("study-mv-cmp-shelf"), TEXT("open_shelf"), TEXT("wall"), TEXT("+y"), 800, 300, 1800, TEXT("#8a6a4a"), false, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-armchair"), TEXT("armchair"), TEXT("free"), TEXT("+y"), 800, 800, 800, TEXT("#a09080"), true, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-cmp-side"), TEXT("side_table"), TEXT("free"), TEXT("+y"), 400, 400, 500, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-rug"), TEXT("rug"), TEXT("free"), TEXT("+y"), 1600, 1200, 10, TEXT("#a09080"), false, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-cmp-bed"), TEXT("bed"), TEXT("wall"), TEXT("+y"), 1400, 2000, 500, TEXT("#a68550"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-single"), TEXT("bed"), TEXT("wall"), TEXT("+y"), 1000, 2000, 450, TEXT("#a68550"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-desk"), TEXT("desk"), TEXT("wall"), TEXT("+y"), 1000, 550, 720, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cmp-chest"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 800, 450, 1000, TEXT("#8a6a4a"), false, TEXT("natural"), TEXT("wood")},
    };
    return M;
}
const FTestModel &ComposedModel(const TCHAR *Id)
{
    for (const FTestModel &M : ComposedModels())
        if (FCString::Strcmp(M.Id, Id) == 0) return M;
    check(false);
    return ComposedModels()[0];
}
bool ComposedIsRug(const FString &AssetId) { return AssetId == TEXT("study-mv-cmp-rug"); }
bool ComposedIsSofa(const FString &AssetId) { return AssetId == TEXT("study-mv-cmp-sofa") || AssetId.StartsWith(TEXT("study-psf-")); }
bool ComposedNear(FAutomationTestBase &Test, const TCHAR *What, double Actual, double Expected, double Tolerance = 1e-6)
{
    return Test.TestTrue(FString::Printf(TEXT("%s (%.6f, expected %.6f)"), What, Actual, Expected), FMath::IsNearlyEqual(Actual, Expected, Tolerance));
}
// ADR-044 section 15: a chair may tuck under a dining table or a desk (Warnings() reports the overlap of their parts as a candidate)
bool ComposedTucks(const FString &A, const FString &B)
{
    const auto Top = [](const FString &Id) { return Id == TEXT("study-mv-cmp-dining") || Id == TEXT("study-mv-cmp-desk"); };
    return (A == TEXT("study-mv-cmp-chair") && Top(B)) || (B == TEXT("study-mv-cmp-chair") && Top(A));
}
bool ComposedInside(const TArray<FVector2D> &Poly, const FVector2D &P)
{
    bool In = false;
    for (int32 I = 0, J = Poly.Num() - 1; I < Poly.Num(); J = I++)
        if ((Poly[I].Y > P.Y) != (Poly[J].Y > P.Y) && P.X < (Poly[J].X - Poly[I].X) * (P.Y - Poly[I].Y) / (Poly[J].Y - Poly[I].Y) + Poly[I].X) In = !In;
    return In;
}
// The distance from a point of the room to the nearest wall face (walls are 100mm thick, centred on the outline).
double ComposedWallFaceDistance(const FRoom &Room, const FVector2D &P)
{
    double D = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Room.Polygon.Num(); ++I)
    {
        const FVector2D A = Room.Polygon[I], AB = Room.Polygon[(I + 1) % Room.Polygon.Num()] - A;
        const double T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / FMath::Max(AB.SizeSquared(), 1e-9), 0.0, 1.0);
        D = FMath::Min(D, (A + AB * T - P).Size());
    }
    return D - 50.0;
}
// ADR-046 section 4.2, written independently of the planner: the widest stretch of a window's width with nothing but a rug in it from the wall face
// to 900mm into the room (sampled every 10mm along the window and every 16mm into the room).
double ComposedExitWindowClear(const FScene &S, const FOpening &Window)
{
    const TArray<FWallSegment> Ws = Walls(S);
    const FWallSegment *W = Ws.FindByPredicate([&](const FWallSegment &X) { return X.Id == Window.WallId; });
    if (!W) return 0;
    const FVector2D T = (W->B - W->A).GetSafeNormal();
    FVector2D N(-T.Y, T.X);
    if (!PointInRoom(S.Rooms[0], (W->A + W->B) / 2 + N * 15, false)) N = -N;
    TArray<TArray<FVector2D>> Feet;
    for (const FItem &I : S.Items)
        if (const FAsset *A = S.Asset(I.AssetId))
            if (!ComposedIsRug(I.AssetId)) Feet.Add(Footprint(I, *A));
    double Best = 0, Run = 0;
    for (double U = 5; U < Window.Width; U += 10)
    {
        bool bFree = true;
        for (double V = 52; V <= 948 && bFree; V += 16)
        {
            const FVector2D P = W->A + T * (Window.Offset + U) + N * V;
            for (const TArray<FVector2D> &F : Feet)
                if (ComposedInside(F, P))
                {
                    bFree = false;
                    break;
                }
        }
        Run = bFree ? Run + 10 : 0;
        Best = FMath::Max(Best, Run);
    }
    return Best;
}
// The learned-taste part T of the rank, read from the plan's own rows (ADR-046 section 3.3: 0.1 x q of taste_learned, "家具も選ぶ" only)
double ComposedTasteOf(const FArrangePlan &P, bool bSelect)
{
    if (!bSelect) return 0;
    for (const FRuleScore &R : P.Breakdown)
        if (R.Key == TEXT("taste_learned") && R.State == ERuleState::Scored) return 0.1 * FMath::Clamp(R.Raw / 10.0, -1.0, 1.0);
    return 0;
}
FString ComposedDescribe(const FArrangePlan &P)
{
    FString Out = FString::Printf(TEXT("%s %s(%s) total %.1f S %.3f C %.3f J %.3f"), *P.Engine, *P.Layout, *P.LayoutName, P.Total, P.Style, P.Comfort, P.Rank);
    for (const FRemovedItem &R : P.Removed) Out += TEXT(" -") + R.Name;
    for (const FString &N : P.AddedNames) Out += TEXT(" +") + N;
    if (!P.Relaxed.IsEmpty()) Out += TEXT(" relaxed: ") + FString::Join(P.Relaxed, TEXT(", "));
    return Out + TEXT(" | ") + P.Reason;
}

struct FComposedRoom : FTestFixtureBase
{
    FGuid Locked, Board, Tv, Sofa;
    explicit FComposedRoom(double Width = 5000, double Depth = 4000)
    {
        ParseProfiles(ComposedModels(), true);
        if (Width == 5000 && Depth == 4000) return;
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {Width, 0}, {Width, Depth}, {0, Depth}};
        Shape.Room.Walls.SetNum(4); // a wall keeps its id only where two corners stay (RemapWalls): AddOpeningOn looks the wall up by its edge
        FString Error;
        check(Doc.Commit(Shape, Error));
    }
    FGuid Add(const TCHAR *ModelId, double X, double Z, double Yaw, double Base = 0, bool bLock = false)
    {
        return AddModel(ComposedModel(ModelId), X, Z, Yaw, Base, bLock);
    }
    // An opening on an edge of the outline (0: Z = 0, 1: X = Width, 2: Z = Depth, running towards X = 0, 3: X = 0); Offset is measured from the
    // start of that edge.
    FGuid AddOpeningOn(int32 Edge, FOpening Opening, double Offset)
    {
        FEdit E;
        E.Type = EEditType::Opening;
        E.Opening = Opening;
        E.Opening.WallId = Doc.Get().Rooms[0].Walls[Edge].Id;
        E.Opening.Offset = Offset;
        FString Error;
        check(Doc.Commit(E, Error));
        return E.Opening.Id;
    }
    // The living room of ArrangementTests.cpp with these models: scattered, a shelf locked to the east wall, a door and a window.
    void Living()
    {
        AddDoor();
        AddWindow();
        Sofa = Add(TEXT("study-mv-cmp-sofa"), 3300, 1200, 0);
        Board = Add(TEXT("study-mv-cmp-tvboard"), 1000, 1500, 1.2);
        Tv = Add(TEXT("text-cmp-tv"), 1000, 1500, 1.2 + UE_DOUBLE_PI, 450); // a text model faces local -Y: turned half way to face as its board
        Add(TEXT("study-mv-cmp-coffee"), 2500, 2500, 0.4);
        Add(TEXT("study-mv-cmp-dining"), 1500, 3200, 0);
        Add(TEXT("study-mv-cmp-chair"), 700, 3200, 1.0);
        Add(TEXT("study-mv-cmp-chair"), 2600, 3300, -2.0);
        Add(TEXT("study-mv-cmp-cabinet"), 4300, 3500, 0.3);
        Locked = Add(TEXT("study-mv-cmp-shelf"), 4800, 2000, 1.5707963267948966, 0, true);
    }
    FArrangeResult Arrange(FArrangeOptions Options) const
    {
        const FScene &Scene = Doc.Get();
        return ArrangeRoom(Scene, Scene.Rooms[0].Id, &Profiles, FArrangementSettings(), Options);
    }
};
FArrangeOptions ComposedOptions(uint32 Seed)
{
    FArrangeOptions O;
    O.Seed = Seed;
    O.Engine = EArrangeEngine::Composed;
    return O;
}

// The mean distance two plans move the pieces apart, as the planner measures it: over the base pieces for two composed plans (ADR-046 section 5.6),
// over every piece both hold when one of them came from the search that fills in (ADR-046 section 5.8).
double ComposedPlansApart(const FScene &Scene, const FArrangePlan &A, const FArrangePlan &B)
{
    const bool bBases = A.Engine == TEXT("composed") && B.Engine == TEXT("composed");
    double Sum = 0;
    int32 N = 0;
    for (const FItem &P : A.Poses)
    {
        const FItem *Q = B.Poses.FindByPredicate([&](const FItem &It) { return It.Id == P.Id; });
        if (!Q || (bBases && !Scene.Items.FindByPredicate([&](const FItem &It) { return It.Id == P.Id && It.BaseHeight == 0; }))) continue;
        Sum += FVector2D(P.X - Q->X, P.Z - Q->Z).Size(), ++N;
    }
    return N > 0 ? Sum / N : TNumericLimits<double>::Max();
}

// What every plan of the composed planner (and of the search that fills in) must hold, checked with the functions the rest of the application uses:
// the plan applies as one edit; every piece stays in the room; Warnings() reports no overlap, wall or door swing for a piece the plan moves or adds
// (a chair tucked under its table aside); the locked piece does not move; the breakdown adds up; the look is judged and J = S + 0.3 C + T. In the
// "今ある家具" mode also: the plans of one search stand 500mm apart on average and its composed plans pass its comfort gate (the small-room fallback
// puts the plans of two searches together: the relaxed ones and the strict ones are compared among themselves). "家具も選ぶ" arranges each set by
// itself, so neither holds between its plans.
void ExpectComposedPlans(FAutomationTestBase &Test, const FComposedRoom &F, const FArrangeResult &R, const TCHAR *Where, bool bSelect = false)
{
    const FScene &Scene = F.Doc.Get();
    const auto RunOf = [](const FArrangePlan &P) { return FString::Join(P.Relaxed, TEXT("|")); };
    const bool bSmallRoom = RoomFloorAreaM2(Scene.Rooms[0]) <= ArrangeSmallRoomM2;
    TMap<FString, double> BestC; // the best C of the composed plans of each search
    for (const FArrangePlan &P : R.Plans)
        if (P.Engine == TEXT("composed"))
        {
            double &Best = BestC.FindOrAdd(RunOf(P)); // C is never below 0
            Best = FMath::Max(Best, P.Comfort);
        }
    for (int32 I = 0; I < R.Plans.Num(); ++I)
    {
        const FArrangePlan &P = R.Plans[I];
        Test.AddInfo(FString::Printf(TEXT("%s plan %d: "), Where, I + 1) + ComposedDescribe(P));
        const bool bComposed = P.Engine == TEXT("composed");
        Test.TestTrue(FString::Printf(TEXT("%s plan %d: made by the composed planner or the search of ADR-044 (%s)"), Where, I + 1, *P.Engine),
                      bComposed || P.Engine == TEXT("classic"));
        FDocument Doc = F.Doc;
        FString Why;
        const bool bApplied = Doc.Commit(ArrangementEdit(P), Why);
        if (!Test.TestTrue(FString::Printf(TEXT("%s plan %d applies as one edit (%s)"), Where, I + 1, *Why), bApplied)) continue;
        const FScene &After = Doc.Get();
        TSet<FGuid> Moved;
        for (const FItem &It : P.Poses) Moved.Add(It.Id);
        for (const FItem &It : P.AddedItems) Moved.Add(It.Id);
        for (const FItem &It : After.Items)
        {
            const FAsset *A = After.Asset(It.AssetId);
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: %s stays inside the room"), Where, I + 1, *It.AssetId),
                          A && ContainsFootprint(*After.Room(It.RoomId), Footprint(It, *A)));
        }
        for (const FWarning &W : Warnings(After))
        {
            if (!Moved.Contains(W.First) && !Moved.Contains(W.Second)) continue;
            const FItem *A = After.Items.FindByPredicate([&](const FItem &It) { return It.Id == W.First; });
            const FItem *B = After.Items.FindByPredicate([&](const FItem &It) { return It.Id == W.Second; });
            if (A && B && ComposedTucks(A->AssetId, B->AssetId)) continue;
            Test.AddError(FString::Printf(TEXT("%s plan %d: %s (%s)"), Where, I + 1, *W.Message, A ? *A->AssetId : TEXT("?")));
        }
        if (F.Locked.IsValid())
        {
            const FItem *Before = Scene.Items.FindByPredicate([&](const FItem &It) { return It.Id == F.Locked; });
            const FItem *Now = After.Items.FindByPredicate([&](const FItem &It) { return It.Id == F.Locked; });
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: the locked shelf did not move by a millimetre"), Where, I + 1),
                          Before && Now && Before->X == Now->X && Before->Z == Now->Z && Before->Yaw == Now->Yaw);
        }
        if (F.Board.IsValid() && F.Tv.IsValid() && !P.RemovedItemIds.Contains(F.Board) && !P.RemovedItemIds.Contains(F.Tv))
        {
            const FItem *Board = After.Items.FindByPredicate([&](const FItem &It) { return It.Id == F.Board; });
            const FItem *Tv = After.Items.FindByPredicate([&](const FItem &It) { return It.Id == F.Tv; });
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: the TV still stands on its board"), Where, I + 1),
                          Board && Tv && FurnitureSupports(After, *Board, *Tv, *After.Asset(Tv->AssetId)));
        }
        double Sum = 0;
        for (const FRuleScore &S : P.Breakdown) Sum += S.Points;
        Test.TestTrue(FString::Printf(TEXT("%s plan %d: the breakdown adds up to the total"), Where, I + 1), FMath::IsNearlyEqual(Sum, P.Total, 1e-6));
        // the look (ADR-046 section 3)
        Test.TestTrue(FString::Printf(TEXT("%s plan %d: S and C are judged, between 0 and 1"), Where, I + 1),
                      P.Style >= 0 && P.Style <= 1 && P.Comfort >= 0 && P.Comfort <= 1);
        Test.TestTrue(FString::Printf(TEXT("%s plan %d: J = S + 0.3 C + T"), Where, I + 1),
                      FMath::IsNearlyEqual(P.Rank, P.Style + 0.3 * P.Comfort + ComposedTasteOf(P, bSelect), 1e-9));
        Test.TestEqual(FString::Printf(TEXT("%s plan %d: eleven metrics"), Where, I + 1), P.Metrics.Num(), StyleMetricCount);
        for (const double M : P.Metrics)
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: a metric is measured in 0..1 or marked as not measured"), Where, I + 1), M == -1.0 || (M >= 0 && M <= 1));
        Test.TestFalse(FString::Printf(TEXT("%s plan %d: a reason is given"), Where, I + 1), P.Reason.IsEmpty());
        // ADR-046 section 5.7: the type that is seen gives the first sentence of the reason ("<the sentence of the type>。<two metrics>。")
        if (!P.Layout.IsEmpty())
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: a layout type has its name"), Where, I + 1), !P.LayoutName.IsEmpty());
        if (bComposed && !P.Layout.IsEmpty())
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: the reason starts with the sentence of the type"), Where, I + 1),
                          P.Reason.Contains(TEXT("配置です。")) && P.Reason.EndsWith(TEXT("。")));
        // ADR-046 section 5.6: past the comfort gate max(0.6, best C - 0.15), in a room of 20 m2 or less best C - 0.15 alone (the best C of the
        // kept plans is no more than that of all candidates)
        if (bComposed && !bSelect)
            Test.TestTrue(FString::Printf(TEXT("%s plan %d: past the comfort gate (C %.3f)"), Where, I + 1, P.Comfort),
                          (bSmallRoom || P.Comfort >= 0.6 - 1e-9) && P.Comfort >= BestC.FindRef(RunOf(P)) - 0.15 - 1e-9);
    }
    if (bSelect) return;
    for (int32 A = 0; A < R.Plans.Num(); ++A)
        for (int32 B = A + 1; B < R.Plans.Num(); ++B)
        {
            if (RunOf(R.Plans[A]) != RunOf(R.Plans[B])) continue;
            const double Apart = ComposedPlansApart(Scene, R.Plans[A], R.Plans[B]);
            Test.TestTrue(FString::Printf(TEXT("%s: plans %d and %d stand 500mm apart on average (%.0f)"), Where, A + 1, B + 1, Apart), Apart >= 500 - 1e-6);
        }
}
// bComposedOnly: compare the plans of the composed planner alone (a search of ADR-044 that fills in may stop at a time limit)
bool ComposedSamePlans(const FArrangeResult &A, const FArrangeResult &B, bool bComposedOnly = false)
{
    TArray<const FArrangePlan *> Pa, Pb;
    for (const FArrangePlan &P : A.Plans)
        if (!bComposedOnly || P.Engine == TEXT("composed")) Pa.Add(&P);
    for (const FArrangePlan &P : B.Plans)
        if (!bComposedOnly || P.Engine == TEXT("composed")) Pb.Add(&P);
    if (Pa.Num() != Pb.Num()) return false;
    for (int32 I = 0; I < Pa.Num(); ++I)
    {
        const FArrangePlan &P = *Pa[I], &Q = *Pb[I];
        if (!(P.Poses == Q.Poses) || P.Engine != Q.Engine || P.Layout != Q.Layout || P.Rank != Q.Rank || P.Total != Q.Total) return false;
    }
    return true;
}

// ---- the style metrics on small made-up rooms (the cases of tools/test_style_metrics.py; the two compute the same numbers)
FStyleScene StyleRoomOf(double Width = 5000, double Depth = 4000)
{
    FStyleScene S;
    S.Polygon = {{0, 0}, {Width, 0}, {Width, Depth}, {0, Depth}};
    S.Built = {true, true, true, true};
    S.Height = 2400;
    FStyleOpening Door;
    Door.C = FVector2D(500, 0), Door.N = FVector2D(0, 1), Door.T = FVector2D(1, 0), Door.W = 800;
    S.Doors.Add(Door);
    return S;
}
FStyleItem StyleItemOf(EFurnitureCategory Cat, double X, double Z, double Yaw, double SX, double SY, double H, double Base = 0)
{
    FStyleItem I;
    I.Cat = Cat, I.C = FVector2D(X, Z), I.Yaw = Yaw, I.SX = SX, I.SY = SY, I.H = H, I.Base = Base;
    return I;
}
// A TV board on the far wall facing the room, a TV on it, a sofa facing it, a coffee table between them.
TArray<FStyleItem> StyleLivingOf(double SofaYaw = 0, double CoffeeX = 2500)
{
    using EC = EFurnitureCategory;
    return {StyleItemOf(EC::TvBoard, 2500, 3750, UE_DOUBLE_PI, 1600, 400, 450), StyleItemOf(EC::Tv, 2500, 3800, UE_DOUBLE_PI, 1200, 100, 700, 450),
            StyleItemOf(EC::Sofa, 2500, 1000, SofaYaw, 2000, 900, 800), StyleItemOf(EC::CoffeeTable, CoffeeX, 2000, 0, 1000, 500, 400)};
}
FStyleScore StyleScoreOf(const TArray<FStyleItem> &Items, bool bSelect = false, const FString &Target = FString(), FStyleScene Room = StyleRoomOf())
{
    Room.Items = Items;
    return ScoreStyle(Room, bSelect, Target, TArray<FRuleScore>());
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedLivingRoom, "Yohaku.Core.ArrangementComposed.LivingRoom",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedLivingRoom::RunTest(const FString &)
{
    FComposedRoom F;
    F.Living();
    const double T0 = FPlatformTime::Seconds();
    const FArrangeResult R = F.Arrange(ComposedOptions(7));
    const double Seconds = FPlatformTime::Seconds() - T0;
    AddInfo(FString::Printf(TEXT("%.2f s, %d evaluations | %s"), Seconds, R.Evaluations, *R.Diagnostics));
    TestTrue(TEXT("The planner runs"), R.bOk);
    TestEqual(TEXT("Three plans"), R.Plans.Num(), 3);
    TestTrue(TEXT("Within 5 seconds for a room of this size (ADR-046 section 5.8)"), Seconds <= 5.0);
    TestTrue(TEXT("The diagnostics say what the composed planner did"), R.Diagnostics.Contains(TEXT("composed: ")));
    ExpectComposedPlans(*this, F, R, TEXT("living room"));
    int32 Composed = 0;
    TSet<FString> Types;
    for (const FArrangePlan &P : R.Plans)
        if (P.Engine == TEXT("composed"))
        {
            ++Composed;
            if (P.Layout.IsEmpty()) continue;
            Types.Add(P.Layout);
            TestTrue(*FString::Printf(TEXT("A plan of a living room is of a living-room type (%s)"), *P.Layout), P.Layout.StartsWith(TEXT("L")));
        }
    TestEqual(TEXT("The composed planner gives all three plans of this room"), Composed, 3);
    TestTrue(*FString::Printf(TEXT("At least two layout types among the plans (ADR-046 section 5.6): %d"), Types.Num()), Types.Num() >= 2);
    for (int32 I = 1; I < R.Plans.Num(); ++I)
        if (R.Plans[I].Engine == TEXT("composed"))
            TestTrue(TEXT("The first plan ranks highest (J)"), R.Plans[0].Rank >= R.Plans[I].Rank - 1e-12);
    // the present arrangement is judged the same way (the screen compares the plans with it)
    TestTrue(TEXT("The present arrangement has a look too"), R.Current.Style >= 0 && R.Current.Style <= 1 && R.Current.Comfort >= 0);
    TestEqual(TEXT("The present arrangement has a row for each of the 34 rules"), R.Current.Breakdown.Num(), 34);
    TestEqual(TEXT("The locked shelf is the only fixed item"), R.FixedItemCount, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedBedroom, "Yohaku.Core.ArrangementComposed.Bedroom",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedBedroom::RunTest(const FString &)
{
    // a bedroom of 14.4 m2: the door on the south wall, a window on the north wall, a double bed turned in the middle of the room
    FComposedRoom F(4000, 3600);
    F.AddOpeningOn(0, DoorDefaults(EDoorType::Hinged), 500);
    FOpening Window = WindowDefaults(EWindowType::Generic);
    Window.Width = 1800, Window.Sill = 900, Window.Height = 1200;
    F.AddOpeningOn(2, Window, 1100); // X 1100..2900
    const FGuid Bed = F.Add(TEXT("study-mv-cmp-bed"), 2000, 1900, 0.3);
    F.Add(TEXT("study-mv-cmp-side"), 3300, 900, 0);
    F.Add(TEXT("study-mv-cmp-chest"), 800, 2700, 1.0);
    const FArrangeResult R = F.Arrange(ComposedOptions(4));
    AddInfo(R.Diagnostics);
    TestTrue(TEXT("Bedroom plans"), R.bOk && R.Plans.Num() >= 2);
    ExpectComposedPlans(*this, F, R, TEXT("bedroom"));
    const FRoom &Room = F.Doc.Get().Rooms[0];
    int32 Composed = 0;
    for (const FArrangePlan &P : R.Plans)
    {
        if (P.Engine != TEXT("composed")) continue;
        ++Composed;
        if (!P.Layout.IsEmpty()) TestTrue(*FString::Printf(TEXT("A plan of a bedroom is of a bedroom type (%s)"), *P.Layout), P.Layout.StartsWith(TEXT("B")));
        // independently: the head of the bed, or one of its long sides, is against a wall
        const FItem *It = P.Poses.FindByPredicate([&](const FItem &I) { return I.Id == Bed; });
        if (!TestTrue(TEXT("The bed is in the plan"), It != nullptr)) continue;
        const FVector2D C(It->X, It->Z), Front = FurnitureFront(*It, true), Side(Front.Y, -Front.X);
        const double Head = ComposedWallFaceDistance(Room, C - Front * 1000);
        const double Long = FMath::Min(ComposedWallFaceDistance(Room, C + Side * 700), ComposedWallFaceDistance(Room, C - Side * 700));
        TestTrue(*FString::Printf(TEXT("The bed stands against a wall, by its head or a long side (%.0f / %.0f mm)"), Head, Long), FMath::Min(Head, Long) <= 150);
    }
    TestTrue(TEXT("The composed planner gives the bedroom plans"), Composed >= 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedSmallRoom, "Yohaku.Core.ArrangementComposed.SmallRoom",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedSmallRoom::RunTest(const FString &)
{
    // A six-tatami room (2700 x 3600): a single bed, a desk with its chair, a chest of drawers. The golden layout, made by hand: the bed's head
    // against the north wall along the east wall, the desk against the west wall facing east with the chair in front of it, the chest against
    // the south wall beside the door's swing.
    const auto Build = [](FComposedRoom &F, bool bGolden) {
        F.AddOpeningOn(0, DoorDefaults(EDoorType::Hinged), 300); // X 300..1100, opening into the room
        FOpening Window = WindowDefaults(EWindowType::Generic);
        Window.Width = 1500, Window.Sill = 900, Window.Height = 1200;
        F.AddOpeningOn(2, Window, 600); // X 600..2100
        const double Pi = UE_DOUBLE_PI;
        if (bGolden)
        {
            F.Add(TEXT("study-mv-cmp-single"), 2149.5, 2549.5, Pi); // the head (local -Y) to the north wall face (Z 3550), the side to the east one (X 2650)
            F.Add(TEXT("study-mv-cmp-desk"), 325.5, 2400, Pi / 2);  // the back to the west wall face (X 50), facing +X
            F.Add(TEXT("study-mv-cmp-chair"), 835, 2400, -Pi / 2);  // in front of the desk, facing it
            F.Add(TEXT("study-mv-cmp-chest"), 1900, 275.5, 0);      // the back to the south wall face (Z 50), facing +Z, beside the door's swing
        }
        else
        {
            F.Add(TEXT("study-mv-cmp-single"), 1300, 1800, 0.5);
            F.Add(TEXT("study-mv-cmp-desk"), 1500, 2900, 2.0);
            F.Add(TEXT("study-mv-cmp-chair"), 800, 1000, 1.0);
            F.Add(TEXT("study-mv-cmp-chest"), 2000, 800, -0.7);
        }
    };
    FComposedRoom Golden(2700, 3600);
    Build(Golden, true);
    TestTrue(TEXT("The room is small (20 m2 or less)"), RoomFloorAreaM2(Golden.Doc.Get().Rooms[0]) <= ArrangeSmallRoomM2);
    FArrangeOptions O = ComposedOptions(5);
    O.bRelaxSmallRooms = true; // as the application in the "今ある家具" mode
    const FArrangeResult G = Golden.Arrange(O);
    FString Problems = FString::Join(G.CurrentProblems, TEXT(" / "));
    TestTrue(*FString::Printf(TEXT("The golden layout keeps every condition (%s)"), *Problems), G.bOk && G.bCurrentValid);
    for (const FWarning &W : Warnings(Golden.Doc.Get())) AddError(TEXT("The golden layout has a warning: ") + W.Message);
    AddInfo(FString::Printf(TEXT("golden: S %.3f C %.3f J %.3f %s"), G.Current.Style, G.Current.Comfort, G.Current.Rank, *G.Current.Layout));

    FComposedRoom F(2700, 3600);
    Build(F, false);
    const double T0 = FPlatformTime::Seconds();
    const FArrangeResult R = F.Arrange(O);
    const double Seconds = FPlatformTime::Seconds() - T0;
    AddInfo(FString::Printf(TEXT("%.2f s | %s"), Seconds, *R.Diagnostics));
    TestFalse(TEXT("The scattered layout breaks the conditions"), R.bCurrentValid);
    TestTrue(TEXT("Plans for the small room"), R.bOk && !R.Plans.IsEmpty());
    TestTrue(TEXT("Within 5 seconds"), Seconds <= 5.0);
    ExpectComposedPlans(*this, F, R, TEXT("small room"));
    const FArrangePlan *Keeps = R.Plans.FindByPredicate([](const FArrangePlan &P) { return P.RemovedItemIds.IsEmpty(); });
    TestTrue(TEXT("A plan keeps every piece (the golden layout shows that one exists)"), Keeps != nullptr);
    double BestRank = -1;
    for (const FArrangePlan &P : R.Plans)
        if (P.RemovedItemIds.IsEmpty() && P.Relaxed.IsEmpty()) BestRank = FMath::Max(BestRank, P.Rank);
    // (2026-12-14, stub build: golden J 0.848 (seen as B2), best plan J 0.842 (B2); every seed is tried in a fraction of the time it may take)
    TestTrue(*FString::Printf(TEXT("A plan that keeps every piece and every condition ranks close to the golden layout (%.3f, golden %.3f)"), BestRank, G.Current.Rank),
             BestRank >= G.Current.Rank - 0.1);
    // the same seed gives the same composed plans when every seed has time (the search of ADR-044 that fills in here is bounded by time)
    FArrangeOptions Od = O;
    Od.ComposedSeconds = 60;
    const FArrangeResult D1 = F.Arrange(Od), D2 = F.Arrange(Od);
    // ADR-046 section 5.6: no floor of 0.6 in a room of 20 m2 or less, so the composed planner gives most of the plans here (2026-12-14, stub build:
    // 8 of 18 kept seeds past the gate, three composed plans; with the floor it was 1 of 18 and two plans from the search that fills in)
    int32 ComposedCount = 0;
    for (const FArrangePlan &P : D1.Plans) ComposedCount += P.Engine == TEXT("composed") ? 1 : 0;
    TestTrue(*FString::Printf(TEXT("The small room gets two composed plans at least (%d)"), ComposedCount), ComposedCount >= 2);
    TestTrue(TEXT("The same seed gives the same composed plans"), ComposedSamePlans(D1, D2, true));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedDeterminism, "Yohaku.Core.ArrangementComposed.Determinism",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedDeterminism::RunTest(const FString &)
{
    FComposedRoom F;
    F.Living();
    for (const uint32 Seed : {2u, 9u})
    {
        FArrangeOptions O = ComposedOptions(Seed);
        O.ComposedSeconds = 60; // every seed is tried whatever the speed of the machine
        const FArrangeResult A = F.Arrange(O), B = F.Arrange(O);
        TestTrue(*FString::Printf(TEXT("Seed %u: plans"), Seed), A.bOk && !A.Plans.IsEmpty());
        TestTrue(*FString::Printf(TEXT("Seed %u: the same seed gives the same plans (poses, engine, type, rank, points)"), Seed), ComposedSamePlans(A, B));
        FString Types;
        for (const FArrangePlan &P : A.Plans) Types += P.Engine + TEXT(" ") + P.Layout + TEXT("; ");
        AddInfo(FString::Printf(TEXT("seed %u: %s"), Seed, *Types));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedFallback, "Yohaku.Core.ArrangementComposed.FallbackToClassic",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedFallback::RunTest(const FString &)
{
    FComposedRoom F;
    F.Living();
    // no time for the composed seeds: the search of ADR-044 gives every plan, and each is judged the same way
    FArrangeOptions O = ComposedOptions(7);
    O.ComposedSeconds = 0;
    const FArrangeResult R = F.Arrange(O);
    AddInfo(R.Diagnostics);
    TestTrue(TEXT("Plans"), R.bOk);
    TestEqual(TEXT("Three plans from the search that fills in"), R.Plans.Num(), 3);
    TestTrue(TEXT("The diagnostics say that no seed was tried and that the search filled in"),
             R.Diagnostics.Contains(TEXT("composed: 0 of")) && R.Diagnostics.Contains(TEXT("| classic: ")));
    for (const FArrangePlan &P : R.Plans) TestEqual(TEXT("Every plan is a plan of the search of ADR-044"), P.Engine, FString(TEXT("classic")));
    ExpectComposedPlans(*this, F, R, TEXT("fallback"));
    // the classic engine alone is the search of ADR-044 as before (its plans are not judged for the look)
    FArrangeOptions C = O;
    C.Engine = EArrangeEngine::Classic;
    const FArrangeResult Classic = F.Arrange(C);
    TestEqual(TEXT("The classic engine gives three plans"), Classic.Plans.Num(), 3);
    for (const FArrangePlan &P : Classic.Plans)
        TestTrue(TEXT("A plan of the classic engine says so and has no look"), P.Engine == TEXT("classic") && P.Style < 0 && P.Layout.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedRugDoor, "Yohaku.Core.ArrangementComposed.RugDoorSwing",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedRugDoor::RunTest(const FString &)
{
    // ADR-046 section 4.1: a rug may not reach into the swing of a door (the door is at X 500..1300 on the south wall and opens 800mm into the room)
    FComposedRoom F;
    F.AddDoor();
    F.AddWindow();
    const FGuid Rug = F.Add(TEXT("study-mv-cmp-rug"), 900, 700, 0); // X 100..1700, Z 100..1300
    F.Add(TEXT("study-mv-cmp-sofa"), 3300, 1200, 0);
    F.Add(TEXT("study-mv-cmp-coffee"), 3300, 2200, 0);
    F.Add(TEXT("study-mv-cmp-cabinet"), 4300, 3749.5, UE_DOUBLE_PI); // its back to the north wall, facing the room
    bool bSwingWarned = false;
    for (const FWarning &W : Warnings(F.Doc.Get())) bSwingWarned |= W.First == Rug && W.Message.StartsWith(TEXT("ドア開閉スペース"));
    TestTrue(TEXT("Control: the rest of the application sees the rug in the swing"), bSwingWarned);
    for (const EArrangeEngine Engine : {EArrangeEngine::Composed, EArrangeEngine::Classic})
    {
        const TCHAR *Name = Engine == EArrangeEngine::Composed ? TEXT("composed") : TEXT("classic");
        FArrangeOptions O = ComposedOptions(3);
        O.Engine = Engine;
        O.bRelaxSmallRooms = true; // never relaxed, even in a small room
        const FArrangeResult R = F.Arrange(O);
        AddInfo(FString(Name) + TEXT(": ") + R.Diagnostics);
        TestFalse(*FString::Printf(TEXT("%s: the present arrangement breaks the conditions"), Name), R.bCurrentValid);
        TestTrue(*FString::Printf(TEXT("%s: the screen says the rug is in the door's swing (%s)"), Name, *FString::Join(R.CurrentProblems, TEXT(" / "))),
                 R.CurrentProblems.ContainsByPredicate([](const FString &L) { return L.Contains(TEXT("（ラグ）がドアの開く範囲")); }));
        TestTrue(*FString::Printf(TEXT("%s: plans"), Name), R.bOk && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
        {
            FDocument Doc = F.Doc;
            FString Why;
            if (!TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(P), Why))) continue;
            for (const FWarning &W : Warnings(Doc.Get()))
                TestFalse(*FString::Printf(TEXT("%s: no plan leaves the rug in the swing (%s)"), Name, *W.Message), W.First == Rug && W.Message.StartsWith(TEXT("ドア開閉スペース")));
        }
        if (Engine == EArrangeEngine::Composed) ExpectComposedPlans(*this, F, R, TEXT("rug"));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedExitWindow, "Yohaku.Core.ArrangementComposed.ExitWindow",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedExitWindow::RunTest(const FString &)
{
    // ADR-046 section 4.2: in a room over 20 m2, 900mm of a walk-through window's width stays clear for 900mm into the room. The window is on the
    // north wall at X 2200..4000 (that wall runs from X = Width towards X = 0); the cabinet stands right in front of its middle.
    const auto Build = [](FComposedRoom &F, double Width) {
        F.AddOpeningOn(0, DoorDefaults(EDoorType::Hinged), 500);
        const double Offset = Width - 4000; // X 2200..4000 whatever the width
        FOpening Window = WindowDefaults(EWindowType::SlidingFullHeight);
        Window.Width = 1800;
        F.AddOpeningOn(2, Window, Offset);
        F.Add(TEXT("study-mv-cmp-cabinet"), 3100, 3749.5, UE_DOUBLE_PI); // its back to the window, X 2700..3500
        F.Add(TEXT("study-mv-cmp-sofa"), 3000, 475.5, 0);                 // its back to the south wall, facing the window
        F.Add(TEXT("study-mv-cmp-coffee"), 3000, 2100, 0);
    };
    FComposedRoom F(6000, 4000);
    Build(F, 6000);
    TestTrue(TEXT("The room is over 20 m2"), RoomFloorAreaM2(F.Doc.Get().Rooms[0]) > ArrangeSmallRoomM2);
    const FOpening *Window = F.Doc.Get().Openings.FindByPredicate([](const FOpening &O) { return O.Kind == EOpeningKind::Window; });
    if (!TestTrue(TEXT("The window is there"), Window != nullptr)) return false;
    TestTrue(*FString::Printf(TEXT("Control: the cabinet leaves less than 900mm clear (%.0f)"), ComposedExitWindowClear(F.Doc.Get(), *Window)),
             ComposedExitWindowClear(F.Doc.Get(), *Window) < 900);
    const auto Says = [](const FArrangeResult &R) { return R.CurrentProblems.ContainsByPredicate([](const FString &L) { return L.Contains(TEXT("掃き出し窓の前（奥行900mm")); }); };
    for (const EArrangeEngine Engine : {EArrangeEngine::Composed, EArrangeEngine::Classic})
    {
        const TCHAR *Name = Engine == EArrangeEngine::Composed ? TEXT("composed") : TEXT("classic");
        FArrangeOptions O = ComposedOptions(6);
        O.Engine = Engine;
        const FArrangeResult R = F.Arrange(O);
        AddInfo(FString(Name) + TEXT(": ") + R.Diagnostics);
        TestFalse(*FString::Printf(TEXT("%s: the present arrangement breaks the conditions"), Name), R.bCurrentValid);
        TestTrue(*FString::Printf(TEXT("%s: the screen says what is in front of the window (%s)"), Name, *FString::Join(R.CurrentProblems, TEXT(" / "))), Says(R));
        TestTrue(*FString::Printf(TEXT("%s: plans"), Name), R.bOk && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
        {
            FDocument Doc = F.Doc;
            FString Why;
            if (!TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(P), Why))) continue;
            const double Clear = ComposedExitWindowClear(Doc.Get(), *Window);
            TestTrue(*FString::Printf(TEXT("%s: every plan keeps 900mm of the window's width clear (%.0f)"), Name, Clear), Clear >= 900 - 10);
        }
        if (Engine == EArrangeEngine::Composed) ExpectComposedPlans(*this, F, R, TEXT("exit window"));
    }
    // the experiment switch turns the condition off (and says so)
    FArrangeOptions Off = ComposedOptions(6);
    Off.Relax.bNoExitWindow = true;
    TestFalse(TEXT("With the switch the window is not asked for"), Says(F.Arrange(Off)));
    TestTrue(TEXT("...and the switch has its own line"), ArrangeRelaxLabels(Off.Relax).Contains(TEXT("掃き出し窓の前の空き（900mm）を求めない")));
    // a room of 20 m2 or less keeps the score rule of ADR-044 only
    FComposedRoom Small(5000, 4000);
    Build(Small, 5000);
    TestFalse(TEXT("A small room does not ask for the window's front"), Says(Small.Arrange(ComposedOptions(6))));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementComposedCandidates, "Yohaku.Core.ArrangementComposed.ModelCandidates",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementComposedCandidates::RunTest(const FString &)
{
    // ADR-046 section 6: the furniture information of the built-in sofa, which the profiler does not write
    {
        FFurnitureProfiles Profiles;
        FFurnitureProfile Mine;
        Mine.ModelId = TEXT("study-psf-v4-blue-gray"), Mine.VersionHash = TEXT("builtin-v4"), Mine.Category = EFurnitureCategory::Armchair;
        Profiles.Add(Mine);
        AddBuiltinFurnitureProfiles(Profiles);
        TestEqual(TEXT("Both revisions in both colours"), Profiles.Num(), 4);
        for (const TCHAR *Id : {TEXT("study-psf-v4-brown"), TEXT("study-psf-v3-brown"), TEXT("study-psf-v3-blue-gray")})
        {
            FAsset A;
            FString Error;
            TestTrue(TEXT("The built-in asset resolves"), BuiltinAsset(Id, FString(), A, Error));
            const FFurnitureProfile *P = Profiles.Find(A.Id, A.ManifestHash);
            TestTrue(*FString::Printf(TEXT("%s: a sofa with its front at +Y, its size and one colour"), Id),
                     P && P->Category == EFurnitureCategory::Sofa && P->bFrontPositiveY && P->SizeMm.Equals(A.Size) && P->Colours.Num() == 1 && !P->bHasLegs);
        }
        const FFurnitureProfile *Kept = Profiles.Find(TEXT("study-psf-v4-blue-gray"), TEXT("builtin-v4"));
        TestTrue(TEXT("An entry the file already has for that version is kept"), Kept && Kept->Category == EFurnitureCategory::Armchair);
    }
    // "家具も選ぶ" with the composed planner: the library holds the built-in sofa (as the application offers it) besides the generated models
    FComposedRoom F;
    F.Living();
    AddBuiltinFurnitureProfiles(F.Profiles);
    const FScene Scene = F.Doc.Get();
    FSelectOptions O;
    for (const FTestModel &M : ComposedModels()) O.Library.Add(MakeAsset(M));
    for (const TCHAR *Id : {TEXT("study-psf-v4-brown"), TEXT("study-psf-v4-blue-gray")})
    {
        FAsset A;
        FString Error;
        if (TestTrue(TEXT("The built-in sofa resolves"), BuiltinAsset(Id, TEXT("builtin-v4"), A, Error))) O.Library.Add(A);
    }
    O.Arrange.Seed = 3;
    O.Arrange.Engine = EArrangeEngine::Composed;
    O.bUseGiven = true;
    O.Use = ERoomUse::Living;
    O.Choices.Models.Add(TEXT("study-psf-v4-brown"), EUseChoice::Must);
    O.Choices.Models.Add(TEXT("study-psf-v4-blue-gray"), EUseChoice::Never);
    const double T0 = FPlatformTime::Seconds();
    const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), O);
    const double Seconds = FPlatformTime::Seconds() - T0;
    AddInfo(FString::Printf(TEXT("select: %.2f s | %s | %s"), Seconds, *R.Diagnostics, *R.Message));
    TestTrue(TEXT("The mode runs"), R.bOk && R.bSelect);
    TestTrue(TEXT("Within ten seconds (ADR-046 section 5.8)"), Seconds <= 10.0);
    TestTrue(TEXT("Plans"), !R.Plans.IsEmpty());
    TestTrue(TEXT("The present arrangement is judged for the look too"), R.Current.Style >= 0 && R.Current.Style <= 1);
    ExpectComposedPlans(*this, F, R, TEXT("select"), true);
    for (const FArrangePlan &P : R.Plans)
    {
        TestTrue(TEXT("The built-in sofa marked 必ず使う is in every plan, with its asset"),
                 P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-psf-v4-brown"); }) &&
                     P.AddedAssets.ContainsByPredicate([](const FAsset &A) { return A.Id == TEXT("study-psf-v4-brown"); }));
        TestFalse(TEXT("The built-in sofa marked 使わない is never added"),
                  P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-psf-v4-blue-gray"); }));
        int32 Sofas = 0;
        for (const FItem &It : Scene.Items) Sofas += ComposedIsSofa(It.AssetId) && !P.RemovedItemIds.Contains(It.Id);
        for (const FItem &It : P.AddedItems) Sofas += ComposedIsSofa(It.AssetId);
        TestEqual(TEXT("The living room has exactly one sofa"), Sofas, 1);
        TestFalse(TEXT("The locked shelf is never moved or removed"),
                  P.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == F.Locked; }) || P.RemovedItemIds.Contains(F.Locked));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementStyleMetrics, "Yohaku.Core.ArrangementStyle.Metrics",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementStyleMetrics::RunTest(const FString &)
{
    using EC = EFurnitureCategory;
    const double Pi = UE_DOUBLE_PI;
    // M1: the seat faces the TV
    ComposedNear(*this, TEXT("M1: a sofa facing the TV"), StyleScoreOf(StyleLivingOf()).M[0], 1.0, 1e-6);
    ComposedNear(*this, TEXT("M1: a sofa turned away from it (seen from the door and centred still)"), StyleScoreOf(StyleLivingOf(Pi / 2)).M[0], 0.6, 1e-6);
    // M4: exact alignment, a deliberate offset, a near miss
    ComposedNear(*this, TEXT("M4: the coffee table on the sofa's centre line"), StyleScoreOf(StyleLivingOf(0, 2500)).M[3], 0.9, 1e-6);
    ComposedNear(*this, TEXT("M4: 300mm off, on purpose"), StyleScoreOf(StyleLivingOf(0, 2800)).M[3], 0.8, 1e-6);
    ComposedNear(*this, TEXT("M4: 80mm off, a near miss"), StyleScoreOf(StyleLivingOf(0, 2580)).M[3], 0.65, 1e-6);
    // M3: open floor, no slivers
    const FStyleScore Empty = StyleScoreOf({StyleItemOf(EC::Plant, 4800, 3800, 0, 300, 300, 900)});
    TestTrue(TEXT("M3: an empty room has more open floor than a furnished one"), Empty.M[2] > StyleScoreOf(StyleLivingOf()).M[2]);
    const FStyleScore Sliver = StyleScoreOf({StyleItemOf(EC::Cabinet, 1000, 300, 0, 800, 400, 800), StyleItemOf(EC::Cabinet, 2000, 300, 0, 800, 400, 800)});
    const FStyleScore Apart = StyleScoreOf({StyleItemOf(EC::Cabinet, 1000, 300, 0, 800, 400, 800), StyleItemOf(EC::Cabinet, 3000, 300, 0, 800, 400, 800)});
    TestTrue(TEXT("M3: a 200mm sliver between two cabinets costs"), Sliver.M[2] < Apart.M[2]);
    // M6 needs two zones
    TestFalse(TEXT("M6: one zone is not measured"), StyleScoreOf(StyleLivingOf()).bHas[5]);
    TArray<FStyleItem> Dining = StyleLivingOf();
    Dining.Add(StyleItemOf(EC::DiningTable, 1000, 3000, 0, 1200, 800, 720));
    Dining.Add(StyleItemOf(EC::Chair, 1000, 2400, 0, 450, 500, 800));
    TestTrue(TEXT("M6: two zones are measured"), StyleScoreOf(Dining).bHas[5]);
    // M5: the symmetry the target asks for (natural_nordic 0.5, minimal 0.8)
    TArray<FStyleItem> Pair = StyleLivingOf(), One = StyleLivingOf();
    Pair.Add(StyleItemOf(EC::SideTable, 1200, 1000, 0, 400, 400, 550));
    Pair.Add(StyleItemOf(EC::SideTable, 3800, 1000, 0, 400, 400, 550));
    One.Add(StyleItemOf(EC::SideTable, 1200, 1000, 0, 400, 400, 550));
    ComposedNear(*this, TEXT("M5: a symmetric pair, minimal"), StyleScoreOf(Pair, false, TEXT("minimal")).M[4], 0.6, 1e-6);
    ComposedNear(*this, TEXT("M5: one side table, minimal"), StyleScoreOf(One, false, TEXT("minimal")).M[4], 0.9, 1e-6);
    ComposedNear(*this, TEXT("M5: a symmetric pair, natural_nordic"), StyleScoreOf(Pair, false, TEXT("natural_nordic")).M[4], 0.0, 1e-6);
    ComposedNear(*this, TEXT("M5: one side table, natural_nordic"), StyleScoreOf(One, false, TEXT("natural_nordic")).M[4], 0.5, 1e-6);
    // M7: a tall piece in the view from the door
    TArray<FStyleItem> Blocked = StyleLivingOf();
    Blocked.Add(StyleItemOf(EC::Wardrobe, 1200, 1200, 0, 1000, 600, 2000));
    TestTrue(TEXT("M7: a wardrobe in front of the door closes the view"), StyleScoreOf(StyleLivingOf()).M[6] > StyleScoreOf(Blocked).M[6]);
    // M10: one colour everywhere (s = 1, 0, 0; no accent; no wood)
    {
        FStyleScene Room = StyleRoomOf();
        Room.bFloorLab = Room.bFloorWood = true;
        Room.FloorLab = FVector(60, 0, 0);
        Room.Walls = {FVector4(60, 0, 0, 5000)};
        FStyleItem Sofa = StyleItemOf(EC::Sofa, 2500, 1000, 0, 2000, 900, 800), Cabinet = StyleItemOf(EC::Cabinet, 4000, 300, 0, 800, 400, 800);
        Sofa.Labs = Cabinet.Labs = {FVector4(60, 0, 0, 1)};
        ComposedNear(*this, TEXT("M10: one colour everywhere"), StyleScoreOf({Sofa, Cabinet}, false, FString(), Room).M[9], 1 - 0.8 / 1.2, 1e-6);
        TestFalse(TEXT("M10: not measured without colours"), StyleScoreOf(StyleLivingOf()).bHas[9]);
    }
    // M11: the tastes of the furniture against the target, "家具も選ぶ" only
    {
        FStyleItem Sofa = StyleItemOf(EC::Sofa, 2500, 1000, 0, 2000, 900, 800), Cabinet = StyleItemOf(EC::Cabinet, 4000, 300, 0, 800, 400, 800);
        Sofa.Tastes.Add(TEXT("japanese"), 0.9);
        Cabinet.Tastes.Add(TEXT("japanese"), 0.5);
        Cabinet.Tastes.Add(TEXT("natural"), 0.5);
        FStyleScene Room = StyleRoomOf();
        Room.Items = {Sofa, Cabinet};
        TestFalse(TEXT("M11: not measured in the 今ある家具 mode"), StyleScoreOf(Room.Items).bHas[10]);
        TestEqual(TEXT("M11: the target is the style nearest to the furniture"), StyleTargetOf(Room), FString(TEXT("japanese")));
        TestTrue(TEXT("M11: japanese furniture fits the japanese target better than the minimal one"),
                 StyleScoreOf(Room.Items, true, TEXT("japanese")).M[10] > StyleScoreOf(Room.Items, true, TEXT("minimal")).M[10]);
        TestEqual(TEXT("A room without tastes is judged against natural_nordic"), StyleTargetOf(StyleRoomOf()), FString(TEXT("natural_nordic")));
    }
    // C, T and J (ADR-046 section 3.3): comfort rules only, with their weights; the learned taste in "家具も選ぶ" only
    {
        const auto Row = [](const TCHAR *Key, ERuleState State, double Raw, double Weight) {
            FRuleScore R;
            R.Key = Key, R.State = State, R.Raw = Raw, R.Weight = Weight;
            return R;
        };
        const TArray<FRuleScore> Rules = {Row(TEXT("circulation"), ERuleState::Scored, 10, 1), Row(TEXT("tv_glare"), ERuleState::Scored, -10, 3),
                                          Row(TEXT("balance"), ERuleState::Scored, 10, 5), Row(TEXT("clearances"), ERuleState::Off, 0, 1),
                                          Row(TEXT("taste_learned"), ERuleState::Scored, 5, 1)};
        FStyleScene Room = StyleRoomOf();
        Room.Items = StyleLivingOf();
        const FStyleScore Existing = ScoreStyle(Room, false, FString(), Rules), Select = ScoreStyle(Room, true, FString(), Rules);
        ComposedNear(*this, TEXT("C: the comfort rules that scored, weighted"), Existing.C, 0.25, 1e-9);
        ComposedNear(*this, TEXT("C: 1 when no comfort rule scored"), ScoreStyle(Room, false, FString(), TArray<FRuleScore>()).C, 1.0, 1e-9);
        ComposedNear(*this, TEXT("T: 0 in the 今ある家具 mode"), Existing.T, 0.0, 1e-9);
        ComposedNear(*this, TEXT("T: 0.1 q of the learned taste in 家具も選ぶ"), Select.T, 0.05, 1e-9);
        for (const FStyleScore *S : {&Existing, &Select})
            TestTrue(TEXT("J = S + 0.3 C + T, S in 0..1"), S->S >= 0 && S->S <= 1 && FMath::Abs(S->J - (S->S + 0.3 * S->C + S->T)) < 1e-12);
        const FStyleScore Again = ScoreStyle(Room, false, FString(), Rules);
        bool bSame = Again.S == Existing.S && Again.J == Existing.J;
        for (int32 K = 0; K < StyleMetricCount; ++K) bSame &= Again.M[K] == Existing.M[K] && Again.bHas[K] == Existing.bHas[K];
        TestTrue(TEXT("The same input gives the same numbers"), bSame);
        FArrangePlan Plan;
        Plan.Breakdown = Rules;
        SetPlanStyle(Plan, Select);
        Plan.Breakdown[4].Raw = -10; // a row replaced after the plan was judged
        RescorePlanStyle(Plan, true);
        ComposedNear(*this, TEXT("RescorePlanStyle: T and J follow the rows, S stays"), Plan.Rank, Select.S + 0.3 * 0.25 - 0.1, 1e-9);
        FArrangePlan NotJudged;
        RescorePlanStyle(NotJudged, true);
        TestTrue(TEXT("RescorePlanStyle leaves a plan without a look alone"), NotJudged.Style < 0 && NotJudged.Rank == 0);
    }
    return true;
}
#endif
