#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildOperations, "Yohaku.Core.BuildOperations",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FBuildOperations::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Error;
    FDocument D;
    const auto Original = D.Get();
    FEdit Paint;
    Paint.Type = EEditType::PaintCells;
    Paint.RoomId = D.Get().Rooms[0].Id;
    Paint.Finish = 1;
    Paint.Cells = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {99, 99}};
    TestTrue(TEXT("Paint rectangle"), D.Commit(Paint, Error));
    TestEqual(TEXT("Only interior cells painted"), D.Get().FloorCells.Num(), 4);
    TestTrue(TEXT("One undo restores entire rectangle"), D.Undo());
    TestTrue(TEXT("Undo exact"), D.Get() == Original);
    TestTrue(TEXT("Redo"), D.Redo());
    FScene Decoded;
    TestTrue(TEXT("v4 decode"), Decode(Encode(D.Get()), Decoded, Error));
    TestTrue(TEXT("Cell IDs and values roundtrip"), Decoded == D.Get());
    auto Invalid = D.Get();
    const auto Duplicate = Invalid.FloorCells[0];
    Invalid.FloorCells.Add(Duplicate);
    TestFalse(TEXT("Duplicate cells rejected"), Validate(Invalid, Error));
    FEdit Line;
    Line.Type = EEditType::DrawWall;
    Line.StrokeWall.A = {2500, 0};
    Line.StrokeWall.B = {2500, 4000};
    TestTrue(TEXT("Boundary wall partitions room"), D.Commit(Line, Error));
    AddInfo(Error);
    TestEqual(TEXT("Two rooms"), D.Get().Rooms.Num(), 2);
    TestEqual(TEXT("Floor paint preserved"), D.Get().FloorCells.Num(), 4);
    TestTrue(TEXT("Partition undo"), D.Undo());
    TestEqual(TEXT("Undo rooms"), D.Get().Rooms.Num(), 1);
    FDocument Chain;
    const FVector2D Points[] = {{6000, 0}, {8000, 0}, {8000, 2000}, {6000, 2000}, {6000, 0}};
    for (int32 I = 0; I < 4; ++I)
    {
        Line.StrokeWall = FScene::FStrokeWall();
        Line.StrokeWall.A = Points[I];
        Line.StrokeWall.B = Points[I + 1];
        TestTrue(FString::Printf(TEXT("Wall stroke %d"), I), Chain.Commit(Line, Error));
        AddInfo(Error);
    }
    TestEqual(TEXT("Closed chain creates room"), Chain.Get().Rooms.Num(), 2);
    TestEqual(TEXT("Closed chain consumed"), Chain.Get().StrokeWalls.Num(), 0);
    FEdit Erase;
    Erase.Type = EEditType::EraseWall;
    Erase.WallId = Chain.Get().Rooms.Last().Walls[0].Id;
    TestTrue(TEXT("Erase physical wall"), Chain.Commit(Erase, Error));
    TestFalse(TEXT("Erased edge retained as floor boundary"), Chain.Get().Rooms.Last().Walls[0].bBuilt);
    TestTrue(TEXT("Erase undo"), Chain.Undo());
    FDocument Occupied;
    FEdit Item;
    Item.Type = EEditType::Add;
    Item.Item.AssetId = VariantId(EVariant::Brown);
    Item.Item.RoomId = Occupied.Get().Rooms[0].Id;
    Item.Item.X = 2500;
    Item.Item.Z = 2000;
    TestTrue(TEXT("Place furniture fixture"), Occupied.Commit(Item, Error));
    const auto Before = Occupied.Get();
    Line.StrokeWall = FScene::FStrokeWall();
    Line.StrokeWall.A = {2500, 0};
    Line.StrokeWall.B = {2500, 4000};
    TestFalse(TEXT("Partition through furniture rejected"), Occupied.Commit(Line, Error));
    TestTrue(TEXT("Failure leaves scene exact"), Before == Occupied.Get());
    Line.StrokeWall.A = {1000, 1000};
    Line.StrokeWall.B = {2000, 1000};
    TestTrue(TEXT("Open interior stroke"), Occupied.Commit(Line, Error));
    TestEqual(TEXT("Standalone stroke retained"), Occupied.Get().StrokeWalls.Num(), 1);
    FEdit WallPaint;
    WallPaint.Type = EEditType::Surface;
    WallPaint.WallId = Line.StrokeWall.Id;
    WallPaint.Finish = 2;
    TestTrue(TEXT("Standalone wall finish without room ID"), Occupied.Commit(WallPaint, Error));
    FDocument Crossed;
    Line.StrokeWall = FScene::FStrokeWall();
    Line.StrokeWall.A = {6000, 0};
    Line.StrokeWall.B = {8000, 0};
    TestTrue(TEXT("First independent wall"), Crossed.Commit(Line, Error));
    const auto Safe = Crossed.Get();
    Line.StrokeWall = FScene::FStrokeWall();
    Line.StrokeWall.A = {7000, -1000};
    Line.StrokeWall.B = {7000, 1000};
    TestTrue(TEXT("Crossing independent wall normalized"), Crossed.Commit(Line, Error));
    TestEqual(TEXT("Crossing creates four fragments"), Crossed.Get().StrokeWalls.Num(), 4);
    auto External = Safe;
    External.StrokeWalls.Add(Line.StrokeWall);
    TestFalse(TEXT("Crossing external v4 load rejected"), Decode(Encode(External), Decoded, Error));
    Line.StrokeWall.A = {7000, 0};
    Line.StrokeWall.B = {9000, 0};
    TestFalse(TEXT("Partial overlap rejected"), Crossed.Commit(Line, Error));
    Line.StrokeWall = FScene::FStrokeWall();
    Line.StrokeWall.A = {8000, 0};
    Line.StrokeWall.B = {8000, 2000};
    TestTrue(TEXT("Endpoint join accepted"), Crossed.Commit(Line, Error));
    return true;
}
#endif
