#include "Arrangement.h"
#include "FurnitureSupport.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/SecureHash.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace Yohaku;

namespace
{
const FString Hash64(const TCHAR *Seed)
{
    const FString Md5 = FMD5::HashAnsiString(Seed); // 32 lowercase hex digits
    return Md5 + Md5;
}
struct FTestModel
{
    const TCHAR *Id, *Category, *Placement, *Front;
    double W, D, H;
    const TCHAR *Hex;
};
FAsset MakeAsset(const FTestModel &M)
{
    FAsset A;
    A.Id = M.Id;
    A.Name = M.Id;
    A.ManifestHash = Hash64(M.Id);
    A.Size = FVector(M.W, M.D, M.H);
    A.Parts.Add({FVector(0, 0, M.H / 2), FVector(M.W, M.D, M.H)});
    return A;
}
FString ProfileJson(const TArray<FTestModel> &Models)
{
    FString Body;
    for (const FTestModel &M : Models)
    {
        const FString Hash = Hash64(M.Id).ToLower();
        Body += FString::Printf(TEXT("%s\"%s\":{\"versionHash\":\"%s\",\"category\":\"%s\",\"placement\":\"%s\",\"front\":\"%s\",\"sizeMm\":[%f,%f,%f],\"hasLegs\":false,")
                                TEXT("\"colours\":[{\"lab\":[50.0,0.0,0.0],\"hex\":\"%s\",\"share\":1.0,\"metal\":false}],\"materials\":[\"wood\"],\"tastes\":[],")
                                TEXT("\"sources\":{\"category\":\"name\",\"tastes\":\"none\",\"colours\":\"texture\"},\"user\":{}}"),
                                Body.IsEmpty() ? TEXT("") : TEXT(","), M.Id, *Hash, M.Category, M.Placement, M.Front, M.W, M.D, M.H, M.Hex);
    }
    return TEXT("{\"schema\":1,\"profiles\":{") + Body + TEXT("}}");
}
bool InPolygon(const TArray<FVector2D> &Poly, const FVector2D &P)
{
    bool In = false;
    for (int32 I = 0, J = Poly.Num() - 1; I < Poly.Num(); J = I++)
        if ((Poly[I].Y > P.Y) != (Poly[J].Y > P.Y) && P.X < (Poly[J].X - Poly[I].X) * (P.Y - Poly[I].Y) / (Poly[J].Y - Poly[I].Y) + Poly[I].X) In = !In;
    return In;
}
const TArray<FTestModel> &Models()
{
    static const TArray<FTestModel> M = {
        {TEXT("study-mv-test-sofa"), TEXT("sofa"), TEXT("either"), TEXT("+y"), 1800, 850, 800, TEXT("#6a7f98")},
        {TEXT("study-mv-test-tvboard"), TEXT("tv_board"), TEXT("wall"), TEXT("+y"), 1400, 400, 450, TEXT("#8a6a4a")},
        {TEXT("text-test-tv"), TEXT("tv"), TEXT("either"), TEXT("-y"), 1000, 100, 600, TEXT("#202020")},
        {TEXT("study-mv-test-coffee"), TEXT("coffee_table"), TEXT("free"), TEXT("+y"), 1000, 500, 400, TEXT("#8a6a4a")},
        {TEXT("study-mv-test-dining"), TEXT("dining_table"), TEXT("free"), TEXT("+y"), 1200, 800, 720, TEXT("#8a6a4a")},
        {TEXT("study-mv-test-chair"), TEXT("chair"), TEXT("free"), TEXT("+y"), 450, 450, 800, TEXT("#6a7f98")},
        {TEXT("study-mv-test-cabinet"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 800, 400, 1800, TEXT("#d0d0d0")},
        {TEXT("study-mv-test-shelf"), TEXT("open_shelf"), TEXT("wall"), TEXT("+y"), 800, 300, 1800, TEXT("#8a6a4a")},
        {TEXT("study-mv-test-desk"), TEXT("desk"), TEXT("wall"), TEXT("+y"), 1200, 600, 720, TEXT("#8a6a4a")},
    };
    return M;
}
const FTestModel &Model(const TCHAR *Id)
{
    for (const FTestModel &M : Models())
        if (FCString::Strcmp(M.Id, Id) == 0) return M;
    check(false);
    return Models()[0];
}
struct FFixture
{
    FDocument Doc;
    FFurnitureProfiles Profiles;
    FGuid Locked, Tv, Board, Sofa;
    FGuid Door, Window;
    FGuid Add(const TCHAR *ModelId, double X, double Z, double Yaw, double Base = 0, bool bLock = false)
    {
        FEdit E;
        E.Type = EEditType::Add;
        E.Asset = MakeAsset(Model(ModelId));
        E.Item.Id = FGuid::NewGuid();
        E.Item.AssetId = E.Asset.Id;
        E.Item.X = X, E.Item.Z = Z, E.Item.Yaw = Yaw, E.Item.BaseHeight = Base;
        FString Error;
        check(Doc.Commit(E, Error));
        if (bLock)
        {
            FEdit L;
            L.Type = EEditType::TogglePositionLock;
            L.Target = E.Item.Id;
            check(Doc.Commit(L, Error));
        }
        return E.Item.Id;
    }
    FFixture(bool bWithDoor = true, bool bScatter = true)
    {
        FString Error;
        TArray<FTestModel> All = Models();
        check(Profiles.Parse(ProfileJson(All), Error));
        if (bWithDoor)
        {
            FEdit D;
            D.Type = EEditType::Opening;
            D.Opening = DoorDefaults(EDoorType::Hinged);
            D.Opening.WallId = FGuid(0, 0, 0, 3); // the wall at Z = 0
            D.Opening.Offset = 500;
            check(Doc.Commit(D, Error));
            Door = D.Opening.Id;
        }
        FEdit W;
        W.Type = EEditType::Opening;
        W.Opening = WindowDefaults(EWindowType::Generic);
        W.Opening.WallId = FGuid(0, 0, 0, 2); // the wall at Z = 4000
        W.Opening.Offset = 1500, W.Opening.Width = 1800, W.Opening.Sill = 900, W.Opening.Height = 1200;
        check(Doc.Commit(W, Error));
        Window = W.Opening.Id;
        if (!bScatter) return;
        // a living room, scattered: the sofa faces the wall, the table stands in the middle, a shelf is locked to the east wall
        Sofa = Add(TEXT("study-mv-test-sofa"), 3300, 1200, 0);
        Board = Add(TEXT("study-mv-test-tvboard"), 1000, 1500, 1.2);
        Tv = Add(TEXT("text-test-tv"), 1000, 1500, 1.2 + UE_DOUBLE_PI, 450); // a text model faces local -Y, so it is turned half way to face the same way as its board
        Add(TEXT("study-mv-test-coffee"), 2500, 2500, 0.4);
        Add(TEXT("study-mv-test-dining"), 1500, 3200, 0);
        Add(TEXT("study-mv-test-chair"), 700, 3200, 1.0);
        Add(TEXT("study-mv-test-chair"), 2600, 3300, -2.0);
        Add(TEXT("study-mv-test-cabinet"), 4300, 3500, 0.3);
        Locked = Add(TEXT("study-mv-test-shelf"), 4800, 2000, 1.5707963267948966, 0, true);
    }
};
// Independent checks of the must-keep conditions of section 3, written against the existing geometry functions.
bool StorageFrontsClear(const FScene &S, FString &Why)
{
    for (const FItem &A : S.Items)
    {
        const FAsset &AA = *S.Asset(A.AssetId);
        if (AA.Id != TEXT("study-mv-test-cabinet") && AA.Id != TEXT("study-mv-test-tvboard")) continue;
        const FVector2D F = FurnitureFront(A, true);
        const FVector2D Side(F.Y, -F.X);
        const double Step = (AA.Id == TEXT("study-mv-test-tvboard") ? 300.0 : 600.0) / 5 - 2; // ADR-044 11.2: a TV board keeps 300mm clear
        for (int32 U = 0; U <= 12; ++U)
            for (int32 V = 0; V <= 5; ++V)
            {
                const FVector2D P = FVector2D(A.X, A.Z) + F * (AA.Size.Y / 2 + 5 + V * Step) + Side * ((U / 12.0 - 0.5) * (AA.Size.X - 10));
                for (const FItem &B : S.Items)
                    if (B.Id != A.Id && B.BaseHeight == 0 && InPolygon(Footprint(B, *S.Asset(B.AssetId)), P))
                    {
                        Why = AA.Id + TEXT(" front blocked by ") + B.AssetId;
                        return false;
                    }
            }
    }
    return true;
}
bool ReachableByPassage(const FScene &S, const FVector2D &From, const FItem &Target)
{
    const FAsset &A = *S.Asset(Target.AssetId);
    for (const double Extra : {450., 600., 800.})
        for (int32 K = 0; K < 16; ++K)
        {
            const double Angle = K * UE_DOUBLE_PI / 8;
            const FVector2D Dir(FMath::Cos(Angle), FMath::Sin(Angle));
            const FVector2D P = FVector2D(Target.X, Target.Z) + Dir * (FMath::Max(A.Size.X, A.Size.Y) / 2 * 1.2 + Extra);
            if (Passage(S, From, P, 450).bFound) return true;
        }
    return false;
}
// How deep two convex footprints overlap (the smallest push that separates them); 0 when they do not.
double OverlapDepth(const TArray<FVector2D> &A, const TArray<FVector2D> &B)
{
    double Best = TNumericLimits<double>::Max();
    for (const TArray<FVector2D> *Poly : {&A, &B})
        for (int32 I = 0; I < Poly->Num(); ++I)
        {
            const FVector2D E = (*Poly)[(I + 1) % Poly->Num()] - (*Poly)[I];
            const FVector2D N = FVector2D(-E.Y, E.X).GetSafeNormal();
            double MinA = TNumericLimits<double>::Max(), MaxA = -MinA, MinB = MinA, MaxB = -MinA;
            for (const FVector2D &P : A) MinA = FMath::Min(MinA, FVector2D::DotProduct(P, N)), MaxA = FMath::Max(MaxA, FVector2D::DotProduct(P, N));
            for (const FVector2D &P : B) MinB = FMath::Min(MinB, FVector2D::DotProduct(P, N)), MaxB = FMath::Max(MaxB, FVector2D::DotProduct(P, N));
            const double Over = FMath::Min(MaxA, MaxB) - FMath::Max(MinA, MinB);
            if (Over <= 0) return 0;
            Best = FMath::Min(Best, Over);
        }
    return Best;
}
FString Describe(const FArrangePlan &P)
{
    FString Out = FString::Printf(TEXT("total %.1f:"), P.Total);
    for (const FRuleScore &R : P.Breakdown)
        if (R.State == ERuleState::Scored) Out += FString::Printf(TEXT(" %s=%.1f"), *R.Key, R.Points);
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangement, "Yohaku.Core.Arrangement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangement::RunTest(const FString &)
{
    FString Error;

    // ---- the front direction convention is pinned against Footprint(): local +Y of a photo model, local -Y of a text model
    {
        FAsset A;
        A.Size = FVector(1000, 400, 800);
        FItem It;
        It.X = 3000, It.Z = 2000;
        for (const double Yaw : {0.0, UE_DOUBLE_PI / 2, UE_DOUBLE_PI, -UE_DOUBLE_PI / 2, 0.7})
        {
            It.Yaw = Yaw;
            const TArray<FVector2D> F = Footprint(It, A); // corners (-1,-1) (1,-1) (1,1) (-1,1) in the item's own x/y
            const FVector2D Centre(It.X, It.Z);
            const FVector2D PlusY = ((F[2] + F[3]) / 2 - Centre), MinusY = ((F[0] + F[1]) / 2 - Centre);
            TestTrue(*FString::Printf(TEXT("Photo-model front is the footprint's +Y side (yaw %.2f)"), Yaw), (PlusY / 200 - FurnitureFront(It, true)).Size() < 1e-9);
            TestTrue(*FString::Printf(TEXT("Text-model front is the footprint's -Y side (yaw %.2f)"), Yaw), (MinusY / 200 - FurnitureFront(It, false)).Size() < 1e-9);
        }
        It.Yaw = UE_DOUBLE_PI / 2;
        TestTrue(TEXT("Yaw 90 degrees: a photo model faces +X of the scene"), (FurnitureFront(It, true) - FVector2D(1, 0)).Size() < 1e-9);
    }

    // ---- rule settings: defaults, round trip, reset, broken file (temp directory only; the user's Preferences is never touched)
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / (TEXT("arrangement-rules-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        const FString Path = Dir / TEXT("arrangement-rules.json");
        FArrangementSettings S;
        TestEqual(TEXT("30 rules in the table of section 2.1"), ArrangementRuleInfos().Num(), 30);
        TestTrue(TEXT("Defaults: height variety off, the opposite rule on, finishes off"), !S.IsOn(TEXT("height_variety")) && S.IsOn(TEXT("height_align")) && !S.IsOn(TEXT("finishes")) && S.IsOn(TEXT("tidiness")));
        TestFalse(TEXT("No height conflict by default"), S.HeightRulesConflict());
        S.On[TEXT("height_variety")] = true;
        TestTrue(TEXT("Both height rules on is reported"), S.HeightRulesConflict());
        S.ResetOnOff();
        S.Weight[TEXT("tidiness")] = 2.5;
        S.On[TEXT("tidiness")] = false;
        S.Hand = EHandedness::Left;
        TestTrue(TEXT("Missing file reads as defaults"), FArrangementSettings().Load(Path, Error));
        TestTrue(TEXT("Save"), S.Save(Path, Error));
        TArray<FString> Left;
        IFileManager::Get().FindFiles(Left, *(Dir / TEXT("*")), true, false);
        TestEqual(TEXT("Atomic save leaves only the settings file"), Left.Num(), 1);
        FArrangementSettings Back;
        TestTrue(TEXT("Load"), Back.Load(Path, Error));
        TestTrue(TEXT("Round trip keeps switches, weights and handedness"), !Back.IsOn(TEXT("tidiness")) && FMath::IsNearlyEqual(Back.WeightOf(TEXT("tidiness")), 2.5) && Back.Hand == EHandedness::Left);
        Back.ResetOnOff();
        TestTrue(TEXT("Reset to default: switches back, learned weight and handedness stay"), Back.IsOn(TEXT("tidiness")) && FMath::IsNearlyEqual(Back.WeightOf(TEXT("tidiness")), 2.5) && Back.Hand == EHandedness::Left);
        FString Original;
        FFileHelper::LoadFileToString(Original, *Path);
        FFileHelper::SaveStringToFile(Original.Replace(TEXT("\"weight\": 2.5"), TEXT("\"weight\": 99")), *Path);
        FString BrokenBytes;
        FFileHelper::LoadFileToString(BrokenBytes, *Path);
        FArrangementSettings Broken;
        TestFalse(TEXT("An out of range weight makes the file broken"), Broken.Load(Path, Error));
        TestTrue(TEXT("A broken file gives the defaults"), Broken.IsOn(TEXT("tidiness")) && Broken.Hand == EHandedness::Right && FMath::IsNearlyEqual(Broken.WeightOf(TEXT("tidiness")), 1.0));
        FString After;
        FFileHelper::LoadFileToString(After, *Path);
        TestTrue(TEXT("The broken file is left in place, unchanged"), After == BrokenBytes && IFileManager::Get().FileExists(*Path));
        FFileHelper::SaveStringToFile(TEXT("{not json"), *Path);
        TestFalse(TEXT("Not JSON is broken too"), FArrangementSettings().Load(Path, Error));
        FFileHelper::SaveStringToFile(Original.Replace(TEXT("\"tidiness\""), TEXT("\"a_future_rule\"")), *Path);
        TestTrue(TEXT("A rule this version does not know is ignored"), FArrangementSettings().Load(Path, Error));
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    }

    // ---- the ArrangeFurniture edit
    {
        FFixture F;
        const FScene Before = F.Doc.Get();
        const int32 History = F.Doc.UndoCount();
        FEdit E;
        E.Type = EEditType::ArrangeFurniture;
        TestFalse(TEXT("Arrange with no poses is rejected"), F.Doc.Commit(E, Error));
        FItem Pose = Before.Items[3]; // the coffee table
        Pose.X += 300, Pose.Z += 200, Pose.Yaw += 1.0;
        E.FurniturePoses = {Pose};
        TestTrue(TEXT("One item is enough"), F.Doc.Commit(E, Error));
        TestTrue(TEXT("Position and facing changed, the rest did not"), F.Doc.Get().Items[3].X == Pose.X && F.Doc.Get().Items[3].Yaw == Pose.Yaw && F.Doc.Get().Items[0] == Before.Items[0]);
        TestEqual(TEXT("A single history entry"), F.Doc.UndoCount(), History + 1);
        TestTrue(TEXT("One undo restores it"), F.Doc.Undo() && F.Doc.Get() == Before);
        // several in one edit, one undo
        E.FurniturePoses = {Before.Items[0], Before.Items[3], Before.Items[4]};
        E.FurniturePoses[0].X -= 200, E.FurniturePoses[1].Z += 300, E.FurniturePoses[2].Yaw += 1.5707963267948966;
        TestTrue(TEXT("Several items at once"), F.Doc.Commit(E, Error));
        TestEqual(TEXT("Still one history entry"), F.Doc.UndoCount(), History + 1);
        TestTrue(TEXT("One undo restores all of them"), F.Doc.Undo() && F.Doc.Get() == Before);
        FEdit Bad = E;
        Bad.FurniturePoses = {Before.Items[3]};
        Bad.FurniturePoses[0].X = -500;
        TestFalse(TEXT("A piece that does not fit the room is rejected"), F.Doc.Commit(Bad, Error));
        Bad.FurniturePoses = {Before.Items[3], Before.Items[3]};
        TestFalse(TEXT("The same item twice is rejected"), F.Doc.Commit(Bad, Error));
        Bad.FurniturePoses = {Before.Items[3]};
        Bad.FurniturePoses[0].Id = FGuid::NewGuid();
        TestFalse(TEXT("An unknown item is rejected"), F.Doc.Commit(Bad, Error));
        Bad.FurniturePoses = {Before.Items[3]};
        Bad.FurniturePoses[0].RoomId = FGuid::NewGuid();
        TestFalse(TEXT("An unknown room is rejected"), F.Doc.Commit(Bad, Error));
        Bad.FurniturePoses = {Before.Items[8]};
        Bad.FurniturePoses[0].X -= 100;
        TestFalse(TEXT("Locked furniture cannot be changed"), F.Doc.Commit(Bad, Error));
        Bad.FurniturePoses = {Before.Items[8], Before.Items[3]};
        Bad.FurniturePoses[1].X += 100;
        TestTrue(TEXT("A locked item that keeps its pose may be listed"), F.Doc.Commit(Bad, Error));
        TestTrue(TEXT("Rejections left the scene alone"), F.Doc.Undo() && F.Doc.Get() == Before);
        Bad.FurniturePoses = {Before.Items[1]}; // the TV board, with the TV standing on it
        Bad.FurniturePoses[0].X += 400;
        TestFalse(TEXT("Moving a base without the item on it is rejected (support kept)"), F.Doc.Commit(Bad, Error));
    }

    // ---- the planner on a scattered living room
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FArrangementSettings Settings;
        FArrangeOptions Options;
        Options.Seed = 7;
        const double T0 = FPlatformTime::Seconds();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, Options);
        const double Seconds = FPlatformTime::Seconds() - T0;
        AddInfo(R.Diagnostics);
        AddInfo(FString::Printf(TEXT("planner: %d movable, %d fixed, %d evaluations, %.2f s, %d plans, current %s valid %d"), R.MovableItemIds.Num(), R.FixedItemCount, R.Evaluations, Seconds, R.Plans.Num(), *Describe(R.Current), R.bCurrentValid));
        TestTrue(TEXT("Planner runs"), R.bOk);
        TestEqual(TEXT("The locked shelf is the only fixed item"), R.FixedItemCount, 1);
        TestEqual(TEXT("Every unlocked base item is movable (TV follows its board)"), R.MovableItemIds.Num(), 7);
        TestTrue(TEXT("Within 5 seconds for a room of this size"), Seconds <= 5.0);
        TestEqual(TEXT("Three plans"), R.Plans.Num(), 3);
        TestFalse(TEXT("The TV is not a separate movable item"), R.MovableItemIds.Contains(F.Tv));

        TArray<FString> Described;
        for (const FArrangePlan &Plan : R.Plans)
        {
            Described.Add(Describe(Plan) + TEXT(" | ") + Plan.Reason);
            // the plan applies as one edit, and one undo returns everything
            FDocument Doc = F.Doc;
            const int32 History = Doc.UndoCount();
            TestTrue(TEXT("Plan applies as an ArrangeFurniture edit"), Doc.Commit(ArrangementEdit(Plan), Error));
            TestEqual(TEXT("One history entry per plan"), Doc.UndoCount(), History + 1);
            const FScene &After = Doc.Get();
            const FItem *Shelf = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == F.Locked; });
            TestTrue(TEXT("The locked furniture did not move by a millimetre"), Shelf && Shelf->X == Scene.Items[8].X && Shelf->Z == Scene.Items[8].Z && Shelf->Yaw == Scene.Items[8].Yaw);
            TestFalse(TEXT("The plan does not list the locked item"), Plan.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == F.Locked; }));
            const FItem *Board = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == F.Board; });
            const FItem *Tv = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == F.Tv; });
            TestTrue(TEXT("The TV still stands on its board"), Board && Tv && FurnitureSupports(After, *Board, *Tv, *After.Asset(Tv->AssetId)));
            // section 3, checked with the existing functions
            TArray<FGuid> Moved;
            for (const FItem &I : Plan.Poses) Moved.Add(I.Id);
            for (const FItem &I : After.Items)
                TestTrue(TEXT("Every item is inside the room"), ContainsFootprint(*After.Room(I.RoomId), Footprint(I, *After.Asset(I.AssetId))));
            for (const FWarning &W : Warnings(After))
            {
                const bool bMine = Moved.Contains(W.First) || Moved.Contains(W.Second);
                // ADR-044 11.1: a chair may tuck under the dining table; its depth is bounded by the dedicated test below
                const FItem *WA = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == W.First; });
                const FItem *WB = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == W.Second; });
                if (WA && WB && ((WA->AssetId == TEXT("study-mv-test-chair") && WB->AssetId == TEXT("study-mv-test-dining")) || (WB->AssetId == TEXT("study-mv-test-chair") && WA->AssetId == TEXT("study-mv-test-dining")))) continue;
                TestFalse(*FString::Printf(TEXT("No overlap / door swing / wall warning for a moved item: %s"), *W.Message), bMine);
            }
            FString Why;
            const bool bFrontsClear = StorageFrontsClear(After, Why);
            TestTrue(*FString::Printf(TEXT("Storage fronts stay clear (%s)"), *Why), bFrontsClear);
            // walk from just inside the door to every seat
            const FOpening &Door = After.Openings[0];
            const FWallSegment *Wall = Walls(After).FindByPredicate([&](const FWallSegment &W) { return W.Id == Door.WallId; });
            const FVector2D Start = Wall->A + (Wall->B - Wall->A).GetSafeNormal() * (Door.Offset + Door.Width / 2) + FVector2D(0, 500);
            for (const FItem &I : After.Items)
            {
                const FString &Id = I.AssetId;
                if (Id == TEXT("study-mv-test-sofa") || Id == TEXT("study-mv-test-chair"))
                    TestTrue(FString(TEXT("Walkable at 450mm to ")) + Id, ReachableByPassage(After, Start, I));
            }
            double Sum = 0;
            int32 Scored = 0;
            for (const FRuleScore &S : Plan.Breakdown)
            {
                Sum += S.Points;
                Scored += S.State == ERuleState::Scored;
                if (S.State != ERuleState::Scored) TestEqual(*(S.Key + TEXT(" points when not scored")), S.Points, 0.0);
            }
            TestTrue(TEXT("The breakdown adds up to the total"), FMath::Abs(Sum - Plan.Total) < 1e-9);
            TestEqual(TEXT("A row for each of the 30 rules"), Plan.Breakdown.Num(), 30);
            TestTrue(TEXT("Some rules score"), Scored >= 6);
            TestFalse(TEXT("A reason is given"), Plan.Reason.IsEmpty());
            TestTrue(TEXT("Missing information is noted nowhere when every model has a profile"), Plan.Notes.IsEmpty());
        }
        for (const FString &D : Described) AddInfo(D);
        for (int32 A = 0; A < R.Plans.Num(); ++A)
        {
            if (A > 0) TestTrue(TEXT("Plans are ordered best first"), R.Plans[A - 1].Total >= R.Plans[A].Total);
            for (int32 B = A + 1; B < R.Plans.Num(); ++B)
            {
                double Mean = 0;
                int32 N = 0;
                for (const FItem &P : R.Plans[A].Poses)
                {
                    const FItem *Q = R.Plans[B].Poses.FindByPredicate([&](const FItem &I) { return I.Id == P.Id; });
                    if (Q && Scene.Items.FindByPredicate([&](const FItem &I) { return I.Id == P.Id && I.BaseHeight == 0; })) Mean += FVector2D(P.X - Q->X, P.Z - Q->Z).Size(), ++N;
                }
                TestTrue(*FString::Printf(TEXT("Plans %d and %d differ by 500mm or more on average (%.0f)"), A, B, N ? Mean / N : 0.0), N > 0 && Mean / N >= 500 - 1);
            }
        }

        // the same seed gives the same plans
        const FArrangeResult Again = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, Options);
        bool bSame = Again.Plans.Num() == R.Plans.Num();
        for (int32 I = 0; bSame && I < R.Plans.Num(); ++I) bSame = R.Plans[I].Poses == Again.Plans[I].Poses && R.Plans[I].Total == Again.Plans[I].Total;
        TestTrue(TEXT("The same seed gives the same result"), bSame);
        FArrangeOptions Other = Options;
        Other.Seed = 8;
        const FArrangeResult Different = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, Other);
        TestEqual(TEXT("Another seed also finds three plans"), Different.Plans.Num(), 3);

        // switching a rule off removes its points
        FArrangementSettings Off;
        Off.On[TEXT("tidiness")] = false;
        Off.On[TEXT("no_back_to_door")] = false;
        const FArrangeResult OffResult = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Off, Options);
        TestTrue(TEXT("Plans with rules off"), OffResult.Plans.Num() > 0);
        for (const FArrangePlan &Plan : OffResult.Plans)
        {
            double Sum = 0;
            for (const FRuleScore &S : Plan.Breakdown)
            {
                Sum += S.Points;
                if (S.Key == TEXT("tidiness") || S.Key == TEXT("no_back_to_door"))
                    TestTrue(*(S.Key + TEXT(" is shown as off with 0 points")), S.State == ERuleState::Off && S.Points == 0);
            }
            TestTrue(TEXT("Total still equals the sum with rules off"), FMath::Abs(Sum - Plan.Total) < 1e-9);
        }
        if (R.Plans.IsEmpty()) return false;
        const FRuleScore *Unchanged = R.Plans[0].Breakdown.FindByPredicate([](const FRuleScore &S) { return S.Key == TEXT("colour_ratio"); });
        TestTrue(TEXT("A rule that moving furniture cannot change says so"), Unchanged && Unchanged->State == ERuleState::Unchanged && Unchanged->Points == 0);

        // a weight changes the points of its rule in proportion
        FArrangementSettings Heavy;
        Heavy.Weight[TEXT("balance")] = 3.0;
        const FArrangeResult HeavyResult = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Heavy, Options);
        for (const FArrangePlan &Plan : HeavyResult.Plans)
        {
            const FRuleScore *S = Plan.Breakdown.FindByPredicate([](const FRuleScore &Row) { return Row.Key == TEXT("balance"); });
            TestTrue(TEXT("Balance is scored with weight 3 within -30..+30"), S && S->State == ERuleState::Scored && FMath::Abs(S->Points) <= 30.0 + 1e-9);
        }

        // no profiles at all: kind other, placement either, noted
        const FArrangeResult NoProfile = ArrangeRoom(Scene, Scene.Rooms[0].Id, nullptr, Settings, Options);
        TestTrue(TEXT("Plans without any furniture information"), NoProfile.bOk && NoProfile.Plans.Num() > 0);
        TestTrue(TEXT("Missing information is reported in the notes"), NoProfile.Notes.ContainsByPredicate([](const FString &S) { return S.StartsWith(TEXT("家具の情報がありません")); }) &&
                     NoProfile.Plans.Num() > 0 && NoProfile.Plans[0].Notes.Num() > 0);
    }

    // ---- a room without doors still gets plans, and the door rules have nothing to score
    {
        FFixture F(false);
        const FScene Scene = F.Doc.Get();
        FArrangementSettings Settings;
        FArrangeOptions Options;
        Options.Seed = 3;
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, Options);
        TestTrue(TEXT("Plans in a room without a door"), R.bOk && R.Plans.Num() == 3);
        for (const FArrangePlan &Plan : R.Plans)
            for (const FRuleScore &S : Plan.Breakdown)
                if (S.Key == TEXT("focal_visible") || S.Key == TEXT("no_back_to_door") || S.Key == TEXT("tall_near_door") || S.Key == TEXT("window_sightline"))
                    TestTrue(*(S.Key + TEXT(" has no target without a door")), S.State == ERuleState::NoTarget && S.Points == 0);
    }

    // ---- ADR-044 11.1: a chair may tuck under a dining table by up to half of its depth; nothing else may overlap
    {
        // Overlap by Depth (mm) along the table's depth axis (scene Z at yaw 0). The chair is 450 deep, so 225 is the limit.
        auto CurrentValid = [&](const TCHAR *Other, double OtherDepth, double Depth)
        {
            FFixture F(false, false);
            F.Add(Other, 2000, 2000, 0);
            F.Add(TEXT("study-mv-test-chair"), 2000, 2000 + OtherDepth / 2 + 225 - Depth, 0);
            const FScene Scene = F.Doc.Get();
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), FArrangeOptions());
            return R.bOk && R.bCurrentValid;
        };
        TestTrue(TEXT("A chair tucked 200mm under the dining table is allowed (limit 225)"), CurrentValid(TEXT("study-mv-test-dining"), 800, 200));
        TestTrue(TEXT("Exactly half the chair's depth under the table is still allowed"), CurrentValid(TEXT("study-mv-test-dining"), 800, 225));
        TestFalse(TEXT("A chair 235mm under the dining table is rejected"), CurrentValid(TEXT("study-mv-test-dining"), 800, 235));
        TestFalse(TEXT("A chair 300mm under the dining table is rejected"), CurrentValid(TEXT("study-mv-test-dining"), 800, 300));
        TestFalse(TEXT("A chair overlapping a sofa by 100mm is rejected"), CurrentValid(TEXT("study-mv-test-sofa"), 850, 100));
        TestTrue(TEXT("A chair 5mm away from the sofa is fine"), CurrentValid(TEXT("study-mv-test-sofa"), 850, -5));
        // and a plan for the same pair never goes deeper than the limit
        FFixture F(false, false);
        F.Add(TEXT("study-mv-test-dining"), 2000, 2000, 0);
        F.Add(TEXT("study-mv-test-chair"), 2000, 2000 + 400 + 225 - 200, 0);
        F.Add(TEXT("study-mv-test-chair"), 3000, 3000, 0);
        const FScene Scene = F.Doc.Get();
        FArrangeOptions Options;
        Options.Seed = 5;
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        TestTrue(TEXT("Plans for a table with two chairs"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            FDocument Doc = F.Doc;
            TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(Plan), Error));
            const FScene &After = Doc.Get();
            const FItem *Table = After.Items.FindByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-mv-test-dining"); });
            for (const FItem &I : After.Items)
            {
                if (I.AssetId != TEXT("study-mv-test-chair")) continue;
                const double Depth = OverlapDepth(Footprint(I, *After.Asset(I.AssetId)), Footprint(*Table, *After.Asset(Table->AssetId)));
                TestTrue(*FString::Printf(TEXT("A chair overlaps the table by at most half its depth (%.1f)"), Depth), Depth <= 225 + 1.0);
            }
        }
    }

    // ---- degenerate requests
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FArrangementSettings Settings;
        TestFalse(TEXT("An unknown room"), ArrangeRoom(Scene, FGuid::NewGuid(), &F.Profiles, Settings).bOk);
        FScene Locked = Scene;
        for (FItem &I : Locked.Items) I.bPositionLocked = true;
        const FArrangeResult R = ArrangeRoom(Locked, Locked.Rooms[0].Id, &F.Profiles, Settings);
        TestTrue(TEXT("A room whose furniture is all locked has nothing to arrange"), !R.bOk && !R.Message.IsEmpty());

        // an item that floats above the dining table with nothing known to hold it: it and what could be under it stay put
        FFixture G;
        const FGuid Floating = G.Add(TEXT("study-mv-test-coffee"), 1500, 3200, 0, 800);
        const FScene Scene2 = G.Doc.Get();
        const FArrangeResult R2 = ArrangeRoom(Scene2, Scene2.Rooms[0].Id, &G.Profiles, Settings);
        const FItem *Dining = Scene2.Items.FindByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-mv-test-dining"); });
        TestTrue(TEXT("The unsupported item and the table under it are not moved"), R2.bOk && Dining && !R2.MovableItemIds.Contains(Floating) && !R2.MovableItemIds.Contains(Dining->Id) && R2.FixedItemCount >= 3);
        for (const FArrangePlan &Plan : R2.Plans)
            TestFalse(TEXT("...and are not in any plan"), Plan.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == Floating || I.Id == Dining->Id; }));
    }
    return true;
}
// ADR-044 section 12: the lights of the recommended arrangement.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementLights, "Yohaku.Core.ArrangementLights", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementLights::RunTest(const FString &)
{
    FString Error;
    const auto AddLight = [&](FFixture &F, double X, double Z, bool bCeiling, bool bPendant, double Kelvin) {
        FEdit E;
        E.Type = EEditType::Light;
        E.Light.RoomId = F.Doc.Get().Rooms[0].Id;
        E.Light.X = X, E.Light.Z = Z;
        E.Light.Height = bCeiling ? F.Doc.Get().Rooms[0].Height : 1000;
        E.Light.bArea = false;
        E.Light.bCeiling = bCeiling, E.Light.bPendant = bPendant;
        E.Light.Pitch = -90;
        E.Light.Temperature = Kelvin;
        E.Light.Intensity = 1500;
        check(F.Doc.Commit(E, Error));
        return E.Light.Id;
    };
    const auto ItemOf = [](const FScene &S, const FArrangePlan &P, const TCHAR *ModelId) {
        FItem Out;
        for (const FItem &I : S.Items)
            if (I.AssetId == ModelId)
            {
                Out = I;
                if (const FItem *Moved = P.Poses.FindByPredicate([&](const FItem &M) { return M.Id == I.Id; })) Out = *Moved;
                break;
            }
        return Out;
    };
    const auto Seats = [&](const FScene &S, const FArrangePlan &P, const TCHAR *ModelId) {
        TArray<TArray<FVector2D>> Out;
        for (const FItem &I : S.Items)
            if (I.AssetId == ModelId)
            {
                FItem At = I;
                if (const FItem *Moved = P.Poses.FindByPredicate([&](const FItem &M) { return M.Id == I.Id; })) At = *Moved;
                Out.Add(Footprint(At, *S.Asset(I.AssetId)));
            }
        return Out;
    };
    const auto Distance = [](const TArray<TArray<FVector2D>> &Shapes, const FVector2D &P) {
        double Best = TNumericLimits<double>::Max();
        for (const TArray<FVector2D> &Poly : Shapes)
        {
            if (InPolygon(Poly, P)) return 0.0;
            for (int32 I = 0; I < Poly.Num(); ++I)
            {
                const FVector2D A = Poly[I], B = Poly[(I + 1) % Poly.Num()], D = B - A;
                const double T = FMath::Clamp(FVector2D::DotProduct(P - A, D) / FMath::Max(D.SizeSquared(), 1e-9), 0.0, 1.0);
                Best = FMath::Min(Best, FVector2D::Distance(P, A + D * T));
            }
        }
        return Best;
    };
    // What the contract says a light of this scene should be set to, worked out again from the plan's own furniture positions.
    const auto Expected = [&](const FScene &S, const FArrangePlan &P, const FLight &L) -> double {
        const TArray<TArray<FVector2D>> Rest = [&]() { TArray<TArray<FVector2D>> R = Seats(S, P, TEXT("study-mv-test-sofa")); return R; }();
        const TArray<TArray<FVector2D>> Desk = Seats(S, P, TEXT("study-mv-test-desk"));
        if (L.bCeiling && !L.bPendant) return !Rest.IsEmpty() ? 3000 : !Desk.IsEmpty() ? 4000 : 0;
        const double DR = Distance(Rest, FVector2D(L.X, L.Z)), DD = Distance(Desk, FVector2D(L.X, L.Z));
        if (DR <= 1500 && (DD > 1500 || DR <= DD)) return 2700;
        return DD <= 1500 ? 4000 : 0;
    };
    const auto Row = [](const FArrangePlan &P, const TCHAR *Key) { return P.Breakdown.FindByPredicate([&](const FRuleScore &R) { return R.Key == Key; }); };

    // ---- the living room with a dining table: a ceiling light, a pendant that hangs far from the table, no light near a wall
    {
        FFixture F;
        const FGuid Ceil = AddLight(F, 2500, 2000, true, false, 5000);
        const FGuid Pend = AddLight(F, 4200, 900, true, true, 2700);
        const FScene Scene = F.Doc.Get();
        const double RoomHeight = Scene.Rooms[0].Height;
        FArrangementSettings Settings;
        FArrangeOptions Options;
        Options.Seed = 3;
        Options.bLights = true;
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, Options);
        TestTrue(TEXT("Plans with lights"), R.bOk && R.Plans.Num() == 3);
        const FRuleScore *CurrentWall = Row(R.Current, TEXT("light_wall_wash"));
        const FRuleScore *CurrentPendant = Row(R.Current, TEXT("pendant_over_table"));
        TestTrue(TEXT("The present lights are scored too: no wall light is -10, a pendant far from the table is below +10"),
                 CurrentWall && CurrentWall->State == ERuleState::Scored && FMath::IsNearlyEqual(CurrentWall->Points, -10.0) &&
                     CurrentPendant && CurrentPendant->State == ERuleState::Scored && CurrentPendant->Points < 9.0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            const FItem Table = ItemOf(Scene, Plan, TEXT("study-mv-test-dining"));
            const FLight *NewPend = Plan.RoomLights.FindByPredicate([&](const FLight &L) { return L.Id == Pend; });
            const FLight *NewCeil = Plan.RoomLights.FindByPredicate([&](const FLight &L) { return L.Id == Ceil; });
            TestTrue(TEXT("The plan carries both existing lights"), NewPend && NewCeil);
            if (!NewPend || !NewCeil) continue;
            TestTrue(TEXT("The pendant hangs right over the middle of the dining table"),
                     FMath::Abs(NewPend->X - Table.X) < 1.0 && FMath::Abs(NewPend->Z - Table.Z) < 1.0);
            const double Gap = PendantBottomMm(*NewPend, RoomHeight) - 720;
            TestTrue(*FString::Printf(TEXT("Its bottom is 650..750mm above the table top (%.1f)"), Gap), Gap >= 650 && Gap <= 750);
            TestTrue(TEXT("The pendant length is within the saved range"), NewPend->PendantDropMm >= MinPendantDrop && NewPend->PendantDropMm <= MaxPendantDrop);
            TestEqual(TEXT("The ceiling light of a room with a sofa is 3000K"), NewCeil->Temperature, 3000.0);
            for (const FLight &L : Plan.RoomLights)
            {
                const double K = Expected(Scene, Plan, L);
                if (K > 0) TestEqual(TEXT("Every light that has a use has the temperature of that use"), L.Temperature, K);
            }
            TestEqual(TEXT("Exactly one wall-washing light is added"), Plan.AddedLights.Num(), 1);
            if (Plan.AddedLights.Num() == 1)
            {
                const FLight &N = Plan.AddedLights[0];
                const double ToWall = FMath::Min(FMath::Min(N.X, 5000 - N.X), FMath::Min(N.Z, 4000 - N.Z)) - 50; // from the wall's inner face
                TestTrue(*FString::Printf(TEXT("The new light stands 300mm from the wall (%.1f)"), ToWall), FMath::Abs(ToWall - 300) < 1.0);
                TestTrue(TEXT("It is a 400 lm, 2700K point light at 1200mm"),
                         N.Height == 1200 && N.Temperature == 2700 && N.Intensity == 400 && !N.bArea && !N.bCeiling && !N.bPendant && !N.bSwitch && N.bOn);
                TestTrue(TEXT("It is beside the sofa"), Distance(Seats(Scene, Plan, TEXT("study-mv-test-sofa")), FVector2D(N.X, N.Z)) <= 1500);
                TestFalse(TEXT("It does not stand in any furniture"), Distance(Seats(Scene, Plan, TEXT("study-mv-test-dining")), FVector2D(N.X, N.Z)) <= 0);
            }
            for (const TCHAR *Key : {TEXT("pendant_over_table"), TEXT("light_colour_temp"), TEXT("light_wall_wash")})
            {
                const FRuleScore *S = Row(Plan, Key);
                TestTrue(*FString::Printf(TEXT("%s is satisfied and worth +10"), Key), S && S->State == ERuleState::Scored && FMath::IsNearlyEqual(S->Points, 10.0));
            }
            double Sum = 0;
            for (const FRuleScore &S : Plan.Breakdown) Sum += S.Points;
            TestTrue(TEXT("The total is still the sum of the breakdown"), FMath::Abs(Sum - Plan.Total) < 1e-9);
            TestTrue(TEXT("The card says what changes"), !Plan.LightSummary.IsEmpty());

            // one edit does it all, and one undo restores furniture and lights
            FDocument Doc = F.Doc;
            TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(Plan), Error));
            TestEqual(TEXT("One light added"), Doc.Get().Lights.Num(), 3);
            TestTrue(TEXT("The pendant is where the plan says"), Doc.Get().Lights.FindByPredicate([&](const FLight &L) { return L.Id == Pend; })->X == NewPend->X);
            FScene Round;
            const FScene Arranged = Doc.Get();
            const FAssetResolver Resolve = [&](const FString &Id, const FString &, FAsset &Out, FString &) {
                const FAsset *Found = Arranged.Asset(Id);
                if (Found) Out = *Found;
                return Found != nullptr;
            };
            TestTrue(TEXT("The arranged scene saves and loads as it is"), Decode(Encode(Arranged), Round, Error, Resolve) && Round == Arranged);
            TestTrue(TEXT("...with a version that carries the pendant length"), Encode(Doc.Get()).Contains(TEXT("\"version\": 13")));
            TestTrue(TEXT("One undo returns furniture and lights"), Doc.Undo() && Doc.Get() == Scene);
            // a second light, or a change to anything but position / colour temperature / pendant length, is refused
            FEdit Two = ArrangementEdit(Plan);
            FLight Extra = Plan.AddedLights.IsEmpty() ? FLight() : Plan.AddedLights[0];
            Extra.Id = FGuid::NewGuid();
            Extra.RoomId = Scene.Rooms[0].Id;
            Two.LightPoses.Add(Extra);
            TestFalse(TEXT("Two new lights in one plan are refused"), F.Doc.Commit(Two, Error));
            FEdit Dim = ArrangementEdit(Plan);
            for (FLight &L : Dim.LightPoses)
                if (L.Id == Ceil) L.Intensity = 100;
            TestFalse(TEXT("Changing the brightness through a plan is refused"), F.Doc.Commit(Dim, Error));
            TestTrue(TEXT("A refused plan leaves the scene alone"), F.Doc.Get() == Scene);
        }

        // "照明も提案する" off: the same furniture, no light change, lighting rows say so
        FArrangeOptions NoLights = Options;
        NoLights.bLights = false;
        const FArrangeResult Plain = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, NoLights);
        TestTrue(TEXT("Plans without lights"), Plain.bOk && Plain.Plans.Num() == R.Plans.Num());
        for (const FArrangePlan &Off : Plain.Plans)
        {
            TestTrue(TEXT("No light is changed or added when lights are not proposed"), Off.ChangedLights.IsEmpty() && Off.AddedLights.IsEmpty() && Off.LightSummary.IsEmpty());
            double LightPoints = 0;
            for (const TCHAR *Key : {TEXT("pendant_over_table"), TEXT("light_colour_temp"), TEXT("light_wall_wash")})
            {
                const FRuleScore *S = Row(Off, Key);
                TestTrue(*FString::Printf(TEXT("%s is unchanged without lights"), Key), S && S->State == ERuleState::Unchanged && S->Points == 0);
            }
            const FArrangePlan *Same = R.Plans.FindByPredicate([&](const FArrangePlan &P) { return P.Poses == Off.Poses; });
            TestTrue(TEXT("The furniture of every plan is exactly the one found with lights"), Same != nullptr);
            if (Same)
            {
                for (const TCHAR *Key : {TEXT("pendant_over_table"), TEXT("light_colour_temp"), TEXT("light_wall_wash")}) LightPoints += Row(*Same, Key)->Points;
                TestTrue(TEXT("The totals differ by exactly the lighting rows"), FMath::Abs(Same->Total - LightPoints - Off.Total) < 1e-9);
            }
        }

        // a rule that is switched off proposes nothing of its kind
        const struct { const TCHAR *Key; } Rules[] = {{TEXT("pendant_over_table")}, {TEXT("light_colour_temp")}, {TEXT("light_wall_wash")}};
        for (const auto &Rule : Rules)
        {
            FArrangementSettings OffSettings;
            OffSettings.On[Rule.Key] = false;
            const FArrangeResult Half = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, OffSettings, Options);
            TestTrue(TEXT("Plans with one lighting rule off"), Half.bOk && Half.Plans.Num() > 0);
            for (const FArrangePlan &Plan : Half.Plans)
            {
                const FRuleScore *S = Row(Plan, Rule.Key);
                TestTrue(*FString::Printf(TEXT("%s shows as off with 0 points"), Rule.Key), S && S->State == ERuleState::Off && S->Points == 0);
                const FLight *Pend2 = Plan.RoomLights.FindByPredicate([&](const FLight &L) { return L.Id == Pend; });
                const FLight *Ceil2 = Plan.RoomLights.FindByPredicate([&](const FLight &L) { return L.Id == Ceil; });
                if (FCString::Strcmp(Rule.Key, TEXT("pendant_over_table")) == 0) TestTrue(TEXT("The pendant stays where it is"), Pend2->X == 4200 && Pend2->Z == 900 && Pend2->PendantDropMm == 0);
                if (FCString::Strcmp(Rule.Key, TEXT("light_colour_temp")) == 0) TestTrue(TEXT("No colour temperature changes"), Ceil2->Temperature == 5000 && Pend2->Temperature == 2700);
                if (FCString::Strcmp(Rule.Key, TEXT("light_wall_wash")) == 0) TestTrue(TEXT("No light is added"), Plan.AddedLights.IsEmpty());
                double Sum = 0;
                for (const FRuleScore &Row2 : Plan.Breakdown) Sum += Row2.Points;
                TestTrue(TEXT("The total is still the sum of the breakdown with a lighting rule off"), FMath::Abs(Sum - Plan.Total) < 1e-9);
            }
        }
    }

    // ---- when the wall light is not added: a light already within 600mm of a wall; a room without a sofa or an armchair; a room without any light
    {
        FFixture F;
        AddLight(F, 2500, 2000, true, false, 5000);
        AddLight(F, 400, 3600, false, false, 2700); // 350mm from the wall's face: it already washes a wall
        FArrangeOptions Options;
        Options.Seed = 3;
        Options.bLights = true;
        const FScene Scene = F.Doc.Get();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        TestTrue(TEXT("Plans with a wall light present"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans) TestTrue(TEXT("No light is added when one is already within 600mm of a wall"), Plan.AddedLights.IsEmpty());
    }
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-dining"), 1500, 3200, 0);
        F.Add(TEXT("study-mv-test-chair"), 700, 3200, 1.0);
        AddLight(F, 2500, 2000, true, false, 5000);
        FArrangeOptions Options;
        Options.Seed = 3;
        Options.bLights = true;
        const FScene Scene = F.Doc.Get();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        TestTrue(TEXT("Plans for a room without a sofa"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            TestTrue(TEXT("No light is added without a seat"), Plan.AddedLights.IsEmpty());
            TestTrue(TEXT("A ceiling light is left alone when the room has no seat, bed or desk"), Plan.ChangedLights.IsEmpty());
            const FRuleScore *S = Row(Plan, TEXT("light_wall_wash"));
            TestTrue(TEXT("The wall-light rule has no target without a seat"), S && S->State == ERuleState::NoTarget && S->Points == 0);
        }
    }
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 3300, 1200, 0);
        AddLight(F, 2500, 2000, true, false, 5000);
        FArrangeOptions Options;
        Options.Seed = 3;
        Options.bLights = true;
        FScene Scene = F.Doc.Get();
        Scene.Lights.Reset(); // no light at all
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        TestTrue(TEXT("Plans for a room without a light"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            TestTrue(TEXT("No light is added to a room that has none"), Plan.AddedLights.IsEmpty() && Plan.ChangedLights.IsEmpty());
            TestTrue(TEXT("Every lighting rule has no target"), Row(Plan, TEXT("light_colour_temp"))->State == ERuleState::NoTarget && Row(Plan, TEXT("pendant_over_table"))->State == ERuleState::NoTarget);
        }
    }

    // ---- a desk and no seat: the ceiling light is 4000K; a lamp by the desk follows the desk
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-desk"), 3000, 3600, 0);
        AddLight(F, 2500, 2000, true, false, 2700);
        AddLight(F, 3000, 3000, false, false, 2700);
        FArrangeOptions Options;
        Options.Seed = 3;
        Options.bLights = true;
        const FScene Scene = F.Doc.Get();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        TestTrue(TEXT("Plans for a desk"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            TestTrue(TEXT("No seat means no wall light"), Plan.AddedLights.IsEmpty());
            for (const FLight &L : Plan.RoomLights)
            {
                const double K = Expected(Scene, Plan, L);
                if (K > 0) TestEqual(TEXT("A desk-only room: the ceiling light is 4000K; a lamp within 1.5m of the desk is 4000K"), L.Temperature, K);
            }
            const FLight *Ceiling = Plan.RoomLights.FindByPredicate([](const FLight &L) { return L.bCeiling; });
            TestTrue(TEXT("The ceiling light of a desk-only room is 4000K"), Ceiling && Ceiling->Temperature == 4000);
        }
    }
    return true;
}
#endif
