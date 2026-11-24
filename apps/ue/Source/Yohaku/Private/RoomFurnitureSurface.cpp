#include "RoomController.h"
#include "FurnitureSupport.h"
bool ARoomController::FurniturePointer(FVector2D &Out, double &Height, FString &Name) const
{
    Height = bPlaceOnFurniture ? HeldBaseHeight : 0;
    FVector Origin, Direction;
    if (!DeprojectMousePositionToWorld(Origin, Direction) || FMath::Abs(Direction.Z) < .00001) return false;
    if (bPlaceOnFurniture && Yohaku::PickFurnitureTop(Document.Get(), Preview, Origin * 10, Direction, Out, Height, Name)) return true;
    const double T = (Height / 10 - Origin.Z) / Direction.Z;
    if (T <= 0) return false;
    const auto P = Origin + Direction * T;
    Out = {P.X * 10, P.Y * 10};
    return true;
}
void ARoomController::SetFurnitureHeight(double Cm)
{
    if (!SelectedItem() || !FMath::IsFinite(Cm) || Cm < 0 || Cm > 3000) return;
    Yohaku::FEdit E; E.Type = Yohaku::EEditType::Move; E.Target = Selected;
    E.Item = *SelectedItem(); E.Item.BaseHeight = Cm * 10;
    Cancel();
    if (Execute(E)) bPlaceOnFurniture = false;
}
