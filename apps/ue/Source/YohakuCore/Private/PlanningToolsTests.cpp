#include "SceneDocument.h"
#include "Misc/AutomationTest.h"

using namespace Yohaku;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlanningToolsTest, "Yohaku.Core.PlanningTools",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPlanningToolsTest::RunTest(const FString &)
{
    FDocument Document;
    FString Error;
    FEdit Add;
    Add.Type = EEditType::Add;
    Add.Item.X = 1400;
    Add.Item.Z = 1500;
    TestTrue(TEXT("First furniture item"), Document.Commit(Add, Error));
    Add.Item.Id = FGuid::NewGuid();
    Add.Item.X = 3000;
    TestTrue(TEXT("Second furniture item"), Document.Commit(Add, Error));
    const FScene Original = Document.Get();

    FEdit Move;
    Move.Type = EEditType::MoveFurnitureSet;
    Move.FurniturePoses = Original.Items;
    for (auto &Pose : Move.FurniturePoses) { Pose.X += 100; Pose.Z += 400; }
    const int32 History = Document.UndoCount();
    TestTrue(TEXT("Both poses committed as one edit"), Document.Commit(Move, Error) &&
             Document.Get().Items == Move.FurniturePoses && Document.UndoCount() == History + 1);
    TestTrue(TEXT("One undo restores both positions"), Document.Undo() && Document.Get() == Original);
    TestTrue(TEXT("One redo restores both moves"), Document.Redo() && Document.Get().Items == Move.FurniturePoses);
    TestTrue(TEXT("Restore positions for rejection test"), Document.Undo());
    Move.FurniturePoses[1].X = -100;
    TestFalse(TEXT("Reject group when even one member is outside"), Document.Commit(Move, Error));
    TestTrue(TEXT("Rejected group leaves every item and undo intact"), Document.Get() == Original &&
             Document.UndoCount() == History);
    Move.FurniturePoses[1] = Move.FurniturePoses[0];
    TestFalse(TEXT("Reject duplicate target IDs"), Document.Commit(Move, Error));

    FEdit Price;
    Price.Type = EEditType::SetFurniturePrice;
    Price.Target = Original.Items[0].Id;
    Price.Item.PriceYen = 0;
    TestTrue(TEXT("Explicit zero price is valid"), Document.Commit(Price, Error));
    Price.Target = Original.Items[1].Id;
    Price.Item.PriceYen = 128000;
    TestTrue(TEXT("Set second item's price independently"), Document.Commit(Price, Error));
    FScene Loaded;
    const FString Priced = Encode(Document.Get());
    TestTrue(TEXT("Prices roundtrip through the layout"), Decode(Priced, Loaded, Error) &&
             Loaded.Items == Document.Get().Items);
    TestFalse(TEXT("Fractional price rejected"), Decode(Priced.Replace(TEXT("128000"), TEXT("128000.5")), Loaded, Error));
    TestTrue(TEXT("Older unpriced scene reads without prices"), Decode(Encode(Original), Loaded, Error) &&
             Loaded.Items[0].PriceYen == -1 && Loaded.Items[1].PriceYen == -1);
    TestTrue(TEXT("Undo restores unknown price"), Document.Undo() && Document.Get().Items[1].PriceYen == -1);
    Price.Target = Original.Items[0].Id;
    Price.Item.PriceYen = -1;
    TestTrue(TEXT("Clear entered price"), Document.Commit(Price, Error) && Document.Get().Items[0].PriceYen == -1);

    Price.Item.PriceYen = 1000;
    TestTrue(TEXT("Set price before asset replacement"), Document.Commit(Price, Error));
    FEdit Replace;
    Replace.Type = EEditType::Replace;
    Replace.Target = Price.Target;
    Replace.Item.AssetId = VariantId(EVariant::BlueGray);
    TestTrue(TEXT("Replacement clears price of the previous furniture"), Document.Commit(Replace, Error) &&
             Document.Get().Items[0].PriceYen == -1);
    FEdit Door;
    Door.Type = EEditType::Opening;
    Door.Opening.WallId = Walls(Document.Get())[0].Id;
    TestTrue(TEXT("Place door"), Document.Commit(Door, Error));
    FEdit Window = Door;
    Window.Opening.Id = FGuid::NewGuid();
    Window.Opening.Kind = EOpeningKind::Window;
    Window.Opening.Offset = 2000;
    Window.Opening.Height = 900;
    Window.Opening.Sill = 900;
    TestTrue(TEXT("Place window"), Document.Commit(Window, Error));
    FEdit Lock;
    Lock.Type = EEditType::TogglePositionLock;
    for (FGuid Id : {Original.Items[0].Id, Door.Opening.Id, Window.Opening.Id})
    {
        Lock.Target = Id;
        TestTrue(TEXT("Lock targeted placement"), Document.Commit(Lock, Error));
    }
    TestTrue(TEXT("Locked furniture, doors and windows survive save and reload"),
             Decode(Encode(Document.Get()), Loaded, Error) && Loaded == Document.Get() && Loaded.Items[0].bPositionLocked &&
             Loaded.Openings[0].bPositionLocked && Loaded.Openings[1].bPositionLocked);
    TestTrue(TEXT("Older saves leave furniture unlocked"), Decode(Encode(Original), Loaded, Error) &&
             !Loaded.Items[0].bPositionLocked);
    const FScene Locked = Document.Get();
    Move.FurniturePoses = Locked.Items;
    Move.FurniturePoses[0].X += 100;
    TestFalse(TEXT("Group edit cannot move locked furniture"), Document.Commit(Move, Error));
    TestTrue(TEXT("Rejected group edit preserves scene"), Document.Get() == Locked);
    FEdit Single;
    Single.Type = EEditType::Move;
    Single.Target = Original.Items[0].Id;
    Single.Item = Locked.Items[0];
    Single.Item.Yaw += .2;
    TestFalse(TEXT("Locked furniture cannot rotate"), Document.Commit(Single, Error));
    Door.Opening.Offset += 100;
    TestFalse(TEXT("Locked door cannot slide"), Document.Commit(Door, Error));
    Window.Opening.Sill += 100;
    TestFalse(TEXT("Locked window cannot change sill position"), Document.Commit(Window, Error));
    Door.Opening = Locked.Openings[0];
    Door.Opening.Closed = true;
    TestTrue(TEXT("Locked door can still close"), Document.Commit(Door, Error) && Document.Get().Openings[0].Closed);
    FEdit RoomMove;
    RoomMove.Type = EEditType::MoveRoom;
    RoomMove.RoomId = Locked.Rooms[0].Id;
    RoomMove.Delta = {500, 0};
    TestFalse(TEXT("Room move cannot shift locked placements"), Document.Commit(RoomMove, Error));
    Lock.Target = Original.Items[0].Id;
    TestTrue(TEXT("Unlock furniture"), Document.Commit(Lock, Error));
    TestTrue(TEXT("Unlocked furniture can rotate"), Document.Commit(Single, Error));
    return true;
}
