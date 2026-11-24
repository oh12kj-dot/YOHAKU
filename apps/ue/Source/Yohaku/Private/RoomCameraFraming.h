#pragma once
#include "CoreMinimal.h"

namespace YohakuUI
{
struct FRoomCameraFrame
{
    FVector Target;
    double Distance;
};
// Fit all corners in the unobscured canvas, including perspective depth.
inline FRoomCameraFrame FrameRoom(const FBox &Bounds, const FRotator &Rotation, double TanHorizontal,
                                  double TanVertical, const FBox2D &Canvas)
{
    const auto Center = Bounds.GetCenter();
    const auto Basis = FRotationMatrix(Rotation);
    const auto Forward = Basis.GetUnitAxis(EAxis::X), Right = Basis.GetUnitAxis(EAxis::Y),
               Up = Basis.GetUnitAxis(EAxis::Z);
    const double Left = Canvas.Min.X * 2 - 1, RightEdge = Canvas.Max.X * 2 - 1, Bottom = 1 - Canvas.Max.Y * 2,
                 Top = 1 - Canvas.Min.Y * 2, CX = (Left + RightEdge) / 2, CY = (Bottom + Top) / 2;
    double Distance = 120;
    for (int32 I = 0; I < 8; ++I)
    {
        const FVector P((I & 1) ? Bounds.Max.X : Bounds.Min.X, (I & 2) ? Bounds.Max.Y : Bounds.Min.Y,
                        (I & 4) ? Bounds.Max.Z : Bounds.Min.Z);
        const auto Delta = P - Center;
        const double X = FVector::DotProduct(Delta, Right) / TanHorizontal,
                     Y = FVector::DotProduct(Delta, Up) / TanVertical, Z = FVector::DotProduct(Delta, Forward);
        Distance = FMath::Max(Distance, 20 - Z);
        Distance = FMath::Max(Distance, (Left * Z - X) / (CX - Left));
        Distance = FMath::Max(Distance, (X - RightEdge * Z) / (RightEdge - CX));
        Distance = FMath::Max(Distance, (Bottom * Z - Y) / (CY - Bottom));
        Distance = FMath::Max(Distance, (Y - Top * Z) / (Top - CY));
    }
    Distance *= 1.04;
    return {Center - Right * CX * Distance * TanHorizontal - Up * CY * Distance * TanVertical, Distance};
}
} // namespace YohakuUI
