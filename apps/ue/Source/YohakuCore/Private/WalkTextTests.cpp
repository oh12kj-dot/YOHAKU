#include "Misc/AutomationTest.h"
#include "TextFurniture.h"
#include "WalkNavigation.h"
using namespace Yohaku;
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWalkTextTest, "Yohaku.WalkAndText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWalkTextTest::RunTest(const FString &)
{
    FString E; FAsset TV, Table, Other;
    TestTrue(TEXT("50 inch TV"), ParseTextFurniture(TEXT("50インチのテレビ"), TV, E));
    const double ScreenWidth = 1270 * 16 / FMath::Sqrt(337.);
    TestTrue(TEXT("16:9 screen and 1cm bezel"), FMath::Abs(TV.Size.X - 20 - ScreenWidth) <= .5);
    TestTrue(TEXT("Screen height plus bezel and stand"), FMath::Abs(TV.Size.Z - 100 - ScreenWidth * 9 / 16) <= .5);
    TestTrue(TEXT("Example low table"), ParseTextFurniture(TEXT("60cm×60cmくらいのローテーブル"), Table, E));
    TestTrue(TEXT("Table dimensions and default height"), Table.Size == FVector(600, 600, 350));
    TestEqual(TEXT("Table has top and four legs"), Table.Parts.Num(), 5);
    TestTrue(TEXT("Fullwidth and shared unit"), ParseTextFurniture(TEXT("６０×６０cmのローテーブル"), Other, E));
    TestTrue(TEXT("Canonical recipe"), Other == Table);
    TestTrue(TEXT("Explicit height"), ParseTextFurniture(TEXT("幅60cm 奥行60cm 高さ40cmのローテーブル"), Other, E));
    TestTrue(TEXT("Explicit height applied"), Other.Size == FVector(600, 600, 400));
    TestTrue(TEXT("Three dimensions shared unit"), ParseTextFurniture(TEXT("0.6×0.6×0.4mのローテーブル"), Other, E));
    TestTrue(TEXT("Meters converted"), Other.Size == FVector(600, 600, 400));
    for (const auto *Bad : {TEXT("冷蔵庫"), TEXT("60×60のローテーブル"), TEXT("-60cm×60cmのローテーブル"),
                           TEXT("0cm×60cmのローテーブル"), TEXT("500インチのテレビ"), TEXT("丸いローテーブル"),
                           TEXT("50インチのテレビとローテーブル"), TEXT("幅60cm 幅80cmのローテーブル"), TEXT("50インチ 60インチのテレビ")})
        TestFalse(FString(TEXT("Reject ")) + Bad, ParseTextFurniture(Bad, Other, E));
    for (const auto &A : {TV, Table})
        for (const auto &B : A.Parts)
        {
            const auto Min = B.Center - B.Size / 2, Max = B.Center + B.Size / 2;
            TestTrue(TEXT("Parts fit external bounds and rest on floor"), Min.X >= -A.Size.X / 2 - .001 && Max.X <= A.Size.X / 2 + .001 &&
                Min.Y >= -A.Size.Y / 2 - .001 && Max.Y <= A.Size.Y / 2 + .001 && Min.Z >= -.001 && Max.Z <= A.Size.Z + .001 && B.Size.GetMin() > 0);
        }
    FDocument D;
    FEdit Add; Add.Type = EEditType::AddAsset; Add.Asset = Table;
    TestTrue(TEXT("Register recipe"), D.Commit(Add, E));
    Add.Type = EEditType::Add; Add.Item.AssetId = Table.Id; Add.Item.X = 1000; Add.Item.Z = 1000;
    TestTrue(TEXT("Place recipe"), D.Commit(Add, E));
    FScene Round;
    TestTrue(TEXT("Recipe scene decodes"), Decode(Encode(D.Get()), Round, E));
    TestTrue(TEXT("Recipe geometry exactly reconstructs"), Round.Asset(Table.Id) && Round.Asset(Table.Id)->Size == Table.Size && Round.Asset(Table.Id)->Parts == Table.Parts);
    TestFalse(TEXT("Tampered recipe hash rejected"), ResolveTextFurniture(Table.Id, TEXT("wrong"), Other, E));
    TestFalse(TEXT("Unknown recipe version rejected"), ResolveTextFurniture(TEXT("text-v2-lowtable-600-600-350-0"), TEXT(""), Other, E));
    TestFalse(TEXT("Noncanonical recipe rejected"), ResolveTextFurniture(TEXT("text-v1-lowtable-0600-600-350-0"), TEXT(""), Other, E));
    // Door edit semantics remain unchanged, including all four combinations.
    for (bool End : {false, true}) for (bool Inward : {false, true})
    {
        FDocument Doors;
        FEdit Edit; Edit.Type = EEditType::Opening; Edit.Opening.WallId = Doors.Get().Rooms[0].Walls[0].Id;
        Edit.Opening.HingeAtEnd = End; Edit.Opening.SwingInward = Inward;
        const auto Before = Doors.Get();
        TestTrue(TEXT("Door swing commit"), Doors.Commit(Edit, E));
        TestTrue(TEXT("Door roundtrip"), Decode(Encode(Doors.Get()), Round, E) && Round == Doors.Get());
        TestTrue(TEXT("Door undo restores scene"), Doors.Undo() && Doors.Get() == Before);
        TestTrue(TEXT("Door redo restores swing"), Doors.Redo() && Doors.Get().Openings[0].HingeAtEnd == End && Doors.Get().Openings[0].SwingInward == Inward);
    }
    FScene S;
    FVector2D Start;
    TestTrue(TEXT("Find standing point"), FindWalkStart(S, S.Rooms[0].Id, 1700, Start));
    TestTrue(TEXT("Standing point valid"), CanWalk(S, Start, 1700));
    TestFalse(TEXT("Outside floor blocked"), CanWalk(S, {-1000, 1000}, 1700));
    TestFalse(TEXT("Wall radius blocked"), CanWalk(S, {100, 1000}, 1700));
    TestFalse(TEXT("Invalid height blocked"), CanWalk(S, Start, 0));
    auto Stop = MoveWalk(S, {1000, 1000}, {-6000, 0}, 1700);
    TestTrue(TEXT("Large delta cannot tunnel through wall"), Stop.X >= 250 && CanWalk(S, Stop, 1700));
    S.Items = D.Get().Items; S.Assets = D.Get().Assets;
    TestFalse(TEXT("Table blocks body"), CanWalk(S, {1000, 1000}, 1700));
    TestTrue(TEXT("Obstructed center finds free start"), FindWalkStart(S, S.Rooms[0].Id, 1700, Start));
    // Shared wall with an opening: matching aperture passes, a low or narrow one blocks.
    S = FScene(); S.Rooms.Reset();
    S.Rooms.Add(FRoom::Rectangle(0, 0, 3000, 3000, TEXT("A")));
    S.Rooms.Add(FRoom::Rectangle(3000, 0, 3000, 3000, TEXT("B")));
    FOpening Door; Door.WallId = S.Rooms[0].Walls[1].Id; Door.OtherWallId = S.Rooms[1].Walls[3].Id;
    Door.Offset = 1000; Door.Width = 1000; Door.Height = 2000; S.Openings.Add(Door);
    TestTrue(TEXT("Fitting doorway passes"), CanWalk(S, {3000, 1500}, 1700));
    TestTrue(TEXT("Transition through shared door"), MoveWalk(S, {2600, 1500}, {800, 0}, 1700).X > 3200);
    {
        // A door shut in the view blocks like a wall; other doors and the default (null) stay open.
        TSet<FGuid> Closed{S.Openings[0].Id};
        TestFalse(TEXT("Closed door blocks doorway"), CanWalk(S, {3000, 1500}, 1700, &Closed));
        TestTrue(TEXT("Closed door stops crossing"), MoveWalk(S, {2600, 1500}, {800, 0}, 1700, &Closed).X < 3000);
        TSet<FGuid> Unrelated{FGuid::NewGuid()};
        TestTrue(TEXT("Unrelated closed door ignored"), CanWalk(S, {3000, 1500}, 1700, &Unrelated));
        TestTrue(TEXT("Room interior unaffected by closed door"), CanWalk(S, {1500, 1500}, 1700, &Closed));
        FColumn Obstacle;
        Obstacle.RoomId = S.Rooms[0].Id;
        Obstacle.X = 1300;
        Obstacle.Z = 1500;
        Obstacle.Width = 2540;
        Obstacle.Depth = 3000;
        S.Columns.Add(Obstacle);
        TestTrue(TEXT("Can start beside the open doorway"), FindWalkStart(S, S.Rooms[0].Id, 1700, Start));
        TestFalse(TEXT("The same start is blocked when the door shuts"), CanWalk(S, Start, 1700, &Closed));
        TestFalse(TEXT("Start search shares the closed-door collision state"), FindWalkStart(S, S.Rooms[0].Id, 1700, Start, &Closed));
        S.Columns.Reset();
    }
    S.Openings[0].Height = 1600;
    TestFalse(TEXT("Low lintel blocks"), CanWalk(S, {3000, 1500}, 1700));
    S.Openings[0].Height = 2000; S.Openings[0].Width = 300;
    TestFalse(TEXT("Narrow door blocks"), CanWalk(S, {3000, 1150}, 1700));
    S.Openings[0].Width = 1000; S.Openings[0].Kind = EOpeningKind::Window;
    TestFalse(TEXT("Floor height window blocks passage"), CanWalk(S, {3000, 1500}, 1700));
    return true;
}
