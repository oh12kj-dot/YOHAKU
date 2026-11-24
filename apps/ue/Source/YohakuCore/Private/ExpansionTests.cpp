#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FExpansionContract, "Yohaku.Core.Expansion",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FExpansionContract::RunTest(const FString &)
{
    using namespace Yohaku;
    FDocument D;
    FString Error;
    const FString Legacy =
        TEXT("{\"format\":\"yohaku-local-study\",\"version\":1,\"room\":{\"widthMm\":5000,\"depthMm\":4000,"
             "\"heightMm\":2600},\"finishes\":[2,1,2,3,4],\"furniture\":[{\"id\":\"12345678-1234-1234-1234-"
             "123456789012\",\"assetVersionId\":\"study-psf-v3-brown\",\"xMm\":2600,\"zMm\":3400,\"yawRad\":0}]} ");
    TestTrue(TEXT("Legacy v1 reads without writing"), D.ReplaceLoaded(Legacy, Error));
    TestFalse(TEXT("Converted scene starts clean"), D.Dirty());
    TestEqual(TEXT("Legacy north finish"), D.Get().Rooms[0].Walls[2].Finish, 1);
    TestEqual(TEXT("Legacy west finish"), D.Get().Rooms[0].Walls[3].Finish, 4);
    TestEqual(TEXT("Legacy item position"), D.Get().Items[0].Z, 3400.);
    TestTrue(TEXT("Explicit new serialization is v10"), Encode(D.Get()).Contains(TEXT("\"version\": 10")));
    FDocument Plan;
    FEdit Add;
    Add.Type = EEditType::AddRoom;
    Add.Room = FRoom::Rectangle(5000, 0, 3000, 2000, TEXT("隣室"));
    TestTrue(TEXT("Adjacent partial boundary room"), Plan.Commit(Add, Error));
    const auto WallList = Walls(Plan.Get());
    int32 Shared = 0;
    for (const auto &A : WallList)
        for (const auto &B : WallList)
            if (A.RoomId != B.RoomId && A.A.Equals(B.B, .001) && A.B.Equals(B.A, .001))
                ++Shared;
    TestEqual(TEXT("Partial shared boundary is split and paired"), Shared, 2);
    FScene Unsplit;
    Unsplit.Rooms.Add(Add.Room);
    TestFalse(TEXT("Unsplit shared wall rejected on external load"), Validate(Unsplit, Error));
    FDocument Resized;
    TestTrue(TEXT("Room before shared resize"), Resized.Commit(Add, Error));
    FEdit Resize;
    Resize.Type = EEditType::Room;
    Resize.RoomId = Add.Room.Id;
    Resize.Width = 3000; Resize.Depth = 3000; Resize.Height = 2600;
    TestTrue(TEXT("Adjacent room resize resegments shared walls"), Resized.Commit(Resize, Error));
    int32 MatchingEdges = 0;
    for (const auto& A : Walls(Resized.Get()))
        for (const auto& B : Walls(Resized.Get()))
            if (A.RoomId != B.RoomId && A.A.Equals(B.B, .001) && A.B.Equals(B.A, .001)) ++MatchingEdges;
    TestEqual(TEXT("Resized shared edges remain paired"), MatchingEdges, 4);
    FEdit Door;
    Door.Type = EEditType::Opening;
    for (const auto &A : WallList)
        for (const auto &B : WallList)
            if (A.RoomId == FGuid(0, 0, 0, 1) && B.RoomId != A.RoomId && A.A.Equals(B.B, .001) && A.B.Equals(B.A, .001))
            {
                Door.Opening.WallId = A.Id;
                Door.Opening.OtherWallId = B.Id;
            }
    Door.Opening.Width = 1200;
    Door.Opening.Offset = 400;
    TestTrue(TEXT("Shared door"), Plan.Commit(Door, Error));
    auto OneSided = Plan.Get();
    OneSided.Openings[0].OtherWallId.Invalidate();
    TestFalse(TEXT("One-sided shared opening rejected"), Validate(OneSided, Error));
    FDocument Restored;
    TestTrue(TEXT("V2 roundtrip with rooms and opening"), Restored.ReplaceLoaded(Encode(Plan.Get()), Error));
    TestTrue(TEXT("Exact room/wall/opening IDs"), Plan.Get() == Restored.Get());
    auto Before = Plan.Get();
    FEdit Invalid = Door;
    Invalid.Opening.Id = FGuid::NewGuid();
    TestFalse(TEXT("Overlapping door rejected"), Plan.Commit(Invalid, Error));
    TestTrue(TEXT("Rejected opening preserves scene"), Before == Plan.Get());
    Invalid.Opening.Offset = 1990;
    TestFalse(TEXT("Wall end overflow rejected"), Plan.Commit(Invalid, Error));
    Invalid = Add;
    Invalid.Room = FRoom::Rectangle(1000, 1000, 2000, 2000, TEXT("重複"));
    TestFalse(TEXT("Interior room overlap rejected"), Plan.Commit(Invalid, Error));
    FEdit L;
    L.Type = EEditType::AddRoom;
    L.Room = FRoom::Rectangle(0, 5000, 3000, 3000, TEXT("L字"));
    L.Room.Polygon = {{0, 5000}, {3000, 5000}, {3000, 6500}, {1500, 6500}, {1500, 8000}, {0, 8000}};
    L.Room.Walls.SetNum(6);
    TestTrue(TEXT("Concave orthogonal room"), Plan.Commit(L, Error));
    TestTrue(TEXT("L interior"), PointInRoom(L.Room, {500, 7500}));
    TestFalse(TEXT("L missing corner"), PointInRoom(L.Room, {2500, 7500}));
    FEdit Bow = L;
    Bow.Room.Id = FGuid::NewGuid();
    Bow.Room.Polygon = {{0, 10000}, {2000, 10000}, {2000, 12000}, {1000, 12000}, {1000, 9000}, {0, 9000}};
    Bow.Room.Walls.SetNum(6);
    TestFalse(TEXT("Self intersection rejected"), Plan.Commit(Bow, Error));
    FDocument Swap;
    FEdit Asset;
    Asset.Type = EEditType::AddAsset;
    Asset.Asset = Swap.Get().Assets[0];
    Asset.Asset.Id = TEXT("test-wide-study");
    Asset.Asset.ManifestHash = TEXT("test-hash");
    Asset.Asset.Size.X = 2100;
    Asset.Asset.Parts = {{{0, 0, 410}, {2100, 870, 820}}};
    TestTrue(TEXT("Register immutable test study"), Swap.Commit(Asset, Error));
    FEdit Place;
    Place.Type = EEditType::Add;
    Place.Item.X = 2000;
    Place.Item.Z = 1500;
    Place.Item.Yaw = PI / 4;
    TestTrue(TEXT("Place for distance test"), Swap.Commit(Place, Error));
    FEdit Replace;
    Replace.Type = EEditType::Replace;
    Replace.Target = Place.Item.Id;
    Replace.Item.AssetId = Asset.Asset.Id;
    Replace.AnchorWallId = Swap.Get().Rooms[0].Walls[3].Id;
    auto Old = Swap.Get().Items[0];
    auto Distance = [&](const FScene &S) {
        double V = DBL_MAX;
        for (auto P : Footprint(S.Items[0], *S.Asset(S.Items[0].AssetId)))
            V = FMath::Min(V, P.X);
        return V;
    };
    double Gap = Distance(Swap.Get());
    TestTrue(TEXT("Wall anchored replacement"), Swap.Commit(Replace, Error));
    TestTrue(TEXT("Wall gap retained at 45 degrees"), FMath::Abs(Distance(Swap.Get()) - Gap) < .002);
    TestEqual(TEXT("Along wall retained"), Swap.Get().Items[0].Z, Old.Z);
    TestEqual(TEXT("Instance id retained"), Swap.Get().Items[0].Id, Old.Id);
    TestTrue(TEXT("Undo restores previous asset and pose"), Swap.Undo());
    TestTrue(TEXT("Undo exact item"), Swap.Get().Items[0] == Old);
    Replace.AnchorWallId = FGuid::NewGuid();
    TestFalse(TEXT("Stale wall rejected"), Swap.Commit(Replace, Error));
    for (double Yaw : TArray<double>{0., double(PI) / 4, double(PI) / 2, double(PI)})
        for (double SignedGap : {-100., 0., 100.})
        {
            FDocument Boundary;
            TestTrue(TEXT("Register boundary test asset"), Boundary.Commit(Asset, Error));
            FEdit Item = Place;
            Item.Item.Yaw = Yaw; Item.Item.X = 0;
            double Support = DBL_MAX;
            for (auto P : Footprint(Item.Item, Boundary.Get().Assets[0])) Support = FMath::Min(Support, P.X);
            Item.Item.X = SignedGap - Support;
            TestTrue(TEXT("Boundary item"), Boundary.Commit(Item, Error));
            FEdit Exchange = Replace;
            Exchange.Target = Item.Item.Id;
            Exchange.AnchorWallId = Boundary.Get().Rooms[0].Walls[3].Id;
            TestTrue(TEXT("Signed gap replacement"), Boundary.Commit(Exchange, Error));
            TestTrue(TEXT("Positive zero negative rotated gap retained"), FMath::Abs(Distance(Boundary.Get()) - SignedGap) < .002);
        }
    FScene PartsScene;
    FAsset Low = PartsScene.Assets[0], High = Low;
    Low.Id = TEXT("low-component"); High.Id = TEXT("high-component");
    Low.Parts = {{{0,0,100},{1000,800,200}}};
    High.Parts = {{{0,0,700},{1000,800,200}}};
    PartsScene.Assets.Append({Low, High});
    FItem First, Second;
    First.X = Second.X = 2500; First.Z = Second.Z = 2000;
    First.AssetId = Low.Id; Second.AssetId = High.Id;
    PartsScene.Items = {First, Second};
    TestFalse(TEXT("Disjoint vertical parts do not collide despite overlapping outer boxes"),
        Warnings(PartsScene).ContainsByPredicate([&](const FWarning& W){ return W.First == First.Id && W.Second == Second.Id; }));
    FScene Empty;
    auto Route = Passage(Empty, {1000, 1000}, {4000, 3000}, 800);
    TestTrue(TEXT("Empty room route"), Route.bValid && Route.bFound);
    FItem Block;
    Block.X = 2500;
    Block.Z = 2000;
    FAsset Wall = Empty.Assets[0];
    Wall.Id = TEXT("test-blocker");
    Wall.Size = {200, 4000, 2000};
    Wall.Parts = {{{0, 0, 1000}, {200, 4000, 2000}}};
    Empty.Assets.Add(Wall);
    Block.AssetId = Wall.Id;
    Empty.Items.Add(Block);
    Route = Passage(Empty, {1000, 1000}, {4000, 3000}, 800);
    TestTrue(TEXT("Furniture closed passage"), Route.bValid && !Route.bFound);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeneratedModelReferenceTest, "Yohaku.Core.GeneratedModelReferences",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGeneratedModelReferenceTest::RunTest(const FString &)
{
    using namespace Yohaku;
    FDocument Document;
    const FString Id = TEXT("text-v2-0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    FString Error;
    FEdit Add;
    Add.Type = EEditType::Add;
    Add.Asset = Document.Get().Assets[0];
    Add.Asset.Id = Id;
    Add.Asset.ManifestHash = Id.Mid(8);
    Add.Item.AssetId = Id;
    Add.Item.X = 2500;
    Add.Item.Z = 2000;
    TestTrue(TEXT("Place generated model"), Document.Commit(Add, Error));
    TestTrue(TEXT("Placed model is required in its save"), Document.Get().UsesAsset(Id));
    const FString Placed = Encode(Document.Get());
    FScene Reloaded;
    TestFalse(TEXT("Missing placed model still prevents loading"), Decode(Placed, Reloaded, Error));
    FEdit Remove;
    Remove.Type = EEditType::Remove;
    Remove.Target = Add.Item.Id;
    TestTrue(TEXT("Remove the last placement"), Document.Commit(Remove, Error));
    TestTrue(TEXT("Registration alone doesn't count as placement"), Document.Get().Asset(Id) && !Document.Get().UsesAsset(Id));
    const FString Clean = Encode(Document.Get());
    TestFalse(TEXT("New saves omit unused generated registrations"), Clean.Contains(Id));
    FString OldSave = Clean;
    const FString LegacyRegistration = FString::Printf(TEXT("\"assets\": [{\"id\":\"%s\",\"manifestHash\":\"%s\"},"),
                                                        *Id, *Add.Asset.ManifestHash);
    TestEqual(TEXT("Inject old unplaced registration"), OldSave.ReplaceInline(TEXT("\"assets\": ["), *LegacyRegistration), 1);
    TestTrue(TEXT("Old save with missing unused file still loads"), Decode(OldSave, Reloaded, Error));
    TestEqual(TEXT("Only stale registration is omitted"), Encode(Reloaded), Clean);
    const FString BadSave = OldSave.Replace(*(TEXT("\"manifestHash\":\"") + Add.Asset.ManifestHash),
                                           TEXT("\"manifestHash\":\"incorrect"));
    TestFalse(TEXT("Malformed old generated reference is still rejected"), Decode(BadSave, Reloaded, Error));
    Document.MarkSaved();

    FEdit EditRoom;
    EditRoom.Type = EEditType::Room;
    EditRoom.RoomId = Document.Get().Rooms[0].Id;
    EditRoom.Width = 5000;
    EditRoom.Depth = 4000;
    EditRoom.Height = 2700;
    TestTrue(TEXT("Edit the room after removing the furniture"), Document.Commit(EditRoom, Error));
    Document.ForgetDeletedAsset(Id);
    TestTrue(TEXT("Undo of a later unrelated edit still works"), Document.Undo() && !Document.Dirty());
    TestFalse(TEXT("Undo cannot restore furniture backed by the deleted file"), Document.Undo());
    TestTrue(TEXT("Redo of an unrelated edit still works"), Document.Redo() && !Document.Get().Asset(Id));

    FDocument RedoPlacement;
    TestTrue(TEXT("Set up a pending redo of a placement"), RedoPlacement.Commit(Add, Error) && RedoPlacement.Undo());
    RedoPlacement.ForgetDeletedAsset(Id);
    TestFalse(TEXT("Redo cannot restore the deleted model"), RedoPlacement.Redo());
    return true;
}
#endif
