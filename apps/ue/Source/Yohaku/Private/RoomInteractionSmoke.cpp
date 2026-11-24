#include "RoomController.h"
#include "Engine/Light.h"
#include "Components/LightComponent.h"
#include "Camera/CameraActor.h"
#include "Components/BoxComponent.h"
#include "Components/MeshComponent.h"
#include "TextFurniture.h"
#include "WalkNavigation.h"
#include "RoomEditorWidget.h"
#include "Camera/PlayerCameraManager.h"
#include "InputKeyEventArgs.h"
#include "LayoutStorage.h"
#include "LocalModels.h"
#include "SceneProjection.h"
#include "RoomEditorStyle.h"
#include "Misc/CommandLine.h"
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
    const auto ReferenceScene = Document.Get();
    const FString ReferenceJson = Encode(ReferenceScene);
    Check(Document.ReplaceLoaded(ReferenceJson, Error) && Document.Get() == ReferenceScene,
          TEXT("V4 reference save roundtrip"));
    Cancel();
    Document = SavedDocument;
    ActiveRoomId = Document.Get().Rooms[0].Id;
    Refresh();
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
