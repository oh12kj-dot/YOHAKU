#include "SceneDocument.h"
namespace Yohaku
{
namespace
{
constexpr double HalfWall = 50; // walls are 100mm thick, centred on the room outline
}
TArray<FWallGap> WallGaps(const FScene &S, const FItem &I, const FAsset &A, double MaxGap)
{
    TArray<FWallGap> All;
    const auto Foot = Footprint(I, A);
    if (Foot.Num() < 3)
        return All;
    const FVector2D Center(I.X, I.Z);
    for (const auto &W : Walls(S))
    {
        if (I.RoomId.IsValid() && W.RoomId != I.RoomId)
            continue;
        const auto D = W.B - W.A;
        const double L = D.Size();
        if (L < 1)
            continue;
        const auto T = D / L;
        // Interior side of the wall, so a piece pushed through it reads as overlapping rather than "outside".
        auto N = FVector2D(-T.Y, T.X);
        const auto *Room = S.Room(W.RoomId);
        if (Room ? !PointInRoom(*Room, (W.A + W.B) / 2 + N * 10, false) : FVector2D::DotProduct(Center - W.A, N) < 0)
            N = -N;
        double MinAlong = TNumericLimits<double>::Max(), MaxAlong = -MinAlong, Near = MinAlong;
        FVector2D Closest = Foot[0];
        for (const auto &P : Foot)
        {
            const double Along = FVector2D::DotProduct(P - W.A, T), Across = FVector2D::DotProduct(P - W.A, N);
            MinAlong = FMath::Min(MinAlong, Along);
            MaxAlong = FMath::Max(MaxAlong, Along);
            if (Across < Near)
            {
                Near = Across;
                Closest = P;
            }
        }
        // Only walls the footprint actually faces (overlapping extent), and not ones it lies behind.
        const double Low = FMath::Max(0., MinAlong), High = FMath::Min(L, MaxAlong);
        if (High - Low < 1 || Near < -HalfWall)
            continue;
        const double Gap = Near - HalfWall;
        if (Gap > MaxGap)
            continue;
        const double Along = FMath::Clamp(FVector2D::DotProduct(Closest - W.A, T), Low, High);
        FWallGap G;
        G.WallId = W.Id;
        G.Normal = N;
        G.Gap = Gap;
        G.From = W.A + T * Along + N * Near;
        G.To = W.A + T * Along + N * HalfWall;
        All.Add(G);
    }
    All.Sort([](const FWallGap &X, const FWallGap &Y) { return X.Gap < Y.Gap; });
    TArray<FWallGap> Out;
    for (const auto &G : All)
        if (Out.Num() < 4 && !Out.ContainsByPredicate([&](const FWallGap &K) { return FVector2D::DotProduct(K.Normal, G.Normal) > .7; }))
            Out.Add(G);
    return Out;
}
FItem SnapToWalls(const FScene &S, const FItem &Item, const FItem &Probe, const FAsset &A, double Reach)
{
    // 1mm clear keeps the footprint off the wall solid, so a flush piece is not a wall-interference warning.
    constexpr double Clear = 1;
    FItem Out = Item;
    TArray<FVector2D> Used;
    for (const auto &Near : WallGaps(S, Probe, A, Reach))
    {
        if (Used.Num() == 2 || Near.Gap < -HalfWall)
            break;
        if (Used.ContainsByPredicate([&](FVector2D U) { return FMath::Abs(FVector2D::DotProduct(U, Near.Normal)) > .3; }))
            continue;
        // Measure the same wall again on the corrected pose and move along its normal only.
        for (const auto &G : WallGaps(S, Out, A, Reach + 200))
            if (G.WallId == Near.WallId)
            {
                const auto Shift = G.Normal * (Clear - G.Gap);
                Out.X += Shift.X;
                Out.Z += Shift.Y;
                Used.Add(Near.Normal);
                break;
            }
    }
    return Out;
}
} // namespace Yohaku
