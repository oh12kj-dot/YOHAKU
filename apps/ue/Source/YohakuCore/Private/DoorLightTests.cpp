#include "SceneDocument.h"
#include "WalkNavigation.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuDoorAndLightTypes, "Yohaku.Core.DoorAndLightTypes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuDoorAndLightTypes::RunTest(const FString &)
{
    using namespace Yohaku;
    FString E;
    TestTrue(TEXT("Door defaults"), DoorDefaults(EDoorType::Hinged).Width == 800 && DoorDefaults(EDoorType::Hinged).Height == 2000 &&
                                        DoorDefaults(EDoorType::Closet).Width == 1200 && DoorDefaults(EDoorType::Entrance).Width == 900 &&
                                        DoorDefaults(EDoorType::Entrance).Height == 2200 && DoorDefaults(EDoorType::Sliding).Kind == EOpeningKind::Door);
    TestTrue(TEXT("Only closets are fixed"), IsOpenableDoor(DoorDefaults(EDoorType::Sliding)) && IsOpenableDoor(DoorDefaults(EDoorType::Entrance)) &&
                                                 !IsOpenableDoor(DoorDefaults(EDoorType::Closet)) && !IsOpenableDoor(WindowDefaults(EWindowType::Fixed)));

    // Every door style, ceiling/pendant lights on and off, and the room light switch survive save and load.
    FDocument D;
    const auto Walls = D.Get().Rooms[0].Walls;
    const EDoorType Types[] = {EDoorType::Hinged, EDoorType::Sliding, EDoorType::Closet, EDoorType::Entrance};
    for (int32 I = 0; I < 4; ++I)
    {
        FEdit Add;
        Add.Type = EEditType::Opening;
        Add.Opening = DoorDefaults(Types[I]);
        Add.Opening.WallId = Walls[I].Id;
        Add.Opening.Offset = 500;
        TestTrue(FString::Printf(TEXT("Door style %d placed"), I), D.Commit(Add, E));
    }
    for (const bool Pendant : {false, true})
    {
        FEdit Light;
        Light.Type = EEditType::Light;
        Light.Light.RoomId = D.Get().Rooms[0].Id;
        Light.Light.X = Pendant ? 1500 : 2500;
        Light.Light.Z = 2000;
        Light.Light.Height = D.Get().Rooms[0].Height;
        Light.Light.bCeiling = true;
        Light.Light.bPendant = Pendant;
        Light.Light.PendantStyle = Pendant ? EPendantStyle::Globe : EPendantStyle::Cone;
        Light.Light.bOn = !Pendant;
        TestTrue(TEXT("Ceiling light placed"), D.Commit(Light, E));
    }
    FEdit Room;
    Room.Type = EEditType::RoomLighting;
    Room.RoomId = D.Get().Rooms[0].Id;
    Room.Room = D.Get().Rooms[0];
    TestFalse(TEXT("Room-wide light starts off"), Room.Room.bRoomLight);
    Room.Room.bRoomLight = true;
    TestTrue(TEXT("Room light switched on"), D.Commit(Room, E) && D.Get().Rooms[0].bRoomLight);
    FScene Round;
    TestTrue(TEXT("Version 8 round trip"), Decode(Encode(D.Get()), Round, E) && Round == D.Get());
    TestTrue(TEXT("Saved as version 10"), Encode(D.Get()).Contains(TEXT("\"version\": 10")));

    // v10: fixture diameter and a wall switch that flips every light of its room.
    {
        FDocument S = D;
        FEdit Size;
        Size.Type = EEditType::Light;
        Size.Light = S.Get().Lights[0];
        Size.Light.Diameter = 800;
        TestTrue(TEXT("Diameter edited"), S.Commit(Size, E) && S.Get().Lights[0].Diameter == 800);
        TestEqual(TEXT("Standard diameter used when 0"), LightDiameter(S.Get().Lights[1]), StandardLightDiameter(S.Get().Lights[1]));
        TestEqual(TEXT("Diameter scale"), LightDiameterScale(S.Get().Lights[0]), 800. / 560.);
        FEdit Switch;
        Switch.Type = EEditType::Light;
        Switch.Light.RoomId = S.Get().Rooms[0].Id;
        Switch.Light.X = 100;
        Switch.Light.Z = 1000;
        Switch.Light.Height = FLight::SwitchHeight;
        Switch.Light.bArea = false;
        Switch.Light.bSwitch = true;
        Switch.Light.Pitch = 0;
        Switch.Light.Intensity = 0;
        TestTrue(TEXT("Switch placed"), S.Commit(Switch, E));
        FScene Saved;
        TestTrue(TEXT("Diameter and switch round trip"), Decode(Encode(S.Get()), Saved, E) && Saved == S.Get());
        // One light on (cone), one off (globe): any on -> all off; then all on.
        FEdit Toggle;
        Toggle.Type = EEditType::ToggleSwitch;
        Toggle.Target = Switch.Light.Id;
        TestTrue(TEXT("Toggle turns all off when any is on"), S.Commit(Toggle, E) &&
                     !S.Get().Lights.ContainsByPredicate([](const FLight &L) { return !L.bSwitch && L.bOn; }));
        TestTrue(TEXT("Toggle again turns all on"), S.Commit(Toggle, E) &&
                     !S.Get().Lights.ContainsByPredicate([](const FLight &L) { return !L.bSwitch && !L.bOn; }) &&
                     S.Get().Lights.FindByPredicate([](const FLight &L) { return L.bSwitch; })->bOn);
        TestTrue(TEXT("Toggle is undoable"), S.Undo() && !S.Get().Lights.ContainsByPredicate([](const FLight &L) { return !L.bSwitch && L.bOn; }));
        FEdit NotSwitch = Toggle;
        NotSwitch.Target = S.Get().Lights[0].Id;
        FScene After;
        TestFalse(TEXT("Toggle needs a switch"), Apply(S.Get(), NotSwitch, After, E));
        FScene Bad = S.Get();
        Bad.Lights[0].Diameter = 20;
        TestFalse(TEXT("Too small diameter rejected"), Decode(Encode(Bad), After, E));
        Bad = S.Get();
        Bad.Lights.Last().bCeiling = true;
        TestFalse(TEXT("A switch cannot be a ceiling light"), Decode(Encode(Bad), After, E));
        // A room with only a switch: nothing to switch.
        FDocument Empty;
        Switch.Light.RoomId = Empty.Get().Rooms[0].Id;
        TestTrue(TEXT("Switch alone placed"), Empty.Commit(Switch, E));
        TestFalse(TEXT("Switch without lights reports"), Empty.Commit(Toggle, E));
    }

    // v13: the length of a pendant. A layout without one stays on the older format; one with it carries the key in every light.
    {
        FDocument S = D;
        FEdit Len;
        Len.Type = EEditType::Light;
        Len.Light = *S.Get().Lights.FindByPredicate([](const FLight &L) { return L.bPendant; });
        TestEqual(TEXT("Pendants start with the standard length"), LightPendantDrop(Len.Light), FLight::PendantDrop);
        Len.Light.PendantDropMm = 1000;
        TestTrue(TEXT("Pendant length edited"), S.Commit(Len, E) && LightPendantDrop(S.Get().Lights[1]) == 1000);
        const FString Saved = Encode(S.Get());
        FScene Back;
        TestTrue(TEXT("Saved as version 13 with the length"), Saved.Contains(TEXT("\"version\": 13")) && Saved.Contains(TEXT("pendantDropMm")));
        TestTrue(TEXT("Version 13 round trip"), Decode(Saved, Back, E) && Back == S.Get() && Back.Lights[1].PendantDropMm == 1000);
        TestFalse(TEXT("The pendant length is part of the comparison"), Back == D.Get());
        for (const double Bad : {100., 299., 1801., 2600., -50.})
        {
            Len.Light.PendantDropMm = Bad;
            TestFalse(*FString::Printf(TEXT("Pendant length %.0f is refused"), Bad), S.Commit(Len, E));
        }
        FEdit OnCone = Len;
        OnCone.Light = S.Get().Lights[0]; // a ceiling light that is not a pendant
        OnCone.Light.PendantDropMm = 800;
        TestFalse(TEXT("Only a pendant has a length"), S.Commit(OnCone, E));
        // a version 12 layout has no such key and reads as the standard length (the look it always had)
        TSharedPtr<FJsonObject> V12;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved), V12);
        V12->SetNumberField(TEXT("version"), 12);
        for (const auto &V : V12->GetArrayField(TEXT("lights"))) V->AsObject()->RemoveField(TEXT("pendantDropMm"));
        FString V12Json;
        FJsonSerializer::Serialize(V12.ToSharedRef(), TJsonWriterFactory<>::Create(&V12Json));
        TestTrue(TEXT("Version 12 loads with the standard pendant length"), Decode(V12Json, Back, E) && Back.Lights.Num() == 2 && Back.Lights[1].PendantDropMm == 0 &&
                                                                              LightPendantDrop(Back.Lights[1]) == FLight::PendantDrop);
        TestFalse(TEXT("Version 13 without the key is refused"), Decode(V12Json.Replace(TEXT("\"version\": 12"), TEXT("\"version\": 13")), Back, E));
        TestFalse(TEXT("Version 12 with the key is refused"), Decode(Saved.Replace(TEXT("\"version\": 13"), TEXT("\"version\": 12")), Back, E));
        // the layouts of older versions (no priceYen / lock either) still load: reuse the v10 form of the unchanged document
        TestTrue(TEXT("A layout without any pendant length is still version 10"), Encode(D.Get()).Contains(TEXT("\"version\": 10")) && !Encode(D.Get()).Contains(TEXT("pendantDropMm")));
    }

    // A layout saved before these fields existed: hinged doors, lights on, room-wide light off.
    TSharedPtr<FJsonObject> Old;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encode(D.Get())), Old);
    Old->SetNumberField(TEXT("version"), 7);
    for (const auto &V : Old->GetArrayField(TEXT("openings"))) V->AsObject()->RemoveField(TEXT("doorType"));
    for (const auto &V : Old->GetArrayField(TEXT("rooms"))) V->AsObject()->RemoveField(TEXT("roomLight"));
    for (const auto &V : Old->GetArrayField(TEXT("lights")))
        for (const TCHAR *Key : {TEXT("ceiling"), TEXT("pendant"), TEXT("on"), TEXT("pendantStyle"), TEXT("diameterMm"), TEXT("switch")}) V->AsObject()->RemoveField(Key);
    FString OldJson;
    FJsonSerializer::Serialize(Old.ToSharedRef(), TJsonWriterFactory<>::Create(&OldJson));
    TestTrue(TEXT("Version 7 still loads"), Decode(OldJson, Round, E));
    TestTrue(TEXT("Old doors are hinged, old lights on, room light off"),
             Round.Openings.Num() == 4 && Round.Openings.FindByPredicate([](const auto &O) { return O.DoorType != EDoorType::Hinged; }) == nullptr &&
                 Round.Lights.Num() == 2 && Round.Lights[0].bOn && Round.Lights[1].bOn && !Round.Lights[0].bCeiling && !Round.Rooms[0].bRoomLight);
    // Version 8 must carry the new keys; a window cannot be a door style; a pendant must be a ceiling light.
    TestFalse(TEXT("Version 8 without new keys rejected"), Decode(OldJson.Replace(TEXT("\"version\": 7"), TEXT("\"version\": 8")), Round, E));
    TestFalse(TEXT("Version 9 without new keys rejected"), Decode(OldJson.Replace(TEXT("\"version\": 7"), TEXT("\"version\": 9")), Round, E));
    {
        // A version 9 layout (no diameter / switch keys) still loads, with standard sizes.
        TSharedPtr<FJsonObject> V9;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encode(D.Get())), V9);
        V9->SetNumberField(TEXT("version"), 9);
        for (const auto &V : V9->GetArrayField(TEXT("lights")))
            for (const TCHAR *Key : {TEXT("diameterMm"), TEXT("switch")}) V->AsObject()->RemoveField(Key);
        FString V9Json;
        FJsonSerializer::Serialize(V9.ToSharedRef(), TJsonWriterFactory<>::Create(&V9Json));
        TestTrue(TEXT("Version 9 loads"), Decode(V9Json, Round, E) && Round == D.Get());
        TestFalse(TEXT("Version 10 without new keys rejected"), Decode(V9Json.Replace(TEXT("\"version\": 9"), TEXT("\"version\": 10")), Round, E));
    }
    {
        FScene Bad = D.Get();
        Bad.Lights[0].bCeiling = false;
        Bad.Lights[0].bPendant = true;
        TestFalse(TEXT("Pendant that is not a ceiling light rejected"), Decode(Encode(Bad), Round, E));
        Bad = D.Get();
        FEdit Window;
        Window.Type = EEditType::Opening;
        Window.Opening = WindowDefaults(EWindowType::Fixed);
        Window.Opening.DoorType = EDoorType::Sliding;
        Window.Opening.WallId = Walls[0].Id;
        Window.Opening.Offset = 2500;
        FScene After;
        TestFalse(TEXT("Window with a door style rejected"), Apply(Bad, Window, After, E));
    }

    // Walking: a closet is a wall; a sliding door in the same doorway is a passage.
    FScene S;
    S.Rooms.Reset();
    S.Rooms.Add(FRoom::Rectangle(0, 0, 3000, 3000, TEXT("A")));
    S.Rooms.Add(FRoom::Rectangle(3000, 0, 3000, 3000, TEXT("B")));
    FOpening Door = DoorDefaults(EDoorType::Sliding);
    Door.WallId = S.Rooms[0].Walls[1].Id;
    Door.OtherWallId = S.Rooms[1].Walls[3].Id;
    Door.Offset = 1000;
    Door.Width = 1000;
    S.Openings.Add(Door);
    TestTrue(TEXT("Sliding doorway passes"), CanWalk(S, {3000, 1500}, 1700));
    S.Openings[0].DoorType = EDoorType::Closet;
    TestFalse(TEXT("Closet blocks walking"), CanWalk(S, {3000, 1500}, 1700));
    return true;
}
#endif
