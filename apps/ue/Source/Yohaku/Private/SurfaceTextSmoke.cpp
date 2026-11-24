#include "RoomController.h"
#include "SceneProjection.h"
#include "FurnitureSupport.h"
#include "TextModels.h"
#include "LayoutStorage.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/MeshComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TimerManager.h"
#include "UnrealClient.h"
void ARoomController::RunSurfaceTextSmokeTest()
{
    using namespace Yohaku;
    FString Root, Fixture;
    if (!FParse::Value(FCommandLine::Get(),TEXT("YohakuLayoutRoot="),Root) ||
        !FParse::Value(FCommandLine::Get(),TEXT("YohakuTextFixtureRoot="),Fixture)) return;
    bool Passed=true; TArray<TSharedPtr<FJsonValue>> Checks;
    auto Check=[&](bool Ok,const TCHAR *Label) { Passed &= Ok; Checks.Add(MakeShared<FJsonValueString>(FString(Ok?TEXT("PASS "):TEXT("FAIL "))+Label)); };
    const bool Reload=FParse::Param(FCommandLine::Get(),TEXT("YohakuSurfaceTextReload"));
    const bool V2=FParse::Param(FCommandLine::Get(),TEXT("YohakuSurfaceTextV2"));
    FString Error;
    if (Reload)
    {
        FString Json; Check(FLayoutStorage::Load(Json,Error) && Document.ReplaceLoaded(Json,Error),TEXT("Fresh process loads v6 scene and text assets"));
        Refresh();
        bool Elevated=false, Rendered=true;
        for (const auto &I:Document.Get().Items)
        {
            auto *Actor=Projection->Find(I.Id); Rendered &= Actor && Actor->Parts.Num()>0 && FMath::Abs(Actor->GetActorLocation().Z-I.BaseHeight/10)<.001;
            Elevated |= I.BaseHeight>0;
        }
        Check(Rendered && Elevated,TEXT("Restart restores model primitives and elevated television"));
        Check(Encode(Document.Get())==Json,TEXT("Restart preserves exact scene serialization"));
    }
    else
    {
        Document=FDocument(); ActiveRoomId=Document.Get().Rooms[0].Id; SetRoom(V2 ? 18000 : 12000,9000,3000);
        int32 Index=0;
        const TArray<FString> Names=V2 ? TArray<FString>{TEXT("fridge"),TEXT("tv"),TEXT("roundtable"),TEXT("chair"),TEXT("sofa"),TEXT("cabinet")} :
            TArray<FString>{TEXT("fridge"),TEXT("washer"),TEXT("roundtable"),TEXT("shelf"),TEXT("compound")};
        for (const auto &Name:Names)
        {
            FAsset A; const bool Imported=FTextModels::Publish(Fixture/Name/TEXT("recipe.json"),A,Error);
            Check(Imported,TEXT("Real local AI recipe publishes")); if (!Imported) continue;
            PlaceTextAsset(A); Preview.X=1800+Index*(V2 ? 2600 : 2100); Preview.Z=2500; Preview.Yaw=0;
            Check(DropFurniture(),TEXT("Open-category AI furniture places"));
            const auto *I=SelectedItem(); auto *Actor=I?Projection->Find(I->Id):nullptr;
            Check(Actor && Actor->Parts.Num()==A.Parts.Num(),TEXT("All generated primitives render"));
            if (FString(Name)==TEXT("shelf")) Check(A.Size.X==800 && A.Size.Z==1200,TEXT("Explicit natural-language dimensions preserved"));
            if (FString(Name)==TEXT("roundtable") || FString(Name)==TEXT("compound"))
            {
                bool Round=false; for (auto Part:A.TextParts) Round |= Part.Shape==TEXT("cylinder");
                Check(Round,TEXT("Explicit round top has cylinder geometry"));
            }
            ++Index;
        }
        const auto *Cab=ModelLibrary.FindByPredicate([](const auto &A) { return A.Size.X>=650 && A.Size.Y>=250 && A.Size.Z>=350 && A.Size.Z<1800 &&
            (A.Name.Contains(TEXT("AV")) || A.Name.Contains(TEXT("USM")) || A.Name.Contains(TEXT("Side")) || A.Name.Contains(TEXT("SALA"))); });
        Check(Cab!=nullptr,TEXT("Photo-generated cabinet available"));
        if (Cab)
        {
            const auto Cabinet=*Cab;
            PlaceStudyAsset(Cabinet); Preview.X=5000; Preview.Z=6500; Preview.Yaw=0;
            Check(DropFurniture(),TEXT("Photo-generated cabinet placed")); const FItem Support=*SelectedItem();
            FurniturePrompt=TEXT("50インチのテレビ"); PrepareLegacyTextFurniture(); Preview.X=Support.X; Preview.Z=Support.Z; Preview.Yaw=0; Preview.BaseHeight=Cabinet.Size.Z;
            Check(DropFurniture(),TEXT("Television placed on photo cabinet top")); const auto Upper=*SelectedItem();
            auto *Actor=Projection->Find(Upper.Id);
            Check(Actor && FMath::Abs(Actor->GetActorLocation().Z-Cabinet.Size.Z/10)<.001,TEXT("Rendered elevation equals cabinet top"));
            Check(FurnitureSupports(Document.Get(),Support,Upper,*Document.Get().Asset(Upper.AssetId)),TEXT("Stand fits cabinet despite screen overhang"));
            const auto Before=Document.Get(); const auto History=Document.UndoCount();
            FEdit Move; Move.Type=EEditType::Move; Move.Target=Support.Id; Move.Item=Support; Move.Item.X+=2500;
            Check(!Execute(Move) && Document.Get()==Before && Document.UndoCount()==History,TEXT("Support move rejected atomically"));
            Move.Type=EEditType::Remove;
            Check(!Execute(Move) && Document.Get()==Before,TEXT("Support removal rejected"));
            Check(BeginFurnitureMove(Upper.Id),TEXT("Elevated item can be held")); Preview.BaseHeight+=100; Cancel();
            Check(Document.Get()==Before,TEXT("Cancel elevated preview retains original pose"));
        }
        // Reproduce the reported dimensions and the 39 mm offset from the floor grid.
        FurniturePrompt = TEXT("ローテーブル 140×42×48cm");
        PrepareLegacyTextFurniture();
        Preview.X = 1800; Preview.Z = 4439; Preview.Yaw = 0;
        Check(DropFurniture(), TEXT("1400 x 420 mm support sits off the floor grid"));
        FurniturePrompt = TEXT("テレビ 124×35×78cm");
        PrepareLegacyTextFurniture();
        Preview.X = 1800; Preview.Z = 3700; Preview.Yaw = 0;
        const FGuid TVId = Preview.Id;
        Check(DropFurniture() && BeginFurnitureMove(TVId), TEXT("350 mm deep TV can be picked up from the floor"));
        bSnap = true;
        GrabOffset = {0, 150};
        UpdateFurniturePose({1800, 3625}, 0, FString());
        Check(Preview.Z == 3800, TEXT("Floor grid and grab offset still apply"));
        FVector2D Hit;
        double Top = 0;
        FString TabletopName;
        Check(PickFurnitureTop(Document.Get(), Preview, {1800, 4439, 2000}, {0, 0, -1}, Hit, Top, TabletopName) && Top == 480,
              TEXT("Pointer ray hits the tabletop"));
        UpdateFurniturePose(Hit + FVector2D(0, -40), Top, TabletopName);
        Check(!DropFurniture(), TEXT("Placement rejects a stand overhanging the tabletop"));
        UpdateFurniturePose(Hit, Top, TabletopName);
        Check(Preview.Z == 4439 && DropFurniture() && SelectedItem() && SelectedItem()->BaseHeight == 480,
              TEXT("Moving TV lands on off-grid tabletop with floor snapping enabled"));
        const auto BeforeWalk=Document.Get(); const auto FOV=ViewCamera->GetCameraComponent()->FieldOfView;
        EnterWalk(); Check(bWalking && !bShowMouseCursor,TEXT("FPS mouse capture active"));
        const auto Sensitivity=MouseSensitivity; const bool IX=bInvertMouseX,IY=bInvertMouseY;
        SetMouseSettings(.2,false,false); const auto Yaw=WalkYaw,Pitch=WalkPitch; ApplyWalkLook(10,5);
        Check(FMath::Abs(WalkYaw-Yaw-2)<.001 && FMath::Abs(WalkPitch-Pitch-1)<.001,TEXT("Mouse movement applies configured sensitivity"));
        SetMouseSettings(.2,true,true); ApplyWalkLook(10,5);
        Check(FMath::Abs(WalkYaw-Yaw)<.001 && FMath::Abs(WalkPitch-Pitch)<.001,TEXT("Both inversion settings reverse mouse axes"));
        ToggleSettings(); Check(bShowSettings && bShowMouseCursor,TEXT("FPS settings pause capture"));
        ToggleSettings(); Check(!bShowSettings && !bShowMouseCursor,TEXT("Settings close resumes capture"));
        Projection->SetFirstPerson(true); bool Ceiling=Projection->CeilingMeshes.Num()==Document.Get().Rooms.Num();
        for (auto Mesh:Projection->CeilingMeshes) Ceiling &= Mesh && Mesh->IsVisible();
        Check(Ceiling,TEXT("Ceiling visible in first-person mode"));
        ExitWalk(); SetMouseSettings(Sensitivity,IX,IY); Projection->SetFirstPerson(false);
        Check(ViewCamera->GetCameraComponent()->FieldOfView==FOV && Document.Get()==BeforeWalk,TEXT("FPS exit preserves camera and layout"));
        Save(); Check(!Document.Dirty(),TEXT("V6 scene with text models and elevated TV saves"));
    }
    ClearSelection(); Refresh(); View(0);
    auto Evidence=MakeShared<FJsonObject>(); Evidence->SetBoolField(TEXT("passed"),Passed); Evidence->SetArrayField(TEXT("checks"),Checks);
    Evidence->SetStringField(TEXT("scene"),Encode(Document.Get())); FString Json;
    FJsonSerializer::Serialize(Evidence,TJsonWriterFactory<>::Create(&Json));
    FFileHelper::SaveStringToFile(Json,*(Root/(Reload?TEXT("reload.json"):TEXT("runtime.json"))));
    FTimerHandle Shot; GetWorldTimerManager().SetTimer(Shot,FTimerDelegate::CreateWeakLambda(this,[this,Root]() {
        FScreenshotRequest::RequestScreenshot(Root/TEXT("models.png"),true,false);
        FTimerHandle Quit; GetWorldTimerManager().SetTimer(Quit,FTimerDelegate::CreateWeakLambda(this,[this]() {
            UKismetSystemLibrary::QuitGame(this,this,EQuitPreference::Quit,false);
        }),3,false);
    }),6,false);
}
