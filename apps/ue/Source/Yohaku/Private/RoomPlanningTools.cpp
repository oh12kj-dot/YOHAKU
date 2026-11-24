#include "RoomController.h"
#include "SceneProjection.h"

bool ARoomController::IsSelectedPositionLocked() const
{
    if (const auto *Item = SelectedItem()) return Item->bPositionLocked;
    const auto *Opening = Document.Get().Openings.FindByPredicate(
        [&](const Yohaku::FOpening &O) { return O.Id == SelectedOpening; });
    return Opening && Opening->bPositionLocked;
}

void ARoomController::ToggleSelectedPositionLock()
{
    const FGuid Id = SelectedItem() ? Selected : SelectedOpening;
    if (!Id.IsValid()) return;
    Cancel(); // Restore the saved position if the click originally picked up an unlocked object.
    Yohaku::FEdit Edit;
    Edit.Type = Yohaku::EEditType::TogglePositionLock;
    Edit.Target = Id;
    if (Execute(Edit))
        Notice = IsSelectedPositionLocked() ? TEXT("配置をロックしました") : TEXT("配置ロックを解除しました");
}

bool ARoomController::MeasurePoint(FVector &Out) const
{
    FHitResult Hit;
    if (GetHitResultUnderCursor(ECC_Visibility, true, Hit))
    {
        Out = Hit.ImpactPoint * 10;
        return true;
    }
    FVector2D Floor;
    if (!FloorPoint(Floor) || !Document.Get().Rooms.ContainsByPredicate(
            [&](const Yohaku::FRoom &Room) { return Yohaku::PointInRoom(Room, Floor); }))
        return false;
    Out = FVector(Floor.X, Floor.Y, 0);
    return true;
}

bool ARoomController::FurnitureSetDown(bool bToggle)
{
    if (bToggle && bDragging)
        Cancel(); // The held actor follows the pointer and could obscure the furniture being selected.
    FHitResult Hit;
    GetHitResultUnderCursor(ECC_Visibility, false, Hit);
    const auto *Actor = Cast<AYFurnitureActor>(Hit.GetActor());
    const auto *Item = Actor ? Document.Get().Items.FindByPredicate(
                                   [&](const Yohaku::FItem &Value) { return Value.Id == Actor->InstanceId; })
                             : nullptr;
    if (bToggle)
    {
        if (Item) ToggleFurnitureSelection(Item->Id);
        return true;
    }

    if (Item && FurnitureSelection.Num() >= 2 && FurnitureSelection.Contains(Item->Id))
    {
        if (Document.Get().Items.ContainsByPredicate([&](const Yohaku::FItem &SelectedFurniture) {
                return SelectedFurniture.bPositionLocked && FurnitureSelection.Contains(SelectedFurniture.Id);
            }))
        {
            Notice = TEXT("配置をロックした家具が含まれています。移動するには選択から外すかロックを解除してください");
            return true;
        }
        FVector2D Floor;
        if (FloorPoint(Floor))
            FurnitureGroupStart = Floor;
        return true;
    }

    ClearSelection();
    return false;
}

void ARoomController::ToggleFurnitureSelection(FGuid Id)
{
    if (Tool == ERoomTool::Select)
    {
        const FGuid First = SelectedItem() ? Selected : FGuid();
        ClearSelection();
        Tool = ERoomTool::SelectFurnitureSet;
        if (First.IsValid())
            FurnitureSelection.Add(First);
    }

    if (FurnitureSelection.Remove(Id) == 0)
        FurnitureSelection.Add(Id);
    if (FurnitureSelection.IsEmpty())
        Tool = ERoomTool::Select;
}

void ARoomController::AssignFurnitureRoom(Yohaku::FItem &Pose) const
{
    const auto &Scene = Document.Get();
    const auto *Asset = Scene.Asset(Pose.AssetId);
    if (!Asset) return;
    const auto Boundary = Yohaku::Footprint(Pose, *Asset);
    if (const auto *Current = Scene.Room(Pose.RoomId); Current && Yohaku::ContainsFootprint(*Current, Boundary))
        return;
    if (const auto *Room = Scene.Rooms.FindByPredicate(
            [&](const Yohaku::FRoom &Candidate) { return Yohaku::ContainsFootprint(Candidate, Boundary); }))
        Pose.RoomId = Room->Id;
}

void ARoomController::UpdateFurnitureGroup()
{
    FVector2D Floor;
    if (!FurnitureGroupStart.IsSet() || !FloorPoint(Floor))
        return;
    const FVector2D RawDelta = Floor - *FurnitureGroupStart;
    const double Step = SnapFurniture() ? 100. : .001;
    const FVector2D Delta(FMath::GridSnap(RawDelta.X, Step), FMath::GridSnap(RawDelta.Y, Step));
    if (Delta.IsNearlyZero() && FurnitureGroupPreview.IsEmpty())
        return;

    FurnitureGroupPreview.Reset(FurnitureSelection.Num());
    for (const Yohaku::FItem &Item : Document.Get().Items)
        if (FurnitureSelection.Contains(Item.Id))
        {
            auto &Pose = FurnitureGroupPreview.Add_GetRef(Item);
            Pose.X += Delta.X;
            Pose.Z += Delta.Y;
            Projection->PreviewPose(Pose);
        }
}

void ARoomController::FinishFurnitureGroup()
{
    if (!FurnitureGroupStart.IsSet())
        return;
    UpdateFurnitureGroup();
    FurnitureGroupStart.Reset();
    if (FurnitureGroupPreview.IsEmpty())
        return;
    Yohaku::FEdit Edit;
    Edit.Type = Yohaku::EEditType::MoveFurnitureSet;
    Edit.FurniturePoses = MoveTemp(FurnitureGroupPreview);
    FurnitureGroupPreview.Reset();
    for (auto &Pose : Edit.FurniturePoses)
        AssignFurnitureRoom(Pose);
    if (!Execute(Edit))
        for (const auto &Item : Document.Get().Items)
            if (FurnitureSelection.Contains(Item.Id))
                Projection->PreviewPose(Item);
}

void ARoomController::AlignFurniture(bool bAlongX, int32 Anchor)
{
    if (Tool != ERoomTool::SelectFurnitureSet || FurnitureSelection.Num() < 2 || FurnitureGroupStart.IsSet())
        return;
    const auto &Scene = Document.Get();
    const auto Coordinate = [&](const Yohaku::FItem &Item)
    {
        const auto Boundary = Yohaku::Footprint(Item, *Scene.Asset(Item.AssetId));
        FBox2D Box(ForceInit);
        for (const auto &P : Boundary) Box += P;
        const auto Point = Anchor < 0 ? Box.Min : Anchor > 0 ? Box.Max : Box.GetCenter();
        return bAlongX ? Point.X : Point.Y;
    };
    const auto *Reference = Scene.Items.FindByPredicate([&](const auto &Item) { return Item.Id == FurnitureSelection[0]; });
    if (!Reference) return;
    const double Target = Coordinate(*Reference);
    Yohaku::FEdit Edit;
    Edit.Type = Yohaku::EEditType::MoveFurnitureSet;
    for (const auto &Item : Scene.Items)
        if (FurnitureSelection.Contains(Item.Id))
        {
            auto &Pose = Edit.FurniturePoses.Add_GetRef(Item);
            const double Delta = Target - Coordinate(Item);
            if (bAlongX) Pose.X += Delta;
            else Pose.Z += Delta;
            AssignFurnitureRoom(Pose);
        }
    Execute(Edit);
}

void ARoomController::SetFurniturePrice(FGuid Id, const FString &Input)
{
    FString Digits = Input.TrimStartAndEnd();
    Digits.ReplaceInline(TEXT(","), TEXT(""));
    for (TCHAR &Ch : Digits)
        if (Ch >= TCHAR(0xFF10) && Ch <= TCHAR(0xFF19))
            Ch = TEXT('0') + (Ch - TCHAR(0xFF10));
    int32 Price = -1;
    if (!Digits.IsEmpty())
    {
        int64 Amount = 0;
        for (const TCHAR Ch : Digits)
        {
            if (Ch < TEXT('0') || Ch > TEXT('9') || (Amount = Amount * 10 + (Ch - TEXT('0'))) > MAX_int32)
            {
                Notice = TEXT("価格は0〜2,147,483,647円の整数で入力してください。空欄で未入力に戻せます");
                return;
            }
        }
        Price = static_cast<int32>(Amount);
    }
    Yohaku::FEdit Edit;
    Edit.Type = Yohaku::EEditType::SetFurniturePrice;
    Edit.Target = Id;
    Edit.Item.PriceYen = Price;
    Execute(Edit);
}
