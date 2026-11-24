#include "RoomController.h"
#include "LocalModels.h"
#include "LayoutStorage.h"
#include "SceneProjection.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UnrealClient.h"
void ARoomController::RunExpansionSmokeTest()
{
    using namespace Yohaku;
    FString Root, Models, Job;
    bool Ok = FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root) &&
              FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Models);
    TArray<FString> Checks;
    auto Check = [&](bool Pass, const TCHAR *Label) {
        Checks.Add(FString(Pass ? TEXT("PASS ") : TEXT("FAIL ")) + Label);
        Ok &= Pass;
    };
    if (!Ok)
    {
        UE_LOG(LogTemp, Error, TEXT("EXPANSION_REQUIRES_ISOLATED_ROOTS"));
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
        return;
    }
    FString Error;
    bool Reload = FParse::Param(FCommandLine::Get(), TEXT("YohakuExpansionReloadSmoke"));
    if (!Reload)
    {
        FEdit Room;
        Room.Type = EEditType::AddRoom;
        Room.Room = FRoom::Rectangle(5000, 0, 3000, 2000, TEXT("隣室"));
        Check(Execute(Room), TEXT("Second room added"));
        FGuid Second = Room.Room.Id;
        FEdit Shape;
        Shape.Type = EEditType::AddRoom;
        Shape.Room = FRoom::Rectangle(0, 5000, 3000, 3000, TEXT("L字の部屋"));
        Shape.Room.Polygon = {{0, 5000}, {3000, 5000}, {3000, 6500}, {2000, 6500}, {1500, 8000}, {0, 8000}};
        Shape.Room.Walls.SetNum(6);
        Check(Execute(Shape), TEXT("Concave room added"));
        FGuid Third = Shape.Room.Id;
        FEdit Door;
        Door.Type = EEditType::Opening;
        auto WallList = Walls(Document.Get());
        for (const auto &A : WallList)
            for (const auto &B : WallList)
                if (A.RoomId == FGuid(0, 0, 0, 1) && B.RoomId == Second && A.A.Equals(B.B, .001) &&
                    A.B.Equals(B.A, .001))
                {
                    Door.Opening.WallId = A.Id;
                    Door.Opening.OtherWallId = B.Id;
                }
        Door.Opening.Offset = 400;
        Door.Opening.Width = 1200;
        Check(Execute(Door), TEXT("Shared doorway added"));
        FEdit Window;
        Window.Type = EEditType::Opening;
        Window.Opening.Kind = EOpeningKind::Window;
        Window.Opening.WallId = FGuid(0, 0, 0, 2);
        Window.Opening.Offset = 1500;
        Window.Opening.Width = 1500;
        Window.Opening.Height = 1000;
        Window.Opening.Sill = 900;
        Check(Execute(Window), TEXT("Window added"));
        Check(FParse::Value(FCommandLine::Get(), TEXT("YohakuStudyJob="), Job),
              TEXT("Explicit real photo generated output"));
        FAsset Generated;
        const bool Published = FLocalModels::Publish(Job, Generated, Error);
        Check(Published, TEXT("Real generated mesh and provenance validated"));
        if (!Published)
            UE_LOG(LogTemp, Error, TEXT("MODEL_PUBLISH_FAILED %s"), *Error);
        if (Published)
        {
            FAsset Sentinel;
            Sentinel.Id = TEXT("unchanged-on-failure");
            Check(!FLocalModels::Resolve(Generated.Id, FString::ChrN(64, '0'), Sentinel, Error) &&
                      Sentinel.Id == TEXT("unchanged-on-failure"),
                  TEXT("Wrong manifest rejected without partial output"));
            if (!Generated.RoughnessFile.IsEmpty())
            {
                TArray<uint8> Original;
                const bool Read =
                    FFileHelper::LoadFileToArray(Original, *Generated.RoughnessFile) && !Original.IsEmpty();
                Check(Read, TEXT("Dedicated texture available"));
                if (Read)
                {
                    auto Modified = Original;
                    Modified[0] ^= 1;
                    const bool Changed = FFileHelper::SaveArrayToFile(Modified, *Generated.RoughnessFile);
                    const bool Rejected =
                        Changed && !FLocalModels::Resolve(Generated.Id, Generated.ManifestHash, Sentinel, Error) &&
                        Sentinel.Id == TEXT("unchanged-on-failure");
                    const bool Restored = FFileHelper::SaveArrayToFile(Original, *Generated.RoughnessFile);
                    Check(Rejected, TEXT("Modified product texture rejected without partial output"));
                    FAsset Readback;
                    Check(Restored && FLocalModels::Resolve(Generated.Id, Generated.ManifestHash, Readback, Error),
                          TEXT("Exact texture evidence restored and revalidated"));
                }
            }
            FEdit Asset;
            Asset.Type = EEditType::AddAsset;
            Asset.Asset = Generated;
            Check(Execute(Asset), TEXT("Generated study registered"));
            FEdit Place;
            Place.Type = EEditType::Add;
            Place.Item.AssetId = Generated.Id;
            Place.Item.X = 2500;
            Place.Item.Z = 2200;
            Place.Item.Yaw = PI;
            Check(Execute(Place), TEXT("Generated photo shape placed"));
            auto *Actor = Projection->Find(Place.Item.Id);
            Check(Actor && Actor->Parts.Num() == 1, TEXT("Generated mesh rendered without PSF substitution"));
            FString SecondJob;
            if (FParse::Value(FCommandLine::Get(), TEXT("YohakuSecondStudyJob="), SecondJob))
            {
                FAsset Alternate;
                const bool AlternatePublished = FLocalModels::Publish(SecondJob, Alternate, Error);
                Check(AlternatePublished, TEXT("Second photo variant validated and published"));
                if (AlternatePublished)
                {
                    ModelLibrary.Add(Alternate);
                    Selected = Place.Item.Id;
                    const FString BeforeColor = Encode(Document.Get());
                    ReplaceAsset(Alternate.Id);
                    const auto *Swapped =
                        Document.Get().Items.FindByPredicate([&](const auto &I) { return I.Id == Place.Item.Id; });
                    Check(Swapped && Swapped->AssetId == Alternate.Id && Swapped->X == Place.Item.X &&
                              Swapped->Z == Place.Item.Z,
                          TEXT("Unregistered photo color replaces without moving furniture"));
                    const auto *SwappedActor = Projection->Find(Place.Item.Id);
                    Check(SwappedActor && SwappedActor->AssetId == Alternate.Id && !SwappedActor->IsHidden(),
                          TEXT("Second photo color rendered"));
                    Undo();
                    Check(Encode(Document.Get()) == BeforeColor,
                          TEXT("Single undo restores exact model reference and registration"));
                    Selected.Invalidate();
                }
            }
            const FString Before = Encode(Document.Get());
            FEdit Swap;
            Swap.Type = EEditType::Replace;
            Swap.Target = Place.Item.Id;
            Swap.Item.AssetId = VariantId(EVariant::BlueGray);
            Swap.AnchorWallId = FGuid(0, 0, 0, 2);
            Check(Execute(Swap), TEXT("Wall anchored asset exchange"));
            Undo();
            Check(Encode(Document.Get()) == Before, TEXT("Undo restores exact generated reference and pose"));
        }
        FEdit Place;
        Place.Type = EEditType::Add;
        Place.Item.RoomId = Second;
        Place.Item.X = 6500;
        Place.Item.Z = 1000;
        Place.Item.Yaw = PI;
        Check(Execute(Place), TEXT("Furniture in second room"));
        Place.Item = FItem();
        Place.Item.RoomId = Third;
        Place.Item.AssetId = VariantId(EVariant::BlueGray);
        Place.Item.X = 750;
        Place.Item.Z = 7000;
        Place.Item.Yaw = PI;
        Check(Execute(Place), TEXT("Furniture in concave room"));
        FEdit Column;
        Column.Type = EEditType::Column;
        Column.Column.X = 4300;
        Column.Column.Z = 3300;
        Check(Execute(Column), TEXT("Column rendered in room"));
        SelectedColumn = Column.Column.Id;
        SetTool(ERoomTool::PlacePointLight);
        Check(!SelectedColumn.IsValid() && !SelectedLight.IsValid(),
              TEXT("Changing building tool clears old object selection"));
        FEdit Light;
        Light.Type = EEditType::Light;
        Light.Light.X = 2500;
        Light.Light.Z = 1800;
        Light.Light.bArea = false;
        if(FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityRaking")))
        {Light.Light.X=1400;Light.Light.Z=1700;Light.Light.Height=1050;Light.Light.Intensity=7000;Light.Light.Temperature=6500;}
        Check(Execute(Light), TEXT("Custom light rendered in room"));
        SetTool(ERoomTool::Select);
        FEdit Ambient;
        Ambient.Type = EEditType::RoomLighting;
        const bool NeutralQuality=FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityNeutral"));
        Ambient.Room.LightIntensity = FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityRaking")) ? 500 : NeutralQuality ? 3500 : 12000;
        Ambient.Room.LightTemperature = NeutralQuality ? 6500 : 4500;
        Ambient.Room.bRoomLight = true; // quality captures keep their fixed room-wide light
        Check(Execute(Ambient), TEXT("Room lighting edited"));
        auto Route = Passage(Document.Get(), {4000, 1000}, {5300, 1000}, 700);
        Check(Route.bValid && Route.bFound, TEXT("Shared door passage evaluated"));
        Save();
        Check(!Document.Dirty(), TEXT("V3 scene saved explicitly"));
    }
    Check(Document.Get().Rooms.Num() == 3, TEXT("Three rooms retained"));
    Check(Document.Get().Openings.Num() == 2, TEXT("Door and window retained"));
    Check(Document.Get().Items.Num() == 3, TEXT("Three furniture instances retained"));
    Check(Document.Get().Columns.Num() == 1 && Document.Get().Lights.Num() == 1,
          TEXT("Column and custom lighting retained"));
    const bool NeutralLighting=FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityNeutral"));
    const bool RakingLighting=FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityRaking"));
    Check(Document.Get().Rooms[0].LightIntensity == (RakingLighting ? 500 : NeutralLighting ? 3500 : 12000) && Document.Get().Rooms[0].LightTemperature == (NeutralLighting ? 6500 : 4500),
          TEXT("Room lighting retained"));
    int32 Studies = 0;
    for (const auto &I : Document.Get().Items)
        if (const auto *A = Document.Get().Asset(I.AssetId))
            if (A->bGeneratedStudy)
            {
                ++Studies;
                Check(A->MaterialStatus ==
                              (A->BaseColorFile.IsEmpty() ? TEXT("not-generated") : TEXT("generated-pbr-estimated")) &&
                          (A->DimensionStatus == TEXT("single-source-unverified") ||
                           A->DimensionStatus == TEXT("partial-height-estimated")),
                      TEXT("Generated draft status never promoted"));
                FGeneratedMesh Mesh;
                Check(FLocalModels::ReadMesh(*A, Mesh, Error), TEXT("Generated shape hash rechecked"));
            }
    Check(Studies == 1, TEXT("One actual generated study"));
    const FString Expected = Encode(Document.Get());
    FDocument MissingModel;
    const FString Untouched = Encode(MissingModel.Get());
    const bool WasDirty = MissingModel.Dirty();
    Check(!MissingModel.ReplaceLoaded(Expected, Error) && Encode(MissingModel.Get()) == Untouched &&
              MissingModel.Dirty() == WasDirty,
          TEXT("Missing model resolver rejects whole load and preserves scene"));
    FString Json;
    Check(FLayoutStorage::Load(Json, Error) && Document.ReplaceLoaded(Json, Error) &&
              Encode(Document.Get()) == Expected,
          TEXT("V3 storage exact roundtrip"));
    ActiveRoomId = Document.Get().Rooms[0].Id;
    Selected.Invalidate();
    Refresh();
    View(0);
    auto Evidence = MakeShared<FJsonObject>();
    Evidence->SetBoolField(TEXT("passed"), Ok);
    Evidence->SetBoolField(TEXT("restart"), Reload);
    Evidence->SetStringField(TEXT("scene"), Encode(Document.Get()));
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (auto S : Checks)
        Rows.Add(MakeShared<FJsonValueString>(S));
    Evidence->SetArrayField(TEXT("checks"), Rows);
    FString Out;
    FJsonSerializer::Serialize(Evidence, TJsonWriterFactory<>::Create(&Out));
    FFileHelper::SaveStringToFile(Out,
                                  *(Root / (Reload ? TEXT("expansion-restart.json") : TEXT("expansion-runtime.json"))),
                                  FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    UE_LOG(LogTemp, Display, TEXT("YOHAKU_EXPANSION %s %s"), Ok ? TEXT("PASS") : TEXT("FAIL"), *Error);
    if (FParse::Param(FCommandLine::Get(),TEXT("YohakuQualityCloseup")))
    {
        CameraTarget=FVector(250,220,43); OrbitYaw=-65; OrbitPitch=10; Distance=235;
        UpdateCamera();
    }
    FTimerHandle Shot;
    GetWorldTimerManager().SetTimer(
        Shot,
        FTimerDelegate::CreateWeakLambda(
            this,
            [this, Root, Reload]() {
                FScreenshotRequest::RequestScreenshot(
                    Root / (Reload ? TEXT("expansion-restart.png") : TEXT("expansion.png")), true, false);
                FTimerHandle Quit;
                GetWorldTimerManager().SetTimer(
                    Quit,
                    FTimerDelegate::CreateWeakLambda(
                        this, [this]() { UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false); }),
                    3, false);
            }),
        12, false);
}
