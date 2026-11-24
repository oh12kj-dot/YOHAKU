#include "Misc/AutomationTest.h"
#include "SceneDocument.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchitectureContract, "Yohaku.Core.ArchitectureV3",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FArchitectureContract::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Error;
    FDocument D;
    FEdit Shape;
    Shape.Type = EEditType::SetPolygon;
    Shape.Room = D.Get().Rooms[0];
    Shape.Room.Polygon = {{0, 0}, {4000, 0}, {5000, 2000}, {4000, 4000}, {0, 4000}};
    Shape.Room.Walls.SetNum(5);
    TestTrue(TEXT("Arbitrary simple polygon accepted"), D.Commit(Shape, Error));
    FDocument Round;
    TestTrue(TEXT("V3 slanted room roundtrip"), Round.ReplaceLoaded(Encode(D.Get()), Error));
    TestTrue(TEXT("Exact polygon/wall IDs and lights"), Round.Get() == D.Get());
    FEdit Other;
    Other.Type = EEditType::AddRoom;
    Other.Room = FRoom::Rectangle(1000, 1000, 2000, 2000, TEXT("overlap"));
    TestFalse(TEXT("Rotated room containment overlap rejected"), D.Commit(Other, Error));
    FDocument Painted;
    FEdit Paint;
    Paint.Type = EEditType::Surface;
    Paint.WallId = Painted.Get().Rooms[0].Walls[0].Id;
    Paint.Finish = 3;
    TestTrue(TEXT("Wall painted before contour redraw"), Painted.Commit(Paint, Error));
    const auto PaintedBefore = Painted.Get();
    FEdit Redraw;
    Redraw.Type = EEditType::SetPolygon;
    Redraw.Room = Painted.Get().Rooms[0];
    Redraw.Room.Polygon[1].X += 200;
    TestTrue(TEXT("Corresponding contour redraw accepted"), Painted.Commit(Redraw, Error));
    TestTrue(TEXT("Redraw preserves wall identities and finishes"),
             Painted.Get().Rooms[0].Walls == PaintedBefore.Rooms[0].Walls);
    Painted.Undo();
    Redraw.Room.Polygon = {{1000, 1000}, {6000, 1000}, {6000, 4500}, {1000, 5000}};
    TestFalse(TEXT("Ambiguous painted contour remap rejected"), Painted.Commit(Redraw, Error));
    TestTrue(TEXT("Ambiguous redraw preserves painted scene"), Painted.Get() == PaintedBefore);
    FDocument Adjacent;
    Other.Room = FRoom::Rectangle(5000, 0, 3000, 2000, TEXT("neighbor"));
    TestTrue(TEXT("Adjacent room"), Adjacent.Commit(Other, Error));
    auto Original = Adjacent.Get();
    FEdit Move;
    Move.Type = EEditType::MoveWall;
    const auto Ws = Walls(Adjacent.Get());
    for (const auto &A : Ws)
        for (const auto &B : Ws)
            if (A.RoomId != B.RoomId && A.A.Equals(B.B, .001) && A.B.Equals(B.A, .001))
                Move.WallId = A.Id;
    Move.Delta = {200, 0};
    TestTrue(TEXT("Shared wall drag moves both rooms atomically"), Adjacent.Commit(Move, Error));
    TestTrue(TEXT("Undo wall move"), Adjacent.Undo());
    TestTrue(TEXT("Undo restores exact topology"), Adjacent.Get() == Original);
    Move.Type = EEditType::MoveVertex;
    Move.Delta = {200, 100};
    TestTrue(TEXT("Shared corner moves atomically"), Adjacent.Commit(Move, Error));
    TestTrue(TEXT("Shared corner undo"), Adjacent.Undo());
    TestTrue(TEXT("Shared corner exact topology restored"), Adjacent.Get() == Original);
    Move.Type = EEditType::MoveWall;
    FDocument Protected;
    FEdit Place;
    Place.Type = EEditType::Add;
    Place.Item.X = 4000;
    Place.Item.Z = 2000;
    TestTrue(TEXT("Furniture before wall edit"), Protected.Commit(Place, Error));
    auto Before = Protected.Get();
    Move.WallId = Protected.Get().Rooms[0].Walls[1].Id;
    Move.Delta = {-1000, 0};
    TestFalse(TEXT("Wall cannot strand furniture outside"), Protected.Commit(Move, Error));
    TestTrue(TEXT("Failed wall edit preserves scene"), Protected.Get() == Before);
    FDocument Structures;
    FEdit Column;
    Column.Type = EEditType::Column;
    Column.Column.X = 2500;
    Column.Column.Z = 2000;
    Column.Column.Width = 200;
    Column.Column.Depth = 4000;
    TestTrue(TEXT("Column placed"), Structures.Commit(Column, Error));
    auto Route = Passage(Structures.Get(), {1000, 1000}, {4000, 1000}, 700);
    TestTrue(TEXT("Column blocks passage"), Route.bValid && !Route.bFound);
    FEdit Light;
    Light.Type = EEditType::Light;
    Light.Light.X = 1500;
    Light.Light.Z = 1500;
    TestTrue(TEXT("Light placed"), Structures.Commit(Light, Error));
    FDocument Restored;
    TestTrue(TEXT("Columns and lighting persist"), Restored.ReplaceLoaded(Encode(Structures.Get()), Error));
    TestTrue(TEXT("Exact structure data"), Restored.Get() == Structures.Get());
    FDocument Rotated;
    FEdit RotatedColumn;
    RotatedColumn.Type = EEditType::Column;
    RotatedColumn.Column.Yaw = UE_DOUBLE_PI / 4;
    TestTrue(TEXT("Rotated column"), Rotated.Commit(RotatedColumn, Error));
    FDocument RotatedRound;
    TestTrue(TEXT("Rotated column read"), RotatedRound.ReplaceLoaded(Encode(Rotated.Get()), Error));
    TestTrue(TEXT("Angular precision retained"), Rotated.Get() == RotatedRound.Get());
    auto Saved = Structures.Get();
    Light.Light.Temperature = 10001;
    TestFalse(TEXT("Unsafe light range rejected"), Structures.Commit(Light, Error));
    TestTrue(TEXT("Invalid light leaves history/scene intact"), Structures.Get() == Saved);
    Column.Column.Id = FGuid::NewGuid();
    TestFalse(TEXT("Overlapping columns rejected"), Structures.Commit(Column, Error));
    FDocument Exchange;
    FEdit Item;
    Item.Type = EEditType::Add;
    TestTrue(TEXT("Exchange source item"), Exchange.Commit(Item, Error));
    const auto ExchangeBefore = Exchange.Get();
    FEdit Version;
    Version.Type = EEditType::Replace;
    Version.Target = Item.Item.Id;
    Version.Asset = Exchange.Get().Assets[0];
    Version.Asset.Id = TEXT("test-unregistered-version");
    Version.Item.AssetId = Version.Asset.Id;
    TestTrue(TEXT("Version registration and replacement are atomic"), Exchange.Commit(Version, Error));
    TestTrue(TEXT("One undo removes new version and restores pose"),
             Exchange.Undo() && Exchange.Get() == ExchangeBefore);
    Version.Asset.Parts.Reset();
    TestFalse(TEXT("Invalid attached version rejected"), Exchange.Commit(Version, Error));
    TestTrue(TEXT("Invalid version preserves complete scene"), Exchange.Get() == ExchangeBefore);
    return true;
}
#endif
