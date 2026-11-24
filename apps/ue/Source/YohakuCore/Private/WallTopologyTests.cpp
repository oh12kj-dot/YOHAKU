#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWallTopologyContract, "Yohaku.Core.WallTopology",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWallTopologyContract::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Error;
    auto Draw = [&](FDocument &D, FVector2D A, FVector2D B) {
        FEdit E;
        E.Type = EEditType::DrawWall;
        E.StrokeWall.A = A;
        E.StrokeWall.B = B;
        bool Ok = D.Commit(E, Error);
        if (!Ok)
            AddInfo(Error);
        return Ok;
    };
    auto Shared = [&](const FScene &S) {
        const auto W = Walls(S);
        for (const auto &A : W)
            for (const auto &B : W)
                if (A.RoomId.IsValid() && B.RoomId.IsValid() && A.RoomId != B.RoomId && A.A.Equals(B.B, .001) &&
                    A.B.Equals(B.A, .001))
                    return A.Id;
        return FGuid();
    };
    auto Adjacent = [&](FDocument &D) -> FGuid {
        FEdit E;
        E.Type = EEditType::AddRoom;
        E.Room = FRoom::Rectangle(5000, 0, 2000, 4000, TEXT("隣室"));
        TestTrue(TEXT("Adjacent fixture"), D.Commit(E, Error));
        return E.Room.Id;
    };
    FDocument Branched;
    const FVector2D Loop[] = {{6000, 0}, {8000, 0}, {9000, 0}, {8000, 0}, {8000, 2000}, {6000, 2000}, {6000, 0}};
    for (int32 I : {0, 1, 3, 4, 5})
        if (!TestTrue(TEXT("Branched loop stroke"), Draw(Branched, Loop[I], Loop[I + 1])))
            return false;
    TestEqual(TEXT("Branched bounded face recognized"), Branched.Get().Rooms.Num(), 2);
    TestEqual(TEXT("Dangling spur remains"), Branched.Get().StrokeWalls.Num(), 1);
    FDocument Attached;
    FEdit AttachedWindow;
    AttachedWindow.Type = EEditType::Opening;
    for (auto W : Walls(Attached.Get()))
        if (W.A.X == 5000 && W.B.X == 5000)
            AttachedWindow.Opening.WallId = W.Id;
    AttachedWindow.Opening.Kind = EOpeningKind::Window;
    AttachedWindow.Opening.Offset = 1000;
    AttachedWindow.Opening.Width = 800;
    AttachedWindow.Opening.Height = 1200;
    AttachedWindow.Opening.Sill = 900;
    TestTrue(TEXT("Attached shared opening fixture"), Attached.Commit(AttachedWindow, Error));
    TestTrue(TEXT("Attached outside first wall"), Draw(Attached, {5000, 0}, {7000, 0}));
    TestTrue(TEXT("Attached outside second wall"), Draw(Attached, {7000, 0}, {7000, 4000}));
    TestTrue(TEXT("Attached outside room closes"), Draw(Attached, {7000, 4000}, {5000, 4000}));
    TestEqual(TEXT("Attached outside floor recognized"), Attached.Get().Rooms.Num(), 2);
    TestTrue(TEXT("Attached opening preserves original side and gains paired side"),
             Attached.Get().Openings.Num() == 1 && Attached.Get().Openings[0].Id == AttachedWindow.Opening.Id &&
                 Attached.Get().Openings[0].WallId == AttachedWindow.Opening.WallId &&
                 Attached.Get().Openings[0].OtherWallId.IsValid());
    FDocument Four;
    TestTrue(TEXT("First four-way partition"), Draw(Four, {2500, 0}, {2500, 4000}));
    TestTrue(TEXT("Crossing existing room seam"), Draw(Four, {0, 2000}, {5000, 2000}));
    TestEqual(TEXT("Four bounded floor regions"), Four.Get().Rooms.Num(), 4);
    FDocument Crossed;
    Draw(Crossed, {6000, 0}, {8000, 0});
    const auto FirstId = Crossed.Get().StrokeWalls[0].Id;
    TestTrue(TEXT("Crossing split accepted"), Draw(Crossed, {7000, -1000}, {7000, 1000}));
    TestEqual(TEXT("Four atomic fragments"), Crossed.Get().StrokeWalls.Num(), 4);
    const auto *First = Crossed.Get().StrokeWalls.FindByPredicate([&](const auto &W) { return W.Id == FirstId; });
    TestTrue(TEXT("First fragment keeps ID and orientation"),
             First && First->A.Equals({6000, 0}) && First->B.Equals({7000, 0}));
    FScene Reload;
    TestTrue(TEXT("Normalized crossings roundtrip"), Decode(Encode(Crossed.Get()), Reload, Error));
    TestTrue(TEXT("Exact normalized scene"), Reload == Crossed.Get());
    FDocument Bent;
    Draw(Bent, {0, 2000}, {2000, 2000});
    TestEqual(TEXT("First bent segment keeps original floor"), Bent.Get().Rooms.Num(), 1);
    TestTrue(TEXT("Bent partition closes through junction"), Draw(Bent, {2000, 2000}, {2000, 4000}));
    TestEqual(TEXT("Bent line partitions original room"), Bent.Get().Rooms.Num(), 2);
    FDocument M;
    const auto BId = Adjacent(M);
    FEdit Paint;
    Paint.Type = EEditType::Surface;
    Paint.RoomId = BId;
    Paint.Surface = ESurface::Floor;
    Paint.Finish = 3;
    TestTrue(TEXT("Other default floor"), M.Commit(Paint, Error));
    Paint.Type = EEditType::PaintCells;
    Paint.RoomId = M.Get().Rooms[0].Id;
    Paint.Finish = 1;
    Paint.Cells = {{0, 0}};
    M.Commit(Paint, Error);
    FEdit Item;
    Item.Type = EEditType::Add;
    Item.Item.RoomId = BId;
    Item.Item.AssetId = VariantId(EVariant::Brown);
    Item.Item.X = 6000;
    Item.Item.Z = 2000;
    M.Commit(Item, Error);
    const auto ItemId = Item.Item.Id;
    FEdit C;
    C.Type = EEditType::Column;
    C.Column.X = 1000;
    C.Column.Z = 1000;
    M.Commit(C, Error);
    FEdit L;
    L.Type = EEditType::Light;
    L.Light.RoomId = BId;
    L.Light.X = 6000;
    L.Light.Z = 3200;
    M.Commit(L, Error);
    FEdit Window;
    Window.Type = EEditType::Opening;
    for (auto W : Walls(M.Get()))
        if (W.RoomId == BId && W.A.X == 7000 && W.B.X == 7000)
            Window.Opening.WallId = W.Id;
    Window.Opening.Kind = EOpeningKind::Window;
    Window.Opening.Offset = 1000;
    Window.Opening.Width = 800;
    Window.Opening.Height = 1200;
    Window.Opening.Sill = 900;
    M.Commit(Window, Error);
    const auto Before = M.Get();
    const int32 History = M.UndoCount();
    FEdit Erase;
    Erase.Type = EEditType::EraseWall;
    Erase.WallId = Shared(M.Get());
    if (!TestTrue(TEXT("Erase shared wall merges"), M.Commit(Erase, Error)))
    {
        AddInfo(Error);
        return false;
    }
    TestEqual(TEXT("Merged room count"), M.Get().Rooms.Num(), 1);
    TestEqual(TEXT("One history entry for merge"), M.UndoCount(), History + 1);
    TestEqual(TEXT("World floor finishes preserved"), M.Get().FloorCells.Num(), 33);
    TestEqual(TEXT("Item keeps ID"), M.Get().Items[0].Id, ItemId);
    TestEqual(TEXT("Item rehomed"), M.Get().Items[0].RoomId, M.Get().Rooms[0].Id);
    TestEqual(TEXT("Light rehomed"), M.Get().Lights[0].RoomId, M.Get().Rooms[0].Id);
    TestEqual(TEXT("Exterior opening ID preserved"), M.Get().Openings[0].Id, Window.Opening.Id);
    const auto Merged = M.Get();
    M.Undo();
    TestTrue(TEXT("Merge undo restores all original state"), M.Get() == Before);
    M.Redo();
    TestTrue(TEXT("Merge redo exact"), M.Get() == Merged);
    TestTrue(TEXT("Merged v4 decode"), Decode(Encode(M.Get()), Reload, Error));
    TestTrue(TEXT("Merged state exact after decode"), Reload == M.Get());
    FDocument Partial;
    Adjacent(Partial);
    if (!Draw(Partial, {4000, 2000}, {5000, 2000}))
        return false;
    const auto Ws = Walls(Partial.Get());
    FGuid Upper, Lower;
    for (const auto &W : Ws)
        if (W.RoomId == Partial.Get().Rooms[0].Id && W.A.X == 5000 && W.B.X == 5000)
        {
            if (W.A.Y == 0)
                Lower = W.Id;
            else
                Upper = W.Id;
        }
    FEdit O;
    O.Type = EEditType::Opening;
    O.Opening.WallId = Upper;
    O.Opening.Offset = 700;
    O.Opening.Width = 800;
    O.Opening.Kind = EOpeningKind::Window;
    O.Opening.Height = 1200;
    O.Opening.Sill = 900;
    for (auto A : Ws)
        if (A.Id == Upper)
            for (auto B : Ws)
                if (A.RoomId != B.RoomId && A.A.Equals(B.B) && A.B.Equals(B.A))
                    O.Opening.OtherWallId = B.Id;
    TestTrue(TEXT("Retained divider opening fixture"), Partial.Commit(O, Error));
    Erase.WallId = Lower;
    TestTrue(TEXT("Partial seam erase merges floor"), Partial.Commit(Erase, Error));
    AddInfo(Error);
    TestEqual(TEXT("Partial seam one region"), Partial.Get().Rooms.Num(), 1);
    TestEqual(TEXT("Unremoved divider and spur retained"), Partial.Get().StrokeWalls.Num(), 2);
    TestTrue(TEXT("Retained divider opening unpaired"), Partial.Get().Openings.Num() == 1 &&
                                                            Partial.Get().Openings[0].Id == O.Opening.Id &&
                                                            !Partial.Get().Openings[0].OtherWallId.IsValid());
    FDocument Height;
    const auto H = Adjacent(Height);
    FEdit Size;
    Size.Type = EEditType::Room;
    Size.RoomId = H;
    Size.Width = 2000;
    Size.Depth = 4000;
    Size.Height = 2800;
    Height.Commit(Size, Error);
    auto Safe = Height.Get();
    auto Count = Height.UndoCount();
    Erase.WallId = Shared(Height.Get());
    TestFalse(TEXT("Unequal heights reject"), Height.Commit(Erase, Error));
    TestTrue(TEXT("Height failure atomic"), Height.Get() == Safe && Height.UndoCount() == Count);
    FDocument Opening;
    Adjacent(Opening);
    O = FEdit();
    O.Type = EEditType::Opening;
    O.Opening.WallId = Shared(Opening.Get());
    for (auto A : Walls(Opening.Get()))
        if (A.Id == O.Opening.WallId)
            for (auto B : Walls(Opening.Get()))
                if (A.RoomId != B.RoomId && A.A.Equals(B.B) && A.B.Equals(B.A))
                    O.Opening.OtherWallId = B.Id;
    Opening.Commit(O, Error);
    Safe = Opening.Get();
    Erase.WallId = O.Opening.WallId;
    TestFalse(TEXT("Opening removal is not implicit"), Opening.Commit(Erase, Error));
    TestTrue(TEXT("Opening rejection atomic"), Opening.Get() == Safe);
    FDocument Diagonal;
    if (!Draw(Diagonal, {0, 0}, {5000, 4000}))
        return false;
    Paint = FEdit();
    Paint.Type = EEditType::Surface;
    Paint.RoomId = Diagonal.Get().Rooms[1].Id;
    Paint.Finish = 3;
    Diagonal.Commit(Paint, Error);
    Safe = Diagonal.Get();
    Erase.WallId = Shared(Diagonal.Get());
    TestFalse(TEXT("Two finishes in one cell reject merge"), Diagonal.Commit(Erase, Error));
    TestTrue(TEXT("Floor conflict leaves exact scene"), Diagonal.Get() == Safe);
    FDocument Hole;
    Draw(Hole, {1000, 1000}, {2000, 1000});
    Draw(Hole, {2000, 1000}, {2000, 2000});
    Draw(Hole, {2000, 2000}, {1000, 2000});
    Safe = Hole.Get();
    TestFalse(TEXT("Nested room unsupported atomically"), Draw(Hole, {1000, 2000}, {1000, 1000}));
    TestTrue(TEXT("Nested rejection retains strokes"), Hole.Get() == Safe);
    return true;
}
#endif
