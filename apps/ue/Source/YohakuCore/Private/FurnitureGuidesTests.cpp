#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuFurnitureGuides, "Yohaku.Core.FurnitureGuides",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuFurnitureGuides::RunTest(const FString &)
{
    using namespace Yohaku;
    FScene S;
    S.Rooms.Reset();
    S.Rooms.Add(FRoom::Rectangle(0, 0, 3700, 4700, TEXT("A")));
    FAsset A;
    A.Id = TEXT("guide-test");
    A.Size = FVector(1000, 500, 400);
    A.Parts.Add({FVector(0, 0, 200), A.Size});
    FItem I;
    I.RoomId = S.Rooms[0].Id;
    I.AssetId = A.Id;
    I.X = 600; // left edge at 100mm: 50mm clear of the 100mm wall's inner face
    I.Z = 2000;
    auto Gaps = WallGaps(S, I, A);
    TestEqual(TEXT("One gap per direction"), Gaps.Num(), 4);
    TestTrue(TEXT("Nearest gap is the left wall face"), Gaps.Num() > 0 && FMath::IsNearlyEqual(Gaps[0].Gap, 50., .01) &&
                                                         Gaps[0].Normal.Equals(FVector2D(1, 0), .001));
    TestTrue(TEXT("Guide ends on the wall face"), Gaps.Num() > 0 && FMath::IsNearlyEqual(Gaps[0].To.X, 50., .01) &&
                                                   FMath::IsNearlyEqual(Gaps[0].From.X, 100., .01));
    TestTrue(TEXT("Right gap measured to inner face"),
             Gaps.ContainsByPredicate([](const FWallGap &G) { return FMath::IsNearlyEqual(G.Gap, 3700 - 50 - 1100., .01); }));
    TestEqual(TEXT("MaxGap filters far walls"), WallGaps(S, I, A, 100).Num(), 1);
    I.Yaw = UE_DOUBLE_HALF_PI;
    Gaps = WallGaps(S, I, A);
    TestTrue(TEXT("Rotation swaps the facing extent"), Gaps.Num() > 0 && FMath::IsNearlyEqual(Gaps[0].Gap, 600 - 250 - 50., .01));
    I.Yaw = 0;
    const auto Flush = SnapToWalls(S, I, I, A);
    TestTrue(TEXT("Near wall pulls flush on its normal only"), FMath::IsNearlyEqual(Flush.X, 551., .01) && Flush.Z == I.Z);
    FItem Corner = I;
    Corner.Z = 280; // near edge at 30mm: inside the wall solid by 20mm
    const auto Both = SnapToWalls(S, Corner, Corner, A);
    TestTrue(TEXT("Corner snaps to two walls"), FMath::IsNearlyEqual(Both.X, 551., .01) && FMath::IsNearlyEqual(Both.Z, 301., .01));
    FItem Far = I;
    Far.X = 1800;
    TestTrue(TEXT("Far item keeps its pose"), SnapToWalls(S, Far, Far, A) == Far);
    // The probe (unsnapped pointer) decides; the grid pose is what gets corrected.
    FItem Grid = I, Probe = I;
    Grid.X = 700;
    Probe.X = 620; // 70mm from the face
    TestTrue(TEXT("Probe within reach corrects the grid pose"), FMath::IsNearlyEqual(SnapToWalls(S, Grid, Probe, A).X, 551., .01));
    Probe.X = 640; // 90mm: beyond the 80mm reach
    TestTrue(TEXT("Probe outside reach leaves the grid pose"), SnapToWalls(S, Grid, Probe, A) == Grid);
    // A flush piece is inside the room and not flagged as hitting the wall.
    S.Assets.Add(A);
    auto Placed = Both;
    S.Items.Add(Placed);
    TestTrue(TEXT("Flush footprint stays in room"), ContainsFootprint(S.Rooms[0], Footprint(Placed, A)));
    TestFalse(TEXT("Flush footprint is not a wall interference"),
              Warnings(S).ContainsByPredicate([&](const FWarning &W) { return W.First == Placed.Id; }));
    // Saved door state round-trips (scene format v7) and older files default to open.
    FDocument D;
    FString E;
    FEdit Door;
    Door.Type = EEditType::Opening;
    Door.Opening.WallId = D.Get().Rooms[0].Walls[0].Id;
    Door.Opening.Closed = true;
    TestTrue(TEXT("Closed door commits"), D.Commit(Door, E));
    FScene Round;
    TestTrue(TEXT("Closed door round-trips"), Decode(Encode(D.Get()), Round, E) && Round == D.Get() && Round.Openings[0].Closed);
    TSharedPtr<FJsonObject> Json;
    TestTrue(TEXT("Encoded scene is JSON"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encode(D.Get())), Json) && Json);
    Json->SetNumberField(TEXT("version"), 6);
    for (const auto &O : Json->GetArrayField(TEXT("openings")))
        O->AsObject()->RemoveField(TEXT("closed"));
    // v8 fields (door style, light switch/kind, room-wide light) did not exist in older files.
    for (const auto &V : Json->GetArrayField(TEXT("openings"))) V->AsObject()->RemoveField(TEXT("doorType"));
    for (const auto &V : Json->GetArrayField(TEXT("rooms"))) V->AsObject()->RemoveField(TEXT("roomLight"));
    for (const auto &V : Json->GetArrayField(TEXT("lights")))
        for (const TCHAR *Key : {TEXT("ceiling"), TEXT("pendant"), TEXT("on"), TEXT("pendantStyle")}) V->AsObject()->RemoveField(Key);
    FString V6;
    FJsonSerializer::Serialize(Json.ToSharedRef(), TJsonWriterFactory<>::Create(&V6));
    TestTrue(TEXT("v6 file without the field opens with doors open"), Decode(V6, Round, E) && !Round.Openings[0].Closed);
    TestFalse(TEXT("v7 opening without closed is rejected"),
              Decode(Encode(D.Get()).Replace(TEXT("\"closed\""), TEXT("\"shut\"")), Round, E));
    return true;
}
#endif
