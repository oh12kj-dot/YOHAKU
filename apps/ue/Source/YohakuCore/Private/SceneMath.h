#pragma once
#include "CoreMinimal.h"
// Shared 2D scene math. These helpers were re-invented per file (Cross x3, signed
// area x2 + absolute variant, Clamp01 x2, yaw wrapping x3 ways); the signed/absolute
// area drift risk disappears with one definition.
namespace Yohaku
{
inline double Cross2D(const FVector2D &A, const FVector2D &B) { return A.X * B.Y - A.Y * B.X; }
inline double SignedArea2D(const TArray<FVector2D> &P)
{
    double A = 0;
    for (int32 I = 0; I < P.Num(); ++I)
        A += Cross2D(P[I], P[(I + 1) % P.Num()]);
    return A / 2;
}
inline double PolygonArea2D(const TArray<FVector2D> &P) { return FMath::Abs(SignedArea2D(P)); }
inline double Clamp01(double V) { return FMath::Clamp(V, 0.0, 1.0); }
// Wraps an angle to (-Pi, Pi].
inline double WrapPi(double A)
{
    A = FMath::Fmod(A, UE_DOUBLE_TWO_PI);
    if (A > UE_DOUBLE_PI)
        A -= UE_DOUBLE_TWO_PI;
    if (A < -UE_DOUBLE_PI)
        A += UE_DOUBLE_TWO_PI;
    return A;
}
} // namespace Yohaku
