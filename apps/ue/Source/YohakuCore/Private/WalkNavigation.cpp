#include "WalkNavigation.h"
namespace Yohaku
{
namespace
{
double SegmentDistance(FVector2D P, FVector2D A, FVector2D B)
{
    const auto D = B - A;
    if (D.SizeSquared() < .001) return (P - A).Size();
    return (P - A - D * FMath::Clamp(FVector2D::DotProduct(P - A, D) / D.SizeSquared(), 0., 1.)).Size();
}
bool NearBox(FVector2D P, FVector2D At, double Yaw, FVector Center, FVector Size)
{
    const auto D = P - At;
    const double C = FMath::Cos(Yaw), S = FMath::Sin(Yaw);
    const FVector2D Local(C * D.X - S * D.Y - Center.X, S * D.X + C * D.Y - Center.Y);
    const double X = FMath::Max(0., FMath::Abs(Local.X) - Size.X / 2);
    const double Y = FMath::Max(0., FMath::Abs(Local.Y) - Size.Y / 2);
    return X * X + Y * Y < WalkRadius * WalkRadius;
}
}
bool CanWalk(const FScene &S, FVector2D P, double Height, const TSet<FGuid> *ClosedDoors)
{
    if (!FMath::IsFinite(P.X) || !FMath::IsFinite(P.Y) || !FMath::IsFinite(Height) || Height < 800 || Height > 2200) return false;
    bool Floor = false;
    for (const auto &R : S.Rooms) if (PointInRoom(R, P) && Height + 20 <= R.Height) Floor = true;
    if (!Floor) return false;
    for (int32 I = 0; I < 16; ++I)
    {
        const double A = I * UE_DOUBLE_TWO_PI / 16;
        const auto Edge = P + FVector2D(FMath::Cos(A), FMath::Sin(A)) * WalkRadius;
        bool Supported = false;
        for (const auto &R : S.Rooms) if (PointInRoom(R, Edge) && Height + 20 <= R.Height) Supported = true;
        if (!Supported) return false;
    }
    // Solid wall pieces include window sills and doorway lintels. Open doors are passageways.
    for (const auto &W : WallPieces(S))
        if (W.Bottom < Height + 20 && W.Bottom + W.Height > 0 && SegmentDistance(P, W.A, W.B) < WalkRadius + 50) return false;
    // A window is never an entrance, even if it is floor-to-ceiling.
    for (const auto &W : Walls(S)) for (const auto &O : S.Openings)
    {
        double Offset;
        // Closet doors never open, so they are walls for walking.
        const bool Blocks = !IsOpenableDoor(O) || (ClosedDoors && ClosedDoors->Contains(O.Id));
        if (Blocks && OpeningOnWall(S, O, W, Offset))
        {
            const auto T = (W.B - W.A).GetSafeNormal();
            if (SegmentDistance(P, W.A + T * Offset, W.A + T * (Offset + O.Width)) < WalkRadius + 50) return false;
        }
    }
    for (const auto &C : S.Columns)
        if (NearBox(P, {C.X, C.Z}, C.Yaw, {0, 0, C.Height / 2}, {C.Width, C.Depth, C.Height})) return false;
    for (const auto &I : S.Items) if (const auto *A = S.Asset(I.AssetId))
        for (const auto &B : A->Parts)
            if (I.BaseHeight + B.Center.Z - B.Size.Z / 2 < Height && I.BaseHeight + B.Center.Z + B.Size.Z / 2 > 0 &&
                NearBox(P, {I.X, I.Z}, I.Yaw, B.Center, B.Size)) return false;
    return true;
}
bool FindWalkStart(const FScene &S, FGuid Id, double Height, FVector2D &Out, const TSet<FGuid> *ClosedDoors)
{
    const auto *R = S.Room(Id);
    if (!R) return false;
    const auto Center = (R->Min() + R->Max()) / 2;
    if (CanWalk(S, Center, Height, ClosedDoors)) { Out = Center; return true; }
    double Best = DBL_MAX;
    // Bounded sampling, including concave rooms; prefer a nearby free spot.
    const auto Min = R->Min(), Max = R->Max();
    const double Step = FMath::Max(200., FMath::Max(Max.X - Min.X, Max.Y - Min.Y) / 100.);
    for (double X = Min.X + WalkRadius; X < Max.X; X += Step)
        for (double Y = Min.Y + WalkRadius; Y < Max.Y; Y += Step)
        {
            const FVector2D P(X, Y);
            if (PointInRoom(*R, P) && (P - Center).SizeSquared() < Best && CanWalk(S, P, Height, ClosedDoors))
            { Out = P; Best = (P - Center).SizeSquared(); }
        }
    return Best < DBL_MAX;
}
FVector2D MoveWalk(const FScene &S, FVector2D Start, FVector2D Delta, double Height, const TSet<FGuid> *ClosedDoors)
{
    if (!CanWalk(S, Start, Height, ClosedDoors) || !FMath::IsFinite(Delta.X) || !FMath::IsFinite(Delta.Y)) return Start;
    const int32 Steps = FMath::Clamp(FMath::CeilToInt(Delta.Size() / 40), 1, 200);
    const auto Step = Delta.GetClampedToMaxSize(8000.) / Steps;
    for (int32 I = 0; I < Steps; ++I)
    {
        if (CanWalk(S, Start + Step, Height, ClosedDoors)) Start += Step;
        else
        {
            if (CanWalk(S, Start + FVector2D(Step.X, 0), Height, ClosedDoors)) Start.X += Step.X;
            if (CanWalk(S, Start + FVector2D(0, Step.Y), Height, ClosedDoors)) Start.Y += Step.Y;
        }
    }
    return Start;
}
}
