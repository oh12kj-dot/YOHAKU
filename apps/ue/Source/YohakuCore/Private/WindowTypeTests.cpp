#include "SceneDocument.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWindowTypeContract, "Yohaku.Core.WindowTypes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWindowTypeContract::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Error;
    for (const auto Type : {EWindowType::Generic, EWindowType::SlidingFullHeight, EWindowType::SlidingWaist,
                           EWindowType::Fixed, EWindowType::Casement})
    {
        FDocument D;
        FEdit Add;
        Add.Type = EEditType::Opening;
        Add.Opening = WindowDefaults(Type);
        Add.Opening.WallId = D.Get().Rooms[0].Walls[0].Id;
        TestTrue(TEXT("Place window preset ") + WindowTypeName(Type), D.Commit(Add, Error));
        FScene Decoded;
        TestTrue(TEXT("v5 decode"), Decode(Encode(D.Get()), Decoded, Error));
        TestTrue(TEXT("Type and dimensions roundtrip"), Decoded == D.Get());
        const auto Before = D.Get();
        const int32 History = D.UndoCount();
        Add.Opening.Sill = D.Get().Rooms[0].Height;
        TestFalse(TEXT("Opening above wall rejected"), D.Commit(Add, Error));
        TestTrue(TEXT("Invalid preset preserves scene"), D.Get() == Before);
        TestEqual(TEXT("Invalid preset preserves history"), D.UndoCount(), History);
        Add.Opening = Before.Openings[0];
        Add.Opening.WindowType = Type == EWindowType::Fixed ? EWindowType::Casement : EWindowType::Fixed;
        TestTrue(TEXT("Type-only edit"), D.Commit(Add, Error));
        TestTrue(TEXT("Type affects equality"), !(D.Get() == Before));
        TestTrue(TEXT("One undo"), D.Undo());
        TestTrue(TEXT("Undo restores type"), D.Get() == Before);
        TestTrue(TEXT("One redo"), D.Redo());
    }
    FDocument D;
    auto Legacy = D.Get();
    auto Window = WindowDefaults(EWindowType::Generic);
    Window.WallId = Legacy.Rooms[0].Walls[0].Id;
    Legacy.Openings.Add(Window);
    Legacy.Rooms[0].Walls[1].bBuilt = false;
    FScene::FStrokeWall Stroke;
    Stroke.A = {7000, 0}; Stroke.B = {7000, 2000};
    Legacy.StrokeWalls.Add(Stroke);
    FScene::FFloorCell Cell;
    Cell.RoomId = Legacy.Rooms[0].Id; Cell.X = 0; Cell.Z = 0; Cell.Finish = 1;
    Legacy.FloorCells.Add(Cell);
    const FString Json = Encode(Legacy);
    FScene Round;
    TestTrue(TEXT("v5 architectural details decode"), Decode(Json, Round, Error));
    TestTrue(TEXT("v5 preserves removed wall, strokes and floor"), Round == Legacy);
    TSharedPtr<FJsonObject> Object;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
    auto Opening = Object->GetArrayField(TEXT("openings"))[0]->AsObject();
    auto Serialize = [&]() { FString Text; FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Text)); return Text; };
    Opening->SetStringField(TEXT("windowType"), TEXT("unknown"));
    TestFalse(TEXT("Unknown type rejected"), Decode(Serialize(), Round, Error));
    Opening->RemoveField(TEXT("windowType"));
    TestFalse(TEXT("Missing v5 type rejected"), Decode(Serialize(), Round, Error));
    Object->SetNumberField(TEXT("version"), 4);
    Opening->RemoveField(TEXT("closed")); // v7 door state does not exist in v4
    // v8 fields (door style, light switch/kind, room-wide light) did not exist in older files.
    for (const auto &V : Object->GetArrayField(TEXT("openings"))) V->AsObject()->RemoveField(TEXT("doorType"));
    for (const auto &V : Object->GetArrayField(TEXT("rooms"))) V->AsObject()->RemoveField(TEXT("roomLight"));
    for (const auto &V : Object->GetArrayField(TEXT("lights")))
        for (const TCHAR *Key : {TEXT("ceiling"), TEXT("pendant"), TEXT("on"), TEXT("pendantStyle")}) V->AsObject()->RemoveField(Key);
    TestTrue(TEXT("v4 migrates in memory"), Decode(Serialize(), Round, Error));
    TestTrue(TEXT("v4 exact legacy appearance and architecture retained"), Round == Legacy);
    Opening->SetStringField(TEXT("windowType"), TEXT("fixed"));
    TestFalse(TEXT("Subtype smuggled into v4 rejected"), Decode(Serialize(), Round, Error));
    Object->SetNumberField(TEXT("version"), 5);
    Opening->SetStringField(TEXT("kind"), TEXT("door"));
    Opening->SetNumberField(TEXT("sillMm"), 0);
    TestFalse(TEXT("Door with window type rejected"), Decode(Serialize(), Round, Error));
    return true;
}
#endif
