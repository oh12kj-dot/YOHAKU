#include "Arrangement.h"
#include "ArrangementChoices.h"
#include "ArrangementTaste.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/SecureHash.h"

#if WITH_DEV_AUTOMATION_TESTS
using namespace Yohaku;

// ADR-044 section 13: the "家具も選ぶ" mode on a synthetic living room (a small library of models with known categories and colours).
namespace
{
struct FModel
{
    const TCHAR *Id, *Category, *Placement, *Front;
    double W, D, H;
    const TCHAR *Hex;
    bool bLegs;
    const TCHAR *Taste;
    const TCHAR *Material;
};
const FString Hash64(const TCHAR *Seed)
{
    const FString Md5 = FMD5::HashAnsiString(Seed);
    return Md5 + Md5;
}
FAsset MakeAsset(const FModel &M)
{
    FAsset A;
    A.Id = M.Id;
    A.Name = M.Id;
    A.ManifestHash = Hash64(M.Id);
    A.Size = FVector(M.W, M.D, M.H);
    A.Parts.Add({FVector(0, 0, M.H / 2), FVector(M.W, M.D, M.H)});
    return A;
}
const TArray<FModel> &Models()
{
    static const TArray<FModel> M = {
        {TEXT("study-mv-sofa-blue"), TEXT("sofa"), TEXT("either"), TEXT("+y"), 1800, 850, 800, TEXT("#6a7f98"), true, TEXT("modern"), TEXT("fabric")},
        {TEXT("study-mv-sofa-brown"), TEXT("sofa"), TEXT("either"), TEXT("+y"), 1600, 850, 800, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-arm-blue"), TEXT("armchair"), TEXT("either"), TEXT("+y"), 800, 800, 780, TEXT("#6a7f98"), true, TEXT("modern"), TEXT("fabric")},
        {TEXT("study-mv-arm-brown"), TEXT("armchair"), TEXT("either"), TEXT("+y"), 800, 800, 780, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("fabric")},
        {TEXT("study-mv-tvboard"), TEXT("tv_board"), TEXT("wall"), TEXT("+y"), 1400, 400, 450, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-tvboard-white"), TEXT("tv_board"), TEXT("wall"), TEXT("+y"), 1200, 400, 450, TEXT("#e8e8e8"), false, TEXT("minimal"), TEXT("wood")},
        {TEXT("text-v2-test-tv"), TEXT("tv"), TEXT("either"), TEXT("-y"), 1000, 100, 600, TEXT("#202020"), false, TEXT(""), TEXT("plastic")},
        {TEXT("study-mv-coffee"), TEXT("coffee_table"), TEXT("free"), TEXT("+y"), 1000, 500, 400, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-dining"), TEXT("dining_table"), TEXT("free"), TEXT("+y"), 1200, 800, 720, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-chair"), TEXT("chair"), TEXT("free"), TEXT("+y"), 450, 450, 800, TEXT("#6a7f98"), true, TEXT("modern"), TEXT("fabric")},
        {TEXT("study-mv-cabinet-a"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 800, 400, 1800, TEXT("#d0d0d0"), false, TEXT("minimal"), TEXT("wood")},
        {TEXT("study-mv-cabinet-b"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 700, 400, 1200, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-cabinet-c"), TEXT("cabinet"), TEXT("wall"), TEXT("+y"), 600, 400, 1100, TEXT("#a09080"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-shelf"), TEXT("open_shelf"), TEXT("wall"), TEXT("+y"), 800, 300, 1800, TEXT("#8a6a4a"), false, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-bed"), TEXT("bed"), TEXT("wall"), TEXT("+y"), 1000, 2000, 420, TEXT("#a68550"), true, TEXT("natural"), TEXT("wood")},
        {TEXT("study-mv-desk"), TEXT("desk"), TEXT("wall"), TEXT("+y"), 1200, 600, 720, TEXT("#8a6a4a"), true, TEXT("natural"), TEXT("wood")},
    };
    return M;
}
const FModel &Model(const TCHAR *Id)
{
    for (const FModel &M : Models())
        if (FCString::Strcmp(M.Id, Id) == 0) return M;
    check(false);
    return Models()[0];
}
FString ProfileJson()
{
    FString Body;
    for (const FModel &M : Models())
    {
        const FString Hash = Hash64(M.Id).ToLower();
        FString Taste = FCString::Strlen(M.Taste) ? FString::Printf(TEXT("{\"name\":\"%s\",\"confidence\":0.8}"), M.Taste) : FString();
        Body += FString::Printf(TEXT("%s\"%s\":{\"versionHash\":\"%s\",\"category\":\"%s\",\"placement\":\"%s\",\"front\":\"%s\",\"sizeMm\":[%f,%f,%f],\"hasLegs\":%s,")
                                TEXT("\"colours\":[{\"lab\":[%s],\"hex\":\"%s\",\"share\":1.0,\"metal\":false}],\"materials\":[\"%s\"],\"tastes\":[%s],")
                                TEXT("\"sources\":{\"category\":\"name\",\"tastes\":\"none\",\"colours\":\"texture\"},\"user\":{}}"),
                                Body.IsEmpty() ? TEXT("") : TEXT(","), M.Id, *Hash, M.Category, M.Placement, M.Front, M.W, M.D, M.H, M.bLegs ? TEXT("true") : TEXT("false"),
                                // a rough Lab for the hex colours used here (the planner only compares them)
                                FCString::Strcmp(M.Hex, TEXT("#6a7f98")) == 0 ? TEXT("52.0,-3.0,-18.0") : FCString::Strcmp(M.Hex, TEXT("#8a6a4a")) == 0 ? TEXT("46.0,10.0,22.0")
                                : FCString::Strcmp(M.Hex, TEXT("#a68550")) == 0 ? TEXT("56.0,8.0,30.0") : FCString::Strcmp(M.Hex, TEXT("#a09080")) == 0 ? TEXT("62.0,5.0,12.0")
                                : FCString::Strcmp(M.Hex, TEXT("#202020")) == 0 ? TEXT("10.0,0.0,0.0") : TEXT("85.0,0.0,0.0"),
                                M.Hex, M.Material, *Taste);
    }
    return TEXT("{\"schema\":1,\"profiles\":{") + Body + TEXT("}}");
}
struct FFixture
{
    FDocument Doc;
    FFurnitureProfiles Profiles;
    TArray<FAsset> Library;
    FGuid Locked, Dining, Cabinet, Board, Tv, Sofa;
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
    FFixture()
    {
        FString Error;
        check(Profiles.Parse(ProfileJson(), Error));
        for (const FModel &M : Models()) Library.Add(MakeAsset(M));
        FEdit D;
        D.Type = EEditType::Opening;
        D.Opening = DoorDefaults(EDoorType::Hinged);
        D.Opening.WallId = FGuid(0, 0, 0, 3);
        D.Opening.Offset = 500;
        check(Doc.Commit(D, Error));
        FEdit W;
        W.Type = EEditType::Opening;
        W.Opening = WindowDefaults(EWindowType::Generic);
        W.Opening.WallId = FGuid(0, 0, 0, 2);
        W.Opening.Offset = 1500, W.Opening.Width = 1800, W.Opening.Sill = 900, W.Opening.Height = 1200;
        check(Doc.Commit(W, Error));
        // a living room, scattered: a blue sofa, the brown board with a TV on it, a dining table the living room has no slot for, two cabinets,
        // a shelf locked to the east wall
        Sofa = Add(TEXT("study-mv-sofa-blue"), 3300, 1200, 0);
        Board = Add(TEXT("study-mv-tvboard"), 1000, 1500, 1.2);
        Tv = Add(TEXT("text-v2-test-tv"), 1000, 1500, 1.2 + UE_DOUBLE_PI, 450);
        Dining = Add(TEXT("study-mv-dining"), 1500, 3200, 0);
        Cabinet = Add(TEXT("study-mv-cabinet-a"), 4300, 3500, 0.3);
        Add(TEXT("study-mv-cabinet-b"), 2800, 3600, 0.2);
        Locked = Add(TEXT("study-mv-shelf"), 4800, 2000, 1.5707963267948966, 0, true);
    }
    FSelectOptions Options() const
    {
        FSelectOptions O;
        O.Library = Library;
        O.Arrange.Seed = 3;
        O.bUseGiven = true; // the fixture has a sofa and a dining table (guessed as リビングダイニング); most checks are about the plain living room
        O.Use = ERoomUse::Living;
        return O;
    }
};
bool HasId(const TArray<FItem> &Items, const FGuid &Id) { return Items.ContainsByPredicate([&](const FItem &I) { return I.Id == Id; }); }
FString Describe(const FArrangePlan &P)
{
    FString S = FString::Printf(TEXT("%s %.1f pts, +%d -%d"), *P.TypeName, P.Total, P.AddedItems.Num(), P.Removed.Num());
    for (const FString &N : P.AddedNames) S += TEXT(" +") + N;
    for (const FRemovedItem &R : P.Removed) S += TEXT(" -") + R.Name + TEXT("(") + R.Reason + TEXT(")");
    return S;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementSelect, "Yohaku.Core.ArrangementSelect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementSelect::RunTest(const FString &)
{
    FString Error;
    FArrangementSettings Settings;

    // ---- the edit: add, remove, one undo
    {
        FFixture F;
        const FScene Before = F.Doc.Get();
        const int32 History = F.Doc.UndoCount();
        FEdit E;
        E.Type = EEditType::ArrangeFurniture;
        FItem New;
        New.Id = FGuid::NewGuid();
        New.RoomId = Before.Rooms[0].Id;
        New.AssetId = TEXT("study-mv-armchair-unknown");
        New.X = 2500, New.Z = 2500;
        E.AddedItems = {New};
        TestFalse(TEXT("Adding a piece whose asset is unknown is rejected"), F.Doc.Commit(E, Error));
        E.AddedAssets = {MakeAsset(Model(TEXT("study-mv-arm-blue")))};
        New.AssetId = TEXT("study-mv-arm-blue");
        E.AddedItems = {New};
        TestTrue(TEXT("Adding a library model brings its asset along"), F.Doc.Commit(E, Error) && F.Doc.Get().Asset(TEXT("study-mv-arm-blue")) && HasId(F.Doc.Get().Items, New.Id));
        TestTrue(TEXT("One undo takes both away"), F.Doc.Undo() && F.Doc.Get() == Before && !F.Doc.Get().Asset(TEXT("study-mv-arm-blue")));
        E.AddedItems[0].X = -900;
        TestFalse(TEXT("An added piece must fit the room"), F.Doc.Commit(E, Error));
        E.AddedItems[0].X = 2500;
        E.AddedItems[0].BaseHeight = 450;
        TestFalse(TEXT("An added piece that stands on nothing is rejected"), F.Doc.Commit(E, Error));
        FEdit R;
        R.Type = EEditType::ArrangeFurniture;
        R.RemovedItems = {F.Locked};
        TestFalse(TEXT("A locked piece cannot be taken out"), F.Doc.Commit(R, Error));
        R.RemovedItems = {F.Cabinet};
        TestTrue(TEXT("An unlocked piece can be taken out"), F.Doc.Commit(R, Error) && !HasId(F.Doc.Get().Items, F.Cabinet) && F.Doc.Get().Asset(TEXT("study-mv-cabinet-a")));
        TestTrue(TEXT("Taking out leaves the model in the layout's assets; one undo brings the piece back"), F.Doc.Undo() && F.Doc.Get() == Before);
        R.RemovedItems = {F.Board};
        TestFalse(TEXT("Taking out a board but not the TV on it is rejected"), F.Doc.Commit(R, Error));
        R.RemovedItems = {F.Board, F.Tv};
        TestTrue(TEXT("...with the TV it is fine"), F.Doc.Commit(R, Error));
        F.Doc.Undo();
        TestEqual(TEXT("The history is back where it was"), F.Doc.UndoCount(), History);
    }

    // ---- the living room: three plans within ten seconds, locked furniture stays, library untouched
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        const double T0 = FPlatformTime::Seconds();
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        const double Seconds = FPlatformTime::Seconds() - T0;
        AddInfo(FString::Printf(TEXT("select: %s | %.2f s | use %s inferred %d | notes %s"), *R.Diagnostics, Seconds, *RoomUseName(R.Use), R.bUseInferred, *FString::Join(R.SlotNotes, TEXT("; "))));
        TestTrue(TEXT("The mode runs and is flagged as such"), R.bOk && R.bSelect);
        TestTrue(TEXT("Within ten seconds"), Seconds <= 10.0);
        TestEqual(TEXT("Three plans"), R.Plans.Num(), 3);
        TestTrue(TEXT("The present arrangement is scored too"), R.Current.Breakdown.Num() == 34);
        TSet<FString> Keys;
        for (int32 I = 0; I < R.Plans.Num(); ++I)
        {
            const FArrangePlan &P = R.Plans[I];
            AddInfo(Describe(P));
            TestTrue(TEXT("A plan is of the select mode and has a type name"), P.bSelect && !P.TypeName.IsEmpty());
            TestFalse(TEXT("The locked shelf is never moved or removed"), HasId(P.Poses, F.Locked) || P.RemovedItemIds.Contains(F.Locked));
            double Sum = 0;
            for (const FRuleScore &S : P.Breakdown) Sum += S.Points;
            TestTrue(TEXT("The breakdown adds up to the score"), FMath::Abs(Sum - P.Total) < 1e-9);
            // the living room has no slot for a dining table: it goes, with a reason
            const FRemovedItem *Gone = P.Removed.FindByPredicate([&](const FRemovedItem &X) { return X.ItemId == F.Dining; });
            TestTrue(TEXT("A dining table is taken out of a living room, with a reason"), Gone && Gone->Reason.StartsWith(TEXT("枠を超える")));
            for (const FRemovedItem &X : P.Removed) TestFalse(TEXT("Every removed piece has a reason"), X.Reason.IsEmpty());
            // the sofa slot is filled
            int32 Sofas = 0;
            for (const FItem &It : Scene.Items)
                if (It.AssetId.StartsWith(TEXT("study-mv-sofa")) && !P.RemovedItemIds.Contains(It.Id)) ++Sofas;
            for (const FItem &It : P.AddedItems) Sofas += It.AssetId.StartsWith(TEXT("study-mv-sofa"));
            TestEqual(TEXT("The living room has exactly one sofa"), Sofas, 1);
            // the plan applies as one edit and one undo takes everything back
            FDocument Doc;
            Doc.ApplyLoaded(FScene(Scene));
            FString Why;
            const FScene Original = Doc.Get();
            TestTrue(*FString::Printf(TEXT("Plan %d applies as one edit (%s)"), I, *Why), Doc.Commit(ArrangementEdit(P), Why));
            TestEqual(TEXT("One history entry"), Doc.UndoCount(), 1);
            for (const FItem &Added : P.AddedItems) TestTrue(TEXT("Added furniture is in the layout"), HasId(Doc.Get().Items, Added.Id) && Doc.Get().Asset(Added.AssetId));
            for (const FGuid &Id : P.RemovedItemIds) TestFalse(TEXT("Removed furniture is out of the layout"), HasId(Doc.Get().Items, Id));
            TestTrue(TEXT("The library still has every model (nothing in it was changed)"), O.Library.Num() == Models().Num());
            for (const FWarning &W : Warnings(Doc.Get()))
                if (HasId(P.AddedItems, W.First) || HasId(P.AddedItems, W.Second) || HasId(P.Poses, W.First) || HasId(P.Poses, W.Second)) AddError(FString::Printf(TEXT("Plan %d: %s"), I, *W.Message));
            TestTrue(TEXT("One undo returns everything"), Doc.Undo() && Doc.Get() == Original);
            Keys.Add(FString::Join(P.AddedNames, TEXT("|")) + TEXT("/") + FString::FromInt(P.RemovedItemIds.Num()) + TEXT("/") + FString::SanitizeFloat(P.Total));
        }
        TestEqual(TEXT("The plans differ"), Keys.Num(), R.Plans.Num());
        // the same seed gives the same plans
        const FArrangeResult Again = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        bool bSame = Again.Plans.Num() == R.Plans.Num();
        for (int32 I = 0; bSame && I < R.Plans.Num(); ++I) bSame &= FMath::Abs(Again.Plans[I].Total - R.Plans[I].Total) < 1e-6 && Again.Plans[I].AddedNames == R.Plans[I].AddedNames;
        TestTrue(TEXT("The same seed gives the same plans"), bSame);
    }

    // ---- ADR-044 section 16 (4): a room with a TV keeps a TV board with the TV in every plan of a living room (not when the TV is marked 使わない)
    {
        for (const int32 Variant : {0, 1, 2})
        {
            FFixture F;
            if (Variant == 2) // a fuller room, like the user's: armchair, coffee table, three chairs, a third cabinet
            {
                F.Add(TEXT("study-mv-arm-brown"), 700, 3000, 0.8);
                F.Add(TEXT("study-mv-coffee"), 2500, 2500, 0.4);
                for (int32 K = 0; K < 3; ++K) F.Add(TEXT("study-mv-chair"), 600 + 700 * K, 3600, 0.2 * K);
                F.Add(TEXT("study-mv-cabinet-c"), 2000, 600, 0.1);
            }
            const FScene Scene = F.Doc.Get();
            FSelectOptions O = F.Options();
            if (Variant >= 1) O.Use = ERoomUse::LivingDining;
            for (const uint32 Seed : {3u, 5u, 9u})
            {
                O.Arrange.Seed = Seed;
                const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
                TestTrue(TEXT("Plans for a room with a TV"), R.bOk && !R.Plans.IsEmpty());
                for (const FArrangePlan &P : R.Plans)
                {
                    int32 Boards = 0, Tvs = 0;
                    for (const FItem &It : Scene.Items)
                    {
                        if (P.RemovedItemIds.Contains(It.Id)) continue;
                        Boards += It.AssetId.StartsWith(TEXT("study-mv-tvboard"));
                        Tvs += It.AssetId.StartsWith(TEXT("text-v2-test-tv"));
                    }
                    for (const FItem &It : P.AddedItems)
                    {
                        Boards += It.AssetId.StartsWith(TEXT("study-mv-tvboard"));
                        Tvs += It.AssetId.StartsWith(TEXT("text-v2-test-tv"));
                    }
                    TestTrue(*FString::Printf(TEXT("The TV board and the TV stay in every plan (variant %d, seed %u): %s"), Variant, Seed, *Describe(P)), Boards >= 1 && Tvs >= 1);
                }
            }
        }
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.Choices.Items.Add(F.Tv, EUseChoice::Never);
        O.Choices.Items.Add(F.Board, EUseChoice::Never);
        O.Choices.Models.Add(TEXT("study-mv-tvboard"), EUseChoice::Never);
        O.Choices.Models.Add(TEXT("study-mv-tvboard-white"), EUseChoice::Never);
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Plans when the TV and every TV board are marked 使わない (the TV slot is then not required)"), R.bOk && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
        {
            TestTrue(TEXT("The TV board and the TV marked 使わない are taken out"), P.RemovedItemIds.Contains(F.Tv) && P.RemovedItemIds.Contains(F.Board));
            TestFalse(TEXT("...and no TV board is added"), P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId.StartsWith(TEXT("study-mv-tvboard")); }));
        }
    }

    // ---- 必ず使う / 使わない
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.Choices.Items.Add(F.Dining, EUseChoice::Must);          // the room's own table, which the living room has no slot for
        O.Choices.Models.Add(TEXT("study-mv-arm-brown"), EUseChoice::Must); // a library armchair
        O.Choices.Items.Add(F.Cabinet, EUseChoice::Never);         // a piece of the room
        O.Choices.Models.Add(TEXT("study-mv-sofa-blue"), EUseChoice::Never); // a model (also the room's sofa)
        O.Choices.Models.Add(TEXT("study-mv-cabinet-c"), EUseChoice::Never);
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Plans are made"), R.bOk && R.Plans.Num() >= 1);
        for (const FArrangePlan &P : R.Plans)
        {
            AddInfo(Describe(P));
            TestFalse(TEXT("A 必ず使う piece of the room is in every plan"), P.RemovedItemIds.Contains(F.Dining));
            TestTrue(TEXT("A 必ず使う model is in every plan"), P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-mv-arm-brown"); }));
            const FRemovedItem *Gone = P.Removed.FindByPredicate([&](const FRemovedItem &X) { return X.ItemId == F.Cabinet; });
            TestTrue(TEXT("A 使わない piece of the room is taken out"), P.RemovedItemIds.Contains(F.Cabinet) && Gone);
            TestFalse(TEXT("A 使わない model is never added"), P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-mv-sofa-blue") || I.AssetId == TEXT("study-mv-cabinet-c"); }));
            TestTrue(TEXT("The room's blue sofa (a 使わない model) is out"), P.RemovedItemIds.Contains(F.Sofa));
            TestFalse(TEXT("The locked piece stays"), P.RemovedItemIds.Contains(F.Locked));
        }
    }
    // not everything marked 必ず使う fits: no plan, the names are shown
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.Choices.Models.Add(TEXT("study-mv-cabinet-a"), EUseChoice::Must);
        O.Choices.Models.Add(TEXT("study-mv-cabinet-b"), EUseChoice::Must);
        O.Choices.Models.Add(TEXT("study-mv-cabinet-c"), EUseChoice::Must);
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Too many 必ず使う: no plan"), R.bOk && R.Plans.IsEmpty());
        TestTrue(TEXT("...and the name of the piece that does not fit is shown"), !R.UnfitMust.IsEmpty() && R.Message.Contains(R.UnfitMust[0]));
        AddInfo(R.Message);
    }
    // a bedroom: the bed slot is required and filled; without a bed to be had the plans say so
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.bUseGiven = true;
        O.Use = ERoomUse::Bedroom;
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Bedroom plans"), R.bOk && !R.Plans.IsEmpty() && !R.bUseInferred && R.Use == ERoomUse::Bedroom);
        for (const FArrangePlan &P : R.Plans)
            TestTrue(TEXT("The required bed slot is filled"), P.AddedItems.ContainsByPredicate([](const FItem &I) { return I.AssetId == TEXT("study-mv-bed"); }));
        FSelectOptions None = F.Options();
        None.bUseGiven = true;
        None.Use = ERoomUse::Bedroom;
        None.Library.RemoveAll([](const FAsset &A) { return A.Id == TEXT("study-mv-bed"); });
        const FArrangeResult NoBed = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, None);
        TestTrue(TEXT("No bed to be had: the plans say so"), NoBed.SlotNotes.ContainsByPredicate([](const FString &N) { return N.Contains(TEXT("ベッド")); }));
    }
    // a dining room: the table with the chairs its width asks for
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.bUseGiven = true;
        O.Use = ERoomUse::Dining;
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Dining room plans"), R.bOk && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
        {
            AddInfo(Describe(P));
            int32 Chairs = 0, Tables = 0;
            TArray<FItem> All = P.AddedItems;
            for (const FItem &It : Scene.Items) if (!P.RemovedItemIds.Contains(It.Id)) All.Add(It);
            for (const FItem &It : All)
            {
                Chairs += It.AssetId == TEXT("study-mv-chair");
                Tables += It.AssetId == TEXT("study-mv-dining");
            }
            TestEqual(TEXT("One dining table"), Tables, 1);
            TestEqual(TEXT("A table 1200mm wide gets four chairs"), Chairs, 4);
        }
    }
    // リビングダイニング: guessed from a sofa or armchair together with a dining table; the plans keep a table with chairs and a sofa
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        F.Add(TEXT("study-mv-chair"), 700, 3200, 1.0);
        const FScene WithChair = F.Doc.Get();
        TestEqual(TEXT("A sofa and a dining table: リビングダイニング"), InferRoomUse(WithChair, WithChair.Rooms[0].Id, &F.Profiles), ERoomUse::LivingDining);
        FScene NoSofa = WithChair;
        NoSofa.Items.RemoveAll([&](const FItem &I) { return I.AssetId.StartsWith(TEXT("study-mv-sofa")); });
        TestEqual(TEXT("A dining table and no sofa: ダイニング"), InferRoomUse(NoSofa, NoSofa.Rooms[0].Id, &F.Profiles), ERoomUse::Dining);
        FScene NoTable = WithChair;
        NoTable.Items.RemoveAll([&](const FItem &I) { return I.AssetId == TEXT("study-mv-dining"); });
        TestEqual(TEXT("A sofa and no table: リビング"), InferRoomUse(NoTable, NoTable.Rooms[0].Id, &F.Profiles), ERoomUse::Living);
        FSelectOptions Guess = F.Options();
        Guess.bUseGiven = false;
        const FArrangeResult R = SelectAndArrange(WithChair, WithChair.Rooms[0].Id, &F.Profiles, Settings, Guess);
        TestTrue(TEXT("LD plans"), R.bOk && R.Use == ERoomUse::LivingDining && R.bUseInferred && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
        {
            AddInfo(Describe(P));
            int32 Tables = 0, Chairs = 0, Sofas = 0, Storage = 0;
            TArray<FItem> All = P.AddedItems;
            for (const FItem &It : WithChair.Items) if (!P.RemovedItemIds.Contains(It.Id)) All.Add(It);
            for (const FItem &It : All)
            {
                Tables += It.AssetId == TEXT("study-mv-dining");
                Chairs += It.AssetId == TEXT("study-mv-chair");
                Sofas += It.AssetId.StartsWith(TEXT("study-mv-sofa"));
                Storage += It.AssetId.StartsWith(TEXT("study-mv-cabinet")) || It.AssetId == TEXT("study-mv-shelf");
            }
            TestEqual(TEXT("LD keeps one dining table"), Tables, 1);
            TestEqual(TEXT("...with the chairs its width asks for"), Chairs, 4);
            TestEqual(TEXT("...and one sofa"), Sofas, 1);
            TestTrue(TEXT("The shared storage slot is not doubled (at most 2 including the locked shelf)"), Storage <= 2);
        }
        FSelectOptions Living = F.Options();
        Living.bUseGiven = true;
        Living.Use = ERoomUse::Living;
        const FArrangeResult L = SelectAndArrange(WithChair, WithChair.Rooms[0].Id, &F.Profiles, Settings, Living);
        bool bDiningOut = !L.Plans.IsEmpty();
        for (const FArrangePlan &P : L.Plans)
        {
            const FRemovedItem *Gone = P.Removed.FindByPredicate([&](const FRemovedItem &X) { return X.ItemId == F.Dining; });
            bDiningOut &= Gone && Gone->Reason.StartsWith(TEXT("枠を超える"));
        }
        TestTrue(TEXT("The リビング use still removes the dining table with the same reason"), bDiningOut);
    }
    // rules off: the set rules score 0 and say "off"
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FArrangementSettings Off;
        for (const TCHAR *Key : {TEXT("hue_harmony"), TEXT("colour_ratio"), TEXT("floor_third"), TEXT("legs_preferred"), TEXT("wood_tones")}) Off.On[Key] = false;
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Off, F.Options());
        TestTrue(TEXT("Plans with rules off"), R.bOk && !R.Plans.IsEmpty());
        for (const FArrangePlan &P : R.Plans)
            for (const TCHAR *Key : {TEXT("hue_harmony"), TEXT("colour_ratio"), TEXT("floor_third"), TEXT("legs_preferred"), TEXT("wood_tones")})
            {
                const FRuleScore *S = P.Breakdown.FindByPredicate([&](const FRuleScore &X) { return X.Key == Key; });
                TestTrue(*FString::Printf(TEXT("%s: off scores nothing"), Key), S && S->State == ERuleState::Off && S->Points == 0);
            }
        const FArrangeResult On = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, F.Options());
        bool bAnyScored = false;
        for (const FArrangePlan &P : On.Plans)
            for (const FRuleScore &S : P.Breakdown) bAnyScored |= S.State == ERuleState::Scored && ArrangementRuleIsSetRule(S.Key);
        TestTrue(TEXT("With the rules on, the set rules score"), bAnyScored);
        TestTrue(TEXT("The new rules count as used in this mode"), ArrangementRuleUsedInSelect(TEXT("hue_harmony")) && ArrangementRuleUsedInSelect(TEXT("tidiness")) && !ArrangementRuleUsedInSelect(TEXT("finishes")));
    }
    // the three types: with a blue armchair among browns, a 1点外し plan exists and scores the rule; the plans are labelled
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        FSelectOptions O = F.Options();
        O.Choices.Models.Add(TEXT("study-mv-arm-blue"), EUseChoice::Must);
        O.Choices.Models.Add(TEXT("study-mv-sofa-blue"), EUseChoice::Never);
        O.Choices.Models.Add(TEXT("study-mv-chair"), EUseChoice::Never);
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, O);
        TestTrue(TEXT("Plans with an accent armchair"), R.bOk && !R.Plans.IsEmpty());
        bool bOneOff = false, bAlign = false;
        for (const FArrangePlan &P : R.Plans)
        {
            AddInfo(Describe(P));
            const FRuleScore *One = P.Breakdown.FindByPredicate([](const FRuleScore &X) { return X.Key == TEXT("one_off"); });
            if (P.Type == ESetType::OneOff) { bOneOff = true; TestTrue(TEXT("A 1点外し plan scores the rule"), One && One->State == ERuleState::Scored); }
            else TestTrue(TEXT("The other types do not count the 1点外し rule"), One && One->State == ERuleState::NoTarget && One->Points == 0);
            bAlign |= P.Type == ESetType::Align;
            TestEqual(TEXT("The type has its name"), P.TypeName, SetTypeName(P.Type));
        }
        TestTrue(TEXT("A set with one blue piece among brown ones is the 1点外し type"), bOneOff);
        // the same plans without the accent: every plan is a type of its own or says it has none
        TSet<int32> Types;
        const FArrangeResult Plain = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, F.Options());
        for (const FArrangePlan &P : Plain.Plans) Types.Add(int32(P.Type));
        TestTrue(TEXT("Plans of one type are not repeated while another type is available"), Types.Num() >= 2);
        (void)bAlign;
    }
    // the choices are kept per layout, atomically; a broken file is ignored and left as it is
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / (TEXT("arrangement-choices-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        const FString Path = Dir / TEXT("arrangement-choices.json");
        FArrangementChoiceStore Store;
        TestTrue(TEXT("A missing file is empty"), Store.Load(Path, Error) && Store.Get(TEXT("a")).Items.IsEmpty());
        FUseChoices C;
        const FGuid Item = FGuid::NewGuid(), Gone = FGuid::NewGuid();
        C.Items.Add(Item, EUseChoice::Must);
        C.Items.Add(Gone, EUseChoice::Never);
        C.Models.Add(TEXT("study-mv-x"), EUseChoice::Never);
        C.Models.Add(TEXT("study-mv-y"), EUseChoice::Auto);
        TSet<FGuid> Known;
        Known.Add(Item);
        Store.Set(TEXT("layout-a"), TEXT("Home"), C, &Known);
        Store.Set(TEXT("layout-b"), TEXT("Other"), FUseChoices());
        TestTrue(TEXT("Saved"), Store.Save(Path, Error));
        TArray<FString> Left;
        IFileManager::Get().FindFiles(Left, *(Dir / TEXT("*")), true, false);
        TestEqual(TEXT("Atomic save leaves only the choices file"), Left.Num(), 1);
        FArrangementChoiceStore Back;
        TestTrue(TEXT("Loaded"), Back.Load(Path, Error));
        const FUseChoices Got = Back.Get(TEXT("layout-a"));
        TestTrue(TEXT("Round trip: the item and the model choices stay, Auto and unknown pieces are not kept"),
                 Got.OfItem(Item) == EUseChoice::Must && Got.OfItem(Gone) == EUseChoice::Auto && Got.OfModel(TEXT("study-mv-x")) == EUseChoice::Never && Got.Models.Num() == 1);
        TestTrue(TEXT("Another layout has its own (empty) choices"), Back.Get(TEXT("layout-b")).Items.IsEmpty() && Back.Get(TEXT("layout-c")).Models.IsEmpty());
        FFileHelper::SaveStringToFile(TEXT("{broken"), *Path);
        FArrangementChoiceStore Broken;
        TestFalse(TEXT("A broken file is reported"), Broken.Load(Path, Error));
        FString After;
        FFileHelper::LoadFileToString(After, *Path);
        TestTrue(TEXT("...and left as it is"), After == TEXT("{broken") && Broken.Get(TEXT("layout-a")).Items.IsEmpty());
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    }
    // a room whose pieces are all locked: nothing to arrange, but the library can still fill it
    {
        FFixture F;
        FScene Scene = F.Doc.Get();
        for (FItem &I : Scene.Items) I.bPositionLocked = true;
        const FArrangeResult R = SelectAndArrange(Scene, Scene.Rooms[0].Id, &F.Profiles, Settings, F.Options());
        for (const FArrangePlan &P : R.Plans)
            TestTrue(TEXT("Everything locked: nothing of the room is moved or removed"), P.Poses.IsEmpty() && P.RemovedItemIds.IsEmpty());
        TestTrue(TEXT("No crash with nothing movable"), R.bOk || !R.Message.IsEmpty());
    }
    return !HasAnyErrors();
}
// ADR-044 section 14: preference learning. The pure store (multipliers, look weights, photos, files) and the way the planner reads it.
namespace
{
FRuleScore Row(const TCHAR *Key, double Raw, ERuleState State = ERuleState::Scored)
{
    FRuleScore S;
    S.Key = Key;
    S.State = State;
    S.Raw = State == ERuleState::Scored ? Raw : 0.0;
    S.Points = S.Raw;
    return S;
}
// A made-up plan: raw points of two rules, one rule that is off, and a feature vector.
FArrangePlan FakePlan(double Tidy, double Balance, double Lightness, double Wood)
{
    FArrangePlan P;
    P.Breakdown = {Row(TEXT("tidiness"), Tidy), Row(TEXT("balance"), Balance), Row(TEXT("clearances"), 0, ERuleState::Off)};
    P.Features.Init(0.0, TasteFeatureNames().Num());
    P.Features[TasteVocabulary().Num()] = Lightness;     // lightness
    P.Features[TasteVocabulary().Num() + 2] = Wood;      // wood_share
    return P;
}
double FeatureIndexValue(const FArrangementTasteStore &S, const FString &Name)
{
    const double *V = S.TasteWeights.Find(Name);
    return V ? *V : 0.0;
}
double Multiplier(const FArrangementTasteStore &S, const TCHAR *Key)
{
    const double *V = S.RuleMultipliers.Find(Key);
    return V ? *V : 1.0;
}
// How much better plan A scores than plan B under a store (rule points x multiplier + look points); the thing learning must raise.
double Advantage(const FArrangementTasteStore &S, const FArrangePlan &A, const FArrangePlan &B)
{
    double Sum = 0;
    for (const FRuleScore &R : A.Breakdown)
    {
        const FRuleScore *O = B.Breakdown.FindByPredicate([&](const FRuleScore &X) { return X.Key == R.Key; });
        Sum += (R.Raw - (O ? O->Raw : 0.0)) * Multiplier(S, *R.Key);
    }
    const TArray<FString> &Names = TasteFeatureNames();
    for (int32 F = 0; F < Names.Num(); ++F) Sum += 10.0 * FeatureIndexValue(S, Names[F]) * (A.Features[F] - B.Features[F]);
    return Sum;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangementTaste, "Yohaku.Core.ArrangementTaste", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangementTaste::RunTest(const FString &)
{
    FString Error;

    // ---- the rule table: the new rule is in it, on by default, a set rule (select mode only)
    {
        const FArrangementRuleInfo *Rule = FindArrangementRule(TEXT("taste_learned"));
        TestTrue(TEXT("The learned rule is in the table, on at the start"), Rule && Rule->bDefaultOn && !Rule->bUsedInStage2);
        TestTrue(TEXT("It is a rule of the 家具も選ぶ mode only"), ArrangementRuleIsSetRule(TEXT("taste_learned")) && ArrangementRuleUsedInSelect(TEXT("taste_learned")));
        TestTrue(TEXT("Its name is 好み（学習）"), Rule && FString(Rule->Name) == TEXT("好み（学習）"));
        FArrangementSettings S;
        TestTrue(TEXT("Nothing learned: no taste, multipliers 1"), !S.HasTaste() && S.EffectiveWeight(TEXT("tidiness")) == 1.0);
        S.Multiplier.Add(TEXT("tidiness"), 1.5);
        S.Weight.Add(TEXT("tidiness"), 2.0);
        TestTrue(TEXT("Points are weighted by weight x multiplier"), FMath::IsNearlyEqual(S.EffectiveWeight(TEXT("tidiness")), 3.0));
    }

    // ---- pairwise learning on made-up plans
    {
        TArray<FArrangePlan> Plans = {FakePlan(8, 2, 0.8, 0.6), FakePlan(2, 6, 0.3, 0.2), FakePlan(5, 5, 0.5, 0.4)};
        FArrangementTasteStore S;
        FTasteRun Run;
        TestTrue(TEXT("Applying a plan learns"), S.Learn(Plans, 0, ETasteVerdict::Applied, Run));
        // m_tidiness = exp(0.05 x ((8-2) + (8-5)) / 10), m_balance = exp(0.05 x ((2-6) + (2-5)) / 10)
        TestTrue(TEXT("The multiplier follows the contract's formula"), FMath::IsNearlyEqual(Multiplier(S, TEXT("tidiness")), FMath::Exp(0.05 * 9.0 / 10.0), 1e-9));
        TestTrue(TEXT("...down for the rule the plan was worse at"), FMath::IsNearlyEqual(Multiplier(S, TEXT("balance")), FMath::Exp(0.05 * -7.0 / 10.0), 1e-9));
        TestTrue(TEXT("A rule that was off in both plans is not touched (and stays off: it has no row of points)"), !S.RuleMultipliers.Contains(TEXT("clearances")));
        TestTrue(TEXT("The look weight follows the contract's formula (lightness)"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("lightness")), 0.3 * ((0.8 - 0.3) + (0.8 - 0.5)), 1e-9));
        TestTrue(TEXT("...and the wood share"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("wood_share")), 0.3 * ((0.6 - 0.2) + (0.6 - 0.4)), 1e-9));
        TestEqual(TEXT("History counts the apply"), S.Applied, 1);
        TestTrue(TEXT("The chosen plan now scores relatively higher than each of the others"), Advantage(S, Plans[0], Plans[1]) > Advantage(FArrangementTasteStore(), Plans[0], Plans[1]) &&
                                                                                           Advantage(S, Plans[0], Plans[2]) > Advantage(FArrangementTasteStore(), Plans[0], Plans[2]));
        // the same plan of the same run is learned once
        const FString Once = S.ToJson();
        TestFalse(TEXT("A second press on the same plan of the same run learns nothing"), S.Learn(Plans, 0, ETasteVerdict::Good, Run));
        TestFalse(TEXT("...whichever button"), S.Learn(Plans, 0, ETasteVerdict::Bad, Run));
        TestEqual(TEXT("...and changes nothing"), S.ToJson(), Once);
        TestFalse(TEXT("A plan that does not exist is not learned from"), S.Learn(Plans, 7, ETasteVerdict::Good, Run));
        // another plan of the run is learned once more; a new run starts again
        TestTrue(TEXT("Another plan of the same run can be learned from"), S.Learn(Plans, 2, ETasteVerdict::Good, Run));
        TestEqual(TEXT("History counts the 良い"), S.Good, 1);
        FTasteRun Next;
        TestTrue(TEXT("A new run can learn from plan 0 again"), S.Learn(Plans, 0, ETasteVerdict::Applied, Next));
    }
    {
        // 違う goes the other way, by the same amount
        TArray<FArrangePlan> Plans = {FakePlan(8, 2, 0.8, 0.6), FakePlan(2, 6, 0.3, 0.2), FakePlan(5, 5, 0.5, 0.4)};
        FArrangementTasteStore Good, Bad;
        FTasteRun R1, R2;
        Good.Learn(Plans, 0, ETasteVerdict::Good, R1);
        Bad.Learn(Plans, 0, ETasteVerdict::Bad, R2);
        TestTrue(TEXT("違う moves the multiplier the opposite way"), Multiplier(Good, TEXT("tidiness")) > 1.0 && Multiplier(Bad, TEXT("tidiness")) < 1.0 &&
                                                                         FMath::IsNearlyEqual(Multiplier(Good, TEXT("tidiness")) * Multiplier(Bad, TEXT("tidiness")), 1.0, 1e-9));
        TestTrue(TEXT("...and the look weight"), FMath::IsNearlyEqual(FeatureIndexValue(Good, TEXT("lightness")), -FeatureIndexValue(Bad, TEXT("lightness")), 1e-9) && FeatureIndexValue(Bad, TEXT("lightness")) < 0);
        TestTrue(TEXT("The disliked plan scores relatively lower afterwards"), Advantage(Bad, Plans[0], Plans[1]) < Advantage(FArrangementTasteStore(), Plans[0], Plans[1]));
        TestEqual(TEXT("History counts the 違う"), Bad.Bad, 1);
    }
    {
        // ranges
        TArray<FArrangePlan> Plans = {FakePlan(10, -10, 1.0, 1.0), FakePlan(-10, 10, 0.0, 0.0)};
        FArrangementTasteStore Up, Down;
        for (int32 I = 0; I < 3000; ++I)
        {
            FTasteRun A, B;
            Up.Learn(Plans, 0, ETasteVerdict::Good, A);
            Down.Learn(Plans, 0, ETasteVerdict::Bad, B);
        }
        TestTrue(TEXT("Multipliers stop at 0.5 and 2.0"), FMath::IsNearlyEqual(Multiplier(Up, TEXT("tidiness")), 2.0) && FMath::IsNearlyEqual(Multiplier(Up, TEXT("balance")), 0.5) &&
                                                           FMath::IsNearlyEqual(Multiplier(Down, TEXT("tidiness")), 0.5) && FMath::IsNearlyEqual(Multiplier(Down, TEXT("balance")), 2.0));
        TestTrue(TEXT("Look weights stop at -3 and 3"), FMath::IsNearlyEqual(FeatureIndexValue(Up, TEXT("lightness")), 3.0) && FMath::IsNearlyEqual(FeatureIndexValue(Down, TEXT("lightness")), -3.0));
        for (const auto &P : Up.RuleMultipliers) TestTrue(TEXT("Every multiplier is within range"), P.Value >= 0.5 && P.Value <= 2.0);
        for (const auto &P : Up.TasteWeights) TestTrue(TEXT("Every weight is within range"), P.Value >= -3.0 && P.Value <= 3.0);
    }
    {
        // plans of the other mode carry no features: only the multipliers move; the learned rule never gets a multiplier of its own
        TArray<FArrangePlan> Plans = {FakePlan(8, 2, 0, 0), FakePlan(2, 6, 0, 0)};
        for (FArrangePlan &P : Plans) P.Features.Reset();
        Plans[0].Breakdown.Add(Row(TEXT("taste_learned"), 6));
        FArrangementTasteStore S;
        FTasteRun Run;
        TestTrue(TEXT("Learned without features"), S.Learn(Plans, 0, ETasteVerdict::Applied, Run));
        TestTrue(TEXT("No look weight moves without features"), S.TasteWeights.IsEmpty());
        TestTrue(TEXT("The multipliers moved"), Multiplier(S, TEXT("tidiness")) > 1.0);
        TestFalse(TEXT("好み（学習）learns through its weights, not a multiplier"), S.RuleMultipliers.Contains(TEXT("taste_learned")));
    }

    // ---- the planner reads the numbers: multipliers, the learned rule, rules that are off, and the reset
    {
        FFixture F;
        const FScene Scene = F.Doc.Get();
        const FGuid RoomId = Scene.Rooms[0].Id;
        FArrangementSettings Plain;
        FSelectOptions O = F.Options();
        const FArrangeResult Base = SelectAndArrange(Scene, RoomId, &F.Profiles, Plain, O);
        TestTrue(TEXT("Unlearned run makes plans"), Base.bOk && Base.Plans.Num() == 3);
        for (const FArrangePlan &P : Base.Plans)
        {
            const FRuleScore *T = P.Breakdown.FindByPredicate([](const FRuleScore &X) { return X.Key == TEXT("taste_learned"); });
            TestTrue(TEXT("Nothing learned: 好み（学習）scores 0"), T && T->Points == 0 && T->State != ERuleState::Scored);
            TestEqual(TEXT("A select plan carries one value per look feature"), P.Features.Num(), TasteFeatureNames().Num());
            double Sum = 0;
            for (const FRuleScore &S : P.Breakdown)
            {
                Sum += S.Points;
                TestTrue(TEXT("Raw and Points agree at weight 1, multiplier 1"), FMath::Abs(S.Raw - S.Points) < 1e-9);
            }
            TestTrue(TEXT("The breakdown still adds up"), FMath::Abs(Sum - P.Total) < 1e-9);
        }

        // multipliers are applied (the present arrangement is scored the same way in both runs, so its rows can be compared exactly)
        FArrangementSettings Weighted;
        Weighted.Multiplier.Add(TEXT("colour_ratio"), 2.0);
        Weighted.Multiplier.Add(TEXT("hue_harmony"), 0.5);
        const FArrangeResult WithM = SelectAndArrange(Scene, RoomId, &F.Profiles, Weighted, O);
        const auto Find = [](const FArrangePlan &P, const TCHAR *Key) { return P.Breakdown.FindByPredicate([&](const FRuleScore &X) { return X.Key == Key; }); };
        const FRuleScore *C0 = Find(Base.Current, TEXT("colour_ratio")), *C1 = Find(WithM.Current, TEXT("colour_ratio")), *H0 = Find(Base.Current, TEXT("hue_harmony")), *H1 = Find(WithM.Current, TEXT("hue_harmony"));
        TestTrue(TEXT("A multiplier of 2 doubles the points of its rule"), C0 && C1 && C0->State == ERuleState::Scored && FMath::Abs(C1->Points - 2.0 * C0->Points) < 1e-9 && FMath::Abs(C1->Raw - C0->Raw) < 1e-9);
        TestTrue(TEXT("A multiplier of 0.5 halves them"), H0 && H1 && FMath::Abs(H1->Points - 0.5 * H0->Points) < 1e-9);
        // ... also in the "今ある家具" mode
        const FArrangeResult Ex0 = ArrangeRoom(Scene, RoomId, &F.Profiles, Plain, FArrangeOptions());
        FArrangementSettings Tidy;
        Tidy.Multiplier.Add(TEXT("tidiness"), 2.0);
        const FArrangeResult Ex1 = ArrangeRoom(Scene, RoomId, &F.Profiles, Tidy, FArrangeOptions());
        const FRuleScore *E0 = Find(Ex0.Current, TEXT("tidiness")), *E1 = Find(Ex1.Current, TEXT("tidiness"));
        TestTrue(TEXT("The multiplier is applied in the other mode too"), E0 && E1 && E0->State == ERuleState::Scored && FMath::Abs(E1->Points - 2.0 * E0->Points) < 1e-9);

        // a rule that is off stays at 0 and off, whatever was learned about it
        FArrangementSettings OffLearned;
        OffLearned.On.Add(TEXT("colour_ratio"), false);
        OffLearned.Multiplier.Add(TEXT("colour_ratio"), 2.0);
        OffLearned.TasteWeight.Add(TEXT("lightness"), 2.0);
        OffLearned.On.Add(TEXT("taste_learned"), false);
        const FArrangeResult OffRun = SelectAndArrange(Scene, RoomId, &F.Profiles, OffLearned, O);
        for (const FArrangePlan &P : OffRun.Plans)
        {
            const FRuleScore *R = Find(P, TEXT("colour_ratio")), *T = Find(P, TEXT("taste_learned"));
            TestTrue(TEXT("A rule that is off stays off and scores 0 after learning"), R && R->State == ERuleState::Off && R->Points == 0 && R->Raw == 0);
            TestTrue(TEXT("...also the learned look rule"), T && T->State == ERuleState::Off && T->Points == 0);
        }

        // the learned look rule: scored, ranks the sets by the learned features, adds up
        FArrangementSettings Likes;
        Likes.TasteWeight.Add(TEXT("lightness"), 3.0);
        Likes.TasteWeight.Add(TEXT("wood_share"), 1.0);
        const FArrangeResult Liked = SelectAndArrange(Scene, RoomId, &F.Profiles, Likes, O);
        TestTrue(TEXT("Plans with a learned look"), Liked.bOk && !Liked.Plans.IsEmpty());
        for (const FArrangePlan &P : Liked.Plans)
        {
            const FRuleScore *T = Find(P, TEXT("taste_learned"));
            TestTrue(TEXT("The learned look rule is scored and within -10..10"), T && T->State == ERuleState::Scored && T->Points >= -10.0 - 1e-9 && T->Points <= 10.0 + 1e-9);
            double Sum = 0;
            for (const FRuleScore &S : P.Breakdown) Sum += S.Points;
            TestTrue(TEXT("The breakdown adds up with it"), FMath::Abs(Sum - P.Total) < 1e-9);
        }
        for (int32 A = 0; A < Liked.Plans.Num(); ++A)
            for (int32 B = A + 1; B < Liked.Plans.Num(); ++B)
            {
                const double Dx = 3.0 * (Liked.Plans[A].Features[TasteVocabulary().Num()] - Liked.Plans[B].Features[TasteVocabulary().Num()]) + 1.0 * (Liked.Plans[A].Features[TasteVocabulary().Num() + 2] - Liked.Plans[B].Features[TasteVocabulary().Num() + 2]);
                const double Dp = Find(Liked.Plans[A], TEXT("taste_learned"))->Points - Find(Liked.Plans[B], TEXT("taste_learned"))->Points;
                TestTrue(TEXT("Between two plans, the one with more of what was learned gets more points from the rule"), Dp * Dx >= -1e-9);
            }

        // learning from real plans, then the reset: the scores are back to the unlearned ones (same input, same seed)
        FArrangementTasteStore Store;
        FTasteRun Run;
        TestTrue(TEXT("Learned from a real plan"), Store.Learn(Base.Plans, 0, ETasteVerdict::Applied, Run) && !Store.IsEmpty());
        for (const FRuleScore &S : Base.Plans[0].Breakdown)
            if (S.State == ERuleState::Scored && S.Key != TEXT("taste_learned"))
            {
                double Expected = 0;
                for (int32 O2 = 1; O2 < Base.Plans.Num(); ++O2)
                {
                    const FRuleScore *Other = Find(Base.Plans[O2], *S.Key);
                    Expected += 0.05 * (S.Raw - (Other && Other->State == ERuleState::Scored ? Other->Raw : 0.0)) / 10.0;
                }
                TestTrue(*FString::Printf(TEXT("Real plans: multiplier of %s follows the formula"), *S.Key), FMath::IsNearlyEqual(Multiplier(Store, *S.Key), FMath::Clamp(FMath::Exp(Expected), 0.5, 2.0), 1e-9));
            }
        FArrangementSettings Learned;
        Store.ApplyTo(Learned);
        const FArrangeResult After = SelectAndArrange(Scene, RoomId, &F.Profiles, Learned, O);
        bool bDiffers = false;
        for (int32 I = 0; I < FMath::Min(After.Plans.Num(), Base.Plans.Num()); ++I) bDiffers |= FMath::Abs(After.Plans[I].Total - Base.Plans[I].Total) > 1e-9 || After.Plans[I].AddedNames != Base.Plans[I].AddedNames;
        TestTrue(TEXT("What was learned changes the scores of the next run"), bDiffers || FMath::Abs(After.Current.Total - Base.Current.Total) > 1e-9);
        Store.Reset();
        TestTrue(TEXT("Reset: nothing learned"), Store.IsEmpty());
        FArrangementSettings Reset;
        Store.ApplyTo(Reset);
        const FArrangeResult Again = SelectAndArrange(Scene, RoomId, &F.Profiles, Reset, O);
        bool bSame = Again.Plans.Num() == Base.Plans.Num() && FMath::Abs(Again.Current.Total - Base.Current.Total) < 1e-12;
        for (int32 I = 0; bSame && I < Base.Plans.Num(); ++I)
        {
            bSame &= FMath::Abs(Again.Plans[I].Total - Base.Plans[I].Total) < 1e-12 && Again.Plans[I].AddedNames == Base.Plans[I].AddedNames && Again.Plans[I].Breakdown.Num() == Base.Plans[I].Breakdown.Num();
            for (int32 R = 0; bSame && R < Base.Plans[I].Breakdown.Num(); ++R) bSame &= Again.Plans[I].Breakdown[R].Points == Base.Plans[I].Breakdown[R].Points && Again.Plans[I].Breakdown[R].State == Base.Plans[I].Breakdown[R].State;
        }
        TestTrue(TEXT("After the reset the scores are exactly the unlearned ones (same input, same seed)"), bSame);
        // the other mode as well
        const FArrangeResult ExAgain = ArrangeRoom(Scene, RoomId, &F.Profiles, Reset, FArrangeOptions());
        TestTrue(TEXT("...and in the 今ある家具 mode"), FMath::Abs(ExAgain.Current.Total - Ex0.Current.Total) < 1e-12 && ExAgain.Plans.Num() == Ex0.Plans.Num() &&
                                                       (ExAgain.Plans.IsEmpty() || FMath::Abs(ExAgain.Plans[0].Total - Ex0.Plans[0].Total) < 1e-12));
        TestTrue(TEXT("Learning never changed the rule switches or weights it was given"), Plain.On.Num() == FArrangementSettings().On.Num() && Plain.IsOn(TEXT("colour_ratio")) && Plain.WeightOf(TEXT("colour_ratio")) == 1.0);
    }

    // ---- photos: merge with the contract's amounts, once per hash, within range
    {
        FArrangementTasteStore S;
        FTastePhoto P;
        P.Hash = TEXT("aaaa");
        P.Tastes = {TEXT("scandinavian"), TEXT("natural"), TEXT("not-a-taste")};
        P.Lightness = 0.8;
        P.Saturation = 0.3;
        P.Amount = TEXT("few");
        P.Colours = {{TEXT("#e8e0d0"), 0.6}, {TEXT("#806040"), 0.4}};
        TestTrue(TEXT("A photo is added"), S.AddPhoto(P));
        TestTrue(TEXT("Tastes that appeared get +0.5"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("taste:scandinavian")), 0.5) && FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("taste:natural")), 0.5) && !S.TasteWeights.Contains(TEXT("taste:not-a-taste")));
        TestTrue(TEXT("Lightness: (photo - 0.5) x 2"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("lightness")), 0.6, 1e-9));
        TestTrue(TEXT("Saturation: (photo - 0.5) x 2"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("saturation")), -0.4, 1e-9));
        TestTrue(TEXT("Few pieces of furniture: -0.5"), FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("amount")), -0.5));
        const FString Once = S.ToJson();
        TestFalse(TEXT("The same photo again is not added twice"), S.AddPhoto(P));
        TestEqual(TEXT("...nothing changes"), S.ToJson(), Once);
        TestEqual(TEXT("One photo is counted"), S.PhotoCount, 1);
        FTastePhoto Q = P;
        Q.Hash = TEXT("bbbb");
        Q.Amount = TEXT("many");
        TestTrue(TEXT("A different photo is added"), S.AddPhoto(Q));
        TestTrue(TEXT("Many: +0.5 (so the two photos cancel on amount)"), FMath::Abs(FeatureIndexValue(S, TEXT("amount"))) < 1e-9 && !S.TasteWeights.Contains(TEXT("amount")));
        FTastePhoto NoAi;
        NoAi.Hash = TEXT("cccc");
        NoAi.Lightness = 0.5;
        NoAi.Saturation = 0.5;
        TestTrue(TEXT("A photo read without AI (colours only) adds no taste and no amount"), S.AddPhoto(NoAi) && FMath::IsNearlyEqual(FeatureIndexValue(S, TEXT("taste:natural")), 1.0));
        for (int32 I = 0; I < 40; ++I)
        {
            FTastePhoto M = P;
            M.Hash = FString::Printf(TEXT("m%d"), I);
            S.AddPhoto(M);
        }
        for (const auto &W : S.TasteWeights) TestTrue(TEXT("Weights stay within -3..3 after many photos"), W.Value >= -3.0 && W.Value <= 3.0);
        TestFalse(TEXT("An empty hash is refused"), S.AddPhoto(FTastePhoto()));
        // what the Python tool writes
        TArray<FTastePhoto> Read;
        TArray<FString> Errors;
        FString Ai;
        const FString Json = TEXT("{\"schema\":1,\"ai\":\"on\",\"photos\":[{\"hash\":\"h1\",\"ok\":true,\"colours\":[{\"hex\":\"#c81e1e\",\"share\":0.5}],\"lightness\":0.4,\"saturation\":0.6,\"tastes\":[\"modern\",\"bogus\"],\"amount\":\"normal\"},")
                             TEXT("{\"hash\":\"h2\",\"ok\":false,\"error\":\"unreadable\"},{\"hash\":\"h3\",\"ok\":true,\"lightness\":0.5}]}");
        TestTrue(TEXT("The tool's output parses"), ParseTastePhotos(Json, Read, Errors, Ai));
        TestTrue(TEXT("The good photos are read, the failed one is reported"), Read.Num() == 1 && Read[0].Hash == TEXT("h1") && Read[0].Tastes == TArray<FString>({TEXT("modern")}) && Errors.Num() == 2 && Ai == TEXT("on"));
        TestFalse(TEXT("Output that is not the tool's is refused"), ParseTastePhotos(TEXT("{\"schema\":2}"), Read, Errors, Ai));
    }

    // ---- the file: round trip, atomic save, broken file
    {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / (TEXT("arrangement-taste-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        const FString Path = Dir / TEXT("arrangement-taste.json");
        FArrangementTasteStore Store;
        TestTrue(TEXT("A missing file means nothing learned"), Store.Load(Path, Error) && Store.IsEmpty());
        TArray<FArrangePlan> Plans = {FakePlan(8, 2, 0.8, 0.6), FakePlan(2, 6, 0.3, 0.2)};
        FTasteRun Run;
        Store.Learn(Plans, 0, ETasteVerdict::Applied, Run);
        FTastePhoto P;
        P.Hash = TEXT("deadbeef");
        P.Tastes = {TEXT("japanese")};
        P.Lightness = 0.7, P.Saturation = 0.2;
        P.Amount = TEXT("normal");
        P.Colours = {{TEXT("#aabbcc"), 1.0}};
        Store.AddPhoto(P);
        TestTrue(TEXT("Saved"), Store.Save(Path, Error));
        TArray<FString> Left;
        IFileManager::Get().FindFiles(Left, *(Dir / TEXT("*")), true, false);
        TestEqual(TEXT("Atomic save leaves only the taste file"), Left.Num(), 1);
        FArrangementTasteStore Back;
        TestTrue(TEXT("Loaded"), Back.Load(Path, Error));
        TestEqual(TEXT("The round trip is exact"), Back.ToJson(), Store.ToJson());
        TestTrue(TEXT("Multipliers, weights, photos and counts survive"), Back.RuleMultipliers.Num() == Store.RuleMultipliers.Num() && Back.TasteWeights.Num() == Store.TasteWeights.Num() &&
                                                                          Back.Photos.Contains(TEXT("deadbeef")) && Back.Applied == 1 && Back.PhotoCount == 1);
        TestTrue(TEXT("The photo is kept as what was read (colours, tastes), not as an image"), Back.Photos[TEXT("deadbeef")].Colours.Num() == 1 && Back.Photos[TEXT("deadbeef")].Tastes.Num() == 1);
        // broken files: not read, nothing learned, the file is left as it is
        const TCHAR *Bad[] = {TEXT("{broken"), TEXT("{\"schema\":2,\"ruleMultipliers\":{},\"tasteWeights\":{},\"photos\":{},\"history\":{}}"),
                              TEXT("{\"schema\":1,\"ruleMultipliers\":{\"tidiness\":9.0},\"tasteWeights\":{},\"photos\":{},\"history\":{\"applied\":0,\"good\":0,\"bad\":0,\"photos\":0}}"),
                              TEXT("{\"schema\":1,\"ruleMultipliers\":{},\"tasteWeights\":{\"lightness\":-7},\"photos\":{},\"history\":{\"applied\":0,\"good\":0,\"bad\":0,\"photos\":0}}"),
                              TEXT("{\"schema\":1,\"ruleMultipliers\":{}}")};
        for (const TCHAR *Text : Bad)
        {
            FFileHelper::SaveStringToFile(Text, *Path);
            FArrangementTasteStore Broken;
            Broken.Applied = 5;
            TestFalse(TEXT("A broken file is reported"), Broken.Load(Path, Error));
            FString After;
            FFileHelper::LoadFileToString(After, *Path);
            TestTrue(TEXT("...is treated as nothing learned, and is left as it is"), After == Text && Broken.IsEmpty());
        }
        IFileManager::Get().DeleteDirectory(*Dir, false, true);
    }

    // ---- what was learned, in words
    {
        FArrangementTasteStore S;
        TestEqual(TEXT("Nothing learned: no sentences"), S.Sentences().Num(), 0);
        S.TasteWeights.Add(TEXT("lightness"), 1.5);
        S.TasteWeights.Add(TEXT("taste:scandinavian"), 1.0);
        S.TasteWeights.Add(TEXT("legs_share"), -0.5);
        S.TasteWeights.Add(TEXT("amount"), 0.1);
        S.RuleMultipliers.Add(TEXT("colour_ratio"), 1.4);
        S.RuleMultipliers.Add(TEXT("balance"), 1.001);
        const TArray<FString> Said = S.Sentences();
        TestEqual(TEXT("At most three, the strongest first"), Said.Num(), 3);
        TestTrue(TEXT("The strongest is the lightness"), Said.Num() == 3 && Said[0] == TEXT("明るい色の案を選びがち"));
        TestTrue(TEXT("The taste is said in words"), Said.Contains(TEXT("北欧のテイストが好み")));
        TestTrue(TEXT("A weighted rule is named"), S.Sentences(10).Contains(TEXT("「色の割合 60:30:10」を重く見ている")));
        TestEqual(TEXT("A tiny change is not worth a sentence (5 of the 6 things are said)"), S.Sentences(10).Num(), 5);
        TestTrue(TEXT("A negative look weight is said the other way round"), Said.Contains(TEXT("脚のない家具が好み")));
    }
    return !HasAnyErrors();
}
#endif
