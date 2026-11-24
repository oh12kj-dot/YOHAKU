#include "SceneDocument.h"
#include "Algo/Reverse.h"
namespace Yohaku
{
bool ApplyWallTopology(const FScene &, const FEdit &, FScene &, FString &);
namespace
{
constexpr double Eps = .01;
double Area(const TArray<FVector2D> &P)
{
    double A = 0;
    for (int32 I = 0; I < P.Num(); ++I)
        A += P[I].X * P[(I + 1) % P.Num()].Y - P[I].Y * P[(I + 1) % P.Num()].X;
    return A / 2;
}
} // namespace
TArray<FVector2D> FloorCellPolygon(const FRoom &R, int32 X, int32 Z)
{
    auto P = R.Polygon;
    const double MinX = X * 500., MaxX = MinX + 500, MinZ = Z * 500., MaxZ = MinZ + 500;
    for (int32 Side = 0; Side < 4; ++Side)
    {
        TArray<FVector2D> Out;
        auto Inside = [&](auto V) {
            return Side == 0 ? V.X >= MinX : Side == 1 ? V.X <= MaxX : Side == 2 ? V.Y >= MinZ : V.Y <= MaxZ;
        };
        auto Intersection = [&](FVector2D A, FVector2D B) {
            const auto D = B - A;
            const double T =
                Side < 2 ? ((Side == 0 ? MinX : MaxX) - A.X) / D.X : ((Side == 2 ? MinZ : MaxZ) - A.Y) / D.Y;
            return A + D * T;
        };
        for (int32 I = 0; I < P.Num(); ++I)
        {
            auto A = P[I], B = P[(I + 1) % P.Num()];
            bool InA = Inside(A), InB = Inside(B);
            if (InA)
                Out.Add(A);
            if (InA != InB)
                Out.Add(Intersection(A, B));
        }
        P = MoveTemp(Out);
    }
    if (P.Num() < 3 || FMath::Abs(Area(P)) < .01)
        P.Reset();
    return P;
}
bool ApplyBuildEdit(const FScene &Before, const FEdit &E, FScene &After, FString &Error)
{
    if (E.Type == EEditType::DrawWall || E.Type == EEditType::EraseWall)
        return ApplyWallTopology(Before, E, After, Error);
    After = Before;
    auto Fail = [&](const TCHAR *M) {
        Error = M;
        return false;
    };
    if (E.Type == EEditType::PaintCells)
    {
        const auto *R = After.Room(E.RoomId);
        if (!R || E.Finish < 0 || E.Finish > 3 || E.Cells.Num() > 8192)
            return Fail(TEXT("床の範囲が不正です"));
        for (auto P : E.Cells)
        {
            if (FloorCellPolygon(*R, P.X, P.Y).Num() < 3)
                continue;
            After.FloorCells.RemoveAll([&](const auto &C) { return C.RoomId == R->Id && C.X == P.X && C.Z == P.Y; });
            if (E.Finish != R->FloorFinish)
                After.FloorCells.Add({R->Id, P.X, P.Y, E.Finish});
        }
    }
    else if (E.Type == EEditType::PaintRoomWalls)
    {
        auto *R = After.Rooms.FindByPredicate([&](const auto &V) { return V.Id == E.RoomId; });
        if (!R)
            return false;
        for (auto &W : R->Walls)
            W.Finish = E.Finish;
    }
    else if (E.Type == EEditType::MoveRoom)
    {
        auto *R = After.Rooms.FindByPredicate([&](const auto &V) { return V.Id == E.RoomId; });
        if (!R || E.Delta.ContainsNaN())
            return Fail(TEXT("部屋の移動量が不正です"));
        const int32 DX = FMath::RoundToInt(E.Delta.X / 500), DZ = FMath::RoundToInt(E.Delta.Y / 500);
        if (!E.Delta.Equals({DX * 500., DZ * 500.}, Eps))
            return Fail(TEXT("部屋は50cmグリッドで移動してください"));
        for (auto &P : R->Polygon)
            P += E.Delta;
        for (auto &I : After.Items)
            if (I.RoomId == R->Id)
            {
                I.X += E.Delta.X;
                I.Z += E.Delta.Y;
            }
        for (auto &C : After.Columns)
            if (C.RoomId == R->Id)
            {
                C.X += E.Delta.X;
                C.Z += E.Delta.Y;
            }
        for (auto &L : After.Lights)
            if (L.RoomId == R->Id)
            {
                L.X += E.Delta.X;
                L.Z += E.Delta.Y;
            }
        for (auto &C : After.FloorCells)
            if (C.RoomId == R->Id)
            {
                C.X += DX;
                C.Z += DZ;
            }
    }
    return Validate(After, Error);
}
} // namespace Yohaku
