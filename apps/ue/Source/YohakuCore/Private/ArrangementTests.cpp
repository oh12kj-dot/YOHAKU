#include "Arrangement.h"
#include "FurnitureSupport.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/SecureHash.h"
#include "ArrangementTestSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace Yohaku;
using namespace Yohaku::ArrangementTestSupport;

namespace
{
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
        {TEXT("study-mv-test-lowtable"), TEXT("dining_table"), TEXT("free"), TEXT("+y"), 800, 600, 500, TEXT("#8a6a4a")},
        {TEXT("study-mv-test-pouf"), TEXT("other"), TEXT("free"), TEXT("+y"), 400, 400, 350, TEXT("#8a6a4a")},
        {TEXT("study-mv-test-table600"), TEXT("dining_table"), TEXT("free"), TEXT("+y"), 800, 600, 600, TEXT("#8a6a4a")},
        {TEXT("text-test-kitchen"), TEXT("appliance"), TEXT("wall"), TEXT("-y"), 1800, 600, 900, TEXT("#d0d0d0")},
        {TEXT("study-mv-test-fridge"), TEXT("appliance"), TEXT("wall"), TEXT("+y"), 600, 600, 1800, TEXT("#d0d0d0")},
        {TEXT("study-mv-test-bed"), TEXT("bed"), TEXT("wall"), TEXT("+y"), 1400, 2000, 500, TEXT("#d8d0c8")},
        {TEXT("study-mv-test-armchair"), TEXT("armchair"), TEXT("free"), TEXT("+y"), 800, 800, 800, TEXT("#6a7f98")},
        {TEXT("study-mv-test-side"), TEXT("side_table"), TEXT("free"), TEXT("+y"), 400, 400, 500, TEXT("#8a6a4a")},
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
struct FFixture : FTestFixtureBase
{
    FGuid Locked, Tv, Board, Sofa;
    FGuid Add(const TCHAR *ModelId, double X, double Z, double Yaw, double Base = 0, bool bLock = false)
    {
        return AddModel(Model(ModelId), X, Z, Yaw, Base, bLock);
    }
    FFixture(bool bWithDoor = true, bool bScatter = true, bool bWithWindow = true)
    {
        ParseProfiles(Models(), false);
        if (bWithDoor)
            AddDoor();
        if (bWithWindow)
            AddWindow();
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
    for (const double Extra : {300., 450., 600., 800.}) // end points on rings around the piece (a finer ring set: 32 directions)
        for (int32 K = 0; K < 32; ++K)
        {
            const double Angle = K * UE_DOUBLE_PI / 16;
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
// ADR-044 section 15, written independently of the planner: the conditions on chairs/stools at tables, in front of sofas and
// armchairs, and in front of appliances, judged on the scene's footprints. Returns what is violated (empty = none).
const FTestModel *ModelOfAsset(const FString &Id)
{
    for (const FTestModel &M : Models())
        if (Id == M.Id) return &M;
    return nullptr;
}
TArray<FString> Section15(const FScene &S)
{
    TArray<FString> Out;
    auto Front = [](const FItem &I, const FTestModel &M) { return FurnitureFront(I, FCString::Strcmp(M.Front, TEXT("+y")) == 0); };
    auto Poly = [](const FVector2D &C, const FVector2D &F, double W, double From, double To) // strip across the front direction, From..To along F from C
    {
        const FVector2D R(F.Y, -F.X);
        return TArray<FVector2D>{C + F * From - R * (W / 2), C + F * From + R * (W / 2), C + F * To + R * (W / 2), C + F * To - R * (W / 2)};
    };
    for (const FItem &A : S.Items)
    {
        const FTestModel *MA = ModelOfAsset(A.AssetId);
        if (!MA) continue;
        const FString CatA = MA->Category;
        const FVector2D CA(A.X, A.Z);
        const FVector2D FA = Front(A, *MA);
        if (CatA == TEXT("chair") || CatA == TEXT("stool"))
            for (const FItem &T : S.Items)
            {
                const FTestModel *MT = ModelOfAsset(T.AssetId);
                if (!MT || (FCString::Strcmp(MT->Category, TEXT("dining_table")) != 0 && FCString::Strcmp(MT->Category, TEXT("desk")) != 0)) continue;
                if (OverlapDepth(Footprint(A, *S.Asset(A.AssetId)), Footprint(T, *S.Asset(T.AssetId))) <= 0.5) continue;
                if (MT->H < 550) Out.Add(A.AssetId + TEXT(" under a low table"));
                if (CatA == TEXT("chair"))
                {
                    if (FVector2D::DotProduct(FA, (FVector2D(T.X, T.Z) - CA).GetSafeNormal()) < 0.7 - 1e-6) Out.Add(A.AssetId + TEXT(" at a table, not facing it"));
                    // rear 45% of the chair's depth
                    if (OverlapDepth(Poly(CA, FA, MA->W, -MA->D / 2, -MA->D / 2 + 0.45 * MA->D), Footprint(T, *S.Asset(T.AssetId))) > 1.0) Out.Add(A.AssetId + TEXT(" backrest overlaps the table"));
                }
            }
        const bool bSeat = CatA == TEXT("sofa") || CatA == TEXT("armchair");
        const bool bApp = CatA == TEXT("appliance");
        if (!bSeat && !bApp) continue;
        const double Clear = bSeat ? 600 : (MA->W >= 1200 ? 900 : 600);
        const TArray<FVector2D> Region = Poly(CA, FA, MA->W, MA->D / 2, MA->D / 2 + Clear);
        for (const FItem &B : S.Items)
        {
            if (B.Id == A.Id) continue;
            const FTestModel *MB = ModelOfAsset(B.AssetId);
            if (!MB) continue;
            const FString CatB = MB->Category;
            const bool bOk = CatB == TEXT("rug") || (bSeat && (CatB == TEXT("coffee_table") || CatB == TEXT("side_table") || CatB == TEXT("lamp") || CatB == TEXT("plant") ||
                                                                   (CatB == TEXT("dining_table") && MB->H < 550))); // ADR-044 16.1: a table under 550mm is a low table
            if (bOk) continue;
            if (A.bPositionLocked && B.bPositionLocked) continue;
            if (OverlapDepth(Region, Footprint(B, *S.Asset(B.AssetId))) > 1.0) Out.Add(B.AssetId + TEXT(" in front of ") + A.AssetId);
        }
    }
    // ---- 15.2, again independent of the planner: 5 (space to use), 6 (chairs), 8 (tipping)
    auto Rect = [](const FVector2D &C, const FVector2D &U, double Hu, const FVector2D &V, double Hv)
    { return TArray<FVector2D>{C - U * Hu - V * Hv, C + U * Hu - V * Hv, C + U * Hu + V * Hv, C - U * Hu + V * Hv}; };
    auto Blocked = [&](const TArray<FVector2D> &Region, const FItem &Owner, bool bIgnoreSeats, bool bRoom)
    {
        if (bRoom && !ContainsFootprint(*S.Room(Owner.RoomId), Region)) return true;
        for (const FItem &B : S.Items)
        {
            const FTestModel *MB = ModelOfAsset(B.AssetId);
            if (B.Id == Owner.Id || !MB || FCString::Strcmp(MB->Category, TEXT("rug")) == 0) continue;
            if (bIgnoreSeats && (FCString::Strcmp(MB->Category, TEXT("chair")) == 0 || FCString::Strcmp(MB->Category, TEXT("stool")) == 0)) continue;
            if (Owner.bPositionLocked && B.bPositionLocked) continue;
            if (B.BaseHeight > 0) continue;
            if (OverlapDepth(Region, Footprint(B, *S.Asset(B.AssetId))) > 1.0) return true;
        }
        return false;
    };
    bool bAnyTable = false;
    for (const FItem &T : S.Items)
        if (const FTestModel *MT = ModelOfAsset(T.AssetId)) bAnyTable |= FCString::Strcmp(MT->Category, TEXT("dining_table")) == 0 || FCString::Strcmp(MT->Category, TEXT("desk")) == 0;
    for (const FItem &A : S.Items)
    {
        const FTestModel *MA = ModelOfAsset(A.AssetId);
        if (!MA) continue;
        const FString Cat = MA->Category;
        const FVector2D C(A.X, A.Z), F = Front(A, *MA), R(F.Y, -F.X);
        if (Cat == TEXT("bed"))
        {
            bool bFreeSide = false;
            for (const double Side : {-1.0, 1.0})
            {
                const TArray<FVector2D> Region = MA->W >= MA->D ? Rect(C + F * (Side * (MA->D / 2 + 250)), R, MA->W / 2, F, 250) : Rect(C + R * (Side * (MA->W / 2 + 250)), R, 250, F, MA->D / 2);
                bFreeSide |= !Blocked(Region, A, false, true);
            }
            if (!bFreeSide && !A.bPositionLocked) Out.Add(A.AssetId + TEXT(" has no free side"));
        }
        if (Cat == TEXT("desk") && Blocked(Rect(C + F * (MA->D / 2 + 375), R, MA->W / 2, F, 375), A, true, true)) Out.Add(A.AssetId + TEXT(" front blocked"));
        if (Cat == TEXT("chair"))
        {
            const FVector2D FrontMid = C + F * (MA->D / 2 + 300);
            const TArray<FVector2D> Reach = Rect(FrontMid, R, MA->W / 2, F, 300);
            const FItem *Target = nullptr;
            for (const FItem &T : S.Items)
            {
                const FTestModel *MT = ModelOfAsset(T.AssetId);
                if (!MT || (FCString::Strcmp(MT->Category, TEXT("dining_table")) != 0 && FCString::Strcmp(MT->Category, TEXT("desk")) != 0)) continue;
                if (OverlapDepth(Reach, Footprint(T, *S.Asset(T.AssetId))) > 1.0 && FVector2D::DotProduct(F, (FVector2D(T.X, T.Z) - C).GetSafeNormal()) >= 0.7 - 1e-6) Target = &T;
            }
            if (!Target && bAnyTable && !A.bPositionLocked) Out.Add(A.AssetId + TEXT(" has no table to face"));
            if (Target && FCString::Strcmp(ModelOfAsset(Target->AssetId)->Category, TEXT("dining_table")) == 0 &&
                Blocked(Rect(C - F * (MA->D / 2 + 150), R, MA->W / 2, F, 150), A, false, true))
                Out.Add(A.AssetId + TEXT(" no room to pull back"));
        }
        if ((Cat == TEXT("chair") || Cat == TEXT("armchair")) && !A.bPositionLocked && !ContainsFootprint(*S.Room(A.RoomId), Rect(C + F * (MA->D / 2 + 150), R, MA->W / 2, F, 150)))
            Out.Add(A.AssetId + TEXT(" faces a wall"));
        if (MA->H >= 1200 && A.BaseHeight <= 0)
        {
            const TArray<FVector2D> Zone = Rect(C + F * (MA->D / 2 + MA->H / 2), R, MA->W / 2, F, MA->H / 2);
            for (const FItem &B : S.Items)
            {
                const FTestModel *MB = ModelOfAsset(B.AssetId);
                if (!MB || B.Id == A.Id || (A.bPositionLocked && B.bPositionLocked)) continue;
                const FString CB = MB->Category;
                if ((CB == TEXT("bed") || CB == TEXT("sofa") || CB == TEXT("armchair")) && OverlapDepth(Zone, Footprint(B, *S.Asset(B.AssetId))) > 1.0) Out.Add(A.AssetId + TEXT(" tips onto ") + B.AssetId);
            }
        }
    }
    return Out;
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
        TestEqual(TEXT("34 rules in the table of section 2.1 (and 15.2)"), ArrangementRuleInfos().Num(), 34);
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
            TestEqual(TEXT("Section 15 holds in every plan"), Section15(After).Num(), 0);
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
            TestEqual(TEXT("A row for each of the 34 rules"), Plan.Breakdown.Num(), 34);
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

    // ---- ADR-044 section 15 (replaces 11.1): a chair tucks under a table only facing it, with its backrest side clear, and only
    //      under a table that is high enough; nothing may stand in front of a sofa / armchair / appliance
    {
        const double Pi = UE_DOUBLE_PI;
        // true when the present layout keeps the conditions
        auto Valid = [&](TFunctionRef<void(FFixture &)> Build)
        {
            FFixture F(false, false);
            Build(F);
            const FScene Scene = F.Doc.Get();
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), FArrangeOptions());
            return R.bOk && R.bCurrentValid;
        };
        // a chair on the +Z side of a table at (2000,2000), overlapping the table top by Depth mm along Z; yaw Pi faces it, 0 turns its back
        auto AtTable = [&](const TCHAR *Table, double TableDepth, double Yaw, double Depth)
        {
            return Valid([&](FFixture &F)
            {
                F.Add(Table, 2000, 2000, 0);
                F.Add(TEXT("study-mv-test-chair"), 2000, 2000 + TableDepth / 2 + 225 - Depth, Yaw);
            });
        };
        TestTrue(TEXT("A chair facing the dining table tucked 200mm is allowed"), AtTable(TEXT("study-mv-test-dining"), 800, Pi, 200));
        TestTrue(TEXT("A chair facing the table tucked 240mm (front 55% of 450 = 247) is allowed"), AtTable(TEXT("study-mv-test-dining"), 800, Pi, 240));
        TestFalse(TEXT("A chair facing the table tucked 260mm has its backrest side (rear 45%) in the table: rejected"), AtTable(TEXT("study-mv-test-dining"), 800, Pi, 260));
        TestFalse(TEXT("A chair facing the table tucked 300mm is rejected"), AtTable(TEXT("study-mv-test-dining"), 800, Pi, 300));
        TestFalse(TEXT("A chair with its back to the table, 100mm in, is rejected"), AtTable(TEXT("study-mv-test-dining"), 800, 0, 100));
        TestFalse(TEXT("A chair with its back to the table, 20mm in, is rejected"), AtTable(TEXT("study-mv-test-dining"), 800, 0, 20));
        TestFalse(TEXT("A chair turned sideways to the table, 100mm in, is rejected"), AtTable(TEXT("study-mv-test-dining"), 800, Pi / 2, 100));
        TestFalse(TEXT("A chair with its back to the only table, even 5mm clear of it, has nowhere to go (15.2 (6))"), AtTable(TEXT("study-mv-test-dining"), 800, 0, -5));
        TestFalse(TEXT("A chair facing a low table (500mm high), 100mm in, is rejected"), AtTable(TEXT("study-mv-test-lowtable"), 600, Pi, 100));
        TestTrue(TEXT("A chair facing a low table but clear of it is fine"), AtTable(TEXT("study-mv-test-lowtable"), 600, Pi, -5));
        TestTrue(TEXT("A chair facing a 600mm high dining table tucked 100mm is allowed (the threshold is 550mm)"), AtTable(TEXT("study-mv-test-table600"), 600, Pi, 100));
        TestTrue(TEXT("A chair facing a desk (720mm) tucked 200mm is allowed"), AtTable(TEXT("study-mv-test-desk"), 600, Pi, 200));
        TestFalse(TEXT("A chair overlapping a sofa by 100mm is rejected"), Valid([&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-sofa"), 2000, 2000, Pi);
            F.Add(TEXT("study-mv-test-chair"), 2000, 2000 + 425 + 225 - 100, 0);
        }));

        // the front of a sofa / armchair: 600mm; a coffee table is fine, a chair is not
        for (const TCHAR *Seat : {TEXT("study-mv-test-sofa"), TEXT("study-mv-test-armchair")})
        {
            const double D = FCString::Strcmp(Seat, TEXT("study-mv-test-sofa")) == 0 ? 850 : 800;
            auto InFront = [&](const TCHAR *Other, double Gap, double OtherDepth)
            {
                return Valid([&](FFixture &F)
                {
                    F.Add(Seat, 2000, 1500, 0); // front is +Z
                    F.Add(Other, 2000, 1500 + D / 2 + Gap + OtherDepth / 2, 0);
                });
            };
            TestFalse(*FString::Printf(TEXT("%s: a chair 300mm in front is rejected"), Seat), InFront(TEXT("study-mv-test-chair"), 300, 450));
            TestFalse(*FString::Printf(TEXT("%s: a chair 580mm in front is rejected"), Seat), InFront(TEXT("study-mv-test-chair"), 580, 450));
            TestTrue(*FString::Printf(TEXT("%s: a chair 650mm in front is fine"), Seat), InFront(TEXT("study-mv-test-chair"), 650, 450));
            TestTrue(*FString::Printf(TEXT("%s: a coffee table 150mm in front is fine"), Seat), InFront(TEXT("study-mv-test-coffee"), 150, 500));
            TestFalse(*FString::Printf(TEXT("%s: a dining table 300mm in front is rejected"), Seat), InFront(TEXT("study-mv-test-dining"), 300, 800));
            TestFalse(*FString::Printf(TEXT("%s: a cabinet 300mm in front is rejected"), Seat), InFront(TEXT("study-mv-test-cabinet"), 300, 400));
            TestTrue(*FString::Printf(TEXT("%s: a chair behind it is fine"), Seat), Valid([&](FFixture &F)
            {
                F.Add(Seat, 2000, 2000, 0);
                F.Add(TEXT("study-mv-test-chair"), 2000, 2000 - D / 2 - 5 - 225, 0);
            }));
        }
        TestTrue(TEXT("A chair beside a sofa, outside its width, is fine"), Valid([&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-sofa"), 2000, 1500, 0);
            F.Add(TEXT("study-mv-test-chair"), 2000 + 900 + 5 + 225, 1500 + 425 + 100, 0);
        }));

        // the front of an appliance: 900mm when it is 1200mm wide or more (a kitchen, front -y like the user's), else 600mm; locked too
        auto InFrontOfAppliance = [&](const TCHAR *App, double X, double FrontFace, double Gap, bool bLock)
        {
            return Valid([&](FFixture &F)
            {
                F.Add(App, X, 400, FCString::Strncmp(App, TEXT("text-"), 5) == 0 ? Pi : 0.0, 0, bLock); // text models face -Y: at yaw 180 the kitchen faces +Z, like a photo model at yaw 0
                F.Add(TEXT("study-mv-test-chair"), X, FrontFace + Gap + 225, 0);
            });
        };
        TestFalse(TEXT("A chair 600mm in front of the locked kitchen (1800 wide) is rejected"), InFrontOfAppliance(TEXT("text-test-kitchen"), 2500, 700, 600, true));
        TestFalse(TEXT("A chair 850mm in front of the locked kitchen is rejected"), InFrontOfAppliance(TEXT("text-test-kitchen"), 2500, 700, 850, true));
        TestTrue(TEXT("A chair 950mm in front of the locked kitchen is fine"), InFrontOfAppliance(TEXT("text-test-kitchen"), 2500, 700, 950, true));
        TestFalse(TEXT("A chair 300mm in front of a 600mm wide appliance is rejected"), InFrontOfAppliance(TEXT("study-mv-test-fridge"), 1000, 700, 300, true));
        TestTrue(TEXT("A chair 650mm in front of a 600mm wide appliance is fine (600mm clearance only)"), InFrontOfAppliance(TEXT("study-mv-test-fridge"), 1000, 700, 650, true));
        TestFalse(TEXT("The same holds for an appliance that is not locked"), InFrontOfAppliance(TEXT("text-test-kitchen"), 2500, 700, 600, false));

        // plans: every plan keeps the conditions (a locked kitchen, a sofa, an armchair, a table with four chairs)
        FFixture F(false, false);
        F.Add(TEXT("text-test-kitchen"), 2500, 400, Pi, 0, true);
        F.Add(TEXT("study-mv-test-sofa"), 800, 3300, Pi);
        F.Add(TEXT("study-mv-test-armchair"), 1200, 2400, 0.5);
        F.Add(TEXT("study-mv-test-coffee"), 1300, 2800, 0);
        F.Add(TEXT("study-mv-test-dining"), 3600, 2200, 0);
        for (const FVector2D &C : {FVector2D(3600, 1750), FVector2D(3600, 2650), FVector2D(3000, 2200), FVector2D(4200, 2200)})
            F.Add(TEXT("study-mv-test-chair"), C.X, C.Y, 0.3);
        const FScene Scene = F.Doc.Get();
        for (const int32 Seed : {5, 6})
        {
            FArrangeOptions Options;
            Options.Seed = Seed;
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
            TestTrue(TEXT("Plans for the kitchen room"), R.bOk && R.Plans.Num() > 0);
            for (const FArrangePlan &Plan : R.Plans)
            {
                FDocument Doc = F.Doc;
                TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(Plan), Error));
                const TArray<FString> V = Section15(Doc.Get());
                TestEqual(*FString::Printf(TEXT("Section 15 violations in a plan (seed %d): %s"), Seed, V.Num() ? *V[0] : TEXT("none")), V.Num(), 0);
            }
        }
    }

    // ---- ADR-044 section 15.2: space to use (5), chairs with somewhere to go (6), more places to walk to (7), tipping furniture (8)
    {
        const double Pi = UE_DOUBLE_PI;
        auto Valid = [&](bool bDoor, TFunctionRef<void(FFixture &)> Build, TArray<FString> *NotesOut = nullptr)
        {
            FFixture F(bDoor, false);
            Build(F);
            const FScene Scene = F.Doc.Get();
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), FArrangeOptions());
            if (NotesOut) *NotesOut = R.Notes;
            return R.bOk && R.bCurrentValid;
        };
        // (5) a bed keeps one long side free (500mm); the bed is 1400 x 2000 at (2500,2000), its sides are x = 1800 and 3200
        auto BedWithShelves = [&](bool bWest, bool bEast)
        {
            return Valid(false, [&](FFixture &F)
            {
                F.Add(TEXT("study-mv-test-bed"), 2500, 2000, 0);
                if (bWest) F.Add(TEXT("study-mv-test-shelf"), 1800 - 150 - 100, 2000, -Pi / 2); // 100mm from the bed, inside its 500mm side strip
                if (bEast) F.Add(TEXT("study-mv-test-shelf"), 3200 + 150 + 100, 2000, Pi / 2);
            });
        };
        TestTrue(TEXT("A bed with both sides free is fine"), BedWithShelves(false, false));
        TestTrue(TEXT("A bed with one side blocked keeps the other: fine"), BedWithShelves(true, false));
        TestFalse(TEXT("A bed with both long sides blocked within 500mm is rejected"), BedWithShelves(true, true));
        // (5) 750mm in front of a desk; the desk's chair may stand there
        auto DeskWith = [&](const TCHAR *Other, double Gap, double Depth, double Yaw)
        {
            return Valid(false, [&](FFixture &F)
            {
                F.Add(TEXT("study-mv-test-desk"), 2500, 2000, 0); // 1200 x 600, front +Z, front face at z = 2300
                F.Add(Other, 2500, 2300 + Gap + Depth / 2, Yaw);
            });
        };
        TestFalse(TEXT("A cabinet 300mm in front of a desk is rejected"), DeskWith(TEXT("study-mv-test-cabinet"), 300, 400, 0));
        TestTrue(TEXT("A cabinet 800mm in front of a desk is fine"), DeskWith(TEXT("study-mv-test-cabinet"), 800, 400, 0));
        TestTrue(TEXT("The desk's own chair in front of it is fine"), DeskWith(TEXT("study-mv-test-chair"), 100, 450, Pi));
        // (5) 300mm behind a dining chair
        auto DiningChairBehind = [&](double TableZ, const TCHAR *Behind, double Gap)
        {
            return Valid(false, [&](FFixture &F)
            {
                F.Add(TEXT("study-mv-test-dining"), 2500, TableZ, 0);
                const double ChairZ = TableZ + 400 + 225 - 100; // tucked 100mm, facing the table
                F.Add(TEXT("study-mv-test-chair"), 2500, ChairZ, Pi);
                if (Behind) F.Add(Behind, 2500, ChairZ + 225 + Gap + 200, 0); // a cabinet 400 deep
            });
        };
        TestFalse(TEXT("A cabinet 100mm behind a dining chair is rejected"), DiningChairBehind(2000, TEXT("study-mv-test-cabinet"), 100));
        TestTrue(TEXT("A cabinet 400mm behind a dining chair is fine"), DiningChairBehind(2000, TEXT("study-mv-test-cabinet"), 400));
        TestFalse(TEXT("A dining chair with its back 100mm from the wall is rejected"), DiningChairBehind(3100, nullptr, 0));
        TestTrue(TEXT("A dining chair with its back 500mm from the wall is fine"), DiningChairBehind(2700, nullptr, 0));

        // (6) a chair needs a table or desk 600mm in front of it, and must not look at a wall (300mm); an armchair neither
        TestTrue(TEXT("A chair facing a table 300mm away is fine"), Valid(false, [&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-dining"), 2500, 2000, 0);
            F.Add(TEXT("study-mv-test-chair"), 2500, 2000 + 400 + 300 + 225, Pi);
        }));
        TestFalse(TEXT("A chair far from every table is rejected"), Valid(false, [&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-dining"), 1200, 1000, 0);
            F.Add(TEXT("study-mv-test-chair"), 3800, 2800, Pi);
        }));
        TestFalse(TEXT("A chair that faces a table's back side is rejected"), Valid(false, [&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-dining"), 2500, 2000, 0);
            F.Add(TEXT("study-mv-test-chair"), 2500, 2000 + 400 + 300 + 225, 0);
        }));
        TestFalse(TEXT("An armchair facing a wall 200mm away is rejected"), Valid(false, [&](FFixture &F) { F.Add(TEXT("study-mv-test-armchair"), 2500, 3950 - 200 - 400, 0); }));
        TestTrue(TEXT("An armchair facing a wall 400mm away is fine"), Valid(false, [&](FFixture &F) { F.Add(TEXT("study-mv-test-armchair"), 2500, 3950 - 400 - 400, 0); }));
        TArray<FString> NoTableNotes;
        TestTrue(TEXT("Without any table or desk in the room a chair is not a violation (it cannot be kept), and the room says so"),
                 Valid(false, [&](FFixture &F) { F.Add(TEXT("study-mv-test-chair"), 2500, 2000, 0); F.Add(TEXT("study-mv-test-sofa"), 1200, 1200, 0); }, &NoTableNotes) &&
                     NoTableNotes.ContainsByPredicate([](const FString &N) { return N.Contains(TEXT("椅子")); }));

        // (7) the other door, the fronts of appliances: a row of tables from wall to wall seals the half of the room beyond it
        auto Sealed = [&](int32 Gap, bool bSecondDoor, bool bKitchen)
        {
            return Valid(true, [&](FFixture &F)
            {
                FString Err;
                if (bSecondDoor)
                {
                    FEdit D;
                    D.Type = EEditType::Opening;
                    D.Opening = DoorDefaults(EDoorType::Hinged);
                    D.Opening.WallId = FGuid(0, 0, 0, 2); // the wall at Z = 4000
                    D.Opening.Offset = 3600;
                    check(F.Doc.Commit(D, Err));
                }
                if (bKitchen) F.Add(TEXT("text-test-kitchen"), 2500, 3650, 0, 0, true); // front -Z, locked, against the wall at Z = 4000
                for (int32 K = 0; K < 4; ++K)
                    if (K != Gap) F.Add(TEXT("study-mv-test-dining"), 655 + 1202 * K, 2000, 0); // 1200 x 800 tables, wall to wall at Z = 2000 (2mm apart; low, so they tip onto nothing)
            });
        };
        TestTrue(TEXT("Control: a row of tables with one gap lets people through to the second door"), Sealed(1, true, false));
        TestFalse(TEXT("A row of tables that cuts the entrance off from the other door is rejected"), Sealed(-1, true, false));
        TestTrue(TEXT("Control: with a gap, the front of the locked kitchen can be reached"), Sealed(1, false, true));
        TestFalse(TEXT("A row of tables that cuts the entrance off from the front of the locked kitchen is rejected"), Sealed(-1, false, true));

        // (8) a tall piece (a 1800mm cabinet) must not tip onto a bed, sofa, armchair, a door swing or the space before a door
        auto TipOnto = [&](const TCHAR *Other, double X, double Z, bool bLockTall)
        {
            return Valid(true, [&](FFixture &F)
            {
                F.Add(TEXT("study-mv-test-cabinet"), 2500, 500, 0, 0, bLockTall); // front +Z, so the zone is z = 700 .. 2500
                F.Add(Other, X, Z, 0);
            });
        };
        TestFalse(TEXT("A bed 800mm in front of a 1800mm cabinet (inside its tipping zone, outside the 600mm door space) is rejected"), TipOnto(TEXT("study-mv-test-bed"), 2500, 2500, false));
        TestTrue(TEXT("A bed beside it (outside the zone) is fine"), TipOnto(TEXT("study-mv-test-bed"), 4000, 2500, false));
        TestFalse(TEXT("A sofa in the zone of a tall pieces is rejected"), TipOnto(TEXT("study-mv-test-sofa"), 2500, 2000, false));
        TestFalse(TEXT("The same holds when the tall piece is locked (the movable bed avoids it)"), TipOnto(TEXT("study-mv-test-bed"), 2500, 2500, true));
        TestFalse(TEXT("A tall piece facing the entrance door, close enough to tip onto the space before it, is rejected"), Valid(true, [&](FFixture &F)
        {
            F.Add(TEXT("study-mv-test-cabinet"), 950, 1700, Pi); // front -Z: zone z = -100 .. 1500
        }));

        // (9)-(11): the points go the right way
        auto Row = [](const FArrangePlan &P, const TCHAR *Key) { return P.Breakdown.FindByPredicate([&](const FRuleScore &R) { return R.Key == Key; }); };
        auto Points = [&](const TCHAR *Key, TFunctionRef<void(FFixture &)> Build)
        {
            FFixture F(true, false);
            Build(F);
            const FScene Scene = F.Doc.Get();
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), FArrangeOptions());
            const FRuleScore *S = Row(R.Current, Key);
            return R.bOk && S && S->State == ERuleState::Scored ? S->Points : -999.0;
        };
        const double Facing = Points(TEXT("facing_coherence"), [&](FFixture &F) { F.Add(TEXT("study-mv-test-sofa"), 2500, 2500, Pi); F.Add(TEXT("study-mv-test-coffee"), 2500, 1700, 0); });
        const double Away = Points(TEXT("facing_coherence"), [&](FFixture &F) { F.Add(TEXT("study-mv-test-sofa"), 2500, 2500, 0); F.Add(TEXT("study-mv-test-coffee"), 2500, 1700, 0); });
        TestTrue(*FString::Printf(TEXT("A sofa facing its coffee table (%.1f) scores above one turned away (%.1f)"), Facing, Away), Facing > -999 && Away > -999 && Facing > Away + 1.0);
        const double Wall = Points(TEXT("facing_coherence"), [&](FFixture &F) { F.Add(TEXT("study-mv-test-sofa"), 2500, 3200, 0); F.Add(TEXT("study-mv-test-coffee"), 2500, 3300, 0); });
        TestTrue(*FString::Printf(TEXT("A sofa looking at a wall 1m away scores below one that does not (%.1f vs %.1f)"), Wall, Facing), Wall > -999 && Wall < Facing);
        const double Mid = Points(TEXT("kitchen_dining_distance"), [&](FFixture &F) { F.Add(TEXT("text-test-kitchen"), 2500, 400, Pi, 0, true); F.Add(TEXT("study-mv-test-dining"), 2500, 2400, 0); });
        const double Close = Points(TEXT("kitchen_dining_distance"), [&](FFixture &F) { F.Add(TEXT("text-test-kitchen"), 2500, 400, Pi, 0, true); F.Add(TEXT("study-mv-test-dining"), 2500, 1200, 0); });
        TestTrue(*FString::Printf(TEXT("A dining table 1.3m from the kitchen front is worth +10 (%.1f), one 100mm from it is below that (%.1f)"), Mid, Close), FMath::IsNearlyEqual(Mid, 10.0, 1e-6) && Close > -999 && Close < Mid - 1.0);
        const double Clear = Points(TEXT("fridge_door"), [&](FFixture &F) { F.Add(TEXT("study-mv-test-fridge"), 1000, 400, 0); });
        const double Tight = Points(TEXT("fridge_door"), [&](FFixture &F) { F.Add(TEXT("study-mv-test-fridge"), 1000, 400, 0); F.Add(TEXT("study-mv-test-shelf"), 1300 + 50 + 400, 400, Pi); });
        TestTrue(*FString::Printf(TEXT("A fridge with both sides free scores 0 (%.1f); one with a shelf 50mm from a side is below (%.1f)"), Clear, Tight), FMath::IsNearlyEqual(Clear, 0.0, 1e-6) && Tight > -999 && Tight < Clear - 1.0);

        // plans keep 5-8 in a furnished room: the checker above is independent of the planner's own geometry
        FFixture F(true, false);
        F.Add(TEXT("text-test-kitchen"), 2500, 3650, 0, 0, true);
        F.Add(TEXT("study-mv-test-bed"), 800, 1500, 0);
        F.Add(TEXT("study-mv-test-desk"), 4200, 3200, 0);
        F.Add(TEXT("study-mv-test-chair"), 4200, 2900, 0.1);
        F.Add(TEXT("study-mv-test-cabinet"), 3000, 1000, 0);
        F.Add(TEXT("study-mv-test-dining"), 2500, 2300, 0);
        for (const FVector2D &C : {FVector2D(2500, 1800), FVector2D(2500, 2800)})
            F.Add(TEXT("study-mv-test-chair"), C.X, C.Y, 0.3);
        const FScene Scene = F.Doc.Get();
        FArrangeOptions Options;
        Options.Seed = 7;
        const double Started = FPlatformTime::Seconds();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), Options);
        AddInfo(FString::Printf(TEXT("15.2 furnished room: %d plans in %.2fs"), R.Plans.Num(), FPlatformTime::Seconds() - Started));
        TestTrue(TEXT("Plans for the furnished room"), R.bOk && R.Plans.Num() > 0);
        for (const FArrangePlan &Plan : R.Plans)
        {
            FDocument Doc = F.Doc;
            TestTrue(TEXT("The plan applies"), Doc.Commit(ArrangementEdit(Plan), Error));
            const TArray<FString> V = Section15(Doc.Get());
            TestEqual(*FString::Printf(TEXT("Section 15 / 15.2 violations in a plan: %s"), V.Num() ? *V[0] : TEXT("none")), V.Num(), 0);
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
            // A light within 600mm of a wall already washes it: a plan that puts the table (and its pendant) there needs no new light.
            const auto NearWall = [](const FLight &L) { return FMath::Min(FMath::Min(L.X, 5000 - L.X), FMath::Min(L.Z, 4000 - L.Z)) - 50 <= ArrangeWallLightReachMm; };
            const bool bWallLit = Plan.RoomLights.ContainsByPredicate([&](const FLight &L) { return NearWall(L) && !Plan.AddedLights.ContainsByPredicate([&](const FLight &N) { return N.Id == L.Id; }); });
            TestEqual(TEXT("Exactly one wall-washing light is added unless a light already stands near a wall"), Plan.AddedLights.Num(), bWallLit ? 0 : 1);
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
            TestEqual(TEXT("One light added"), Doc.Get().Lights.Num(), 2 + Plan.AddedLights.Num());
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
            if (Plan.AddedLights.Num() == 1) TestFalse(TEXT("Two new lights in one plan are refused"), F.Doc.Commit(Two, Error));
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

// ---------------------------------------------------------------------------------------------------------------------------------
// ADR-044 section 16: furniture is placed as groups with a fixed layout inside, turned only along the walls, with wall pieces against
// the wall. The checks below read the geometry of a finished plan only (written independently of the planner).
namespace
{
struct FP16 // one piece of a plan in plan view
{
    const FItem *It = nullptr;
    const FTestModel *M = nullptr;
    FString Cat;
    FVector2D C, F, R; // centre, front, right-hand side
    double W = 0, D = 0, H = 0;
};
TArray<FP16> Pieces16(const FScene &S, bool bBaseOnly = true)
{
    TArray<FP16> Out;
    for (const FItem &I : S.Items)
    {
        const FTestModel *M = ModelOfAsset(I.AssetId);
        if (!M || (bBaseOnly && I.BaseHeight > 0)) continue;
        FP16 P;
        P.It = &I, P.M = M, P.Cat = M->Category, P.C = FVector2D(I.X, I.Z);
        P.F = FurnitureFront(I, FCString::Strcmp(M->Front, TEXT("+y")) == 0);
        P.R = FVector2D(P.F.Y, -P.F.X);
        P.W = M->W, P.D = M->D, P.H = M->H;
        Out.Add(P);
    }
    return Out;
}
double Dot2(const FVector2D &A, const FVector2D &B) { return A.X * B.X + A.Y * B.Y; }
// the extent of a piece's footprint along a unit vector
void Extent16(const FScene &S, const FItem &I, const FVector2D &U, double &Lo, double &Hi)
{
    Lo = TNumericLimits<double>::Max(), Hi = -Lo;
    for (const FVector2D &P : Footprint(I, *S.Asset(I.AssetId))) Lo = FMath::Min(Lo, Dot2(P, U)), Hi = FMath::Max(Hi, Dot2(P, U));
}
bool IsWallPiece16(const FString &Cat) { return Cat == TEXT("cabinet") || Cat == TEXT("open_shelf") || Cat == TEXT("tv_board") || Cat == TEXT("appliance") || Cat == TEXT("desk") || Cat == TEXT("bed") || Cat == TEXT("wardrobe"); }
// yaw modulo a quarter turn must be one of Allowed (the walls' directions)
bool YawAligned16(double Yaw, const TArray<double> &Allowed)
{
    const double Q = UE_DOUBLE_PI / 2;
    double M = FMath::Fmod(Yaw, Q);
    if (M < 0) M += Q;
    for (const double A : Allowed)
    {
        double D = FMath::Abs(M - A);
        D = FMath::Min(D, Q - D);
        if (D < 1e-4) return true;
    }
    return false;
}
// The rectangular test room (0,0)-(5000,4000): the faces of its 100mm walls are at 50 and 4950 / 3950.
double BackGap16(const FP16 &P)
{
    const FVector2D B = P.C - P.F * (P.D / 2);
    if (P.F.X > 0.999) return B.X - 50;
    if (P.F.X < -0.999) return 4950 - B.X;
    if (P.F.Y > 0.999) return B.Y - 50;
    if (P.F.Y < -0.999) return 3950 - B.Y;
    return 1e9;
}
// ADR-044 section 16.2 (12): the viewing range, the quadrilateral from the front edge of the sofa (the armchair when there is no sofa) to the screen of
// the TV it faces, holds nothing but a coffee table, a rug, a low table (under 550mm), and pieces up to 400mm high. Returns the pieces in it.
// How far two convex polygons overlap (the smallest shift that separates them; 0 when they are apart)
double Overlap16(const TArray<FVector2D> &A, const TArray<FVector2D> &B)
{
    double Depth = TNumericLimits<double>::Max();
    for (const TArray<FVector2D> *Poly : {&A, &B})
        for (int32 K = 0; K < Poly->Num(); ++K)
        {
            const FVector2D E = (*Poly)[(K + 1) % Poly->Num()] - (*Poly)[K];
            const FVector2D N = FVector2D(-E.Y, E.X).GetSafeNormal();
            double ALo = 1e18, AHi = -1e18, BLo = 1e18, BHi = -1e18;
            for (const FVector2D &P : A) ALo = FMath::Min(ALo, Dot2(P, N)), AHi = FMath::Max(AHi, Dot2(P, N));
            for (const FVector2D &P : B) BLo = FMath::Min(BLo, Dot2(P, N)), BHi = FMath::Max(BHi, Dot2(P, N));
            Depth = FMath::Min(Depth, FMath::Min(AHi, BHi) - FMath::Max(ALo, BLo));
            if (Depth <= 0) return 0;
        }
    return Depth;
}
bool Inside16(const TArray<FVector2D> &Poly, const FVector2D &P)
{
    bool bPos = false, bNeg = false;
    for (int32 K = 0; K < Poly.Num(); ++K)
    {
        const FVector2D E = Poly[(K + 1) % Poly.Num()] - Poly[K], V = P - Poly[K];
        const double Cr = E.X * V.Y - E.Y * V.X;
        bPos |= Cr > 1e-6, bNeg |= Cr < -1e-6;
    }
    return !(bPos && bNeg);
}
TArray<FString> View16(const FScene &S)
{
    TArray<FString> Out;
    const TArray<FP16> All = Pieces16(S, false);
    const FP16 *Seat = nullptr, *Tv = nullptr;
    for (const FP16 &P : All)
        if (P.Cat == TEXT("sofa") && !Seat) Seat = &P;
    if (!Seat)
        for (const FP16 &P : All)
            if (P.Cat == TEXT("armchair") && !Seat) Seat = &P;
    for (const FP16 &P : All)
        if (P.Cat == TEXT("tv") && !Tv) Tv = &P;
    if (!Seat || !Tv) return Out;
    if (Dot2(Seat->F, (Tv->C - Seat->C).GetSafeNormal()) < 0.9 || Dot2(Tv->F, (Seat->C - Tv->C).GetSafeNormal()) < 0.5) return Out;
    const FVector2D Sf = Seat->C + Seat->F * (Seat->D / 2), Tf = Tv->C + Tv->F * (Tv->D / 2), R = Seat->R;
    const FVector2D Tr = (Dot2(Tv->R, R) < 0 ? -Tv->R : Tv->R) * (Tv->W / 2);
    const TArray<FVector2D> Quad = {Sf - R * (Seat->W / 2), Sf + R * (Seat->W / 2), Tf + Tr, Tf - Tr};
    for (const FP16 &P : All)
    {
        if (&P == Seat || &P == Tv || P.Cat == TEXT("rug") || P.Cat == TEXT("coffee_table") || (P.Cat == TEXT("dining_table") && P.H < 550) || P.It->BaseHeight + P.H <= 400) continue;
        const TArray<FVector2D> Foot = Footprint(*P.It, *S.Asset(P.It->AssetId));
        if (Inside16(Foot, Tv->C)) continue; // the board the TV stands on
        if (Overlap16(Quad, Foot) > 1.0) Out.Add(FString(P.M->Id) + TEXT(" stands in the viewing range"));
    }
    return Out;
}
// every rule of section 16 that a plan can be checked against; bRectangular: the room is the test room, Allowed: the yaws that run along its walls
TArray<FString> Section16(const FScene &S, bool bRectangular, const TArray<double> &Allowed)
{
    TArray<FString> Out;
    const TArray<FP16> All = Pieces16(S, false), Base = Pieces16(S, true);
    Out.Append(View16(S));
    // (2) turned only along the walls
    for (const FP16 &P : All)
        if (!P.It->bPositionLocked && !YawAligned16(P.It->Yaw, Allowed)) Out.Add(P.M->Id + FString::Printf(TEXT(" is turned %.4f rad (not along a wall)"), P.It->Yaw));
    // (1) wall pieces: the back within 50mm of the wall face, facing into the room
    if (bRectangular)
        for (const FP16 &P : Base)
            if (!P.It->bPositionLocked && IsWallPiece16(P.Cat))
            {
                const double G = BackGap16(P);
                if (G < -0.6 || G > 50.6) Out.Add(P.M->Id + FString::Printf(TEXT(" is not against a wall (back gap %.0f)"), G));
            }
    // the group of relaxing: sofa and the TV (on its board) face each other
    const FP16 *Sofa = nullptr, *Board = nullptr, *Coffee = nullptr;
    for (const FP16 &P : Base)
    {
        if (P.Cat == TEXT("sofa") && !Sofa) Sofa = &P;
        if (P.Cat == TEXT("tv_board") && !Board) Board = &P;
        if ((P.Cat == TEXT("coffee_table") || (P.Cat == TEXT("dining_table") && P.H < 550)) && !Coffee) Coffee = &P;
    }
    const TArray<FP16> Stacked = Pieces16(S, false);
    const FP16 *Tv = nullptr;
    for (const FP16 &P : Stacked)
        if (P.Cat == TEXT("tv") && P.It->BaseHeight > 0) Tv = &P;
    if (Sofa && Board)
    {
        const FVector2D U = Board->F; // from the board towards the room
        if (Dot2(Sofa->F, -U) < 0.9999) Out.Add(TEXT("the sofa does not face the board"));
        const FVector2D Centre = Tv ? Tv->C : Board->C;
        if (FMath::Abs(Dot2(Centre - Sofa->C, FVector2D(-U.Y, U.X))) > 150 + 1e-6) Out.Add(TEXT("the TV is not on the sofa's centre line (within 150mm)"));
        const double FrontOfBoard = Dot2(Board->C, U) + Board->D / 2, FrontOfSofa = Dot2(Sofa->C, U) - Sofa->D / 2;
        const double Gap = FrontOfSofa - FrontOfBoard;
        if (Gap < 1500 - 1 || Gap > 3000 + 1) Out.Add(FString::Printf(TEXT("sofa front to board front is %.0f (1500-3000)"), Gap));
    }
    if (Sofa && Coffee)
    {
        double Lo, Hi;
        Extent16(S, *Coffee->It, Sofa->F, Lo, Hi);
        const double Gap = Lo - (Dot2(Sofa->C, Sofa->F) + Sofa->D / 2);
        if (Gap < 400 - 1 || Gap > 450 + 1) Out.Add(FString::Printf(TEXT("the coffee table is %.0f from the sofa's front (400-450)"), Gap));
        if (FMath::Abs(Dot2(Coffee->C - Sofa->C, Sofa->R)) > 20) Out.Add(TEXT("the coffee table is not on the sofa's centre line"));
    }
    // armchairs beside the coffee table face its centre, a quarter turn from the sofa
    if (Sofa && Coffee)
        for (const FP16 &A : Base)
            if (A.Cat == TEXT("armchair") && !A.It->bPositionLocked)
            {
                const FVector2D To = (Coffee->C - A.C).GetSafeNormal();
                if (Dot2(A.F, To) < 0.99) Out.Add(TEXT("an armchair does not face the coffee table"));
                if (FMath::Abs(Dot2(A.F, Sofa->F)) > 1e-3) Out.Add(TEXT("an armchair is not a quarter turn from the sofa"));
                if (FMath::Abs(Dot2(A.C - Coffee->C, Sofa->F)) > 5) Out.Add(TEXT("an armchair is not level with the coffee table"));
            }
    // the group of eating: chairs along the sides of the table, long sides first, evenly spaced from the middle, facing the table's centre
    for (int32 Ti = 0; Ti < Base.Num(); ++Ti)
    {
        const FP16 &T = Base[Ti];
        if (T.Cat != TEXT("dining_table") || T.H < 550) continue;
        struct FSeatAt
        {
            double Lat = 0, Cw = 0;
        };
        TMap<int32, TArray<FSeatAt>> SideSeats; // 0: +F, 1: -F, 2: +R, 3: -R
        for (const FP16 &Ch : Base)
        {
            if (Ch.Cat != TEXT("chair") || Ch.It->bPositionLocked) continue;
            if (Dot2(Ch.F, (T.C - Ch.C).GetSafeNormal()) < 0.6 || (T.C - Ch.C).Size() > 1500) continue;
            int32 Side = -1;
            const FVector2D Normals[4] = {T.F, -T.F, T.R, -T.R};
            for (int32 K = 0; K < 4; ++K)
                if (Dot2(-Ch.F, Normals[K]) > 0.9999) Side = K;
            if (Side < 0)
            {
                Out.Add(FString(Ch.M->Id) + TEXT(" does not face a side of its table"));
                continue;
            }
            const FVector2D N = Normals[Side], Tn = FVector2D(-N.Y, N.X);
            const double Half = Side < 2 ? T.D / 2 : T.W / 2, Len = Side < 2 ? T.W : T.D;
            const double AlongN = Dot2(Ch.C - T.C, N), Lat = Dot2(Ch.C - T.C, Tn);
            const double Tuck = Half + Ch.D / 2 - AlongN;
            if (Tuck < 100 - 1 || Tuck > 150 + 1) Out.Add(FString::Printf(TEXT("a chair is tucked %.0fmm under the table (100-150)"), Tuck));
            if (FMath::Abs(Lat) + Ch.W / 2 > Len / 2 + 1) Out.Add(TEXT("a chair is beside the table's corner, not along its side"));
            SideSeats.FindOrAdd(Side).Add({Lat, Ch.W});
        }
        // long sides first, evenly from the middle of the side
        const bool bLongF = T.W >= T.D;
        int32 OnShort = 0;
        for (const auto &Pair : SideSeats)
        {
            const bool bLong = (Pair.Key < 2) == bLongF;
            if (!bLong) OnShort += Pair.Value.Num();
            double Mean = 0, Pitch = -1;
            TArray<double> Lats;
            for (const FSeatAt &A : Pair.Value) Lats.Add(A.Lat), Mean += A.Lat / Pair.Value.Num();
            Lats.Sort();
            if (FMath::Abs(Mean) > 1.0) Out.Add(TEXT("the chairs of a side are not centred on its middle"));
            for (int32 K = 1; K < Lats.Num(); ++K)
            {
                const double P = Lats[K] - Lats[K - 1];
                if (Pitch >= 0 && FMath::Abs(P - Pitch) > 1.0) Out.Add(TEXT("the chairs of a side are not evenly spaced"));
                Pitch = P;
            }
        }
        if (OnShort > 0)
            for (int32 K = 0; K < 4; ++K)
            {
                const bool bLong = (K < 2) == bLongF;
                if (!bLong) continue;
                const double Len = FMath::Max(T.W, T.D);
                const int32 Cap = FMath::FloorToInt(Len / (450.0 + 40.0)); // the chair of the test models is 450 wide
                if ((SideSeats.Contains(K) ? SideSeats[K].Num() : 0) < Cap) Out.Add(TEXT("a chair is at the end of the table while a long side still has room"));
            }
    }
    // the group of sleeping: a side table beside the head of the bed, its back edge level with the head
    for (const FP16 &Bed : Base)
        if (Bed.Cat == TEXT("bed"))
            for (const FP16 &St : Base)
                if (St.Cat == TEXT("side_table") && (St.C - Bed.C).Size() < 1600)
                {
                    if (Dot2(St.F, Bed.F) < 0.9999) Out.Add(TEXT("the side table is not turned like the bed"));
                    if (FMath::Abs(Dot2(St.C - Bed.C, Bed.F) + (Bed.D / 2 - St.D / 2)) > 1) Out.Add(TEXT("the side table is not level with the head of the bed"));
                    if (FMath::Abs(FMath::Abs(Dot2(St.C - Bed.C, Bed.R)) - (Bed.W / 2 + St.W / 2 + 30)) > 1) Out.Add(TEXT("the side table is not beside the bed"));
                }
    // the group of working: the chair in front of the desk, facing it
    for (const FP16 &Desk : Base)
        if (Desk.Cat == TEXT("desk"))
            for (const FP16 &Ch : Base)
                if (Ch.Cat == TEXT("chair") && (Ch.C - Desk.C).Size() < 1000 && Dot2(Ch.F, -Desk.F) > 0.9)
                {
                    if (Dot2(Ch.F, -Desk.F) < 0.9999) Out.Add(TEXT("the desk chair does not face the desk"));
                    const double Tuck = Desk.D / 2 + Ch.D / 2 - Dot2(Ch.C - Desk.C, Desk.F);
                    if (Tuck < 100 - 1 || Tuck > 150 + 1) Out.Add(FString::Printf(TEXT("the desk chair is tucked %.0fmm under the desk"), Tuck));
                    if (FMath::Abs(Dot2(Ch.C - Desk.C, Desk.R)) > 1) Out.Add(TEXT("the desk chair is not in front of the middle of the desk"));
                }
    return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementGroups, "Yohaku.Core.ArrangementGroups", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementGroups::RunTest(const FString &)
{
    FString Error;
    const double Pi = UE_DOUBLE_PI;
    const TArray<double> Axis = {0.0};
    // runs the planner and checks every plan with Section16 and Section15; returns the result
    auto Check = [&](const FString &Name, FFixture &F, uint32 Seed, bool bRect, const TArray<double> &Allowed, int32 MinPlans = 1)
    {
        const FScene Scene = F.Doc.Get();
        FArrangeOptions O;
        O.Seed = Seed;
        const double T0 = FPlatformTime::Seconds();
        const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), O);
        AddInfo(FString::Printf(TEXT("%s: %d plans in %.2fs | %s"), *Name, R.Plans.Num(), FPlatformTime::Seconds() - T0, *R.Diagnostics));
        TestTrue(*FString::Printf(TEXT("%s: at least %d plan(s)"), *Name, MinPlans), R.bOk && R.Plans.Num() >= MinPlans);
        for (const FArrangePlan &Plan : R.Plans)
        {
            FDocument Doc = F.Doc;
            TestTrue(*FString::Printf(TEXT("%s: the plan applies"), *Name), Doc.Commit(ArrangementEdit(Plan), Error));
            const TArray<FString> V16 = Section16(Doc.Get(), bRect, Allowed), V15 = Section15(Doc.Get());
            TestEqual(*FString::Printf(TEXT("%s: section 16 holds in every plan (%s)"), *Name, V16.Num() ? *V16[0] : TEXT("none")), V16.Num(), 0);
            TestEqual(*FString::Printf(TEXT("%s: section 15 holds in every plan (%s)"), *Name, V15.Num() ? *V15[0] : TEXT("none")), V15.Num(), 0);
        }
        return R;
    };

    // ---- the living room of section 16: the sofa faces the TV on the board against a wall, the coffee table between them on the centre
    //      line, an armchair beside the table facing it, a table with chairs along its sides, storage against the walls
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 3300, 1200, 0);
        F.Add(TEXT("study-mv-test-tvboard"), 1000, 1500, 1.2);
        F.Add(TEXT("text-test-tv"), 1000, 1500, 1.2 + Pi, 450);
        F.Add(TEXT("study-mv-test-coffee"), 2500, 2500, 0.4);
        F.Add(TEXT("study-mv-test-armchair"), 700, 3000, 0.8);
        F.Add(TEXT("study-mv-test-dining"), 1500, 3200, 0);
        F.Add(TEXT("study-mv-test-chair"), 700, 3200, 1.0);
        F.Add(TEXT("study-mv-test-chair"), 2600, 3300, -2.0);
        F.Add(TEXT("study-mv-test-cabinet"), 4300, 3500, 0.3);
        const FGuid Locked = F.Add(TEXT("study-mv-test-shelf"), 4800, 2000, Pi / 2, 0, true);
        for (const uint32 Seed : {3u, 11u})
        {
            const FArrangeResult R = Check(FString::Printf(TEXT("living room seed %u"), Seed), F, Seed, true, Axis, 2);
            for (const FArrangePlan &Plan : R.Plans) TestFalse(TEXT("the locked shelf is not in a plan"), Plan.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == Locked; }));
        }
    }

    // ---- the chairs of a table: 2, 3, 4 and 5 chairs at a 1200 x 800 table (the fifth goes to a short end once the long sides are full)
    for (const int32 N : {2, 3, 4, 5})
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-dining"), 2200, 2000, 0.3);
        for (int32 K = 0; K < N; ++K) F.Add(TEXT("study-mv-test-chair"), 600 + 700 * K, 3500, 0.2 * K);
        Check(FString::Printf(TEXT("%d chairs"), N), F, 5, true, Axis);
    }

    // ---- no TV: the sofa and its coffee table, 400-450mm from the sofa's front
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 2500, 2500, 0.6);
        F.Add(TEXT("study-mv-test-coffee"), 1500, 1500, 0.3);
        Check(TEXT("sofa and coffee table"), F, 4, true, Axis);
    }
    // ---- a table under 550mm (it cannot take a chair under it) is the low table of the sofa
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 2500, 2500, 0.6);
        F.Add(TEXT("study-mv-test-lowtable"), 1500, 1500, 0.3);
        Check(TEXT("sofa and a low table"), F, 4, true, Axis);
    }
    // ---- a table of 600mm (the user's 800 x 600 dining table) is a dining table: it takes chairs along its sides even when a sofa is in the room
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 2500, 2500, 0.6);
        F.Add(TEXT("study-mv-test-table600"), 1500, 1500, 0.3);
        for (int32 K = 0; K < 4; ++K) F.Add(TEXT("study-mv-test-chair"), 600 + 700 * K, 3500, 0.2 * K);
        const FArrangeResult R = Check(TEXT("a 600mm dining table with four chairs and a sofa"), F, 4, true, Axis);
        for (const FArrangePlan &Plan : R.Plans)
        {
            const FScene Applied = [&]() { FDocument D = F.Doc; FString E; D.Commit(ArrangementEdit(Plan), E); return D.Get(); }();
            int32 Near = 0;
            const FItem *Table = nullptr;
            for (const FItem &I : Applied.Items) if (I.AssetId == TEXT("study-mv-test-table600")) Table = &I;
            for (const FItem &I : Applied.Items)
                if (I.AssetId == TEXT("study-mv-test-chair") && Table && FVector2D(I.X - Table->X, I.Z - Table->Z).Size() < 700) ++Near;
            TestEqual(TEXT("all four chairs stand at the 600mm table"), Near, 4);
        }
    }
    // ---- sleeping and working
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-bed"), 3000, 2000, 0.4);
        F.Add(TEXT("study-mv-test-side"), 1500, 1500, 0.9);
        F.Add(TEXT("study-mv-test-desk"), 1500, 3000, 0.3);
        F.Add(TEXT("study-mv-test-chair"), 1900, 3300, 0.7);
        Check(TEXT("bed with a side table, desk with its chair"), F, 6, true, Axis);
    }

    // ---- the viewing range between the sofa and the TV (section 16.2): the room as it is is invalid when something that is not a coffee table, a rug or low is in it
    {
        const auto Valid = [&](TFunctionRef<void(FFixture &)> Build, bool bTv = true)
        {
            FFixture F(true, false);
            if (bTv)
            {
                F.Add(TEXT("study-mv-test-tvboard"), 2500, 300, 0);
                F.Add(TEXT("text-test-tv"), 2500, 300, Pi, 450);
            }
            F.Add(TEXT("study-mv-test-sofa"), 2500, 3400, Pi);
            Build(F);
            const FScene Scene = F.Doc.Get();
            const FArrangeResult R = ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), FArrangeOptions());
            return R.bOk && R.bCurrentValid;
        };
        TestTrue(TEXT("The sofa facing the TV with nothing between them is valid"), Valid([](FFixture &) {}));
        TestFalse(TEXT("A dining table between the sofa and the TV is invalid"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-dining"), 2500, 1400, 0); }));
        TestFalse(TEXT("A chair between the sofa and the TV is invalid"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-chair"), 2500, 1400, Pi); }));
        TestFalse(TEXT("An armchair in front of one half of the sofa, in the range, is invalid"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-armchair"), 2000, 1500, 0); }));
        TestTrue(TEXT("A coffee table in the range is fine"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-coffee"), 2500, 2550, 0); }));
        TestTrue(TEXT("A 350mm high piece in the range is fine"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-pouf"), 2500, 1400, 0); }));
        TestTrue(TEXT("A chair beside the range is fine"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-chair"), 4400, 1400, Pi); }));
        TestTrue(TEXT("Without a TV nothing is asked of the space in front of the sofa"), Valid([](FFixture &F) { F.Add(TEXT("study-mv-test-dining"), 2500, 1400, 0); }, false));
    }

    // ---- the TV board is locked: everything else is built around it (the board against the east wall, facing west)
    {
        FFixture F(true, false);
        const FGuid Board = F.Add(TEXT("study-mv-test-tvboard"), 4750, 2000, -Pi / 2, 0, true);
        F.Add(TEXT("text-test-tv"), 4750, 2000, -Pi / 2 + Pi, 450);
        F.Add(TEXT("study-mv-test-sofa"), 1500, 1200, 0.3);
        F.Add(TEXT("study-mv-test-coffee"), 2500, 3000, 1.1);
        F.Add(TEXT("study-mv-test-armchair"), 900, 3000, 0.8);
        const FArrangeResult R = Check(TEXT("locked TV board"), F, 9, true, Axis);
        for (const FArrangePlan &Plan : R.Plans)
        {
            TestFalse(TEXT("the locked board is not moved"), Plan.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == Board; }));
            TestTrue(TEXT("the sofa, the coffee table and the armchair are all placed in the plan"), Plan.Poses.Num() >= 3);
        }
    }

    // ---- a room with slanted walls: furniture is turned along a wall or along the axes, never in between
    {
        FFixture F(false, false, false);
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = F.Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {4000, 0}, {5000, 2000}, {4000, 4000}, {0, 4000}};
        Shape.Room.Walls.SetNum(5);
        check(F.Doc.Commit(Shape, Error));
        F.Add(TEXT("study-mv-test-sofa"), 1500, 1500, 0.3);
        F.Add(TEXT("study-mv-test-tvboard"), 1000, 3500, 0.4);
        F.Add(TEXT("study-mv-test-coffee"), 2500, 2500, 0.4);
        F.Add(TEXT("study-mv-test-cabinet"), 3000, 3500, 0.3);
        F.Add(TEXT("study-mv-test-dining"), 2500, 1000, 0.7);
        F.Add(TEXT("study-mv-test-chair"), 1500, 2000, 0.2);
        F.Add(TEXT("study-mv-test-chair"), 2000, 2200, 0.2);
        const double Q = Pi / 2;
        const double A1 = FMath::Fmod(FMath::Atan2(1000.0, 2000.0) + 4 * Pi, Q), A2 = FMath::Fmod(FMath::Atan2(-1000.0, 2000.0) + 4 * Pi, Q);
        Check(TEXT("room with slanted walls"), F, 2, false, {0.0, A1, A2, Q - A1, Q - A2});
    }
    return true;
}

// ADR-044 section 16.3: in the "今ある家具" mode a plan may take out a piece whose role another piece already has (a second dining table), never a locked piece or
// one marked 必ず使う; plans that take nothing out come first; the removed piece stays in the library and one undo brings it back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementDuplicates, "Yohaku.Core.ArrangementDuplicates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementDuplicates::RunTest(const FString &)
{
    FString Error;
    // a square room of Side mm (no door, no window) holding two dining tables; returns the ids
    auto TwoTables = [&](FFixture &F, double Side, FGuid &A, FGuid &B, bool bLockA = false)
    {
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = F.Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {Side, 0}, {Side, Side}, {0, Side}};
        Shape.Room.Walls.SetNum(4);
        check(F.Doc.Commit(Shape, Error));
        A = F.Add(TEXT("study-mv-test-dining"), Side / 2, 500, 0, 0, bLockA);
        B = F.Add(TEXT("study-mv-test-dining"), Side / 2, Side - 500, 0);
    };
    auto Run = [&](FFixture &F, bool bRemove, const FUseChoices &Choices, uint32 Seed = 1)
    {
        const FScene Scene = F.Doc.Get();
        FArrangeOptions O;
        O.Seed = Seed;
        O.bRemoveDuplicates = bRemove;
        O.Choices = Choices;
        return ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), O);
    };

    // ---- a room that holds one table, not two
    {
        FFixture F(false, false, false);
        FGuid A, B;
        TwoTables(F, 1500, A, B);
        const FScene Before = F.Doc.Get();
        const FArrangeResult Without = Run(F, false, FUseChoices());
        TestTrue(TEXT("Without the option no plan is made for two tables in a room for one"), Without.bOk && Without.Plans.IsEmpty());
        const FArrangeResult R = Run(F, true, FUseChoices());
        AddInfo(FString::Printf(TEXT("duplicates: %d plans | %s"), R.Plans.Num(), *R.Diagnostics));
        TestTrue(TEXT("With the option plans are found"), R.bOk && R.Plans.Num() >= 1);
        for (const FArrangePlan &P : R.Plans)
        {
            TestEqual(TEXT("one table is taken out"), P.RemovedItemIds.Num(), 1);
            const FGuid Gone = P.RemovedItemIds.IsEmpty() ? FGuid() : P.RemovedItemIds[0];
            TestTrue(TEXT("it is one of the two tables"), Gone == A || Gone == B);
            TestTrue(TEXT("the reason is 役割が重なる"), P.Removed.Num() == 1 && P.Removed[0].ItemId == Gone && P.Removed[0].Reason.StartsWith(TEXT("役割が重なる")));
            TestFalse(TEXT("the removed table has no pose"), P.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == Gone; }));
            TestTrue(TEXT("the other table is placed"), P.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == (Gone == A ? B : A); }));
            double Sum = 0;
            for (const FRuleScore &S : P.Breakdown) Sum += S.Points;
            TestTrue(TEXT("the breakdown adds up to the score"), FMath::Abs(Sum - P.Total) < 1e-9);
            FFixture G(false, false, false);
            G.Doc = F.Doc;
            FString E2;
            TestTrue(TEXT("the plan can be applied"), G.Doc.Commit(ArrangementEdit(P), E2));
            TestTrue(TEXT("the table is out of the layout but its model stays in the library"), !G.Doc.Get().Items.ContainsByPredicate([&](const FItem &I) { return I.Id == Gone; }) && G.Doc.Get().Asset(TEXT("study-mv-test-dining")));
            TestTrue(TEXT("one undo brings it back"), G.Doc.Undo() && G.Doc.Get() == Before);
        }
    }

    // ---- a locked table is never taken out; the other one goes
    {
        FFixture F(false, false, false);
        FGuid A, B;
        TwoTables(F, 1500, A, B, true);
        F.Add(TEXT("study-mv-test-pouf"), 1200, 1200, 0); // something to move once the table is out
        const FArrangeResult R = Run(F, true, FUseChoices());
        TestTrue(TEXT("A plan is found with the unlocked table taken out"), R.bOk && R.Plans.Num() >= 1);
        for (const FArrangePlan &P : R.Plans) TestTrue(TEXT("only the unlocked table is removed"), P.RemovedItemIds.Num() == 1 && P.RemovedItemIds[0] == B);
    }

    // ---- 必ず使う on both: nothing is taken out, so no plan
    {
        FFixture F(false, false, false);
        FGuid A, B;
        TwoTables(F, 1500, A, B);
        FUseChoices Choices;
        Choices.Items.Add(A, EUseChoice::Must);
        const FArrangeResult OneMust = Run(F, true, Choices);
        TestTrue(TEXT("With one table marked 必ず使う the other is the one taken out"), OneMust.Plans.Num() >= 1);
        for (const FArrangePlan &P : OneMust.Plans) TestTrue(TEXT("the marked table stays"), P.RemovedItemIds.Num() == 1 && P.RemovedItemIds[0] == B);
        Choices.Items.Add(B, EUseChoice::Must);
        const FArrangeResult BothMust = Run(F, true, Choices);
        TestTrue(TEXT("With both marked 必ず使う nothing is taken out and there is no plan"), BothMust.bOk && BothMust.Plans.IsEmpty());
    }

    // ---- a room for both: the plans that take nothing out come first
    {
        FFixture F(false, false, false);
        FGuid A, B;
        TwoTables(F, 4000, A, B);
        const FArrangeResult R = Run(F, true, FUseChoices());
        TestTrue(TEXT("Plans are found"), R.bOk && R.Plans.Num() >= 1);
        TestTrue(TEXT("The first plan takes nothing out"), !R.Plans.IsEmpty() && R.Plans[0].RemovedItemIds.IsEmpty());
        int32 Last = 0;
        for (const FArrangePlan &P : R.Plans)
        {
            TestTrue(TEXT("Plans that take something out never come before ones that take nothing out"), P.RemovedItemIds.Num() >= Last);
            Last = P.RemovedItemIds.Num();
        }
    }
    return true;
}
// 2026-12-13 (decision of the user): in a small room, when the conditions of the ADR give no plan that keeps every piece, a few of them are relaxed in two
// steps and the plan says which; the screen gets Japanese sentences for what the present arrangement breaks and, without a plan, for what is missing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementSmallRoom, "Yohaku.Core.ArrangementSmallRoom", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementSmallRoom::RunTest(const FString &)
{
    FString Error;
    // ---- the tiers and their labels
    {
        TestTrue(TEXT("Tier 0 is the ADR"), ArrangeRelaxTier(0).IsDefault() && ArrangeRelaxLabels(ArrangeRelaxTier(0)).IsEmpty());
        const TArray<FString> One = ArrangeRelaxLabels(ArrangeRelaxTier(1));
        TestEqual(TEXT("Tier 1 relaxes four distances"), One.Num(), 4);
        TestTrue(TEXT("Tier 1: storage 600 -> 450"), One.Contains(TEXT("収納の前の空き 600→450mm")));
        TestTrue(TEXT("Tier 1: TV board 300 -> 200"), One.Contains(TEXT("テレビ台の前の空き 300→200mm")));
        TestTrue(TEXT("Tier 1: chair back 300 -> 200"), One.Contains(TEXT("椅子を引く空き 300→200mm")));
        TestTrue(TEXT("Tier 1: chair-wall 300 -> 200"), One.Contains(TEXT("椅子と壁の間 300→200mm")));
        const FArrangeRelax Two = ArrangeRelaxTier(2);
        TestTrue(TEXT("Tier 2 also drops the viewing range"), Two.bNoView && ArrangeRelaxLabels(Two).Num() == 5);
        TestTrue(TEXT("Never relaxed: the path, sofa / appliance fronts, bed side, desk front, tipping"),
                 Two.Walk == 1 && Two.Seat == 1 && Two.Appliance == 1 && Two.BedSide == 1 && Two.DeskFront == 1 && !Two.bNoTip && !Two.bNoExtraReach);
        FFixture F(false, false, false);
        TestTrue(TEXT("The test room is 20 m2"), FMath::Abs(RoomFloorAreaM2(F.Doc.Get().Rooms[0]) - 20.0) < 1e-6);
    }
    auto Run = [&](const FFixture &F, bool bRelax)
    {
        const FScene Scene = F.Doc.Get();
        FArrangeOptions O;
        O.bRemoveDuplicates = true;
        O.bRelaxSmallRooms = bRelax;
        return ArrangeRoom(Scene, Scene.Rooms[0].Id, &F.Profiles, FArrangementSettings(), O);
    };
    // ---- a 1000 x 1450 room with two 800 x 400 cabinets: flush against the short walls they face each other across a 549mm gap
    // (1450 - 800 - 2x50.5mm wall faces; 600 asked by the ADR, 450 after tier 1)
    {
        FFixture F(false, false, false);
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = F.Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {1000, 0}, {1000, 1450}, {0, 1450}};
        Shape.Room.Walls.SetNum(4);
        check(F.Doc.Commit(Shape, Error));
        const FGuid A = F.Add(TEXT("study-mv-test-cabinet"), 500, 300, 0);
        const FGuid B = F.Add(TEXT("study-mv-test-cabinet"), 500, 600, UE_DOUBLE_PI); // the two overlap now

        const FArrangeResult Strict = Run(F, false);
        AddInfo(TEXT("strict: ") + Strict.Diagnostics);
        TestTrue(TEXT("The ADR gives no plan that keeps both cabinets"), Strict.bOk && !Strict.Plans.ContainsByPredicate([](const FArrangePlan &P) { return P.RemovedItemIds.IsEmpty(); }));
        TestEqual(TEXT("Without the fallback nothing is relaxed"), Strict.RelaxTier, 0);
        TestFalse(TEXT("The present arrangement breaks the conditions"), Strict.bCurrentValid);
        TestTrue(TEXT("...and the screen says so in Japanese"), Strict.CurrentProblems.ContainsByPredicate([](const FString &L) { return L.Contains(TEXT("が重なっています")); }));
        TestTrue(TEXT("At most five sentences"), Strict.CurrentProblems.Num() <= 5);
        if (Strict.Plans.IsEmpty())
            TestTrue(TEXT("Without a plan the hints name what is missing"), !Strict.Hints.IsEmpty() && Strict.Hints[0].StartsWith(TEXT("足りない条件: ")));

        const FArrangeResult Small = Run(F, true);
        AddInfo(TEXT("small-room fallback: ") + Small.Diagnostics);
        TestEqual(TEXT("Tier 1 is enough"), Small.RelaxTier, 1);
        TestTrue(TEXT("The result says what was relaxed"), Small.Relaxed.Contains(TEXT("収納の前の空き 600→450mm")));
        TestTrue(TEXT("Plans are found"), !Small.Plans.IsEmpty());
        TestTrue(TEXT("No hint is left when there is a plan"), Small.Hints.IsEmpty());
        TestFalse(TEXT("The present arrangement is still judged by the ADR"), Small.bCurrentValid);
        if (!Small.Plans.IsEmpty())
        {
            const FArrangePlan &P = Small.Plans[0];
            TestTrue(TEXT("The first plan keeps both cabinets"), P.RemovedItemIds.IsEmpty() && P.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == A; }) &&
                                                                     P.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == B; }));
            TestTrue(TEXT("...and carries the relaxed conditions"), P.Relaxed == Small.Relaxed);
            FFixture G(false, false, false);
            G.Doc = F.Doc;
            FString Why;
            TestTrue(TEXT("The relaxed plan applies as one edit"), G.Doc.Commit(ArrangementEdit(P), Why));
        }
        for (const FArrangePlan &P : Small.Plans)
            TestTrue(TEXT("A plan is relaxed exactly when it keeps every piece"), P.Relaxed.IsEmpty() != P.RemovedItemIds.IsEmpty());
    }
    // ---- a room where the ADR finds plans: the fallback changes nothing
    {
        FFixture F(true, false);
        F.Add(TEXT("study-mv-test-sofa"), 3300, 1200, 0);
        F.Add(TEXT("study-mv-test-coffee"), 2500, 2500, 0.4);
        F.Add(TEXT("study-mv-test-cabinet"), 4300, 3500, 0.3);
        const FArrangeResult R = Run(F, true);
        TestTrue(TEXT("Plans are found"), R.bOk && !R.Plans.IsEmpty());
        TestEqual(TEXT("Nothing is relaxed"), R.RelaxTier, 0);
        for (const FArrangePlan &P : R.Plans) TestTrue(TEXT("No plan is marked relaxed"), P.Relaxed.IsEmpty());
    }
    // ---- a room over 20 m2 is never relaxed
    {
        FFixture F(false, false, false);
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = F.Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {1000, 0}, {1000, 1350}, {3000, 1350}, {3000, 8000}, {0, 8000}};
        Shape.Room.Walls.SetNum(6);
        check(F.Doc.Commit(Shape, Error));
        TestTrue(TEXT("The room is over 20 m2"), RoomFloorAreaM2(F.Doc.Get().Rooms[0]) > ArrangeSmallRoomM2);
        F.Add(TEXT("study-mv-test-cabinet"), 500, 300, 0);
        F.Add(TEXT("study-mv-test-cabinet"), 500, 600, UE_DOUBLE_PI);
        TestEqual(TEXT("A large room keeps the conditions of the ADR"), Run(F, true).RelaxTier, 0);
    }
    return true;
}
// ADR-044 section 16.3: "450mm" is 450mm. Passage() measures the true clearance (no half-diagonal slack of the lattice).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuPassageClearance, "Yohaku.Core.PassageClearance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuPassageClearance::RunTest(const FString &)
{
    FString Error;
    int32 Serial = 0;
    // a 4400 x 3000 room without door or window; Blocks are axis-aligned boxes (x0, x1, z0, z1 in mm) standing from the floor to 1000mm
    auto Scene = [&](const TArray<TArray<double>> &Blocks)
    {
        FFixture F(false, false, false);
        FEdit Shape;
        Shape.Type = EEditType::SetPolygon;
        Shape.Room = F.Doc.Get().Rooms[0];
        Shape.Room.Polygon = {{0, 0}, {4400, 0}, {4400, 3000}, {0, 3000}};
        Shape.Room.Walls.SetNum(4);
        check(F.Doc.Commit(Shape, Error));
        FScene S = F.Doc.Get();
        for (const TArray<double> &B : Blocks)
        {
            FAsset A;
            A.Id = FString::Printf(TEXT("test-block-%d"), ++Serial);
            A.Name = A.Id;
            A.ManifestHash = Hash64(*A.Id);
            A.Size = FVector(B[1] - B[0], B[3] - B[2], 1000);
            A.Parts.Add({FVector(0, 0, 500), A.Size});
            S.Assets.Add(A);
            FItem I;
            I.Id = FGuid::NewGuid();
            I.AssetId = A.Id;
            I.X = (B[0] + B[1]) / 2, I.Z = (B[2] + B[3]) / 2;
            S.Items.Add(I);
        }
        return S;
    };
    const TArray<double> Offsets = {0, 3, 7, 10, 13, 17}; // the whole arrangement is slid against the lattice

    // ---- a straight corridor between two boxes that reach the walls, walked along z and (turned) along x
    for (const bool bAlongX : {false, true})
        for (const double Gap : {470.0, 430.0})
            for (const double Off : Offsets)
            {
                const double C = 2200 + Off, Cz = 1500 + Off * 0.7;
                TArray<TArray<double>> Blocks;
                FVector2D From, To;
                if (!bAlongX)
                {
                    Blocks = {{0, C - Gap / 2, 1100, 1900}, {C + Gap / 2, 4400, 1100, 1900}};
                    From = {C, 500}, To = {C, 2500};
                }
                else
                {
                    Blocks = {{1700, 2700, 0, Cz - Gap / 2}, {1700, 2700, Cz + Gap / 2, 3000}};
                    From = {900, Cz}, To = {3500, Cz};
                }
                const FPassageResult R = Passage(Scene(Blocks), From, To, 450);
                const FString What = FString::Printf(TEXT("%.0fmm corridor along %s, slid by %.0fmm"), Gap, bAlongX ? TEXT("x") : TEXT("z"), Off);
                TestTrue(What + TEXT(" is evaluated"), R.bValid);
                if (Gap > 450) TestTrue(What + TEXT(" is passable at 450"), R.bFound);
                else TestFalse(What + TEXT(" is not passable at 450"), R.bFound);
            }

    // ---- the diagonal gap between a table corner and an open door leaf (471mm corner to corner) is passable; a 430mm one is not
    for (const double Len : {471.0, 430.0})
        for (const double Off : Offsets)
        {
            const double Dx = 249 * Len / 471, Dz = 400 * Len / 471, X = 2000 + Off, Z = 1500 + Off * 0.6;
            const TArray<TArray<double>> Blocks = {{0, X, Z, 3000}, {X + Dx, 4400, 0, Z - Dz}};
            const FPassageResult R = Passage(Scene(Blocks), {900, 500}, {3300, 2500}, 450);
            const FString What = FString::Printf(TEXT("%.0fmm diagonal gap, slid by %.0fmm"), Len, Off);
            if (Len > 450) TestTrue(What + TEXT(" is passable at 450"), R.bFound);
            else TestFalse(What + TEXT(" is not passable at 450"), R.bFound);
        }

    // ---- what Passage() meant before stays: a wide way is found, a closed one is not, a wider walker needs a wider way
    {
        const FPassageResult Open = Passage(Scene({{0, 1800, 1100, 1900}}), {900, 500}, {900, 2500}, 450);
        TestTrue(TEXT("Walking around a box is possible"), Open.bFound && Open.Path.Num() >= 2);
        TestTrue(TEXT("The reported minimum width is at least the asked width"), Open.MinimumWidthMm >= 450 - 1);
        TestFalse(TEXT("A closed row of boxes cannot be passed"), Passage(Scene({{0, 4400, 1100, 1900}}), {900, 500}, {900, 2500}, 450).bFound);
        TestTrue(TEXT("A 700mm walker passes a 800mm corridor"), Passage(Scene({{0, 1800, 1100, 1900}, {2600, 4400, 1100, 1900}}), {2200, 500}, {2200, 2500}, 700).bFound);
        TestFalse(TEXT("A 900mm walker does not pass a 800mm corridor"), Passage(Scene({{0, 1800, 1100, 1900}, {2600, 4400, 1100, 1900}}), {2200, 500}, {2200, 2500}, 900).bFound);
    }
    return true;
}
#endif
