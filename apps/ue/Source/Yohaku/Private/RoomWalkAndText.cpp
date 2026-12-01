#include "RoomController.h"
#include "WalkNavigation.h"
#include "TextFurniture.h"
#include "SceneProjection.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/App.h"
#include "ProductResearch.h"

void ARoomController::CreateTextFurniture()
{
    FString Error;
    if (!Research || !Research->GenerateText(FurniturePrompt, Error)) Notice = Error;
    else Notice = TEXT("生成を予約しました。画面を閉じても続行します。");
}
void ARoomController::PlaceTextAsset(const Yohaku::FAsset &Source)
{
    Yohaku::FAsset A; FString Error;
    if (!Yohaku::FTextModels::Resolve(Source.Id, Source.ManifestHash, A, Error)) { Notice = Error; return; }
    Cancel(); Tool = ERoomTool::Place;
    Preview = Yohaku::FItem(); Preview.AssetId = A.Id; Preview.RoomId = ActiveRoomId;
    if (!Document.Get().Asset(A.Id)) PendingPlacementAsset = A;
    Notice = A.QualitySummary + TEXT(" 左クリックで配置・Escで取消");
    FSlateApplication::Get().SetAllUserFocusToGameViewport();
}

void ARoomController::SetPersonHeight(double Cm)
{
    if (!FMath::IsFinite(Cm) || Cm < 80 || Cm > 220)
    { Notice = TEXT("身長は80〜220cmで指定してください"); return; }
    if (bWalking)
    {
        const auto Closed = Projection->ClosedDoors();
        if (!Yohaku::CanWalk(Document.Get(), WalkPosition, Cm * 10, &Closed))
        { Notice = TEXT("この位置にはその身長で立てません。広い場所へ移動してください"); return; }
        if (WalkSeat.IsSet() && !HasSeatedEyeClearance(*WalkSeat, Cm))
        { Notice = TEXT("この座面ではその身長の目線が遮られます"); return; }
    }
    PersonHeightCm = Cm;
    if (GConfig && !FApp::IsUnattended())
    {
        GConfig->SetDouble(TEXT("Yohaku.Walk"), TEXT("HeightCm"), Cm, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
    if (bWalking) UpdateCamera();
}
void ARoomController::EnterWalk()
{
    if (bWalking) return;
    CloseArrangement();
    FVector2D Start;
    const auto Closed = Projection->ClosedDoors();
    if (!Yohaku::FindWalkStart(Document.Get(), ActiveRoomId, PersonHeightCm * 10, Start, &Closed))
    { Notice = TEXT("この部屋に立てる場所がありません。家具の間隔・天井高・身長を確認してください"); return; }
    const auto Center = (CurrentRoom().Min() + CurrentRoom().Max()) / 2;
    const auto Direction = Center - Start;
    EnterWalkAt(Start, Direction.SizeSquared() > 1 ? FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X)) : -90);
}
void ARoomController::PickWalkStart()
{
    if (bWalking) ExitWalk();
    SetTool(ERoomTool::WalkStart);
    Notice = TEXT("床をクリックした場所から歩きます。ドラッグすると向きも決められます");
}
bool ARoomController::EnterWalkAt(FVector2D Start, double Yaw)
{
    if (bWalking) return false;
    const auto Closed = Projection->ClosedDoors();
    if (!Yohaku::CanWalk(Document.Get(), Start, PersonHeightCm * 10, &Closed))
    { Notice = TEXT("そこには立てません。家具や壁から少し離れた床を選んでください"); return false; }
    Cancel();
    ClearSelection();
    SavedCameraLocation = ViewCamera->GetActorLocation();
    SavedCameraRotation = ViewCamera->GetActorRotation();
    SavedCameraFOV = ViewCamera->GetCameraComponent()->FieldOfView;
    // 90 degrees (16:9 reference, vertical held) is close to how a room reads to a person standing in it;
    // the previous 75 degrees cropped the view like a short telephoto and made rooms feel smaller.
    ViewCamera->GetCameraComponent()->SetFieldOfView(90);
    WalkPosition = Start;
    WalkYaw = Yaw;
    WalkPitch = -20;
    bWalking = true; bInitialCameraFitPending = false;
    WalkKeys.Reset();
    Notice = TEXT("WASD / 矢印で歩く・マウスで見回す・Eでドアや照明を操作、椅子に座る・F1で設定・Escで編集へ");
    UpdateCamera();
    ConfigureWalkInput();
    FSlateApplication::Get().SetAllUserFocusToGameViewport();
    return true;
}
void ARoomController::ExitWalk()
{
    if (!bWalking) return;
    bWalking = false; bShowSettings = false; WalkKeys.Reset(); bRightGesture = false;
    WalkSeat.Reset();
    WalkSeatMotion.Reset();
    bWalkSeatInView = false;
    ViewCamera->GetCameraComponent()->SetFieldOfView(SavedCameraFOV);
    ViewCamera->SetActorLocation(SavedCameraLocation);
    ViewCamera->SetActorRotation(SavedCameraRotation);
    ConfigureWalkInput();
    Notice = TEXT("編集視点へ戻りました");
}
void ARoomController::TickWalk(float Dt)
{
    const bool bSeatWasMoving = WalkSeatMotion.IsSet();
    if (bSeatWasMoving)
    {
        WalkSeatMotion->Elapsed += FMath::Max(0.f, Dt);
        if (WalkSeatMotion->Elapsed >= WalkSeatMotion->Duration())
            WalkSeatMotion.Reset();
        UpdateCamera();
        return;
    }
    const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
    const FString Type = Focus.IsValid() ? Focus->GetTypeAsString() : FString();
    if (!FSlateApplication::Get().IsActive() || bShowSettings || bShowResearch || Type.Contains(TEXT("EditableText")) || Type.Contains(TEXT("SpinBox")))
    {
        WalkKeys.Reset();
        bRightGesture = false;
        return;
    }
    float MouseX = 0, MouseY = 0;
    GetInputMouseDelta(MouseX, MouseY);
    ApplyWalkLook(MouseX, MouseY);
    if (WalkSeat.IsSet())
    {
        UpdateCamera();
        return;
    }
    const double Forward = (WalkKeys.Contains(EKeys::W) || WalkKeys.Contains(EKeys::Up) ? 1. : 0.) -
                           (WalkKeys.Contains(EKeys::S) || WalkKeys.Contains(EKeys::Down) ? 1. : 0.);
    const double Side = (WalkKeys.Contains(EKeys::D) || WalkKeys.Contains(EKeys::Right) ? 1. : 0.) -
                        (WalkKeys.Contains(EKeys::A) || WalkKeys.Contains(EKeys::Left) ? 1. : 0.);
    const double Yaw = FMath::DegreesToRadians(WalkYaw);
    const FVector2D Direction = (FVector2D(FMath::Cos(Yaw), FMath::Sin(Yaw)) * Forward +
                                FVector2D(-FMath::Sin(Yaw), FMath::Cos(Yaw)) * Side).GetClampedToMaxSize(1.);
    const auto Closed = Projection->ClosedDoors();
    if (!Direction.IsNearlyZero()) WalkPosition = Yohaku::MoveWalk(Document.Get(), WalkPosition, Direction * 1400 * FMath::Clamp(double(Dt), 0., .25), PersonHeightCm * 10, &Closed);
    UpdateCamera();
    FSeatProfile Profile;
    bWalkSeatInView = FindWalkSeat(Profile) != nullptr;
}
bool ARoomController::ToggleSwitchAhead()
{
    if (!Projection || !ViewCamera) return false;
    const FVector From = ViewCamera->GetActorLocation(), To = From + ViewCamera->GetActorForwardVector() * 300;
    FHitResult Hit;
    if (GetWorld()->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility))
    {
        const FGuid Id = Projection->PickLight(Hit.GetComponent());
        if (Document.Get().Lights.ContainsByPredicate([&](const auto &L) { return L.Id == Id && L.bSwitch; }))
            return ToggleSwitch(Id);
        // Looking at a door (or anything else close): leave it to the door.
        if (Projection->IsDoor(Projection->PickOpening(Hit.GetComponent()))) return false;
    }
    // Otherwise the nearest switch within arm's reach roughly ahead.
    const double Yaw = FMath::DegreesToRadians(WalkYaw);
    const FVector2D Ahead(FMath::Cos(Yaw), FMath::Sin(Yaw));
    FGuid Best;
    double BestDistance = 1300;
    for (const auto &L : Document.Get().Lights)
    {
        if (!L.bSwitch) continue;
        const FVector2D To2 = FVector2D(L.X, L.Z) - WalkPosition;
        const double Dist = To2.Size();
        if (Dist < BestDistance && FVector2D::DotProduct(To2.GetSafeNormal(), Ahead) > .6) { BestDistance = Dist; Best = L.Id; }
    }
    return Best.IsValid() && ToggleSwitch(Best);
}
void ARoomController::ToggleDoorAtCursor()
{
    if (!Projection || !ViewCamera) return;
    if (bWalking && ToggleSwitchAhead()) return;
    if (!bWalking)
    {
        FHitResult Under;
        if (GetHitResultUnderCursor(ECC_Visibility, false, Under))
        {
            const FGuid Id = Projection->PickLight(Under.GetComponent());
            if (Document.Get().Lights.ContainsByPredicate([&](const auto &L) { return L.Id == Id && L.bSwitch; }))
            {
                ToggleSwitch(Id);
                return;
            }
        }
    }
    FGuid Door;
    FHitResult Hit;
    if (bWalking)
    {
        // Look-at door within arm's reach; otherwise the nearest door ahead.
        const FVector From = ViewCamera->GetActorLocation(), To = From + ViewCamera->GetActorForwardVector() * 300;
        if (GetWorld()->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility)) Door = Projection->PickOpening(Hit.GetComponent());
        if (!Projection->IsDoor(Door))
        {
            Door.Invalidate();
            double Best = 2000;
            const double Yaw = FMath::DegreesToRadians(WalkYaw);
            const FVector2D Ahead(FMath::Cos(Yaw), FMath::Sin(Yaw));
            for (const auto &W : Yohaku::Walls(Document.Get())) for (const auto &O : Document.Get().Openings)
            {
                double Offset;
                if (!Yohaku::IsOpenableDoor(O) || !Yohaku::OpeningOnWall(Document.Get(), O, W, Offset)) continue;
                const auto Center = W.A + (W.B - W.A).GetSafeNormal() * (Offset + O.Width / 2);
                const auto To2 = Center - WalkPosition;
                const double Dist = To2.Size();
                if (Dist < Best && FVector2D::DotProduct(To2.GetSafeNormal(), Ahead) > .5) { Best = Dist; Door = O.Id; }
            }
        }
    }
    else if (GetHitResultUnderCursor(ECC_Visibility, false, Hit))
        Door = Projection->PickOpening(Hit.GetComponent());
    if (!Projection->IsDoor(Door))
    {
        if (bWalking) Notice = TEXT("近くにドアやスイッチがありません");
        return;
    }
    if (Projection->IsDoorOpen(Door) && bWalking)
    {
        auto Closed = Projection->ClosedDoors();
        Closed.Add(Door);
        if (!Yohaku::CanWalk(Document.Get(), WalkPosition, PersonHeightCm * 10, &Closed))
        { Notice = TEXT("ドアの通り道から少し離れると閉められます"); return; }
    }
    SetDoorClosed(Door, Projection->IsDoorOpen(Door));
}
bool ARoomController::SetDoorClosed(const FGuid &Door, bool Closed)
{
    const auto *O = Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == Door; });
    if (!O || !Yohaku::IsOpenableDoor(*O) || O->Closed == Closed) return false;
    // A saved, undoable layout edit: reopening the file shows the doors as they were left.
    Yohaku::FEdit E; E.Type = Yohaku::EEditType::Opening; E.Opening = *O; E.Opening.Closed = Closed;
    return Execute(E);
}
FString ARoomController::CursorHint() const
{
    if (bWalking || bShowResearch || bShowSettings)
        return FString();
    if (bBuildingWall && Tool != ERoomTool::MoveRoom)
    {
        if (!LengthEntry.IsEmpty())
            return FString::Printf(TEXT("%s cm  Enterで確定"), *LengthEntry.Replace(TEXT("x"), TEXT(" × ")));
        return bWallRectangle ? TEXT("離して確定・数字で幅、Xのあと奥行(cm)") : TEXT("離して確定・数字で長さ(cm)");
    }
    if (HoldingFurniture())
    {
        if (!FurniturePlacementError().IsEmpty())
            return TEXT("ここには置けません");
        if (bFurniturePress)
            return TEXT("離して配置");
        return TEXT("クリックで配置・Rか右クリックで回転");
    }
    switch (Tool)
    {
    case ERoomTool::Measure:
        return MeasureStart.IsSet() && !MeasureEnd.IsSet() ? TEXT("終点をクリック") : TEXT("測る場所を2点クリック");
    case ERoomTool::SelectFurnitureSet: return TEXT("Ctrl＋クリックで選択・解除 / 選択済みの家具をドラッグ");
    case ERoomTool::DrawWall: return TEXT("ドラッグで壁・Shiftで部屋");
    case ERoomTool::AddRoom: return TEXT("対角にドラッグして部屋");
    case ERoomTool::EraseWall: return TEXT("クリックで削除");
    case ERoomTool::Eyedropper: return TEXT("クリックで同じものを持つ");
    case ERoomTool::MoveRoom: return TEXT("床をドラッグして移動");
    case ERoomTool::MoveWall: return TEXT("壁の中央か角をドラッグ");
    case ERoomTool::Polygon: return TEXT("クリックで頂点を追加");
    case ERoomTool::PlaceDoor: return TEXT("壁の上でクリックしてドア");
    case ERoomTool::PlaceWindow: return TEXT("壁の上でクリックして窓");
    case ERoomTool::PlaceColumn: return TEXT("クリックで柱を置く");
    case ERoomTool::PlaceAreaLight:
    case ERoomTool::PlaceCeilingLight:
    case ERoomTool::PlacePendantLight:
    case ERoomTool::PlacePointLight: return TEXT("クリックで照明を置く");
    case ERoomTool::PlaceSwitch: return TEXT("壁の近くをクリックしてスイッチ");
    case ERoomTool::PaintSurface: return bPaintFloor ? TEXT("ドラッグで範囲を塗る") : TEXT("クリックで壁を塗る");
    case ERoomTool::PassageStart: return TEXT("通路の始点をクリック");
    case ERoomTool::PassageEnd: return TEXT("通路の終点をクリック");
    case ERoomTool::CameraOrbit: return TEXT("ドラッグで視点を回転");
    case ERoomTool::CameraPan: return TEXT("ドラッグで視点を移動");
    case ERoomTool::WalkStart: return TEXT("クリックで立つ・ドラッグで向き");
    default: return FString();
    }
}
void ARoomController::ToggleSelectedDoor()
{
    if (Projection && Projection->IsDoor(SelectedOpening)) SetDoorClosed(SelectedOpening, Projection->IsDoorOpen(SelectedOpening));
}
bool ARoomController::IsSelectedDoorOpen() const
{
    return !Projection || Projection->IsDoorOpen(SelectedOpening);
}
void ARoomController::SetDoorSwing(bool End, bool Inward)
{
    const auto *O = Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == SelectedOpening; });
    if (O && O->Kind == Yohaku::EOpeningKind::Door)
    {
        Yohaku::FEdit E; E.Type = Yohaku::EEditType::Opening; E.Opening = *O;
        const auto Id = O->Id;
        E.Opening.HingeAtEnd = End; E.Opening.SwingInward = Inward;
        if (Execute(E)) SelectOpening(Id);
        return;
    }
    SetTool(ERoomTool::PlaceDoor);
    bHingeAtEnd = End; bSwingInward = Inward;
    Notice = TEXT("選んだ開き方でドアを配置 / 壁に合わせてクリック");
}
void ARoomController::PrepareLegacyTextFurniture()
{
    Yohaku::FAsset A; FString Error;
    if (!Yohaku::ParseTextFurniture(FurniturePrompt, A, Error)) { Notice = Error; return; }
    Cancel();
    Tool = ERoomTool::Place;
    Preview = Yohaku::FItem(); Preview.AssetId = A.Id; Preview.RoomId = ActiveRoomId;
    if (!Document.Get().Asset(A.Id)) PendingPlacementAsset = A;
    Notice = A.Name + TEXT(" / ") + A.QualitySummary + TEXT(" 左クリックで配置・Escで取消");
    FSlateApplication::Get().SetAllUserFocusToGameViewport();
}

void ARoomController::ApplyWalkLook(double X, double Y)
{
    if (!FMath::IsFinite(X) || !FMath::IsFinite(Y)) return;
    WalkYaw += X * MouseSensitivity * (bInvertMouseX ? -1 : 1);
    WalkPitch = FMath::Clamp(WalkPitch + Y * MouseSensitivity * (bInvertMouseY ? -1 : 1), -85., 85.);
}
