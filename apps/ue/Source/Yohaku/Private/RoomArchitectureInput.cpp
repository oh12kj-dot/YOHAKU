#include "Components/PrimitiveComponent.h"
#include "RoomController.h"
#include "SceneProjection.h"

namespace
{
// Wall drawing snaps to existing architecture before the 50cm world grid. A room typed as 370x470cm
// has walls off the 50cm grid; grid-only snapping left new walls 20cm beside them instead of joined.
FVector2D SnapBuildPoint(const Yohaku::FScene &S, FVector2D P)
{
    constexpr double Grid = 500, Reach = 200;
    const auto Walls = Yohaku::Walls(S);
    // 1. Corners / wall ends.
    double Best = Reach;
    TOptional<FVector2D> Corner;
    for (const auto &W : Walls)
        for (const auto V : {W.A, W.B})
            if ((V - P).Size() < Best) { Best = (V - P).Size(); Corner = V; }
    if (Corner) return *Corner;
    // 2. Onto a wall line (T junction), keeping the along-wall position on the grid when the wall is straight.
    Best = Reach * .75;
    TOptional<FVector2D> OnWall;
    for (const auto &W : Walls)
    {
        const auto D = W.B - W.A;
        if (D.SizeSquared() < 1) continue;
        const double T = FMath::Clamp(FVector2D::DotProduct(P - W.A, D) / D.SizeSquared(), 0., 1.);
        const auto Q = W.A + D * T;
        if ((Q - P).Size() >= Best) continue;
        Best = (Q - P).Size();
        auto R = Q;
        if (FMath::Abs(D.X) < .5) R.Y = FMath::Clamp(FMath::GridSnap(P.Y, Grid), FMath::Min(W.A.Y, W.B.Y), FMath::Max(W.A.Y, W.B.Y));
        else if (FMath::Abs(D.Y) < .5) R.X = FMath::Clamp(FMath::GridSnap(P.X, Grid), FMath::Min(W.A.X, W.B.X), FMath::Max(W.A.X, W.B.X));
        OnWall = R;
    }
    if (OnWall) return *OnWall;
    // 3. Line up with existing corners on each axis, otherwise the grid.
    FVector2D Out(FMath::GridSnap(P.X, Grid), FMath::GridSnap(P.Y, Grid));
    double BestX = Reach * .75, BestY = Reach * .75;
    for (const auto &W : Walls)
        for (const auto V : {W.A, W.B})
        {
            if (FMath::Abs(V.X - P.X) < BestX) { BestX = FMath::Abs(V.X - P.X); Out.X = V.X; }
            if (FMath::Abs(V.Y - P.Y) < BestY) { BestY = FMath::Abs(V.Y - P.Y); Out.Y = V.Y; }
        }
    return Out;
}
}

bool ARoomController::TypedLengths(double &First, TOptional<double> &Second) const
{
    // Centimetres, as the dimension labels show them: "370" or "370x470" for a room.
    FString A, B;
    if (!LengthEntry.Split(TEXT("x"), &A, &B)) A = LengthEntry;
    auto Parse = [](const FString &T, double &Out) {
        if (T.IsEmpty() || !T.IsNumeric()) return false;
        Out = FCString::Atod(*T) * 10;
        return FMath::IsFinite(Out) && Out >= 100 && Out <= 50000;
    };
    if (!Parse(A, First)) return false;
    Second.Reset();
    double D;
    if (!B.IsEmpty() && Parse(B, D)) Second = D;
    return true;
}
bool ARoomController::TypeBuildLength(const FKey &Key)
{
    if (!bBuildingWall || Tool == ERoomTool::MoveRoom) return false;
    static const FKey Digits[] = {EKeys::Zero, EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four,
                                  EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
    static const FKey Pad[] = {EKeys::NumPadZero, EKeys::NumPadOne, EKeys::NumPadTwo, EKeys::NumPadThree, EKeys::NumPadFour,
                               EKeys::NumPadFive, EKeys::NumPadSix, EKeys::NumPadSeven, EKeys::NumPadEight, EKeys::NumPadNine};
    bool Changed = false;
    for (int32 I = 0; I < 10; ++I)
        if ((Key == Digits[I] || Key == Pad[I]) && LengthEntry.Len() < 12) { LengthEntry.AppendInt(I); Changed = true; }
    if ((Key == EKeys::Period || Key == EKeys::Decimal) && LengthEntry.Len() < 12) { LengthEntry += TEXT("."); Changed = true; }
    if ((Key == EKeys::X || Key == EKeys::Multiply || Key == EKeys::Comma) && bWallRectangle && !LengthEntry.Contains(TEXT("x")) &&
        !LengthEntry.IsEmpty()) { LengthEntry += TEXT("x"); Changed = true; }
    if (Key == EKeys::BackSpace && !LengthEntry.IsEmpty()) { LengthEntry.LeftChopInline(1); Changed = true; }
    if (Key == EKeys::Enter)
    {
        double L; TOptional<double> D;
        if (!TypedLengths(L, D)) { Notice = TEXT("長さはcmで入力してください（10〜5000cm）"); return true; }
        LastBuildPointer.Reset();
        UpdateBuildGesture();
        CommitBuildGesture();
        return true;
    }
    if (Changed)
    {
        LastBuildPointer.Reset();
        UpdateBuildGesture();
    }
    return Changed;
}

bool ARoomController::WallUnderCursor(const TArray<Yohaku::FWallSegment> &Ws, Yohaku::FWallSegment &Out, FVector2D &At) const
{
    FVector Origin, Direction;
    if (!DeprojectMousePositionToWorld(Origin, Direction))
        return false;
    return Yohaku::FirstWallOnRay(Ws, Origin * 10, Direction, bWalking, Out, At);
}
bool ARoomController::NearestWall(FVector2D P, Yohaku::FWallSegment &Out, double Limit) const
{
    bool Found = false;
    for (const auto &W : Yohaku::Walls(Document.Get()))
    {
        auto D = W.B - W.A;
        double T = FMath::Clamp(FVector2D::DotProduct(P - W.A, D) / D.SizeSquared(), 0., 1.);
        double WallDistance = (P - W.A - T * D).Size();
        if (WallDistance < Limit - .001 || (FMath::Abs(WallDistance - Limit) < .001 && W.RoomId == ActiveRoomId))
        {
            Out = W;
            Limit = WallDistance;
            Found = true;
        }
    }
    return Found;
}
const Yohaku::FColumn *ARoomController::SelectedColumnData() const
{
    if (bMovingColumn)
        return &PreviewColumn;
    return Document.Get().Columns.FindByPredicate([&](const auto &C) { return C.Id == SelectedColumn; });
}
const Yohaku::FLight *ARoomController::SelectedLightData() const
{
    if (bMovingLight)
        return &PreviewLight;
    return Document.Get().Lights.FindByPredicate([&](const auto &L) { return L.Id == SelectedLight; });
}
void ARoomController::ClearSelection()
{
    Cancel();
    Selected.Invalidate();
    SelectedWall.Invalidate();
    SelectedOpening.Invalidate();
    SelectedColumn.Invalidate();
    SelectedLight.Invalidate();
    bRoomSelected = false;
    Refresh();
}
void ARoomController::StartPainting(int32 Finish, bool Floor)
{
    ClearSelection();
    Tool = ERoomTool::PaintSurface;
    PaintFinish = Finish;
    bPaintFloor = Floor;
    Notice = Floor ? TEXT("床をドラッグして範囲を塗る / Shiftで部屋全体 / Escで取消")
                   : TEXT("壁をクリックして塗る / Shiftで部屋の壁全体 / Escで終了");
}
void ARoomController::EditColumn(const Yohaku::FColumn &C)
{
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Column;
    E.Column = C;
    Cancel();
    SelectedColumn = E.Column.Id;
    Execute(E);
}
void ARoomController::EditLight(const Yohaku::FLight &L)
{
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Light;
    E.Light = L;
    Cancel();
    SelectedLight = E.Light.Id;
    Execute(E);
}
void ARoomController::SetRoomLighting(double Intensity, double Temperature, bool bOn)
{
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::RoomLighting;
    E.RoomId = ActiveRoomId;
    E.Room.LightIntensity = Intensity;
    E.Room.LightTemperature = Temperature;
    E.Room.bRoomLight = bOn;
    Execute(E);
}
void ARoomController::SetPendantStyle(Yohaku::EPendantStyle Style)
{
    // With a pendant selected, change that pendant (undoable); otherwise choose the shape for the next one.
    const auto *L = Document.Get().Lights.FindByPredicate([&](const auto &V) { return V.Id == SelectedLight; });
    if (L && L->bPendant)
    {
        if (L->PendantStyle == Style)
            return;
        Yohaku::FEdit E;
        E.Type = Yohaku::EEditType::Light;
        E.Light = *L;
        E.Light.PendantStyle = Style;
        const FGuid Id = L->Id;
        if (Execute(E))
            SelectedLight = Id;
        return;
    }
    DraftPendantStyle = Style;
}
bool ARoomController::SwitchOnWall(FVector2D P, Yohaku::FLight &L) const
{
    Yohaku::FWallSegment W;
    if (!NearestWall(P, W, 800))
        return false;
    const FVector2D D = W.B - W.A;
    if (D.SizeSquared() < 1)
        return false;
    const double T = FMath::Clamp(FVector2D::DotProduct(P - W.A, D) / D.SizeSquared(), 0., 1.);
    // Keep the plate (70 mm wide) on the wall, clear of the corners.
    const double Margin = FMath::Min(.5, 80 / D.Size());
    const FVector2D Foot = W.A + D * FMath::Clamp(T, Margin, 1 - Margin);
    FVector2D N = FVector2D(-D.Y, D.X).GetSafeNormal();
    // The room side: the side of the clicked point, or else the side inside the wall's room.
    const auto *R = Document.Get().Room(W.RoomId);
    const double Side = FVector2D::DotProduct(P - Foot, N);
    if (FMath::Abs(Side) > 1 ? Side < 0 : (R && !Yohaku::PointInRoom(*R, Foot + N * 100)))
        N = -N;
    const FVector2D At = Foot + N * 56; // wall faces are 50 mm from the wall line
    FGuid Room;
    for (const auto &V : Document.Get().Rooms)
        if (Yohaku::PointInRoom(V, At))
        {
            Room = V.Id;
            break;
        }
    if (!Room.IsValid())
        return false;
    L.RoomId = Room;
    L.X = At.X;
    L.Z = At.Y;
    L.Yaw = FMath::Atan2(N.Y, N.X);
    return true;
}
bool ARoomController::ToggleSwitch(const FGuid &Id)
{
    const auto *S = Document.Get().Lights.FindByPredicate([&](const auto &V) { return V.Id == Id && V.bSwitch; });
    if (!S)
        return false;
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::ToggleSwitch;
    E.Target = Id;
    if (!Execute(E))
        return false;
    const auto *After = Document.Get().Lights.FindByPredicate([&](const auto &V) { return V.Id == Id; });
    Notice = After && After->bOn ? TEXT("部屋の照明をつけました") : TEXT("部屋の照明を消しました");
    return true;
}
void ARoomController::SetLightOn(const FGuid &Id, bool bOn)
{
    const auto *L = Document.Get().Lights.FindByPredicate([&](const auto &V) { return V.Id == Id; });
    if (!L || L->bOn == bOn)
        return;
    // A saved, undoable layout edit, like opening a door.
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Light;
    E.Light = *L;
    E.Light.bOn = bOn;
    if (Execute(E))
        SelectedLight = Id;
}
bool ARoomController::HandleArchitectureDown(FVector2D P)
{
    if (bMovingColumn || bMovingLight)
    {
        UpdateArchitecturePointer();
        Yohaku::FEdit E;
        E.Type = bMovingColumn ? Yohaku::EEditType::Column : Yohaku::EEditType::Light;
        E.Column = PreviewColumn;
        E.Light = PreviewLight;
        if (Execute(E))
        {
            bMovingColumn = bMovingLight = false;
            Refresh();
        }
        return true;
    }
    if (Tool == ERoomTool::PlaceDoor || Tool == ERoomTool::PlaceWindow)
    {
        UpdateOpeningPreview(P);
        if (bWallPreviewValid)
        {
            const bool Moving = SelectedOpening.IsValid();
            const auto Draft = OpeningDraft;
            WallPreview.Reset();
            if (Execute(BuildGesture))
            {
                if (Moving)
                {
                    OpeningDraft.Reset();
                    Tool = ERoomTool::Select;
                }
                else
                {
                    OpeningDraft = Yohaku::FOpening();
                    OpeningDraft->Kind = Draft->Kind;
                    OpeningDraft->WindowType = Draft->WindowType;
                }
            }
        }
        return true;
    }
    if (Tool == ERoomTool::DrawWall || Tool == ERoomTool::AddRoom)
    {
        BuildStart = SnapBuildPoint(Document.Get(), P);
        LengthEntry.Reset();
        bWallRectangle = Tool == ERoomTool::AddRoom || ModifierKeys.Contains(EKeys::LeftShift) ||
                         ModifierKeys.Contains(EKeys::RightShift);
        LastBuildPointer.Reset();
        bBuildingWall = true;
        UpdateBuildGesture();
        return true;
    }
    FHitResult Hit;
    GetHitResultUnderCursor(ECC_Visibility, false, Hit);
    if (Tool == ERoomTool::MoveRoom)
    {
        const auto Id = Projection->PickFloor(Hit.GetComponent());
        if (!Id.IsValid())
            return true;
        ActiveRoomId = Id;
        BuildStart = P;
        LastBuildPointer.Reset();
        bBuildingWall = true;
        bWallRectangle = false;
        UpdateBuildGesture();
        return true;
    }
    if (Tool == ERoomTool::Eyedropper)
    {
        if (const auto *Actor = Cast<AYFurnitureActor>(Hit.GetActor()))
        {
            StartPlacementAsset(Actor->AssetId);
            return true;
        }
        const auto WallId = Projection->PickWall(Hit.GetComponent());
        const auto Ws = Yohaku::Walls(Document.Get());
        if (const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == WallId; }))
        {
            StartPainting(W->Finish, false);
            return true;
        }
        const auto RoomId = Projection->PickFloor(Hit.GetComponent());
        if (const auto *R = Document.Get().Room(RoomId))
        {
            int32 Finish = R->FloorFinish;
            const int32 X = FMath::FloorToInt32(P.X / 500), Z = FMath::FloorToInt32(P.Y / 500);
            if (const auto *C = Document.Get().FloorCells.FindByPredicate(
                    [&](const auto &V) { return V.RoomId == RoomId && V.X == X && V.Z == Z; }))
                Finish = C->Finish;
            StartPainting(Finish, true);
        }
        return true;
    }
    const FGuid Column = Projection->PickColumn(Hit.GetComponent()), Light = Projection->PickLight(Hit.GetComponent());
    if (Tool == ERoomTool::Select && (Column.IsValid() || Light.IsValid()))
    {
        ClearSelection();
        SelectedColumn = Column;
        SelectedLight = Light;
        if (const auto *C = SelectedColumnData())
        {
            PreviewColumn = *C;
            ActiveRoomId = C->RoomId;
            GrabOffset = FVector2D(C->X, C->Z) - P;
            bMovingColumn = true;
        }
        if (const auto *L = SelectedLightData())
        {
            PreviewLight = *L;
            ActiveRoomId = L->RoomId;
            if (L->bSwitch)
                PointerAtHeight(L->Height, P);
            GrabOffset = FVector2D(L->X, L->Z) - P;
            bMovingLight = true;
        }
        float MouseX = 0, MouseY = 0;
        GetMousePosition(MouseX, MouseY);
        DragPointerStart = {MouseX, MouseY};
        bDragMoved = false;
        Refresh();
        return true;
    }
    const FGuid Opening = Projection->PickOpening(Hit.GetComponent());
    if (Tool == ERoomTool::Select && Opening.IsValid())
    {
        ClearSelection();
        SelectOpening(Opening);
        const auto *O = Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == Opening; });
        if (O && !O->bPositionLocked)
        {
            OpeningDraft = *O;
            Tool = O->Kind == Yohaku::EOpeningKind::Door ? ERoomTool::PlaceDoor : ERoomTool::PlaceWindow;
        }
        Refresh();
        return true;
    }
    if (Tool == ERoomTool::PlaceSwitch)
    {
        Yohaku::FEdit E;
        E.Type = Yohaku::EEditType::Light;
        E.Light.bSwitch = true;
        E.Light.bArea = false;
        E.Light.Height = Yohaku::FLight::SwitchHeight;
        E.Light.Pitch = 0;
        E.Light.Intensity = 0;
        if (!SwitchOnWall(P, E.Light))
        {
            Notice = TEXT("壁の近くをクリックしてください（スイッチは壁に付きます）");
            return true;
        }
        // Shows the room's current state.
        E.Light.bOn = Document.Get().Lights.ContainsByPredicate(
            [&](const auto &V) { return !V.bSwitch && V.RoomId == E.Light.RoomId && V.bOn; });
        ActiveRoomId = E.Light.RoomId;
        if (Execute(E))
        {
            SelectedLight = E.Light.Id;
            Tool = ERoomTool::Select;
            Notice = TEXT("スイッチを付けました。歩いて見るときにEキーかクリックで部屋の照明を切り替えます");
            Refresh();
        }
        return true;
    }
    if (Tool == ERoomTool::PlaceColumn || Tool == ERoomTool::PlaceAreaLight || Tool == ERoomTool::PlacePointLight ||
        Tool == ERoomTool::PlaceCeilingLight || Tool == ERoomTool::PlacePendantLight)
    {
        for (const auto &R : Document.Get().Rooms)
            if (Yohaku::PointInRoom(R, P))
            {
                ActiveRoomId = R.Id;
                break;
            }
        double Step = bSnap ? 100. : 1.;
        P.X = FMath::GridSnap(P.X, Step);
        P.Y = FMath::GridSnap(P.Y, Step);
        Yohaku::FEdit E;
        if (Tool == ERoomTool::PlaceColumn)
        {
            E.Type = Yohaku::EEditType::Column;
            E.Column.RoomId = ActiveRoomId;
            E.Column.X = P.X;
            E.Column.Z = P.Y;
            E.Column.Height = CurrentRoom().Height;
            if (Execute(E))
            {
                SelectedColumn = E.Column.Id;
                Tool = ERoomTool::Select;
                Refresh();
            }
        }
        else
        {
            E.Type = Yohaku::EEditType::Light;
            E.Light.RoomId = ActiveRoomId;
            E.Light.X = P.X;
            E.Light.Z = P.Y;
            E.Light.Height = CurrentRoom().Height - 200;
            E.Light.bArea = Tool == ERoomTool::PlaceAreaLight;
            // Ceiling lights sit on the ceiling: a 4000 lm daylight-white disc, or a warm 1500 lm pendant.
            E.Light.bCeiling = Tool == ERoomTool::PlaceCeilingLight || Tool == ERoomTool::PlacePendantLight;
            E.Light.bPendant = Tool == ERoomTool::PlacePendantLight;
            E.Light.PendantStyle = E.Light.bPendant ? DraftPendantStyle : Yohaku::EPendantStyle::Cone;
            if (E.Light.bCeiling)
            {
                E.Light.Height = CurrentRoom().Height;
                E.Light.Pitch = -90;
                E.Light.Intensity = E.Light.bPendant ? 1500 : 4000;
                E.Light.Temperature = E.Light.bPendant ? 2700 : 5000;
            }
            if (Execute(E))
            {
                SelectedLight = E.Light.Id;
                Tool = ERoomTool::Select;
                Refresh();
            }
        }
        return true;
    }
    if (Tool == ERoomTool::EraseWall)
    {
        Yohaku::FEdit Remove;
        bool Target = false;
        if (Opening.IsValid())
        {
            Remove.Type = Yohaku::EEditType::RemoveOpening;
            Remove.Target = Opening;
            Target = true;
        }
        else if (Column.IsValid())
        {
            Remove.Type = Yohaku::EEditType::RemoveColumn;
            Remove.Target = Column;
            Target = true;
        }
        else if (Light.IsValid())
        {
            Remove.Type = Yohaku::EEditType::RemoveLight;
            Remove.Target = Light;
            Target = true;
        }
        else if (const auto *A = Cast<AYFurnitureActor>(Hit.GetActor()))
        {
            Remove.Type = Yohaku::EEditType::Remove;
            Remove.Target = A->InstanceId;
            Target = true;
        }
        if (Target)
        {
            Execute(Remove);
            return true;
        }
        Yohaku::FWallSegment W;
        const auto Id = Projection->PickWall(Hit.GetComponent());
        const auto Ws = Yohaku::Walls(Document.Get());
        const auto *Picked = Ws.FindByPredicate([&](const auto &V) { return V.Id == Id; });
        if (Picked)
            W = *Picked;
        if (Picked || NearestWall(P, W))
        {
            Yohaku::FEdit E;
            E.Type = Yohaku::EEditType::EraseWall;
            E.WallId = W.Id;
            Execute(E);
        }
        return true;
    }
    if (Tool != ERoomTool::MoveWall && Tool != ERoomTool::PlaceDoor && Tool != ERoomTool::PlaceWindow &&
        Tool != ERoomTool::PaintSurface)
        return false;
    const FGuid WallId = Projection->PickWall(Hit.GetComponent());
    const auto Walls = Yohaku::Walls(Document.Get());
    Yohaku::FWallSegment W;
    const auto *Picked = Walls.FindByPredicate([&](const auto &V) { return V.Id == WallId; });
    bool HasWall = Picked != nullptr;
    if (Picked)
        W = *Picked;
    else
        HasWall = NearestWall(P, W);
    bVertexWallDrag = false;
    if (Tool == ERoomTool::MoveWall)
    {
        float MouseX = 0, MouseY = 0;
        GetMousePosition(MouseX, MouseY);
        double Closest = 144;
        for (const auto &Candidate : Walls)
        {
            FVector2D Screen;
            if (ProjectWorldLocationToScreen({Candidate.A.X / 10, Candidate.A.Y / 10, 0}, Screen))
            {
                const double D = FVector2D::DistSquared(Screen, {MouseX, MouseY});
                if (D < Closest)
                {
                    W = Candidate;
                    HasWall = true;
                    Closest = D;
                    bVertexWallDrag = true;
                }
            }
        }
    }
    if (Tool == ERoomTool::PaintSurface)
    {
        const bool Shift = ModifierKeys.Contains(EKeys::LeftShift) || ModifierKeys.Contains(EKeys::RightShift);
        if (bPaintFloor)
        {
            const auto Room = Projection->PickFloor(Hit.GetComponent());
            if (!Room.IsValid())
                return true;
            ActiveRoomId = PaintRoom = Room;
            if (Shift)
            {
                Yohaku::FEdit E;
                E.Type = Yohaku::EEditType::Surface;
                E.RoomId = Room;
                E.Surface = Yohaku::ESurface::Floor;
                E.Finish = PaintFinish;
                Execute(E);
            }
            else
            {
                PaintStart = {FMath::FloorToInt32(P.X / 500), FMath::FloorToInt32(P.Y / 500)};
                LastBuildPointer.Reset();
                bPaintingCells = true;
                UpdateBuildGesture();
            }
        }
        else if (HasWall)
        {
            Yohaku::FEdit E;
            E.Type = Shift && W.RoomId.IsValid() ? Yohaku::EEditType::PaintRoomWalls : Yohaku::EEditType::Surface;
            E.RoomId = W.RoomId;
            E.WallId = W.Id;
            E.Finish = PaintFinish;
            Execute(E);
        }
        return true;
    }
    if (!HasWall)
    {
        Notice = TEXT("壁または壁の中央のハンドルを選んでください");
        return true;
    }
    ActiveRoomId = W.RoomId;
    Selected.Invalidate();
    SelectedColumn.Invalidate();
    SelectedLight.Invalidate();
    SelectedWall = W.Id;
    bRoomSelected = true;
    if (Tool == ERoomTool::MoveWall)
    {
        bMovingWall = true;
        WallDragStart = P;
        WallDelta = FVector2D::ZeroVector;
        bWallPreviewValid = true;
        WallPreview = Document.Get();
        Refresh();
        return true;
    }
    return true;
}

bool ARoomController::UpdateArchitecturePointer()
{
    if (UpdateBuildGesture())
        return true;
    FVector2D P;
    if (Tool == ERoomTool::PlaceDoor || Tool == ERoomTool::PlaceWindow)
    {
        if (FloorPoint(P))
            UpdateOpeningPreview(P);
        return true;
    }
    if (bRightGesture && (bMovingColumn || bMovingLight))
        return true;
    if (!(bMovingWall || bMovingColumn || bMovingLight))
        return false;
    if (!PointerAtHeight(bMovingLight && PreviewLight.bSwitch ? PreviewLight.Height : 0, P))
        return true;
    const double Step = bSnap ? 100. : 1.;
    if (bMovingWall)
    {
        WallDelta = P - WallDragStart;
        const auto Walls = Yohaku::Walls(Document.Get());
        const auto *W = Walls.FindByPredicate([&](const auto &V) { return V.Id == SelectedWall; });
        if (!W)
            return true;
        auto D = (W->B - W->A).GetSafeNormal();
        auto N = FVector2D(-D.Y, D.X);
        WallDelta = bVertexWallDrag ? FVector2D(FMath::GridSnap(WallDelta.X, Step), FMath::GridSnap(WallDelta.Y, Step))
                                    : N * FMath::GridSnap(FVector2D::DotProduct(WallDelta, N), Step);
        Yohaku::FEdit E;
        E.Type = bVertexWallDrag ? Yohaku::EEditType::MoveVertex : Yohaku::EEditType::MoveWall;
        E.WallId = SelectedWall;
        E.Delta = WallDelta;
        Yohaku::FScene Candidate;
        FString Error;
        bWallPreviewValid = Yohaku::Apply(Document.Get(), E, Candidate, Error);
        if (bWallPreviewValid)
        {
            WallPreview = MoveTemp(Candidate);
            Projection->Reconcile(*WallPreview, Selected);
            Notice = TEXT("ドラッグで壁を移動 / 離して確定 / Escで中止");
        }
        else
        {
            WallPreview.Reset();
            Projection->Reconcile(Document.Get(), Selected);
            Notice = Error;
        }
        return true;
    }
    float X, Y;
    GetMousePosition(X, Y);
    bDragMoved |= FVector2D::DistSquared(DragPointerStart, {X, Y}) >= 9;
    if (!bDragMoved)
        return true;
    auto Position = P + GrabOffset;
    Position.X = FMath::GridSnap(Position.X, Step);
    Position.Y = FMath::GridSnap(Position.Y, Step);
    if (bMovingColumn)
    {
        PreviewColumn.X = Position.X;
        PreviewColumn.Z = Position.Y;
        Projection->PreviewColumn(PreviewColumn);
    }
    else if (PreviewLight.bSwitch)
    {
        // Project at the height of the plate so perspective does not push the pointer away from the wall.
        if (SwitchOnWall(P + GrabOffset, PreviewLight))
            Projection->PreviewLight(PreviewLight);
    }
    else
    {
        PreviewLight.X = Position.X;
        PreviewLight.Z = Position.Y;
        Projection->PreviewLight(PreviewLight);
    }
    return true;
}
bool ARoomController::HandleArchitectureUp()
{
    if (bBuildingWall || bPaintingCells)
    {
        UpdateBuildGesture();
        CommitBuildGesture();
        return true;
    }
    if (bMovingWall)
    {
        UpdateArchitecturePointer();
        const bool Valid = bWallPreviewValid;
        bMovingWall = false;
        WallPreview.Reset();
        if (Valid)
        {
            Yohaku::FEdit E;
            E.Type = bVertexWallDrag ? Yohaku::EEditType::MoveVertex : Yohaku::EEditType::MoveWall;
            E.WallId = SelectedWall;
            E.Delta = WallDelta;
            Execute(E);
        }
        Refresh();
        return true;
    }
    if (bMovingLight && PreviewLight.bSwitch && Document.Get().Lights.ContainsByPredicate(
            [this](const auto &L) { return L.Id == PreviewLight.Id; }))
    {
        UpdateArchitecturePointer();
        if (!bDragMoved)
            return true; // A click still picks up the switch for a second click to place it.
        bMovingLight = false;
        EditLight(PreviewLight);
        return true;
    }
    if (bMovingColumn || bMovingLight)
        return true;
    return false;
}

bool ARoomController::UpdateBuildGesture()
{
    if (!bBuildingWall && !bPaintingCells)
        return false;
    FVector2D P;
    if (!FloorPoint(P))
        return true;
    return UpdateBuildGesture(P);
}
bool ARoomController::UpdateBuildGesture(FVector2D P)
{
    const auto Relative=Tool==ERoomTool::MoveRoom?P-BuildStart:P;
    const bool Drawing = bBuildingWall && Tool != ERoomTool::MoveRoom;
    const FVector2D Quantized=Drawing?SnapBuildPoint(Document.Get(),P):bBuildingWall?FVector2D(FMath::GridSnap(Relative.X,500.),FMath::GridSnap(Relative.Y,500.)):FVector2D(FMath::FloorToDouble(P.X/500),FMath::FloorToDouble(P.Y/500));
    if (LastBuildPointer.IsSet() && LastBuildPointer->Equals(Quantized, .001))
        return true;
    LastBuildPointer = Quantized;
    BuildGesture = Yohaku::FEdit();
    if (bBuildingWall && Tool == ERoomTool::MoveRoom)
    {
        BuildGesture.Type = Yohaku::EEditType::MoveRoom;
        BuildGesture.RoomId = ActiveRoomId;
        BuildGesture.Delta = {FMath::GridSnap(P.X - BuildStart.X, 500.), FMath::GridSnap(P.Y - BuildStart.Y, 500.)};
    }
    else if (bBuildingWall)
    {
        P = Quantized;
        double TypedA = 0;
        TOptional<double> TypedB;
        const bool Typed = TypedLengths(TypedA, TypedB);
        if (Typed && bWallRectangle)
        {
            // Typed width (x) and depth (y) grow from the start corner toward the pointer.
            const auto D = P - BuildStart;
            P.X = BuildStart.X + (D.X < 0 ? -TypedA : TypedA);
            if (TypedB) P.Y = BuildStart.Y + (D.Y < 0 ? -*TypedB : *TypedB);
        }
        if (bWallRectangle)
        {
            BuildGesture.Type = Yohaku::EEditType::AddRoom;
            BuildGesture.Room = Yohaku::FRoom::Rectangle(
                FMath::Min(P.X, BuildStart.X), FMath::Min(P.Y, BuildStart.Y), FMath::Abs(P.X - BuildStart.X),
                FMath::Abs(P.Y - BuildStart.Y), FString::Printf(TEXT("部屋%d"), Document.Get().Rooms.Num() + 1));
        }
        else
        {
            auto D = P - BuildStart;
            if (FMath::Abs(D.X) > 2 * FMath::Abs(D.Y))
                P.Y = BuildStart.Y;
            else if (FMath::Abs(D.Y) > 2 * FMath::Abs(D.X))
                P.X = BuildStart.X;
            else
            {
                const double L = FMath::Max(FMath::Abs(D.X), FMath::Abs(D.Y));
                P = BuildStart + FVector2D(FMath::Sign(D.X) * L, FMath::Sign(D.Y) * L);
            }
            if (Typed)
            {
                auto Direction = (P - BuildStart).GetSafeNormal();
                if (Direction.IsNearlyZero()) Direction = FVector2D(1, 0);
                P = BuildStart + Direction * TypedA;
            }
            BuildGesture.Type = Yohaku::EEditType::DrawWall;
            BuildGesture.StrokeWall.A = BuildStart;
            BuildGesture.StrokeWall.B = P;
            BuildGesture.StrokeWall.Height = CurrentRoom().Height;
        }
    }
    else
    {
        BuildGesture.Type = Yohaku::EEditType::PaintCells;
        BuildGesture.RoomId = PaintRoom;
        BuildGesture.Finish = PaintFinish;
        const FIntPoint End(FMath::FloorToInt32(P.X / 500), FMath::FloorToInt32(P.Y / 500));
        const int32 MinX = FMath::Min(PaintStart.X, End.X), MaxX = FMath::Max(PaintStart.X, End.X),
                    MinZ = FMath::Min(PaintStart.Y, End.Y), MaxZ = FMath::Max(PaintStart.Y, End.Y);
        if (int64(MaxX - MinX + 1) * (MaxZ - MinZ + 1) <= 8192)
            for (int32 X = MinX; X <= MaxX; ++X)
                for (int32 Z = MinZ; Z <= MaxZ; ++Z)
                    BuildGesture.Cells.Add({X, Z});
        else
        {
            bWallPreviewValid = false;
            WallPreview.Reset();
            Notice = TEXT("一度に塗る範囲が大きすぎます");
            Projection->Reconcile(Document.Get(), Selected);
            return true;
        }
    }
    Yohaku::FScene Candidate;
    FString Error;
    bWallPreviewValid = Yohaku::Apply(Document.Get(), BuildGesture, Candidate, Error);
    if (bWallPreviewValid)
    {
        WallPreview = MoveTemp(Candidate);
        Projection->Reconcile(*WallPreview, Selected);
        Notice = TEXT("離して確定 / Escで取消");
    }
    else
    {
        WallPreview.Reset();
        Projection->Reconcile(Document.Get(), Selected);
        Notice = Error;
    }
    return true;
}

void ARoomController::CommitBuildGesture()
{
    const bool Valid = bWallPreviewValid;
    bBuildingWall = bPaintingCells = false;
    LengthEntry.Reset();
    WallPreview.Reset();
    if (Valid)
        Execute(BuildGesture);
    else
        Refresh();
}

bool ARoomController::UpdateOpeningPreview(FVector2D P)
{
    if (!OpeningDraft.IsSet())
        return false;
    // Pick against the layout's walls, not the rendered meshes: the preview itself cuts an (open) doorway under the
    // cursor, so a mesh trace on the next frame went through that hole, hit another wall or the floor, and the
    // door jumped back and forth.
    const auto Ws = Yohaku::Walls(Document.Get());
    Yohaku::FWallSegment W;
    FVector2D OnWall;
    if (WallUnderCursor(Ws, W, OnWall))
        P = OnWall;
    else if (!NearestWall(P, W))
    {
        bWallPreviewValid = false;
        WallPreview.Reset();
        Projection->Reconcile(Document.Get(), Selected);
        Notice = TEXT("配置する壁にカーソルを合わせてください / Escで取消");
        return false;
    }
    BuildGesture = Yohaku::FEdit();
    BuildGesture.Type = Yohaku::EEditType::Opening;
    auto &O = BuildGesture.Opening;
    O = *OpeningDraft;
    O.WallId = W.Id;
    O.OtherWallId.Invalidate();
    O.Width = OpeningWidth;
    O.Height = OpeningHeight;
    O.Sill = OpeningSill;
    O.WindowType = O.Kind == Yohaku::EOpeningKind::Window ? OpeningWindowType : Yohaku::EWindowType::Generic;
    O.HingeAtEnd = bHingeAtEnd;
    O.SwingInward = bSwingInward;
    const auto D = W.B - W.A;
    const double Limit = D.Size() - O.Width;
    O.Offset = FMath::Clamp(
        // Same rule as furniture: Alt held releases the 10 cm steps.
        FMath::GridSnap(FVector2D::DotProduct(P - W.A, D.GetSafeNormal()) - O.Width / 2, SnapFurniture() ? 100. : 1.), 0.,
        FMath::Max(0., Limit));
    for (const auto &Other : Ws)
        if (Other.Id != W.Id && Other.RoomId != W.RoomId && Other.A.Equals(W.B, .001) && Other.B.Equals(W.A, .001))
            O.OtherWallId = Other.Id;
    Yohaku::FScene Candidate;
    FString Error;
    bWallPreviewValid = Yohaku::Apply(Document.Get(), BuildGesture, Candidate, Error);
    if (bWallPreviewValid)
    {
        WallPreview = MoveTemp(Candidate);
        Projection->Reconcile(*WallPreview, Selected);
        Notice = TEXT("左クリックで配置 / Escで元に戻す");
    }
    else
    {
        WallPreview.Reset();
        Projection->Reconcile(Document.Get(), Selected);
        Notice = Error;
    }
    return bWallPreviewValid;
}
