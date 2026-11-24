#include "FurnitureSupport.h"
#include "TextFurniture.h"
#include "WalkNavigation.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
using namespace Yohaku;
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSupportTest,"Yohaku.FurnitureSupport",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSupportTest::RunTest(const FString &)
{
    FString Error; FDocument D;
    FAsset Cabinet; Cabinet.Id=TEXT("test-cabinet"); Cabinet.ManifestHash=TEXT("test-v1"); Cabinet.Size={1200,400,700};
    Cabinet.Parts={{{0,0,350},{1200,400,700}}};
    FEdit E; E.Type=EEditType::Add; E.Asset=Cabinet; E.Item.AssetId=Cabinet.Id; E.Item.X=2000; E.Item.Z=2000;
    TestTrue(TEXT("Cabinet floor placement"),D.Commit(E,Error)); const auto CabinetItem=E.Item;
    FAsset TV; TestTrue(TEXT("Create television"),ParseTextFurniture(TEXT("50インチのテレビ"),TV,Error));
    E=FEdit(); E.Type=EEditType::Add; E.Asset=TV; E.Item.AssetId=TV.Id; E.Item.X=2000; E.Item.Z=2000; E.Item.BaseHeight=700;
    const auto TVItem=E.Item;
    TestTrue(TEXT("TV rests on cabinet"),D.Commit(E,Error));
    TestTrue(TEXT("Stand support permits screen overhang"),FurnitureSupports(D.Get(),CabinetItem,TVItem,TV));
    TestTrue(TEXT("Contact is not penetration"),Warnings(D.Get()).IsEmpty());
    FScene Round;
    auto Resolver=[Cabinet](const FString &Id,const FString &Hash,FAsset &Out,FString &Err) {
        if (Id==Cabinet.Id && Hash==Cabinet.ManifestHash) { Out=Cabinet; return true; }
        return BuiltinAsset(Id,Hash,Out,Err);
    };
    TestTrue(TEXT("v6 exact height roundtrip"),Decode(Encode(D.Get()),Round,Error,Resolver) && Round==D.Get() && Round.Items[1].BaseHeight==700);
    TSharedPtr<FJsonObject> Fractional; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encode(D.Get())),Fractional);
    Fractional->GetArrayField(TEXT("furniture"))[1]->AsObject()->SetNumberField(TEXT("baseHeightMm"),700.0001);
    FString FractionalJson; FJsonSerializer::Serialize(Fractional.ToSharedRef(),TJsonWriterFactory<>::Create(&FractionalJson));
    D.SetAssetResolver(Resolver);
    TestTrue(TEXT("Fractional saved elevation loads normalized"),D.ReplaceLoaded(FractionalJson,Error) && D.Get().Items[1].BaseHeight==700);
    auto Before=D.Get(); const int32 History=D.UndoCount();
    E=FEdit(); E.Type=EEditType::Move; E.Target=CabinetItem.Id; E.Item=CabinetItem; E.Item.X=3500;
    TestFalse(TEXT("Moving support rejected"),D.Commit(E,Error));
    TestTrue(TEXT("Rejected support move atomic"),D.Get()==Before && D.UndoCount()==History);
    E.Type=EEditType::Remove;
    TestFalse(TEXT("Deleting support rejected"),D.Commit(E,Error));
    E.Type=EEditType::Replace; E.Item.AssetId=TV.Id;
    TestFalse(TEXT("Replacing support with changed height rejected"),D.Commit(E,Error));
    E=FEdit(); E.Type=EEditType::Move; E.Target=TVItem.Id; E.Item=TVItem; E.Item.BaseHeight=0;
    TestTrue(TEXT("Upper item can return to floor"),D.Commit(E,Error));
    TestTrue(TEXT("Undo restores elevation"),D.Undo() && D.Get()==Before);
    TestTrue(TEXT("Redo restores floor placement"),D.Redo() && D.Get().Items[1].BaseHeight==0);
    E=FEdit(); E.Type=EEditType::Move; E.Target=CabinetItem.Id; E.Item=CabinetItem; E.Item.X=3500;
    TestTrue(TEXT("Support moves after upper item moved"),D.Commit(E,Error));
    E.Target=TVItem.Id; E.Item=TVItem; E.Item.BaseHeight=2300;
    TestFalse(TEXT("Elevated object exceeding ceiling rejected"),D.Commit(E,Error));
    FVector2D P; double Height; FString Name;
    FScene S=Before;
    auto Moving=TVItem;
    TestTrue(TEXT("Ray selects cabinet top and excludes moving TV"),PickFurnitureTop(S,Moving,{2000,2000,4000},{0,0,-1},P,Height,Name) && Height==700);
    Moving.Yaw=UE_DOUBLE_PI/2;
    TestFalse(TEXT("Turned stand too deep for cabinet"),FurnitureSupports(S,CabinetItem,Moving,TV));
    // Legacy items remain on the floor; v6 elevation is required and validated.
    TSharedPtr<FJsonObject> O; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Encode(Before)),O);
    auto Row=O->GetArrayField(TEXT("furniture"))[1]->AsObject();
    auto Serialize=[&]() { FString Json; FJsonSerializer::Serialize(O.ToSharedRef(),TJsonWriterFactory<>::Create(&Json)); return Json; };
    Row->RemoveField(TEXT("baseHeightMm"));
    TestFalse(TEXT("Missing v6 height rejected"),Decode(Serialize(),Round,Error,Resolver));
    O->SetNumberField(TEXT("version"),5);
    for (auto V:O->GetArrayField(TEXT("furniture"))) V->AsObject()->RemoveField(TEXT("baseHeightMm"));
    // v8 fields (door style, light switch/kind, room-wide light) did not exist in older files.
    for (const auto &V : O->GetArrayField(TEXT("openings"))) V->AsObject()->RemoveField(TEXT("doorType"));
    for (const auto &V : O->GetArrayField(TEXT("rooms"))) V->AsObject()->RemoveField(TEXT("roomLight"));
    for (const auto &V : O->GetArrayField(TEXT("lights")))
        for (const TCHAR *Key : {TEXT("ceiling"), TEXT("pendant"), TEXT("on"), TEXT("pendantStyle")}) V->AsObject()->RemoveField(Key);
    TestTrue(TEXT("Legacy v5 defaults to floor"),Decode(Serialize(),Round,Error,Resolver) && Round.Items[1].BaseHeight==0);
    O->SetNumberField(TEXT("version"),6);
    for (auto V:O->GetArrayField(TEXT("furniture"))) V->AsObject()->SetNumberField(TEXT("baseHeightMm"),0);
    Row->SetNumberField(TEXT("baseHeightMm"),-1);
    TestFalse(TEXT("Negative elevation rejected"),Decode(Serialize(),Round,Error,Resolver));
    // Height-sensitive navigation: a high overhead object does not block the person's body.
    S=FScene(); S.Assets.Add(TV); auto Overhead=TVItem; Overhead.BaseHeight=1900; S.Items.Add(Overhead);
    TestTrue(TEXT("Overhead part clears short person"),CanWalk(S,{2000,2000},1700));
    TestFalse(TEXT("Overhead part blocks taller person"),CanWalk(S,{2000,2000},2200));
    return true;
}
