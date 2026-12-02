#include "RoomController.h"
#include "ArrangementChoices.h"
#include "ArrangementTaste.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Engine/Light.h"
#include "Components/LightComponent.h"
#include "Camera/CameraActor.h"
#include "Components/BoxComponent.h"
#include "Components/MeshComponent.h"
#include "TextFurniture.h"
#include "TextModels.h"
#include "WalkNavigation.h"
#include "RoomEditorWidget.h"
#include "Camera/PlayerCameraManager.h"
#include "InputKeyEventArgs.h"
#include "LayoutStorage.h"
#include "LocalModels.h"
#include "ProductResearch.h"
#include "SceneProjection.h"
#include "RoomEditorStyle.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TimerManager.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"
#include "Components/PrimitiveComponent.h"

void ARoomController::RunInteractionSmokeTest()
{
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root))
        return;
    using namespace Yohaku;
    TArray<TSharedPtr<FJsonValue>> Checks;
    bool Passed = true;
    auto Check = [&](bool Ok, const TCHAR *Label) {
        Passed &= Ok;
        Checks.Add(MakeShared<FJsonValueString>(FString(Ok ? TEXT("PASS ") : TEXT("FAIL ")) + Label));
    };
    auto Key = [&](FKey K, EInputEvent Event = IE_Pressed) {
        InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, 1.f));
    };
    const auto CameraDocument = Document.Get();
    bool CameraFit = true;
    int32 VW = 0, VH = 0;
    GetViewportSize(VW, VH);
    for (int32 Mode : {0, 1})
    {
        View(Mode);
        PlayerCameraManager->UpdateCamera(0);
        const auto Canvas = Widget->CameraCanvasRect();
        for (const auto &R : Document.Get().Rooms)
            for (auto V : R.Polygon)
                for (double Z : {0., R.Height / 10})
                {
                    FVector2D Pixel;
                    CameraFit &= ProjectWorldLocationToScreen(FVector(V.X / 10, V.Y / 10, Z), Pixel) &&
                                 Canvas.IsInside(FVector2D(Pixel.X / VW, Pixel.Y / VH));
                }
    }
    Check(CameraFit, TEXT("Overview and top view fit room corners above dock"));
    Check(Document.Get() == CameraDocument, TEXT("Camera framing preserves document"));
    const FVector BeforeWalkLocation = ViewCamera->GetActorLocation();
    const FRotator BeforeWalkRotation = ViewCamera->GetActorRotation();
    const double PreviousHeight = PersonHeightCm;
    for (double Height : {80., 170., 220.})
    {
        SetPersonHeight(Height); EnterWalk();
        Check(bWalking && FMath::Abs(ViewCamera->GetActorLocation().Z - Height * .93) < .001, TEXT("Walk eye elevation follows configured height"));
        ExitWalk();
    }
    {
        // Unlit rooms: a dim working light in the edit views, none while walking.
        EnterWalk(); Projection->SetFirstPerson(bWalking); // what the next frame applies
        bool HiddenWhileWalking = !Projection->WorkingLights().IsEmpty();
        for (auto L : Projection->WorkingLights()) HiddenWhileWalking &= L && !L->GetLightComponent()->IsVisible();
        ExitWalk(); Projection->SetFirstPerson(bWalking);
        bool ShownWhileEditing = !Projection->WorkingLights().IsEmpty();
        for (auto L : Projection->WorkingLights()) ShownWhileEditing &= L && L->GetLightComponent()->IsVisible();
        Check(HiddenWhileWalking && ShownWhileEditing, TEXT("Working light only in the edit views"));
    }
    SetPersonHeight(170); SetPersonHeight(-10);
    Check(PersonHeightCm == 170, TEXT("Invalid height preserves setting"));
    EnterWalk();
    const double SavedSensitivity = MouseSensitivity; const bool SavedInvertX = bInvertMouseX, SavedInvertY = bInvertMouseY;
    SetMouseSettings(.4,true,true);
    Check(MouseSensitivity==.4 && bInvertMouseX && bInvertMouseY,TEXT("FPS sensitivity and inversion settings apply"));
    SetMouseSettings(-1,false,false);
    Check(MouseSensitivity==.4 && bInvertMouseX && bInvertMouseY,TEXT("Invalid sensitivity preserves settings"));
    Check(!bShowMouseCursor,TEXT("FPS hides cursor and captures mouse"));
    Projection->SetFirstPerson(true);
    bool CeilingsVisible=Projection->CeilingMeshes.Num()==Document.Get().Rooms.Num();
    for (auto Mesh : Projection->CeilingMeshes) CeilingsVisible &= Mesh && Mesh->IsVisible();
    Check(CeilingsVisible,TEXT("First-person ceiling for every room"));
    ToggleSettings(); Check(bShowSettings && bShowMouseCursor && WalkKeys.IsEmpty(),TEXT("Settings release mouse and stop walking"));
    ToggleSettings(); Check(!bShowSettings && !bShowMouseCursor,TEXT("Closing settings resumes FPS capture"));
    SetMouseSettings(SavedSensitivity,SavedInvertX,SavedInvertY);
    Check(bWalking && Yohaku::CanWalk(Document.Get(), WalkPosition, 1700), TEXT("Walk starts at a free floor position"));
    Key(EKeys::W); Check(WalkKeys.Contains(EKeys::W), TEXT("Walk input routed to navigation"));
    Key(EKeys::W, IE_Released); Check(WalkKeys.IsEmpty(), TEXT("Key release clears movement"));
    Key(EKeys::Delete); Check(Document.Get() == CameraDocument, TEXT("Walk suppresses editing shortcuts"));
    Key(EKeys::Tab); Check(bHideInterface && bWalking, TEXT("Tab hides the interface while walking"));
    Key(EKeys::W); Check(WalkKeys.Contains(EKeys::W), TEXT("Walking still moves with the interface hidden"));
    Key(EKeys::W, IE_Released); Key(EKeys::Tab);
    Check(!bHideInterface && bWalking && Document.Get() == CameraDocument, TEXT("Tab brings the interface back and keeps walking"));
    Key(EKeys::Escape);
    Check(!bWalking && WalkKeys.IsEmpty() && ViewCamera->GetActorLocation().Equals(BeforeWalkLocation) &&
          ViewCamera->GetActorRotation().Equals(BeforeWalkRotation), TEXT("Escape restores exact editor camera"));
    Check(Document.Get() == CameraDocument, TEXT("Walk and height preserve layout document"));
    {
        const double SavedDoorWidth = DoorWidth;
        SetDoorWidth(900); SetTool(ERoomTool::PlaceDoor);
        Check(OpeningWidth == 900 && OpeningDraft.IsSet(), TEXT("New doors use the chosen width"));
        SetDoorWidth(5000); SetDoorWidth(100);
        Check(DoorWidth == 900 && OpeningWidth == 900, TEXT("Out-of-range door widths are ignored"));
        Cancel(); SetTool(ERoomTool::Select); SetDoorWidth(SavedDoorWidth);
        Check(Document.Get() == CameraDocument, TEXT("Choosing a door width changes no layout"));
        // Door styles carry into the held door; each keeps its own width; the entrance height applies.
        const double SavedEntrance = EntranceHeight;
        SetDoorType(Yohaku::EDoorType::Closet);
        Check(OpeningDraft.IsSet() && OpeningDraft->DoorType == Yohaku::EDoorType::Closet && OpeningWidth == DoorWidths[2],
              TEXT("Closet door style uses its own width"));
        SetDoorType(Yohaku::EDoorType::Entrance); SetEntranceHeight(2300);
        Check(OpeningDraft->DoorType == Yohaku::EDoorType::Entrance && OpeningHeight == 2300, TEXT("Entrance door height applies"));
        SetEntranceHeight(2600);
        Check(EntranceHeight == 2300, TEXT("Out-of-range entrance height ignored"));
        SetEntranceHeight(SavedEntrance);
        SetWindowType(Yohaku::EWindowType::Casement); SetWindowWidth(1200);
        Check(OpeningWidth == 1200 && OpeningDraft->DoorType == Yohaku::EDoorType::Hinged, TEXT("Window width applies to the held window"));
        SetWindowWidth(0);
        Check(OpeningWidth == Yohaku::WindowDefaults(Yohaku::EWindowType::Casement).Width, TEXT("Standard window width restored"));
        Cancel(); SetDoorType(Yohaku::EDoorType::Hinged); Cancel(); SetTool(ERoomTool::Select);
        Check(Document.Get() == CameraDocument, TEXT("Choosing door styles changes no layout"));
    }
    Key(EKeys::Tab); Check(bHideInterface, TEXT("Tab hides the interface in the editor"));
    Key(EKeys::Escape); Check(!bHideInterface && Document.Get() == CameraDocument, TEXT("Escape restores a hidden interface"));
    SetPersonHeight(PreviousHeight);
    FurniturePrompt = TEXT("60cm×60cmくらいのローテーブル");
    const auto BeforeText = Document.Get(); const int32 TextHistory = Document.UndoCount();
    PrepareLegacyTextFurniture();
    Check(Tool == ERoomTool::Place && PreviewAsset() && PreviewAsset()->Size == FVector(600, 600, 350), TEXT("Text furniture prepares dimensioned preview"));
    Check(Document.Get() == BeforeText && Document.UndoCount() == TextHistory, TEXT("Text preview preserves document/history"));
    Cancel(); Check(Document.Get() == BeforeText, TEXT("Text cancel creates no asset"));
    for (const auto *Prompt : {TEXT("50インチのテレビ"), TEXT("60cm×60cmくらいのローテーブル")})
    {
        FurniturePrompt = Prompt; PrepareLegacyTextFurniture(); Preview.X = 1500; Preview.Z = 1500;
        const auto Asset = *PreviewAsset();
        Check(DropFurniture(), TEXT("Procedural furniture places"));
        const auto *Item = SelectedItem(); auto *Actor = Item ? Projection->Find(Item->Id) : nullptr;
        Check(Actor && Actor->Parts.Num() >= 3 && Actor->PickBounds->GetUnscaledBoxExtent().Equals(Asset.Size / 20), TEXT("Procedural geometry and bounds rendered"));
        Yohaku::FScene Reloaded; FString ParseError;
        Check(Yohaku::Decode(Yohaku::Encode(Document.Get()), Reloaded, ParseError) && Reloaded.Asset(Asset.Id) && Reloaded.Asset(Asset.Id)->Parts == Asset.Parts, TEXT("Procedural asset geometry reloads from scene"));
        Undo(); Check(Document.Get() == BeforeText, TEXT("One undo removes text asset and placement"));
    }
    FurniturePrompt = TEXT("600インチのテレビ"); PrepareLegacyTextFurniture();
    Check(Document.Get() == BeforeText && !HoldingFurniture(), TEXT("Invalid text creates nothing"));
    Cancel();
    {
        const FString Recipe = TEXT(R"({"format":"yohaku-text-geometry","version":2,"prompt":"chair","generator":"Qwen3-VL-4B / assembly-v2","specifiedAxes":[],"recipe":{"supported":true,"name":"chair","note":"estimated","sizeMm":[500,500,800],"parts":[{"shape":"roundedbox","material":"wood","role":"seat","rotation":[0,0,0],"center":[0.62,0.44,0.55],"size":[0.72,0.8,0.1]},{"shape":"box","material":"wood","role":"leg","rotation":[0,0,0],"center":[0.5,0.5,0.25],"size":[0.1,0.1,0.5]}]}})");
        FEdit Add;
        FString Error;
        Add.Type = EEditType::Add;
        if (FTextModels::DecodeRecipe(Recipe, Add.Asset, Error))
        {
            Add.Asset.Id = TEXT("text-v2-seating-smoke-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
            Add.Asset.ManifestHash = TEXT("seating-smoke-fixture");
            Add.Item.AssetId = Add.Asset.Id;
            Add.Item.RoomId = ActiveRoomId;
            Add.Item.X = Add.Item.Z = 2000;
            Add.Item.Yaw = UE_DOUBLE_PI / 2;
            const bool Added = Document.Commit(Add, Error);
            Check(Added, TEXT("Generated chair fixture places"));
            if (Added)
            {
                Refresh();
                Selected = Add.Item.Id;
                Check(SelectedSeatProfile().OffsetCm.Equals(FVector(6, -3, 48), .01),
                      TEXT("Generated chair uses the named seat part"));
                const double SavedHeight = PersonHeightCm;
                SetPersonHeight(170);
                EnterWalkAt({1080, 2000}, 0);
                WalkPitch = -40;
                if (bWalking) UpdateCamera();
                Key(EKeys::E);
                TickWalk(.6f);
                Check(WalkSeat.IsSet() && WalkSeat->ItemId == Add.Item.Id &&
                          ViewCamera->GetActorLocation().Equals(FVector(197, 194, 121.1), .01) &&
                          FMath::IsNearlyEqual(FRotator::NormalizeAxis(WalkYaw), 180.),
                      TEXT("E sits on the generated chair at its rotated seat point"));
                ExitWalk();
                SetPersonHeight(SavedHeight);
                Undo();
            }
        }
        else
            Check(false, TEXT("Generated chair fixture decodes"));
    }
    StartPlacement(EVariant::Brown);
    const auto Empty = Document.Get();
    const int32 InitialHistory = Document.UndoCount();
    RotateFurniture(45);
    RotateFurniture(-45);
    Check(Document.Get() == Empty && Document.UndoCount() == InitialHistory,
          TEXT("New preview rotation preserves document and history"));
    Cancel();
    Check(Document.Get() == Empty && !HoldingFurniture(), TEXT("Cancel new placement creates nothing"));
    StartPlacement(EVariant::Brown);
    Preview.X = 2400;
    Preview.Z = 2000;
    Check(DropFurniture(), TEXT("Click-style drop creates item"));
    const FGuid Id = Selected;
    const Yohaku::FScene Original = Document.Get();
    {
        const FString AssetId = SelectedItem()->AssetId;
        const TCHAR *Section = TEXT("Yohaku.Seating");
        FString PreviousProfile;
        const bool HadProfile = GConfig->GetString(Section, *AssetId, PreviousProfile, GGameUserSettingsIni);
        ResetSelectedSeatProfile();
        const FSeatProfile Automatic = SelectedSeatProfile();
        Check(Automatic.OffsetCm.Equals(FVector(0, 8.5, 41)), TEXT("Built-in sofa uses cushion position and height"));
        const FSeatProfile Manual{{8, 5, 48}, 15};
        SetSelectedSeatProfile(Manual);
        Check(SelectedSeatProfile().OffsetCm.Equals(Manual.OffsetCm) &&
                  SelectedSeatProfile().FacingCorrection == Manual.FacingCorrection, TEXT("Seat model override reads back"));
        SetSelectedSeatProfile({{0, 0, -2}, 0});
        Check(SelectedSeatProfile().OffsetCm.Equals(Manual.OffsetCm), TEXT("Invalid seat height preserves model override"));
        SetSelectedSeatEnabled(false);
        Check(SelectedSeatProfile().OffsetCm.Z == 0, TEXT("Seating can be disabled for a model"));
        SetSelectedSeatProfile(Manual);
        const double SavedHeight = PersonHeightCm;
        SetPersonHeight(170);
        const FVector2D StandAt(2400, 1050);
        const FVector EditCamera = ViewCamera->GetActorLocation();
        const int32 UndoCount = Document.UndoCount();
        Check(EnterWalkAt(StandAt, 90), TEXT("Walk starts in front of sofa"));
        Key(EKeys::E);
        Check(!WalkSeat.IsSet(), TEXT("Looking above the sofa does not sit"));
        WalkPitch = -40;
        UpdateCamera();
        const FVector StandingCamera = ViewCamera->GetActorLocation();
        const FRotator StandingRotation = ViewCamera->GetActorRotation();
        Key(EKeys::E);
        Check(WalkSeatMotion.IsSet() && ViewCamera->GetActorLocation().Equals(StandingCamera) &&
                  ViewCamera->GetActorRotation().Equals(StandingRotation),
              TEXT("Sitting starts from the standing camera"));
        TickWalk(.275f);
        const FVector MidSeat = ViewCamera->GetActorLocation();
        Check(WalkSeatMotion.IsSet() && MidSeat.Z < StandingCamera.Z && MidSeat.Z > 121.1 &&
                  MidSeat.Y > StandingCamera.Y && MidSeat.Y < 195.,
              TEXT("Sitting lowers and moves the camera before reaching the cushion"));
        Key(EKeys::E);
        Check(WalkSeat.IsSet() && WalkSeatMotion.IsSet(), TEXT("Repeated E does not interrupt sitting"));
        TickWalk(.3f);
        Check(WalkSeat.IsSet() && WalkSeat->ItemId == Id && WalkSeatHint().Contains(TEXT("立つ")) &&
                  !WalkSeatMotion.IsSet() &&
                  ViewCamera->GetActorLocation().Equals(FVector(232, 195, 121.1), .01) &&
                  FMath::IsNearlyEqual(FRotator::NormalizeAxis(WalkYaw), -75., .01),
              TEXT("E sits at the configured point facing the sofa front"));
        const FVector SeatedCamera = ViewCamera->GetActorLocation();
        Key(EKeys::W);
        ApplyWalkLook(20, 0);
        UpdateCamera();
        Check(WalkKeys.IsEmpty() && ViewCamera->GetActorLocation().Equals(SeatedCamera) &&
                  !FMath::IsNearlyEqual(FRotator::NormalizeAxis(WalkYaw), -75., .01),
              TEXT("Seated player can look around without walking"));
        WalkPosition = {-100000, -100000};
        Key(EKeys::E);
        Check(WalkSeat.IsSet() && !WalkSeatMotion.IsSet() && ViewCamera->GetActorLocation().Equals(SeatedCamera),
              TEXT("Standing stays seated when the destination is blocked"));
        WalkPosition = StandAt;
        const double SeatedPitch = ViewCamera->GetActorRotation().Pitch;
        Key(EKeys::E);
        Check(!WalkSeat.IsSet() && WalkSeatMotion.IsSet() && WalkSeatMotion->bStandingUp &&
                  ViewCamera->GetActorLocation().Equals(SeatedCamera),
              TEXT("Standing starts at the current seated camera"));
        Key(EKeys::W);
        Key(EKeys::E);
        TickWalk(.18f);
        Check(WalkSeatMotion.IsSet() && WalkKeys.IsEmpty() && ViewCamera->GetActorLocation().Y < SeatedCamera.Y &&
                  ViewCamera->GetActorLocation().Z < 135. && ViewCamera->GetActorRotation().Pitch < SeatedPitch,
              TEXT("Standing leans toward the exit before rising and defers movement"));
        TickWalk(.2f);
        Check(WalkSeatMotion.IsSet() && ViewCamera->GetActorLocation().Z > SeatedCamera.Z &&
                  ViewCamera->GetActorLocation().Z < 158.1,
              TEXT("Standing raises the viewpoint continuously"));
        TickWalk(.32f);
        Check(!WalkSeatMotion.IsSet() && ViewCamera->GetActorLocation().Equals(FVector(240, 105, 158.1), .01),
              TEXT("Standing finishes at the original walking point"));
        Key(EKeys::W);
        Check(WalkKeys.Contains(EKeys::W), TEXT("Walking input resumes after standing"));
        WalkKeys.Reset();
        WalkYaw = 90;
        WalkPitch = -40;
        UpdateCamera();
        Key(EKeys::E);
        TickWalk(.2f);
        Key(EKeys::Escape);
        Check(!bWalking && !WalkSeat.IsSet() && !WalkSeatMotion.IsSet() && ViewCamera->GetActorLocation().Equals(EditCamera) &&
                  Document.Get() == Original && Document.UndoCount() == UndoCount,
              TEXT("Esc exits seating and restores the edit view without modifying the scene"));
        SetPersonHeight(SavedHeight);
        Selected = Id;
        if (HadProfile) GConfig->SetString(Section, *AssetId, *PreviousProfile, GGameUserSettingsIni);
        else ResetSelectedSeatProfile();
    }
    Document.MarkSaved();
    Selected = Id;
    ToggleSelectedPositionLock();
    Check(IsSelectedPositionLocked() && SelectedItem() && !BeginFurnitureMove(Id) && !HoldingFurniture(),
          TEXT("Locked furniture stays selected without being picked up"));
    ToggleSelectedPositionLock();
    Check(!IsSelectedPositionLocked(), TEXT("Unlock keeps the furniture selected"));
    const int32 History = Document.UndoCount();
    Check(BeginFurnitureMove(Id) && HoldingFurniture(), TEXT("Click picks up existing furniture"));
    const double PickedYaw = Preview.Yaw;
    Key(EKeys::Period);
    Key(EKeys::Comma);
    Check(Preview.Yaw == PickedYaw, TEXT("Period and comma do not rotate"));
    Key(EKeys::R);
    Check(FMath::IsNearlyEqual(Preview.Yaw, PickedYaw - FMath::DegreesToRadians(15.)), TEXT("R turns held furniture 15 degrees"));
    Key(EKeys::LeftShift);
    Key(EKeys::R);
    Key(EKeys::LeftShift, IE_Released);
    Check(FMath::IsNearlyEqual(Preview.Yaw, PickedYaw), TEXT("Shift+R turns it back"));
    Preview.X += 250;
    Check(Document.Get() == Original && !Document.Dirty() && Document.UndoCount() == History,
          TEXT("Held move and rotation are preview only"));
    Key(EKeys::Escape);
    Check(Document.Get() == Original && !Document.Dirty() && !HoldingFurniture(),
          TEXT("Escape restores pose and saved state"));
    BeginFurnitureMove(Id);
    Check(DropFurniture() && Document.UndoCount() == History && !Document.Dirty(),
          TEXT("No-op drop preserves history and dirty state"));
    BeginFurnitureMove(Id);
    Preview.X = 2600;
    Preview.Z = 2400;
    Check(DropFurniture() && Document.UndoCount() == History + 1, TEXT("Moved drop creates exactly one edit"));
    const auto Moved = Document.Get();
    Undo();
    Check(Document.Get() == Original && Document.CanRedo(), TEXT("Undo restores exact original with redo branch"));
    BeginFurnitureMove(Id);
    Preview.X = -50000;
    Check(!DropFurniture() && HoldingFurniture() && Document.Get() == Original && Document.CanRedo() &&
              Document.UndoCount() == History && !Document.Dirty(),
          TEXT("Invalid drop retains held object, scene, redo, history and saved state"));
    Cancel();
    Redo();
    Check(Document.Get() == Moved, TEXT("Redo survives canceled invalid placement"));
    BeginFurnitureMove(Id);
    const double Yaw = Preview.Yaw;
    RightDown();
    RightUp();
    Check(FMath::IsNearlyEqual(Preview.Yaw, Yaw - UE_DOUBLE_PI / 4) && Document.Get() == Moved,
          TEXT("Right click rotates held preview only"));
    Key(EKeys::LeftAlt);
    Check(!SnapFurniture(), TEXT("Alt temporarily bypasses snap"));
    Key(EKeys::LeftAlt, IE_Released);
    Check(SnapFurniture() == bSnap, TEXT("Alt release restores snap preference"));
    FlushPressedKeys();
    Check(!HoldingFurniture() && Document.Get() == Moved, TEXT("Focus loss cancels held preview"));
    OpenProduct();
    for (FKey K :
         {EKeys::R, EKeys::Period, EKeys::Comma, EKeys::Delete, EKeys::LeftMouseButton, EKeys::RightMouseButton})
        Key(K);
    Check(Document.Get() == Moved && !HoldingFurniture(),
          TEXT("Modal input never rotates deletes picks or places in scene"));
    bShowResearch = false;
    StartPlacement(EVariant::BlueGray);
    Preview.X = 1200;
    Preview.Z = 1200;
    Check(DropFurniture(true) && HoldingFurniture() && Document.Get().Items.Num() == 2,
          TEXT("Shift drop commits one instance and retains a fresh preview"));
    Check(Preview.Id != Selected, TEXT("Repeated placement has a new instance ID"));
    Cancel();
    {
        const auto Before = Document.Get();
        ClearSelection();
        Selected = Before.Items[0].Id;
        ToggleFurnitureSelection(Before.Items[1].Id);
        Check(FurnitureSelection.Num() == 2 && FurnitureSelection[0] == Before.Items[0].Id &&
              FurnitureSelection[1] == Before.Items[1].Id,
              TEXT("Ctrl selection adds to a single selection and keeps the first item as reference"));
        ToggleFurnitureSelection(Before.Items[1].Id);
        Check(FurnitureSelection.Num() == 1 && FurnitureSelection[0] == Before.Items[0].Id,
              TEXT("Ctrl selection toggles an already selected item off"));
        ToggleFurnitureSelection(Before.Items[1].Id);
        FlushPressedKeys();
        Check(Tool == ERoomTool::SelectFurnitureSet && FurnitureSelection.Num() == 2,
              TEXT("Opening a Slate menu keeps the furniture selection"));
        AlignFurniture(true, 0);
        const auto &Aligned = Document.Get().Items;
        Check(FMath::IsNearlyEqual(Aligned[0].X, Aligned[1].X) &&
              Aligned[0].Z == Before.Items[0].Z && Aligned[1].Z == Before.Items[1].Z,
              TEXT("Horizontal centre alignment uses the first item and preserves depth"));
        Undo();
        Check(Document.Get() == Before, TEXT("One undo restores the pre-alignment arrangement"));
        SetFurniturePrice(Before.Items[0].Id, TEXT("１２８,０００"));
        Check(Document.Get().Items[0].PriceYen == 128000 && Document.Get().Items[1].PriceYen == -1,
              TEXT("Price entry accepts full-width digits and affects only the specified item"));
        Undo();
    }
    if (!ModelLibrary.IsEmpty())
    {
        const auto Asset = ModelLibrary.Last();
        const auto BeforeAsset = Document.Get();
        const int32 BeforeAssetHistory = Document.UndoCount();
        PlaceStudyAsset(Asset);
        Check(Document.Get() == BeforeAsset && Document.UndoCount() == BeforeAssetHistory,
              TEXT("Generated catalog pick does not register an asset or dirty scene"));
        Cancel();
        Check(Document.Get() == BeforeAsset, TEXT("Cancel generated placement preserves asset set"));
        PlaceStudyAsset(Asset);
        Preview.X = 3500;
        Preview.Z = 1500;
        Check(DropFurniture() && Document.Get().Asset(Asset.Id),
              TEXT("Generated drop attaches asset and item together"));
        Undo();
        Check(Document.Get() == BeforeAsset, TEXT("One undo removes generated item and attached asset"));
    }
    Save();
    FString Json, Error;
    Yohaku::FScene Reload;
    Check(FLayoutStorage::Load(Json, Error) && Decode(Json, Reload, Error) && Reload == Document.Get(),
          TEXT("Save and decode preserve clicked placements"));
    for (bool Strong : {false, true})
        Check(IFileManager::Get().FileExists(
                  *(FPaths::ProjectContentDir() / TEXT("Slate/Fonts/") /
                    (Strong ? TEXT("NotoSansJP-SemiBold.ttf") : TEXT("NotoSansJP-Regular.ttf")))),
              TEXT("Bundled Japanese font present at runtime"));
    const auto SavedDocument = Document;
    Document = FDocument();
    ActiveRoomId = Document.Get().Rooms[0].Id;
    Refresh();
    const auto Bare = Document.Get();
    const int32 BareHistory = Document.UndoCount();
    StartPainting(1, true);
    PaintRoom = ActiveRoomId;
    PaintStart = {0, 0};
    bPaintingCells = true;
    LastBuildPointer.Reset();
    UpdateBuildGesture({750, 750});
    Check(bWallPreviewValid && WallPreview.IsSet() && WallPreview->FloorCells.Num() == 4 && Document.Get() == Bare &&
              Document.UndoCount() == BareHistory,
          TEXT("Floor rectangle previews four cells without document mutation"));
    Cancel();
    Check(Document.Get() == Bare && !WallPreview.IsSet(), TEXT("Escape discards architecture preview"));
    StartPainting(1, true);
    PaintRoom = ActiveRoomId;
    PaintStart = {0, 0};
    bPaintingCells = true;
    LastBuildPointer.Reset();
    UpdateBuildGesture({750, 750});
    CommitBuildGesture();
    Check(Document.Get().FloorCells.Num() == 4 && Document.UndoCount() == BareHistory + 1 &&
              Tool == ERoomTool::PaintSurface,
          TEXT("Floor rectangle commits one edit and retains brush"));
    Undo();
    Check(Document.Get() == Bare, TEXT("Floor gesture undo restores all cells"));
    Key(EKeys::B);
    Check(Tool == ERoomTool::DrawWall, TEXT("B selects line wall tool"));
    BuildStart = {2500, 0};
    bBuildingWall = true;
    bWallRectangle = false;
    LastBuildPointer.Reset();
    UpdateBuildGesture({2500, 4000});
    Check(bWallPreviewValid && WallPreview->Rooms.Num() == 2 && Document.Get() == Bare,
          TEXT("Wall partition preview preserves document"));
    CommitBuildGesture();
    Check(Document.Get().Rooms.Num() == 2 && Tool == ERoomTool::DrawWall,
          TEXT("Wall partition commits and retains wall tool"));
    const auto Partitioned = Document.Get();
    FGuid Seam;
    for (const auto &W : Walls(Partitioned))
        if (W.A.X == 2500 && W.B.X == 2500)
            Seam = W.Id;
    FEdit Erase;
    Erase.Type = EEditType::EraseWall;
    Erase.WallId = Seam;
    Execute(Erase);
    Check(Document.Get().Rooms.Num() == 1 && !Projection->RenderError.Len(),
          TEXT("Shared wall removal merges native floor projection"));
    Undo();
    Check(Document.Get() == Partitioned && !Projection->RenderError.Len(),
          TEXT("Merged room undo restores partition and projection"));
    Redo();
    Check(Document.Get().Rooms.Num() == 1, TEXT("Merged room redo"));
    Undo();
    Undo();
    Check(Document.Get() == Bare, TEXT("Wall partition one undo"));
    FEdit Loose;
    Loose.Type = EEditType::DrawWall;
    Loose.StrokeWall.A = {1000, 3000};
    Loose.StrokeWall.B = {3500, 3000};
    Execute(Loose);
    Projection->Cutaway(FVector(150, 0, 100));
    bool LooseVisible = false;
    TArray<UPrimitiveComponent *> WallComponents;
    Projection->GetComponents(WallComponents);
    for (const auto *Component : WallComponents)
        if (Projection->PickWall(Component) == Loose.StrokeWall.Id)
            LooseVisible |=
                Component->IsVisible() && Component->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block;
    Check(LooseVisible, TEXT("Independent wall remains visible and pickable from either drawing direction"));
    Undo();
    SetTool(ERoomTool::MoveRoom);
    BuildStart = {1234, 1000};
    bBuildingWall = true;
    LastBuildPointer.Reset();
    UpdateBuildGesture({1470, 1000});
    Check(BuildGesture.Delta.IsNearlyZero(), TEXT("Room drag below half-grid stays at origin"));
    UpdateBuildGesture({1600, 1000});
    Check(BuildGesture.Delta.Equals({500, 0}, .01),
          TEXT("Room move cache tracks relative grid crossing from arbitrary grab point"));
    Cancel();
    Check(Document.Get() == Bare, TEXT("Room move preview cancel preserves scene"));
    StartReferencePlacement(EVariant::Brown);
    Preview.X = 2500;
    Preview.Z = 2200;
    Check(HoldingFurniture() && PreviewAsset() && PreviewAsset()->Id == TEXT("study-psf-v4-brown") &&
              PreviewAsset()->Parts.Num() >= 36,
          TEXT("Catalog selects new reference v4 with actual mesh bounds"));
    Check(DropFurniture() && Document.Get().Asset(TEXT("study-psf-v4-brown")),
          TEXT("New reference asset and instance attach together"));
    Check(Projection->Find(Selected) && !Projection->RenderError.Len(),
          TEXT("Native v4 furniture renders without fallback"));
    FColumn C;
    C.X = 1000;
    C.Z = 1000;
    C.RoomId = ActiveRoomId;
    EditColumn(C);
    const auto BeforeColumn = Document.Get();
    PreviewColumn = C;
    PreviewColumn.X += 500;
    SelectedColumn = C.Id;
    bMovingColumn = true;
    Projection->PreviewColumn(PreviewColumn);
    RightDown();
    RightUp();
    Check(Document.Get() == BeforeColumn && PreviewColumn.Yaw != C.Yaw,
          TEXT("Right click rotates held column preview only"));
    Cancel();
    bool ColumnRestored = false;
    TArray<UPrimitiveComponent *> Components;
    Projection->GetComponents(Components);
    for (const auto *Component : Components)
        if (Projection->PickColumn(Component) == C.Id)
            ColumnRestored = Component->GetRelativeLocation().Equals(FVector(C.X / 10, C.Z / 10, C.Height / 20), .01);
    Check(Document.Get() == BeforeColumn && ColumnRestored, TEXT("Column cancel restores native mesh and document"));
    Undo();
    FLight L;
    L.X = 1000;
    L.Z = 3000;
    L.RoomId = ActiveRoomId;
    EditLight(L);
    const auto BeforeLight = Document.Get();
    PreviewLight = L;
    PreviewLight.X += 500;
    SelectedLight = L.Id;
    bMovingLight = true;
    Projection->PreviewLight(PreviewLight);
    Cancel();
    bool LightRestored = false;
    Components.Reset();
    Projection->GetComponents(Components);
    for (const auto *Component : Components)
        if (Projection->PickLight(Component) == L.Id)
            LightRestored =
                Component->GetRelativeLocation().Equals(FVector(L.X / 10, L.Z / 10, L.Height / 10 + 3), .01);
    Check(Document.Get() == BeforeLight && LightRestored, TEXT("Light cancel restores native fixture and document"));
    Undo();
    {
        // Ceiling and pendant fixtures (lathe meshes) must be hit by the cursor trace, or they cannot be selected.
        const FRoom Room = CurrentRoom(); // a copy: each edit replaces the scene
        const FVector2D Mid = (Room.Min() + Room.Max()) / 2;
        int32 Placed = 0, Picked = 0;
        for (const auto Style : {-1, int32(EPendantStyle::Cone), int32(EPendantStyle::Globe)})
        {
            FLight Ceiling;
            Ceiling.RoomId = ActiveRoomId;
            Ceiling.X = FMath::GridSnap(Mid.X + (Style + 1) * 400 - 400, 100.);
            Ceiling.Z = FMath::GridSnap(Mid.Y, 100.);
            Ceiling.Height = Room.Height;
            Ceiling.bCeiling = true;
            Ceiling.bPendant = Style >= 0;
            Ceiling.PendantStyle = Style >= 0 ? EPendantStyle(Style) : EPendantStyle::Cone;
            Ceiling.Diameter = Style == int32(EPendantStyle::Globe) ? 600 : 0;
            EditLight(Ceiling);
            Placed += Document.Get().Lights.ContainsByPredicate([&](const auto &L) { return L.Id == Ceiling.Id; });
            FHitResult Hit;
            const FVector Top(Ceiling.X / 10, Ceiling.Z / 10, Room.Height / 10 + 200), Bottom(Ceiling.X / 10, Ceiling.Z / 10, 1);
            if (GetWorld()->LineTraceSingleByChannel(Hit, Top, Bottom, ECC_Visibility) && Projection->PickLight(Hit.GetComponent()) == Ceiling.Id)
                ++Picked;
        }
        Check(Placed == 3 && Picked == 3, TEXT("Ceiling and pendant lights (incl. resized) are pickable by trace"));
        // A wall switch snaps onto the nearest wall, faces the room and flips the room's lights.
        FLight Switch;
        Switch.bSwitch = true;
        Switch.bArea = false;
        Switch.Height = FLight::SwitchHeight;
        Switch.Pitch = 0;
        Switch.Intensity = 0;
        const bool OnWall = SwitchOnWall(FVector2D(Room.Min().X + 300, Mid.Y), Switch);
        Check(OnWall && FMath::Abs(Switch.X - (Room.Min().X + 56)) < 1 && FMath::Abs(Switch.Z - Mid.Y) < 1 &&
                  FMath::Abs(FMath::Cos(Switch.Yaw) - 1) < .001,
              TEXT("Switch snaps to the west wall facing the room"));
        EditLight(Switch);
        const bool AnyOnBefore = Document.Get().Lights.ContainsByPredicate([&](const auto &L) { return !L.bSwitch && L.RoomId == Switch.RoomId && L.bOn; });
        const bool Toggled = ToggleSwitch(Switch.Id);
        const bool AnyOnAfter = Document.Get().Lights.ContainsByPredicate([&](const auto &L) { return !L.bSwitch && L.RoomId == Switch.RoomId && L.bOn; });
        Check(Toggled && AnyOnBefore != AnyOnAfter, TEXT("Switch flips the room lights"));
        FHitResult SwitchHit;
        const FVector Eye(Switch.X / 10 + 60, Switch.Z / 10, Switch.Height / 10);
        Check(GetWorld()->LineTraceSingleByChannel(SwitchHit, Eye, Eye - FVector(80, 0, 0), ECC_Visibility) &&
                  Projection->PickLight(SwitchHit.GetComponent()) == Switch.Id,
              TEXT("Switch plate is pickable from the room"));
        for (int32 I = 0; I < 5; ++I)
            Undo();
    }
    {
        // ADR-044 section 11 (2-2): おすすめ配置. Button -> three plans -> preview -> decide -> undo; locked furniture never moves; Esc puts
        // the 3D view back. A fixed seed, no furniture profiles (the isolated model root has none), and the rule settings go beside the
        // isolated layouts, never to the user's Preferences folder.
        const FDocument SavedForArrange = Document;
        const FGuid SavedArrangeRoom = ActiveRoomId;
        Document = FDocument();
        ActiveRoomId = Document.Get().Rooms[0].Id;
        ClearSelection();
        const FVector2D Spots[] = {{1200, 1200}, {3000, 1000}, {1400, 2600}, {3200, 2800}};
        FGuid LockedId;
        for (int32 I = 0; I < 4; ++I)
        {
            StartPlacement(I % 2 ? EVariant::BlueGray : EVariant::Brown);
            Preview.X = Spots[I].X;
            Preview.Z = Spots[I].Y;
            Preview.Yaw = I * 0.9;
            DropFurniture();
            if (I == 3) LockedId = Selected;
        }
        Cancel();
        Selected = LockedId;
        ToggleSelectedPositionLock();
        ClearSelection();
        const auto Placed = Document.Get();
        const int32 PlacedHistory = Document.UndoCount();
        const FItem *LockedBefore = Placed.Items.FindByPredicate([&](const FItem &I) { return I.Id == LockedId; });
        Check(Placed.Items.Num() == 4 && LockedBefore && LockedBefore->bPositionLocked, TEXT("Arrangement fixture: four pieces, one locked"));
        ArrangeSeed = 1;
        OpenArrangement();
        Check(ArrangeStage == EArrangeStage::Setup && ArrangeRoomId == Placed.Rooms[0].Id, TEXT("The arrangement button opens the room and mode step on the room with the furniture"));
        RunArrangement();
        Check(ArrangeStage == EArrangeStage::Working, TEXT("Calculating runs off the game thread"));
        Check(WaitForArrangement(60) && ArrangeResult.IsValid() && ArrangeResult->Plans.Num() == 3, TEXT("Calculation gives three plan cards"));
        const FString FirstTotals = ArrangeResult.IsValid() ? FString::Printf(TEXT("%.6f %.6f %.6f"), ArrangeResult->Plans.Num() > 0 ? ArrangeResult->Plans[0].Total : 0.0,
                                                                              ArrangeResult->Plans.Num() > 1 ? ArrangeResult->Plans[1].Total : 0.0,
                                                                              ArrangeResult->Plans.Num() > 2 ? ArrangeResult->Plans[2].Total : 0.0) : FString();
        Check(Document.Get() == Placed && Document.UndoCount() == PlacedHistory, TEXT("Calculating does not change the document"));
        if (ArrangeResult.IsValid() && ArrangeResult->Plans.Num() == 3)
        {
            const FArrangePlan Plan0 = ArrangeResult->Plans[0];
            const FItem *PlanMoved = Plan0.Poses.FindByPredicate([&](const FItem &I) { return I.Id != LockedId; });
            const FItem *PlanOriginal = PlanMoved ? Placed.Items.FindByPredicate([&](const FItem &I) { return I.Id == PlanMoved->Id; }) : nullptr;
            PreviewArrangement(0);
            const auto *Actor = PlanMoved ? Projection->Find(PlanMoved->Id) : nullptr;
            const auto *LockedActor = Projection->Find(LockedId);
            Check(ArrangePreview == 0 && Actor && PlanOriginal && FMath::Abs(Actor->GetActorLocation().X - PlanMoved->X / 10) < .01 && FMath::Abs(Actor->GetActorLocation().Y - PlanMoved->Z / 10) < .01 &&
                      (PlanMoved->X != PlanOriginal->X || PlanMoved->Z != PlanOriginal->Z || PlanMoved->Yaw != PlanOriginal->Yaw),
                  TEXT("Pressing a card shows that plan in 3D"));
            Check(Document.Get() == Placed && Document.UndoCount() == PlacedHistory && !Plan0.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == LockedId; }),
                  TEXT("The preview leaves the document alone and the locked piece is not in the plan"));
            Check(LockedActor && FMath::Abs(LockedActor->GetActorLocation().X - LockedBefore->X / 10) < .001 && FMath::Abs(LockedActor->GetActorLocation().Y - LockedBefore->Z / 10) < .001,
                  TEXT("The locked piece does not move by a millimetre in the preview"));
            PreviewArrangement(1);
            Check(ArrangePreview == 1 && Projection->Find(PlanMoved->Id) && ArrangeResult->Plans[1].Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == PlanMoved->Id; }), TEXT("Another card switches the preview"));
            ShowArrangeBreakdown(0);
            const FArrangePlan &Shown = ArrangeResult->Plans[0];
            double Sum = 0;
            for (const FRuleScore &S : Shown.Breakdown) Sum += S.Points;
            Check(ArrangeBreakdown == 0 && Shown.Breakdown.Num() == 31 && FMath::Abs(Sum - Shown.Total) < 1e-6, TEXT("The breakdown lists all 31 rules and adds up to the card's score"));
            OpenArrangeRules(TEXT("tidiness"));
            Check(bShowArrangeRules && ArrangeRuleFocus == TEXT("tidiness"), TEXT("A breakdown row opens the rule settings at that rule"));
            Key(EKeys::Escape);
            Check(!bShowArrangeRules && ArrangeBreakdown == 0 && ArrangeStage == EArrangeStage::Plans, TEXT("Esc closes the rule settings first"));
            Key(EKeys::Escape);
            Check(ArrangeBreakdown == -2 && ArrangeStage == EArrangeStage::Plans, TEXT("Esc then closes the breakdown"));
            PreviewArrangement(0);
            Key(EKeys::Escape);
            const auto *BackActor = Projection->Find(PlanMoved->Id);
            Check(ArrangeStage == EArrangeStage::Closed && Document.Get() == Placed && BackActor && FMath::Abs(BackActor->GetActorLocation().X - PlanOriginal->X / 10) < .01 &&
                      FMath::Abs(BackActor->GetActorLocation().Y - PlanOriginal->Z / 10) < .01,
                  TEXT("Esc puts the 3D view back and changes nothing"));
        }
        // decide: one edit, locked piece untouched, one undo returns everything
        OpenArrangement();
        RunArrangement();
        const bool bAgain = WaitForArrangement(60);
        Check(bAgain && ArrangeResult.IsValid() && ArrangeResult->Plans.Num() == 3 &&
                  FirstTotals == FString::Printf(TEXT("%.6f %.6f %.6f"), ArrangeResult->Plans[0].Total, ArrangeResult->Plans[1].Total, ArrangeResult->Plans[2].Total),
              TEXT("The same layout and seed give the same plans"));
        if (bAgain && ArrangeResult.IsValid() && ArrangeResult->Plans.Num() == 3)
        {
            const FArrangePlan Chosen = ArrangeResult->Plans[0];
            PreviewArrangement(0);
            const bool bApplied = ApplyArrangement(0);
            const FItem *LockedAfter = Document.Get().Items.FindByPredicate([&](const FItem &I) { return I.Id == LockedId; });
            bool bPosesMatch = true;
            for (const FItem &P : Chosen.Poses)
            {
                const FItem *Now = Document.Get().Items.FindByPredicate([&](const FItem &I) { return I.Id == P.Id; });
                bPosesMatch &= Now && Now->X == P.X && Now->Z == P.Z && Now->Yaw == P.Yaw;
            }
            Check(bApplied && ArrangeStage == EArrangeStage::Closed && Document.UndoCount() == PlacedHistory + 1 && bPosesMatch, TEXT("\"この案にする\" applies the plan as exactly one edit"));
            Check(LockedAfter && LockedAfter->X == LockedBefore->X && LockedAfter->Z == LockedBefore->Z && LockedAfter->Yaw == LockedBefore->Yaw && LockedAfter->bPositionLocked,
                  TEXT("The locked piece is exactly where it was after deciding"));
            Undo();
            Check(Document.Get() == Placed && Document.UndoCount() == PlacedHistory, TEXT("One undo brings back the whole layout"));
        }
        // the layout changing while plans are shown or being made drops them
        OpenArrangement();
        RunArrangement();
        FEdit Nudge;
        Nudge.Type = EEditType::ArrangeFurniture;
        FItem Small = Document.Get().Items[0];
        Small.X += 100;
        Nudge.FurniturePoses = {Small};
        FString NudgeError;
        const bool bNudged = Document.Commit(Nudge, NudgeError);
        Check(bNudged && !WaitForArrangement(60) && ArrangeStage == EArrangeStage::Failed && !ArrangeMessage.IsEmpty(), TEXT("A result for a layout that changed meanwhile is dropped"));
        Undo();
        RunArrangement();
        WaitForArrangement(60);
        PreviewArrangement(0);
        Nudge.FurniturePoses = {Document.Get().Items[0]};
        Nudge.FurniturePoses[0].Z += 100;
        Check(Document.Commit(Nudge, NudgeError), TEXT("Arrangement fixture: edit while plans are shown"));
        Refresh();
        Check(ArrangeStage == EArrangeStage::Failed && !ArrangeResult.IsValid(), TEXT("Plans are closed when the layout changes under them"));
        Undo();
        CloseArrangement();
        Check(ArrangeStage == EArrangeStage::Closed && Document.Get() == Placed, TEXT("Arrangement fixture restored"));
        // rules: switching one off takes it out of the score; settings stay beside the isolated layouts
        OpenArrangement();
        const FString PrefsPath = ArrangeSettingsPath();
        Check(PrefsPath.StartsWith(FPaths::ConvertRelativePathToFull(Root)) && !IFileManager::Get().FileExists(*PrefsPath), TEXT("Rule settings use the isolated folder and open without creating a file"));
        SetArrangeRule(TEXT("tidiness"), false);
        SetArrangeRule(TEXT("height_variety"), true);
        SetArrangeHand(EHandedness::Left);
        FArrangementSettings Saved;
        FString PrefsError;
        Check(IFileManager::Get().FileExists(*PrefsPath) && Saved.Load(PrefsPath, PrefsError) && !Saved.IsOn(TEXT("tidiness")) && Saved.Hand == EHandedness::Left, TEXT("Rule changes are saved at once"));
        Check(ArrangeSettings.HeightRulesConflict(), TEXT("Both opposite height rules on is flagged"));
        RunArrangement();
        const bool bOff = WaitForArrangement(60);
        const FRuleScore *Tidy = bOff && ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty() ? ArrangeResult->Plans[0].Breakdown.FindByPredicate([](const FRuleScore &S) { return S.Key == TEXT("tidiness"); }) : nullptr;
        Check(Tidy && Tidy->State == ERuleState::Off && Tidy->Points == 0, TEXT("A rule switched off is shown as off with no points"));
        ResetArrangeRules();
        Check(ArrangeSettings.IsOn(TEXT("tidiness")) && !ArrangeSettings.IsOn(TEXT("height_variety")) && ArrangeSettings.Hand == EHandedness::Left, TEXT("Reset brings back the switches only"));
        CloseArrangement();
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(PrefsPath), false, true);
        Document = SavedForArrange;
        ActiveRoomId = SavedArrangeRoom;
        ClearSelection();
        Refresh();
    }
    {
        // ADR-044 section 12: lights in a plan. The planner's own proposals are checked by Yohaku.Core.ArrangementLights (the isolated
        // model root has no furniture information, so this run proposes none); here a plan that carries light changes is put through the
        // screen: the card shows them in 3D, Esc takes them back, deciding is one edit, one undo restores furniture and lights.
        const FDocument SavedForLights = Document;
        const FGuid SavedLightsRoom = ActiveRoomId;
        Document = FDocument();
        ActiveRoomId = Document.Get().Rooms[0].Id;
        ClearSelection();
        const FVector2D Spots[] = {{1200, 1200}, {3000, 1000}, {1400, 2600}};
        for (int32 I = 0; I < 3; ++I)
        {
            StartPlacement(I % 2 ? EVariant::BlueGray : EVariant::Brown);
            Preview.X = Spots[I].X;
            Preview.Z = Spots[I].Y;
            Preview.Yaw = I * 0.9;
            DropFurniture();
        }
        Cancel();
        const FGuid RoomId = Document.Get().Rooms[0].Id;
        const double RoomHeight = Document.Get().Rooms[0].Height;
        const struct { double X, Z; bool Pendant; double Kelvin; } Lamps[] = {{2500, 2000, false, 5000}, {3800, 3200, true, 2700}};
        for (const auto &Lamp : Lamps)
        {
            FEdit E;
            E.Type = EEditType::Light;
            E.Light.RoomId = RoomId;
            E.Light.X = Lamp.X, E.Light.Z = Lamp.Z;
            E.Light.Height = RoomHeight;
            E.Light.Pitch = -90;
            E.Light.bCeiling = true;
            E.Light.bPendant = Lamp.Pendant;
            E.Light.Intensity = Lamp.Pendant ? 1500 : 4000;
            E.Light.Temperature = Lamp.Kelvin;
            FString LampError;
            Check(Document.Commit(E, LampError), TEXT("Light plan fixture: a ceiling light and a pendant"));
        }
        Refresh();
        const auto LitBase = Document.Get();
        const int32 LitHistory = Document.UndoCount();
        const FLight CeilingBefore = LitBase.Lights[0], PendantBefore = LitBase.Lights[1];
        ArrangeSeed = 1;
        OpenArrangement();
        Check(bArrangeLights, TEXT("\"照明も提案する\" is on at the start"));
        RunArrangement();
        Check(WaitForArrangement(60) && ArrangeResult.IsValid() && ArrangeResult->Plans.Num() > 0, TEXT("Plans for a room with lights"));
        const auto InjectLights = [&]() {
            // what the planner proposes for a room with a sofa and a dining table, made by hand for a room without furniture information
            FArrangePlan &Plan = ArrangeResult->Plans[0];
            FLight Ceiling = CeilingBefore, Pendant = PendantBefore, Lamp;
            Ceiling.Temperature = 3000;
            Pendant.X = 2000, Pendant.Z = 2200, Pendant.PendantDropMm = 1100;
            Lamp.RoomId = RoomId;
            Lamp.X = 350, Lamp.Z = 2500, Lamp.Height = 1200, Lamp.Pitch = -90, Lamp.Intensity = 400, Lamp.Temperature = 2700, Lamp.bArea = false;
            Plan.ChangedLights = {Ceiling, Pendant};
            Plan.AddedLights = {Lamp};
            return Lamp.Id;
        };
        if (ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty())
        {
            Check(ArrangeResult->Plans[0].ChangedLights.IsEmpty() && ArrangeResult->Plans[0].AddedLights.IsEmpty(), TEXT("No light is proposed for furniture without information"));
            const FGuid LampId = InjectLights();
            PreviewArrangement(0);
            FVector At;
            float Kelvin = 0;
            Check(Projection->LightState(PendantBefore.Id, At, Kelvin) && FMath::Abs(At.X - 200) < .01 && FMath::Abs(At.Y - 220) < .01, TEXT("Pressing a card moves the pendant to its place in 3D"));
            Check(Projection->LightState(CeilingBefore.Id, At, Kelvin) && FMath::Abs(Kelvin - 3000) < .5, TEXT("...and shows the new colour temperature"));
            Check(Projection->LightState(LampId, At, Kelvin) && FMath::Abs(At.X - 35) < .01 && FMath::Abs(Kelvin - 2700) < .5, TEXT("...and the light the plan adds"));
            Check(Document.Get() == LitBase && Document.UndoCount() == LitHistory, TEXT("The preview of lights leaves the document alone"));
            PreviewArrangement(-1);
            Check(!Projection->LightState(LampId, At, Kelvin) && Projection->LightState(PendantBefore.Id, At, Kelvin) && FMath::Abs(At.X - PendantBefore.X / 10) < .01,
                  TEXT("The original view brings the lights back"));
            PreviewArrangement(0);
            Key(EKeys::Escape);
            Check(ArrangeStage == EArrangeStage::Closed && Document.Get() == LitBase && !Projection->LightState(LampId, At, Kelvin) &&
                      Projection->LightState(PendantBefore.Id, At, Kelvin) && FMath::Abs(At.X - PendantBefore.X / 10) < .01 &&
                      Projection->LightState(CeilingBefore.Id, At, Kelvin) && FMath::Abs(Kelvin - 5000) < .5,
                  TEXT("Esc puts the lights of the view back"));
        }
        OpenArrangement();
        RunArrangement();
        if (WaitForArrangement(60) && ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty())
        {
            const FGuid LampId = InjectLights();
            PreviewArrangement(0);
            const bool bApplied = ApplyArrangement(0);
            const FLight *PendantNow = Document.Get().Lights.FindByPredicate([&](const FLight &L) { return L.Id == PendantBefore.Id; });
            FVector At;
            float Kelvin = 0;
            Check(bApplied && Document.UndoCount() == LitHistory + 1 && Document.Get().Lights.Num() == 3 && PendantNow && PendantNow->X == 2000 && PendantNow->PendantDropMm == 1100 &&
                      Document.Get().Lights.ContainsByPredicate([&](const FLight &L) { return L.Id == LampId; }),
                  TEXT("Deciding applies furniture and lights as exactly one edit"));
            Check(Projection->LightState(LampId, At, Kelvin) && Projection->LightState(PendantBefore.Id, At, Kelvin) && FMath::Abs(At.X - 200) < .01,
                  TEXT("The decided lights are in the 3D view"));
            Undo();
            Check(Document.Get() == LitBase && Document.UndoCount() == LitHistory && !Projection->LightState(LampId, At, Kelvin) &&
                      Projection->LightState(PendantBefore.Id, At, Kelvin) && FMath::Abs(At.X - PendantBefore.X / 10) < .01,
                  TEXT("One undo returns furniture and lights"));
        }
        // the switch: off means furniture only
        OpenArrangement();
        SetArrangeLights(false);
        RunArrangement();
        const bool bPlain = WaitForArrangement(60) && ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty();
        const FRuleScore *Temp = bPlain ? ArrangeResult->Plans[0].Breakdown.FindByPredicate([](const FRuleScore &S) { return S.Key == TEXT("light_colour_temp"); }) : nullptr;
        Check(bPlain && Temp && Temp->State == ERuleState::Unchanged && ArrangeResult->Plans[0].ChangedLights.IsEmpty(), TEXT("With \"照明も提案する\" off the lighting rules do not change"));
        SetArrangeLights(true);
        CloseArrangement();
        Document = SavedForLights;
        ActiveRoomId = SavedLightsRoom;
        ClearSelection();
        Refresh();
    }
    {
        // ADR-044 section 13: 家具も選ぶ. Furniture information for the two built-in models is given in memory (the brown one is a sofa, the blue-gray
        // one an armchair), and the library the plans may add from is those two models.
        const FDocument SavedForSelect = Document;
        const FGuid SavedSelectRoom = ActiveRoomId;
        Document = FDocument();
        ActiveRoomId = Document.Get().Rooms[0].Id;
        ClearSelection();
        const FVector2D Spots[] = {{1200, 1200}, {3000, 1000}, {1400, 2600}, {3200, 2800}};
        TArray<FGuid> Ids;
        for (int32 I = 0; I < 4; ++I)
        {
            StartPlacement(I % 2 ? EVariant::BlueGray : EVariant::Brown);
            Preview.X = Spots[I].X;
            Preview.Z = Spots[I].Y;
            Preview.Yaw = I * 0.9;
            DropFurniture();
            Ids.Add(Selected);
        }
        Cancel();
        Selected = Ids[0];
        ToggleSelectedPositionLock();
        ClearSelection();
        const Yohaku::FScene Placed = Document.Get();
        const int32 PlacedHistory = Document.UndoCount();
        const FAsset *Brown = Placed.Asset(VariantId(EVariant::Brown)), *Blue = Placed.Asset(VariantId(EVariant::BlueGray));
        Check(Placed.Items.Num() == 4 && Brown && Blue, TEXT("Select fixture: four pieces, a locked brown sofa"));
        if (Placed.Items.Num() == 4 && Brown && Blue)
        {
            // furniture information for the two built-in models (their version hash is not a file digest, so it cannot come from furniture-profiles.json)
            const auto Profile = [](const FAsset &A, EFurnitureCategory Category, double L, double Aa, double B) {
                FFurnitureProfile P;
                P.ModelId = A.Id;
                P.VersionHash = A.ManifestHash;
                P.Category = Category;
                P.SizeMm = A.Size;
                P.bHasLegs = true;
                P.Colours.Add({L, Aa, B, TEXT("#808080"), 1.0, false});
                P.Materials.Add(TEXT("fabric"));
                return P;
            };
            ArrangeProfilesOverride = MakeShared<FFurnitureProfiles>();
            ArrangeProfilesOverride->Add(Profile(*Brown, EFurnitureCategory::Sofa, 46, 10, 22));
            ArrangeProfilesOverride->Add(Profile(*Blue, EFurnitureCategory::Armchair, 52, -3, -18));
            ArrangeLibraryOverride = TArray<FAsset>{*Brown, *Blue};
            ArrangeSeed = 1;
            ArrangeMode = EArrangeMode::Existing;
            OpenArrangement();
            Check(ArrangeStage == EArrangeStage::Setup && ArrangeMode == EArrangeMode::Existing, TEXT("The panel opens in the mode of today's furniture"));
            SetArrangeMode(EArrangeMode::Select);
            Check(ArrangeMode == EArrangeMode::Select && ArrangeInferredUse == ERoomUse::Living && !bArrangeUseGiven, TEXT("\"家具も選ぶ\" can be pressed and guesses a living room (a sofa, no bed)"));
            SetArrangeUse(true, ERoomUse::Dining);
            Check(EffectiveArrangeUse() == ERoomUse::Dining, TEXT("The use of the room can be chosen"));
            SetArrangeUse(false, ERoomUse::Living);
            // 使わない on both pieces of the room that are armchairs (an item choice), 必ず使う on the armchair model: one has to come from the library
            CycleArrangeItemChoice(Ids[1]);
            CycleArrangeItemChoice(Ids[1]);
            CycleArrangeItemChoice(Ids[3]);
            CycleArrangeItemChoice(Ids[3]);
            CycleArrangeItemChoice(Ids[0]); // locked: ignored
            CycleArrangeModelChoice(Blue->Id);
            Check(ArrangeChoices.OfItem(Ids[1]) == EUseChoice::Never && ArrangeChoices.OfItem(Ids[3]) == EUseChoice::Never && ArrangeChoices.OfItem(Ids[0]) == EUseChoice::Auto &&
                      ArrangeChoices.OfModel(Blue->Id) == EUseChoice::Must,
                  TEXT("Each press cycles おまかせ -> 必ず使う -> 使わない; a locked piece cannot be marked"));
            const FString ChoicesPath = ArrangeChoicesPath();
            FString Saved;
            Check(FFileHelper::LoadFileToString(Saved, *ChoicesPath) && Saved.Contains(TEXT("never")) && Saved.Contains(TEXT("must")) && ChoicesPath != FArrangementChoiceStore::DefaultPath(),
                  TEXT("The choices are saved beside the isolated layouts, not in the user's Preferences"));
            Check(Document.Get() == Placed && Document.UndoCount() == PlacedHistory, TEXT("Choosing does not change the layout"));
            RunArrangement();
            Check(WaitForArrangement(60) && ArrangeResult.IsValid() && ArrangeResult->bSelect && !ArrangeResult->Plans.IsEmpty(), TEXT("The select calculation gives plans"));
            if (ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty())
            {
                for (const FArrangePlan &Plan : ArrangeResult->Plans)
                {
                    Check(Plan.bSelect && !Plan.TypeName.IsEmpty() && !Plan.RemovedItemIds.Contains(Ids[0]) && !Plan.Poses.ContainsByPredicate([&](const FItem &I) { return I.Id == Ids[0]; }),
                          TEXT("Every plan has a type and leaves the locked sofa alone"));
                    Check(Plan.RemovedItemIds.Contains(Ids[1]) && Plan.RemovedItemIds.Contains(Ids[3]) && Plan.Removed.ContainsByPredicate([&](const FRemovedItem &R) { return R.ItemId == Ids[1] && !R.Reason.IsEmpty(); }),
                          TEXT("使わない pieces are taken out, with a reason"));
                    Check(Plan.AddedItems.ContainsByPredicate([&](const FItem &I) { return I.AssetId == Blue->Id; }) && Plan.AddedItems.Num() == Plan.AddedNames.Num(), TEXT("The 必ず使う model is added from the library"));
                }
                const FArrangePlan Plan0 = ArrangeResult->Plans[0];
                const FGuid AddedId = Plan0.AddedItems.IsEmpty() ? FGuid() : Plan0.AddedItems[0].Id;
                PreviewArrangement(0);
                Check(ArrangePreview == 0 && Projection->Find(AddedId) && !Projection->Find(Ids[1]) && Projection->Find(Ids[0]) && Document.Get() == Placed,
                      TEXT("A card shows the whole plan in 3D: added pieces appear, taken-out pieces go, the layout is untouched"));
                Key(EKeys::Escape);
                Check(ArrangeStage == EArrangeStage::Closed && !Projection->Find(AddedId) && Projection->Find(Ids[1]) && Projection->Find(Ids[3]) && Document.Get() == Placed,
                      TEXT("Esc puts the 3D view back to the layout"));
                // decide: one edit, one undo
                OpenArrangement();
                Check(ArrangeMode == EArrangeMode::Select && ArrangeChoices.OfItem(Ids[1]) == EUseChoice::Never, TEXT("The mode and the choices of the layout are still there when the panel is opened again"));
                RunArrangement();
                if (WaitForArrangement(60) && ArrangeResult.IsValid() && !ArrangeResult->Plans.IsEmpty())
                {
                    const FArrangePlan Chosen = ArrangeResult->Plans[0];
                    const FGuid ChosenAdded = Chosen.AddedItems.IsEmpty() ? FGuid() : Chosen.AddedItems[0].Id;
                    PreviewArrangement(0);
                    const bool bApplied = ApplyArrangement(0);
                    const Yohaku::FScene Now = Document.Get();
                    Check(bApplied && Document.UndoCount() == PlacedHistory + 1 && ArrangeStage == EArrangeStage::Closed &&
                              Chosen.AddedItems.Num() > 0 && Now.Items.ContainsByPredicate([&](const FItem &I) { return I.Id == ChosenAdded; }) && !Now.Items.ContainsByPredicate([&](const FItem &I) { return I.Id == Ids[1]; }) &&
                              Projection->Find(ChosenAdded) && !Projection->Find(Ids[1]),
                          TEXT("Deciding applies the additions and removals as exactly one edit, and the 3D view shows them"));
                    Undo();
                    Check(Document.Get() == Placed && Document.UndoCount() == PlacedHistory && !Projection->Find(ChosenAdded) && Projection->Find(Ids[1]),
                          TEXT("One undo returns the removed and the added pieces"));
                }
            }
            // 必ず使う that cannot all be in the room: no plan, the name is shown
            OpenArrangement();
            ArrangeChoices = FUseChoices();
            CycleArrangeItemChoice(Ids[2]); // the unlocked brown sofa: a living room holds one sofa and the locked one is it
            Check(ArrangeChoices.OfItem(Ids[2]) == EUseChoice::Must, TEXT("A piece is marked 必ず使う"));
            RunArrangement();
            WaitForArrangement(60);
            Check(ArrangeStage == EArrangeStage::Failed && ArrangeResult.IsValid() && !ArrangeResult->UnfitMust.IsEmpty() && ArrangeMessage.Contains(ArrangeResult->UnfitMust[0]),
                  TEXT("Furniture that cannot all fit is named and no plan is made"));
            CloseArrangement();
            // back to the first mode: the plans of today's furniture are unchanged by the new mode
            ArrangeChoices = FUseChoices();
            ArrangeMode = EArrangeMode::Existing;
            OpenArrangement();
            RunArrangement();
            Check(WaitForArrangement(60) && ArrangeResult.IsValid() && !ArrangeResult->bSelect && ArrangeResult->Plans.Num() > 0 && ArrangeResult->Plans[0].AddedItems.IsEmpty() && ArrangeResult->Plans[0].RemovedItemIds.IsEmpty(),
                  TEXT("The mode of today's furniture neither adds nor takes out furniture"));
            CloseArrangement();
            IFileManager::Get().Delete(*ArrangeChoicesPath(), false, true, true);
        }
        ArrangeLibraryOverride.Reset();
        ArrangeProfilesOverride.Reset();
        ArrangeChoices = FUseChoices();
        ArrangeMode = EArrangeMode::Existing;
        bArrangeUseGiven = false;
        Document = SavedForSelect;
        ActiveRoomId = SavedSelectRoom;
        ClearSelection();
        Refresh();
    }
    {
        // ADR-044 section 14: learning from the cards, from photos, and the reset. Everything is written beside the isolated layouts (never the user's
        // Preferences); the photos are synthetic pictures made here; the photo tool runs without the AI (colours only, no GPU).
        const FDocument SavedForTaste = Document;
        const FGuid SavedTasteRoom = ActiveRoomId;
        Document = FDocument();
        ActiveRoomId = Document.Get().Rooms[0].Id;
        ClearSelection();
        const FVector2D TasteSpots[] = {{1200, 1200}, {3000, 1000}, {1400, 2600}, {3200, 2800}};
        for (int32 I = 0; I < 4; ++I)
        {
            StartPlacement(I % 2 ? EVariant::BlueGray : EVariant::Brown);
            Preview.X = TasteSpots[I].X;
            Preview.Z = TasteSpots[I].Y;
            Preview.Yaw = I * 0.9;
            DropFurniture();
        }
        Cancel();
        ClearSelection();
        const Yohaku::FScene TasteBase = Document.Get();
        const int32 TasteHistory = Document.UndoCount();
        const FAsset *TasteBrown = TasteBase.Asset(VariantId(EVariant::Brown)), *TasteBlue = TasteBase.Asset(VariantId(EVariant::BlueGray));
        Check(TasteBase.Items.Num() == 4 && TasteBrown && TasteBlue, TEXT("Learning fixture: four pieces"));
        if (TasteBrown && TasteBlue)
        {
            // the plans of the 家具も選ぶ mode differ in colours, so they have something to be learned from
            const auto TasteProfile = [](const FAsset &A, EFurnitureCategory Category, double L, double Aa, double B, const TCHAR *Taste) {
                FFurnitureProfile P;
                P.ModelId = A.Id;
                P.VersionHash = A.ManifestHash;
                P.Category = Category;
                P.SizeMm = A.Size;
                P.bHasLegs = true;
                P.Colours.Add({L, Aa, B, TEXT("#808080"), 1.0, false});
                P.Materials.Add(TEXT("fabric"));
                P.Tastes.Add({Taste, 0.8});
                return P;
            };
            ArrangeProfilesOverride = MakeShared<FFurnitureProfiles>();
            ArrangeProfilesOverride->Add(TasteProfile(*TasteBrown, EFurnitureCategory::Sofa, 46, 10, 22, TEXT("natural")));
            ArrangeProfilesOverride->Add(TasteProfile(*TasteBlue, EFurnitureCategory::Armchair, 52, -3, -18, TEXT("modern")));
            ArrangeLibraryOverride = TArray<FAsset>{*TasteBrown, *TasteBlue};
        }
        ArrangeSeed = 1;
        ArrangeMode = EArrangeMode::Select;
        bArrangeUseGiven = false;
        bArrangeTasteNoAi = true;
        const FString TastePath = ArrangeTastePath();
        const FString FullRoot = FPaths::ConvertRelativePathToFull(Root);
        Check(TastePath.StartsWith(FullRoot) && TastePath != FArrangementTasteStore::DefaultPath(), TEXT("The learned taste is kept beside the isolated layouts, not in the user's Preferences"));
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(TastePath), false, true);
        OpenArrangement();
        Check(ArrangeTaste.IsEmpty() && ArrangeTasteSummary() == TEXT("まだ学んでいません") && !IFileManager::Get().FileExists(*TastePath) && ArrangeSettings.Multiplier.IsEmpty(),
              TEXT("Nothing learned: the panel says so, and opening it creates no file"));
        RunArrangement();
        const bool bTasteRun = WaitForArrangement(60) && ArrangeResult.IsValid() && ArrangeResult->Plans.Num() >= 2;
        Check(bTasteRun, TEXT("Learning fixture: at least two plans"));
        const auto Totals = [&]() {
            if (!ArrangeResult.IsValid()) return FString();
            FString Out = FString::Printf(TEXT("cur %.6f"), ArrangeResult->Current.Total);
            for (const FArrangePlan &P : ArrangeResult->Plans) Out += FString::Printf(TEXT(" %.6f"), P.Total);
            return Out;
        };
        const FString Unlearned = Totals();
        if (bTasteRun)
        {
            const bool bTidyOn = ArrangeSettings.IsOn(TEXT("tidiness"));
            MarkArrangementLiked(1);
            Check(ArrangeVerdicts.FindRef(1) == 1 && ArrangeTaste.Good == 1 && IFileManager::Get().FileExists(*TastePath) && ArrangeTasteCounts().Contains(TEXT("良い 1回")),
                  TEXT("良い learns from the card at once, saves, and is counted"));
            const FString AfterGood = ArrangeTaste.ToJson();
            MarkArrangementLiked(1);
            MarkArrangementDisliked(1);
            Check(ArrangeTaste.ToJson() == AfterGood && ArrangeTaste.Good == 1 && ArrangeTaste.Bad == 0, TEXT("Pressing again on the same card of the same run learns nothing more"));
            MarkArrangementDisliked(0);
            Check(ArrangeVerdicts.FindRef(0) == 2 && ArrangeTaste.Bad == 1, TEXT("違う learns from another card"));
            Check(Totals() == Unlearned && Document.Get() == TasteBase && Document.UndoCount() == TasteHistory && ArrangeSettings.IsOn(TEXT("tidiness")) == bTidyOn,
                  TEXT("Learning leaves the plans on the screen, the layout and the rule switches alone"));
            RunArrangement();
            const bool bLearnedRun = WaitForArrangement(60);
            Check(bLearnedRun && Totals() != Unlearned && ArrangeVerdicts.IsEmpty(), TEXT("The next calculation reads what was learned; a new run can be learned from again"));
            Check(Document.Get() == TasteBase, TEXT("Calculating with a learned taste still does not touch the layout"));
            const bool bApplied = ApplyArrangement(0);
            Check(bApplied && ArrangeTaste.Applied == 1 && Document.UndoCount() == TasteHistory + 1, TEXT("Applying a card learns from it (once) and is still exactly one edit"));
            Undo();
            Check(Document.Get() == TasteBase, TEXT("One undo returns the layout"));
            Check(!ArrangeTaste.RuleMultipliers.IsEmpty() || !ArrangeTaste.TasteWeights.IsEmpty(), TEXT("Something was learned from the plans (a multiplier or a look weight moved)"));
        }
        // photos
        const FString PhotoDir = FullRoot / TEXT("taste-photos");
        IFileManager::Get().MakeDirectory(*PhotoDir, true);
        const auto MakePng = [&](const FString &Name, FColor Left, FColor Right) {
            IImageWrapperModule &Wrapper = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
            TSharedPtr<IImageWrapper> Png = Wrapper.CreateImageWrapper(EImageFormat::PNG);
            TArray<FColor> Pixels;
            for (int32 Y = 0; Y < 24; ++Y)
                for (int32 X = 0; X < 32; ++X) Pixels.Add(X < 16 ? Left : Right);
            Png->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), 32, 24, ERGBFormat::BGRA, 8);
            const FString Path = PhotoDir / Name;
            FFileHelper::SaveArrayToFile(Png->GetCompressed(), *Path);
            return Path;
        };
        const FString PhotoA = MakePng(TEXT("room-a.png"), FColor(235, 225, 205), FColor(140, 100, 60));
        const FString NotPhoto = PhotoDir / TEXT("notes.txt");
        FFileHelper::SaveStringToFile(TEXT("not a photo"), *NotPhoto);
        TArray<uint8> PhotoBytes;
        FFileHelper::LoadFileToArray(PhotoBytes, *PhotoA);
        const double PhotoStart = FPlatformTime::Seconds();
        Check(!StartTastePhotos({NotPhoto}) && !ArrangeTasteBusy(), TEXT("Only jpg and png photos are accepted"));
        Check(StartTastePhotos({PhotoA, NotPhoto}) && ArrangeTaste.PhotoCount == 0, TEXT("A photo starts reading in the background (the call returns at once)"));
        Check(ArrangeTasteBusy() && !StartTastePhotos({PhotoA}), TEXT("A second photo run cannot start while one is reading"));
        const bool bRead = WaitForTastePhotos(120);
        Check(bRead && ArrangeTaste.PhotoCount == 1 && ArrangeTaste.Photos.Num() == 1 && ArrangeTasteMessage.Contains(TEXT("1枚の写真")), TEXT("The photo is read and learned from"));
        TArray<uint8> PhotoAfter;
        TArray<FString> Left;
        IFileManager::Get().FindFiles(Left, *(PhotoDir / TEXT("*")), true, false);
        Check(FFileHelper::LoadFileToArray(PhotoAfter, *PhotoA) && PhotoAfter == PhotoBytes && Left.Num() == 2, TEXT("The photo is neither changed nor copied"));
        FString TasteJson;
        FFileHelper::LoadFileToString(TasteJson, *TastePath);
        Check(TasteJson.Contains(TEXT("\"colours\"")) && !TasteJson.Contains(TEXT("room-a")) && !TasteJson.Contains(PhotoDir), TEXT("Only what was read (colours, tastes) and the hash of the file name are kept, not the name or the path"));
        const FString AfterPhoto = ArrangeTaste.ToJson();
        Check(StartTastePhotos({PhotoA}) && WaitForTastePhotos(120) && ArrangeTaste.ToJson() == AfterPhoto && ArrangeTasteMessage.Contains(TEXT("読み込み済み")),
              TEXT("The same photo read again is not added twice"));
        const FString PhotoB = MakePng(TEXT("room-b.png"), FColor(30, 30, 30), FColor(60, 40, 20));
        ArrangeGenerationBusyOverride = true;
        Check(StartTastePhotos({PhotoB}) && ArrangeTasteStage == EArrangeTasteStage::Waiting && ArrangeTasteBusy(), TEXT("While generation runs the photos wait, and the panel says so"));
        TickArrangeTaste();
        Check(ArrangeTasteStage == EArrangeTasteStage::Waiting && ArrangeTaste.PhotoCount == 1, TEXT("...and keep waiting while it runs"));
        ArrangeGenerationBusyOverride = false;
        TickArrangeTaste();
        Check(ArrangeTasteStage == EArrangeTasteStage::Reading && WaitForTastePhotos(120) && ArrangeTaste.PhotoCount == 2, TEXT("When generation is over the photos are read"));
        ArrangeGenerationBusyOverride.Reset();
        TArray<FString> Many;
        for (int32 I = 0; I < 8; ++I) Many.Add(MakePng(FString::Printf(TEXT("many-%d.png"), I), FColor(20 + I * 25, 120, 200 - I * 20), FColor(240, 230 - I * 10, 100)));
        Check(StartTastePhotos(Many) && ArrangeTasteMessage.Contains(TEXT("2枚は使えません")) && WaitForTastePhotos(180) && ArrangeTaste.PhotoCount == 8, TEXT("At most six photos are read in one go"));
        Check(FPlatformTime::Seconds() - PhotoStart < 400, TEXT("Reading photos stays within a few minutes"));
        // reset: asks first (never confirmed when nobody can answer), then the file goes to the Recycle Bin and nothing else changes
        SetArrangeRule(TEXT("balance"), false);
        const FString RulesPath = ArrangeSettingsPath();
        const bool bResetDeclined = !ResetArrangeTaste(false);
        Check(bResetDeclined && IFileManager::Get().FileExists(*TastePath) && ArrangeTaste.PhotoCount == 8 && ArrangeTaste.Good == 1, TEXT("The reset asks first: not confirmed, nothing is lost"));
        const bool bReset = ResetArrangeTaste(true);
        FArrangementSettings RulesAfter;
        FString RulesError;
        Check(bReset && ArrangeTaste.IsEmpty() && !IFileManager::Get().FileExists(*TastePath) && ArrangeSettings.Multiplier.IsEmpty() && ArrangeSettings.TasteWeight.IsEmpty() &&
                  ArrangeTasteSummary() == TEXT("まだ学んでいません"),
              TEXT("The reset empties what was learned and moves the file to the Recycle Bin"));
        Check(RulesAfter.Load(RulesPath, RulesError) && !RulesAfter.IsOn(TEXT("balance")) && !ArrangeSettings.IsOn(TEXT("balance")), TEXT("The reset leaves the rule switches alone"));
        SetArrangeRule(TEXT("balance"), true);
        if (ArrangeStage == EArrangeStage::Closed) OpenArrangement();
        RunArrangement();
        const bool bAfterReset = WaitForArrangement(60);
        Check(bAfterReset && bTasteRun && Totals() == Unlearned, TEXT("After the reset the scores are exactly the unlearned ones (same layout, same seed)"));
        // a broken file is not read and is kept as ".broken"
        CloseArrangement();
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(TastePath), true);
        FFileHelper::SaveStringToFile(TEXT("{broken"), *TastePath);
        OpenArrangement();
        FString BrokenText;
        Check(ArrangeTaste.IsEmpty() && !IFileManager::Get().FileExists(*TastePath) && FFileHelper::LoadFileToString(BrokenText, *(TastePath + TEXT(".broken"))) && BrokenText == TEXT("{broken") &&
                  ArrangeTasteMessage.Contains(TEXT("読めなかった")),
              TEXT("A broken taste file is not read, starts from nothing and is kept as .broken"));
        CloseArrangement();
        ArrangeLibraryOverride.Reset();
        ArrangeProfilesOverride.Reset();
        ArrangeMode = EArrangeMode::Existing;
        bArrangeUseGiven = false;
        bArrangeTasteNoAi = false;
        ArrangeGenerationBusyOverride.Reset();
        IFileManager::Get().DeleteDirectory(*PhotoDir, false, true);
        IFileManager::Get().DeleteDirectory(*FPaths::GetPath(TastePath), false, true);
        ArrangeTasteMessage.Reset();
        Document = SavedForTaste;
        ActiveRoomId = SavedTasteRoom;
        ClearSelection();
        Refresh();
    }
    const auto ReferenceScene = Document.Get();
    const FString ReferenceJson = Encode(ReferenceScene);
    Check(Document.ReplaceLoaded(ReferenceJson, Error) && Document.Get() == ReferenceScene,
          TEXT("V4 reference save roundtrip"));
    Cancel();
    Document = SavedDocument;
    ActiveRoomId = Document.Get().Rooms[0].Id;
    Refresh();
    if (FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("YohakuModelDeletionSmoke")) &&
        FLocalModels::Root() == FPaths::ConvertRelativePathToFull(Root / TEXT("models")) &&
        FTextModels::Root() == FPaths::ConvertRelativePathToFull(Root / TEXT("text")))
    {
        const auto TextAssets = FTextModels::List();
        const auto UrlAsset = ModelLibrary.FindByPredicate([](const FAsset &Asset) {
            return !Asset.SourceUrl.IsEmpty() && !Asset.ProductId.StartsWith(TEXT("own-"));
        });
        Check(!TextAssets.IsEmpty() && UrlAsset, TEXT("Text and URL deletion fixtures available"));
        if (!TextAssets.IsEmpty() && UrlAsset)
        {
            const TArray<FAsset> Assets{TextAssets[0], *UrlAsset};
            bAutosave = false;
            for (const auto &Asset : Assets)
            {
                NewLayout(false);
                const bool bText = Asset.Id.StartsWith(TEXT("text-v2-"));
                const FString Path = bText ? FTextModels::Root() / (Asset.Id + TEXT(".json")) : FLocalModels::Root() / Asset.Id;
                auto Exists = [&]() { return bText ? FPaths::FileExists(Path) : FPaths::DirectoryExists(Path); };
                if (bText) PlaceTextAsset(Asset);
                else PlaceStudyAsset(Asset);
                Preview.X = 2000;
                Preview.Z = 1600;
                const bool bPlaced = DropFurniture();
                const auto *RegenerationAsset = SelectedRegenerationAsset();
                Check(bPlaced && RegenerationAsset && RegenerationAsset->Id == Asset.Id &&
                          RegenerationAsset->ManifestHash == Asset.ManifestHash,
                      TEXT("Placed furniture regeneration uses the selected model and its verified revision"));
                Save();
                const FString PlacedJson = Encode(Document.Get());
                Yohaku::FScene PlacedScene;
                Check(bPlaced && !Document.Dirty() && Document.ReadLayout(PlacedJson, PlacedScene, Error) &&
                          PlacedScene.UsesAsset(Asset.Id),
                      TEXT("Generated furniture placed, saved, and readable"));
                SetLibraryHidden({Asset.Id}, true);
                TSet<FString> Hidden;
                Check(FLocalModels::ReadHidden(Hidden, Error) && Hidden.Contains(Asset.Id) && Exists() &&
                          !Document.Dirty() && Document.Get().UsesAsset(Asset.Id),
                      TEXT("Hiding a generated model preserves its files and placement"));
                SetLibraryHidden({Asset.Id}, false);
                Check(FLocalModels::ReadHidden(Hidden, Error) && !Hidden.Contains(Asset.Id) && Exists() &&
                          (bText || ModelLibrary.ContainsByPredicate([&](const auto &A) { return A.Id == Asset.Id; })),
                      TEXT("Restoring a hidden generated model makes it available again"));
                DeleteModelFiles(Asset, true);
                Check(Exists() && Notice.Contains(TEXT("このレイアウト")), TEXT("File deletion blocked while still placed"));
                FString Other;
                Check(FLayoutStorage::Create(FLayoutStorage::NextName(), PlacedJson, Other, Error),
                      TEXT("Second layout uses the same model"));
                bool bSaveOpenLayout = false;
                const auto Users = LayoutsUsingModel(Asset.Id, bSaveOpenLayout, Error);
                Check(Error.IsEmpty() && !bSaveOpenLayout && Users.ContainsByPredicate([&](const auto &L) { return L.Id == Other; }),
                      TEXT("Model management can open the other layout by ID"));
                Selected = Document.Get().Items.IsEmpty() ? FGuid() : Document.Get().Items.Last().Id;
                DeleteSelected();
                const bool bRemoved = Document.Dirty() && !Document.Get().UsesAsset(Asset.Id);
                Check(bRemoved, TEXT("Last instance removed before saving"));
                DeleteModelFiles(Asset, true);
                Check(Exists() && Document.Dirty(), TEXT("Other layout's placement protects the model and open edits"));
                if (!Other.IsEmpty())
                {
                    const auto Active = FLayoutStorage::ActiveId();
                    Check(FLayoutStorage::SetActive(Other, Error), TEXT("Simulate another window switching the active layout"));
                    DeleteModelFiles(Asset, true);
                    FString OtherJson;
                    Check(Exists() && Document.Dirty() && FLayoutStorage::LoadId(Other, OtherJson, Error) &&
                              OtherJson == PlacedJson && FLayoutStorage::SetActive(Active, Error),
                          TEXT("External layout switch cannot redirect deletion's save"));
                }
                DeleteLayout(Other, true);
                DeleteModelFiles(Asset);
                Check(Exists() && Document.Dirty(), TEXT("Unconfirmed deletion leaves the model and unsaved edits alone"));
                Research->InspectGenerated(Asset);
                DeleteModelFiles(Asset, true);
                if (Exists())
                    Checks.Add(MakeShared<FJsonValueString>(TEXT("Model deletion notice: ") + Notice));
                FString Saved;
                Yohaku::FScene Scene;
                Check(!Exists() && !Document.Dirty() && FLayoutStorage::Load(Saved, Error) &&
                          Document.ReadLayout(Saved, Scene, Error) && !Scene.UsesAsset(Asset.Id) && !Document.CanUndo(),
                      bText ? TEXT("Text model recycled after last instance removal and layout reloads")
                            : TEXT("URL model recycled after last instance removal and layout reloads"));
                Check(!Research->DisplayedModel().IsSet(), TEXT("Deleted model is removed from the product preview"));
                if (!bText && FPaths::DirectoryExists(FPaths::ProjectDir() / TEXT("Tools/ReviewedModels") / Asset.Id))
                {
                    int32 Added = 0;
                    Check(FLocalModels::InstallBundled(Added, Error) && !Exists(),
                          TEXT("Bundled URL model stays deleted when the startup installer runs"));
                }
            }
        }
    }
    auto Result = MakeShared<FJsonObject>();
    Result->SetBoolField(TEXT("passed"), Passed);
    Result->SetArrayField(TEXT("checks"), Checks);
    FString Output;
    FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Output));
    FFileHelper::SaveStringToFile(Output, *(Root / TEXT("interaction.json")));
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuBuildVisual")))
    {
        Document = FDocument();
        ActiveRoomId = Document.Get().Rooms[0].Id;
        ClearSelection();
        FEdit Floor;
        Floor.Type = EEditType::PaintCells;
        Floor.RoomId = ActiveRoomId;
        Floor.Finish = 3;
        for (int32 X = 0; X < 4; ++X)
            for (int32 Z = 0; Z < 4; ++Z)
                Floor.Cells.Add({X, Z});
        Execute(Floor);
        FEdit Wall;
        Wall.Type = EEditType::DrawWall;
        Wall.StrokeWall.A = {1000, 3000};
        Wall.StrokeWall.B = {3500, 3000};
        Execute(Wall);
        for (int32 I = 0; I < 3; ++I)
        {
            const FVector2D Path[] = {{5000, 0}, {7000, 0}, {7000, 4000}, {5000, 4000}};
            Wall.StrokeWall = Yohaku::FScene::FStrokeWall();
            Wall.StrokeWall.A = Path[I];
            Wall.StrokeWall.B = Path[I + 1];
            Execute(Wall);
        }
        StartReferencePlacement(EVariant::Brown);
        Preview.X = 3000;
        Preview.Z = 1800;
        Preview.Yaw = 0;
        DropFurniture();
        ClearSelection();
        SetTool(ERoomTool::DrawWall);
        View(0);
        Notice = TEXT("壁はドラッグ / 床は範囲塗り / Shiftで部屋全体 / Gでグリッド");
        FFileHelper::SaveStringToFile(Encode(Document.Get()), *(Root / TEXT("build-visual.yohaku.json")));
        FTimerHandle Shot;
        GetWorldTimerManager().SetTimer(
            Shot,
            FTimerDelegate::CreateWeakLambda(
                this,
                [this, Root]() {
                    FScreenshotRequest::RequestScreenshot(Root / TEXT("build-visual.png"), true, false);
                    // Second frame: the plan view with dimension lines and room areas.
                    FTimerHandle Plan;
                    GetWorldTimerManager().SetTimer(
                        Plan,
                        FTimerDelegate::CreateWeakLambda(
                            this,
                            [this, Root]() {
                                Cancel();
                                View(1);
                                // Selected (not held) so its outline sits on the real mesh: overlay/scene registration check.
                                if (!Document.Get().Items.IsEmpty())
                                {
                                    Selected = Document.Get().Items.Last().Id;
                                    Refresh();
                                }
                                FTimerHandle Shot2;
                                GetWorldTimerManager().SetTimer(
                                    Shot2,
                                    FTimerDelegate::CreateWeakLambda(
                                        this,
                                        [this, Root]() {
                                            FScreenshotRequest::RequestScreenshot(Root / TEXT("plan-visual.png"), true, false);
                                            FTimerHandle Quit;
                                            GetWorldTimerManager().SetTimer(
                                                Quit,
                                                FTimerDelegate::CreateWeakLambda(
                                                    this,
                                                    [this]() { UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false); }),
                                                3, false);
                                        }),
                                    1.5, false);
                            }),
                        2, false);
                }),
            12, false);
        return;
    }
    UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
}
