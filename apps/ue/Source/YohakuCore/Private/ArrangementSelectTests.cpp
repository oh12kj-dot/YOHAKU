#include "Arrangement.h"
#include "ArrangementChoices.h"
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
        TestTrue(TEXT("The present arrangement is scored too"), R.Current.Breakdown.Num() == 30);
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
#endif
