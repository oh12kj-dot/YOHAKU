#include "Algo/Reverse.h"
#include "SceneDocument.h"
namespace Yohaku
{
namespace
{
constexpr double Eps = .001;
bool Range(double V, double L, double H)
{
    return FMath::IsFinite(V) && V >= L && V <= H;
}
double Cross(FVector2D A, FVector2D B)
{
    return A.X * B.Y - A.Y * B.X;
}
double Distance(FVector2D P, FVector2D A, FVector2D B)
{
    auto D = B - A;
    double T = FMath::Clamp(FVector2D::DotProduct(P - A, D) / D.SizeSquared(), 0., 1.);
    return (P - A - T * D).Size();
}
bool Touch(FVector2D A, FVector2D B, FVector2D C, FVector2D D)
{
    if (FMath::Max(A.X, B.X) + Eps < FMath::Min(C.X, D.X) || FMath::Max(C.X, D.X) + Eps < FMath::Min(A.X, B.X) ||
        FMath::Max(A.Y, B.Y) + Eps < FMath::Min(C.Y, D.Y) || FMath::Max(C.Y, D.Y) + Eps < FMath::Min(A.Y, B.Y))
        return false;
    return Cross(B - A, C - A) * Cross(B - A, D - A) <= Eps && Cross(D - C, A - C) * Cross(D - C, B - C) <= Eps;
}
bool PolygonValid(const FRoom &R)
{
    int32 N = R.Polygon.Num();
    if (N < 3 || N > 32 || R.Walls.Num() != N || R.Name.TrimStartAndEnd().IsEmpty() || R.Name.Len() > 100 ||
        !Range(R.Height, 1000, 6000) || !Range(R.LightIntensity, 0, 50000) || !Range(R.LightTemperature, 1500, 10000) ||
        R.FloorFinish < 0 || R.FloorFinish > 3)
        return false;
    double Area = 0;
    for (int32 I = 0; I < N; ++I)
    {
        auto A = R.Polygon[I], B = R.Polygon[(I + 1) % N], C = R.Polygon[(I + 2) % N];
        if (!Range(A.X, -30000, 30000) || !Range(A.Y, -30000, 30000) || (B - A).Size() < 100 ||
            (FMath::Abs(Cross(B - A, C - B)) < Eps && FVector2D::DotProduct(B - A, C - B) <= 0))
            return false;
        Area += Cross(A, B);
        for (int32 J = I + 1; J < N; ++J)
            if (J != I + 1 && !(I == 0 && J == N - 1) && Touch(A, B, R.Polygon[J], R.Polygon[(J + 1) % N]))
                return false;
    }
    return Area > 0 && R.Width() >= 500 && R.Depth() >= 500 && R.Width() <= 30000 && R.Depth() <= 30000;
}
bool RoomsOverlap(const FRoom &A, const FRoom &B)
{
    if (A.Max().X < B.Min().X + Eps || B.Max().X < A.Min().X + Eps || A.Max().Y < B.Min().Y + Eps ||
        B.Max().Y < A.Min().Y + Eps)
        return false;
    for (const auto *First : {&A, &B})
    {
        const auto &Second = First == &A ? B : A;
        for (int32 I = 0; I < First->Polygon.Num(); ++I)
        {
            auto P = First->Polygon[I], Q = First->Polygon[(I + 1) % First->Polygon.Num()];
            if (PointInRoom(Second, P, false))
                return true;
            auto D = (Q - P).GetSafeNormal();
            auto Sample = (P + Q) / 2 + FVector2D(-D.Y, D.X) * .01;
            if (PointInRoom(*First, Sample, false) && PointInRoom(Second, Sample, false))
                return true;
            for (int32 J = 0; J < Second.Polygon.Num(); ++J)
            {
                auto U = Second.Polygon[J], V = Second.Polygon[(J + 1) % Second.Polygon.Num()];
                if (Cross(Q - P, U - P) * Cross(Q - P, V - P) < -Eps &&
                    Cross(V - U, P - U) * Cross(V - U, Q - U) < -Eps)
                    return true;
            }
        }
    }
    return false;
}

struct FBox2
{
    TArray<FVector2D> Points;
    double Low, High;
};
FVector2D World(FVector2D V, const FItem &I)
{
    double C = FMath::Cos(I.Yaw), S = FMath::Sin(I.Yaw);
    return {I.X + C * V.X + S * V.Y, I.Z - S * V.X + C * V.Y};
}
FBox2 Box(const FItem &I, FVector Center, FVector Size)
{
    FBox2 B;
    B.Low = I.BaseHeight + Center.Z - Size.Z / 2;
    B.High = I.BaseHeight + Center.Z + Size.Z / 2;
    for (auto V : {FVector2D(-1, -1), FVector2D(1, -1), FVector2D(1, 1), FVector2D(-1, 1)})
        B.Points.Add(World({Center.X + V.X * Size.X / 2, Center.Y + V.Y * Size.Y / 2}, I));
    return B;
}
bool Intersects(const FBox2 &A, const FBox2 &B)
{
    if (A.High <= B.Low + Eps || B.High <= A.Low + Eps)
        return false;
    for (const auto *P : {&A.Points, &B.Points})
        for (int32 I = 0; I < 2; ++I)
        {
            auto Edge = (*P)[I + 1] - (*P)[I];
            FVector2D N(-Edge.Y, Edge.X);
            double AL = DBL_MAX, AH = -DBL_MAX, BL = DBL_MAX, BH = -DBL_MAX;
            for (auto V : A.Points)
            {
                double D = FVector2D::DotProduct(N, V);
                AL = FMath::Min(AL, D);
                AH = FMath::Max(AH, D);
            }
            for (auto V : B.Points)
            {
                double D = FVector2D::DotProduct(N, V);
                BL = FMath::Min(BL, D);
                BH = FMath::Max(BH, D);
            }
            if (AH <= BL + Eps || BH <= AL + Eps)
                return false;
        }
    return true;
}
bool PointInBox(FVector2D P, const FBox2 &B, double Radius)
{
    double Min = DBL_MAX;
    bool Inside = true;
    for (int32 I = 0; I < 4; ++I)
    {
        auto A = B.Points[I], C = B.Points[(I + 1) % 4];
        Inside &= Cross(C - A, P - A) >= -Eps;
        Min = FMath::Min(Min, Distance(P, A, C));
    }
    return Inside || Min < Radius;
}

} // namespace
bool PointInRoom(const FRoom &R, const FVector2D &P, bool Boundary)
{
    bool In = false;
    int32 N = R.Polygon.Num();
    for (int32 I = 0, J = N - 1; I < N; J = I++)
    {
        auto A = R.Polygon[J], B = R.Polygon[I];
        if (Distance(P, A, B) <= Eps)
            return Boundary;
        if ((A.Y > P.Y) != (B.Y > P.Y) && P.X < (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y) + A.X)
            In = !In;
    }
    return In;
}
TArray<FWallSegment> Walls(const FScene &S)
{
    TArray<FWallSegment> R;
    for (const auto &Room : S.Rooms)
        for (int32 I = 0; I < Room.Polygon.Num(); ++I)
            if (Room.Walls[I].bBuilt)
                R.Add({Room.Walls[I].Id, Room.Id, Room.Polygon[I], Room.Polygon[(I + 1) % Room.Polygon.Num()],
                       Room.Height, Room.Walls[I].Finish});
    for (const auto &W : S.StrokeWalls)
        R.Add({W.Id, {}, W.A, W.B, W.Height, W.Finish});
    return R;
}
bool FirstWallOnRay(const TArray<FWallSegment> &Ws, const FVector &OriginMm, const FVector &Direction, bool bAllSides,
                    FWallSegment &Out, FVector2D &At)
{
    const FVector2D O(OriginMm.X, OriginMm.Y), R(Direction.X, Direction.Y);
    auto Cross = [](const FVector2D &A, const FVector2D &B) { return A.X * B.Y - A.Y * B.X; };
    double Best = TNumericLimits<double>::Max();
    for (const auto &W : Ws)
    {
        const FVector2D E = W.B - W.A;
        if (E.SizeSquared() < 1)
            continue;
        // Same visibility rule as the cutaway: a room wall is only seen (and picked) from inside its room.
        const FVector2D T = E.GetSafeNormal();
        if (!bAllSides && W.RoomId.IsValid() && FVector2D::DotProduct(O - W.A, {-T.Y, T.X}) < 0)
            continue;
        const double Denominator = Cross(R, E);
        if (FMath::Abs(Denominator) < 1e-9)
            continue;
        const double S = Cross(W.A - O, E) / Denominator, U = Cross(W.A - O, R) / Denominator;
        const double Z = OriginMm.Z + Direction.Z * S;
        if (S <= 0 || U < 0 || U > 1 || Z < 0 || Z > W.Height || S >= Best)
            continue;
        Best = S;
        Out = W;
        At = W.A + E * U;
    }
    return Best < TNumericLimits<double>::Max();
}
TArray<FWallPiece> WallPieces(const FScene &S)
{
    TArray<FWallPiece> Out;
    for (const auto &W : Walls(S))
    {
        double L = (W.B - W.A).Size();
        auto T = (W.B - W.A) / L;
        TArray<double> X{0, L}, Y{0, W.Height};
        for (const auto &O : S.Openings)
        {
            double D;
            if (OpeningOnWall(S, O, W, D))
            {
                X.AddUnique(D);
                X.AddUnique(D + O.Width);
                Y.AddUnique(O.Sill);
                Y.AddUnique(O.Sill + O.Height);
            }
        }
        X.Sort();
        Y.Sort();
        for (int32 I = 1; I < X.Num(); ++I)
            for (int32 J = 1; J < Y.Num(); ++J)
            {
                double MX = (X[I] + X[I - 1]) / 2, MY = (Y[J] + Y[J - 1]) / 2;
                bool Hole = false;
                for (const auto &O : S.Openings)
                {
                    double D;
                    if (OpeningOnWall(S, O, W, D) && MX > D && MX < D + O.Width && MY > O.Sill &&
                        MY < O.Sill + O.Height)
                    {
                        Hole = true;
                        break;
                    }
                }
                if (!Hole)
                    Out.Add({W, W.A + T * X[I - 1], W.A + T * X[I], Y[J - 1], Y[J] - Y[J - 1]});
            }
    }
    return Out;
}
bool OpeningOnWall(const FScene &S, const FOpening &O, const FWallSegment &W, double &Offset)
{
    if (O.WallId == W.Id)
    {
        Offset = O.Offset;
        return true;
    }
    if (O.OtherWallId == W.Id)
    {
        Offset = (W.B - W.A).Size() - O.Offset - O.Width;
        return true;
    }
    return false;
}
TArray<FVector2D> Footprint(const FItem &I, const FAsset &A)
{
    return Box(I, {0, 0, A.Size.Z / 2}, A.Size).Points;
}
bool ContainsFootprint(const FRoom &R, const TArray<FVector2D> &Foot)
{
    if (Foot.Num() < 3)
        return false;
    for (auto P : Foot)
        if (!PointInRoom(R, P))
            return false;
    for (int32 K = 0; K < Foot.Num(); ++K)
    {
        auto A = Foot[K], B = Foot[(K + 1) % Foot.Num()], D = B - A;
        TArray<double> Cuts{0, 1};
        for (int32 I = 0; I < R.Polygon.Num(); ++I)
        {
            auto U = R.Polygon[I], V = R.Polygon[(I + 1) % R.Polygon.Num()], E = V - U;
            double Den = Cross(D, E);
            if (FMath::Abs(Den) <= Eps)
                continue;
            double T = Cross(U - A, E) / Den, S = Cross(U - A, D) / Den;
            if (T > 0 && T < 1 && S >= 0 && S <= 1)
                Cuts.AddUnique(T);
        }
        Cuts.Sort();
        for (int32 I = 1; I < Cuts.Num(); ++I)
            if (!PointInRoom(R, A + D * (Cuts[I - 1] + Cuts[I]) / 2))
                return false;
    }
    return true;
}
TArray<FVector2D> ColumnFootprint(const FColumn &C)
{
    FItem I;
    I.X = C.X;
    I.Z = C.Z;
    I.Yaw = C.Yaw;
    return Box(I, {0, 0, C.Height / 2}, {C.Width, C.Depth, C.Height}).Points;
}
bool ValidateGeometry(const FScene &S, FString &Error)
{
    auto Fail = [&](const TCHAR *M) {
        Error = M;
        return false;
    };
    if (S.Rooms.IsEmpty() || S.Rooms.Num() > 16 || S.Openings.Num() > 128)
        return Fail(TEXT("部屋は1〜16室、開口は128件までです"));
    TSet<FGuid> Ids;
    for (int32 I = 0; I < S.Rooms.Num(); ++I)
    {
        const auto &R = S.Rooms[I];
        if (!R.Id.IsValid() || Ids.Contains(R.Id) || !PolygonValid(R))
            return Fail(TEXT("部屋の輪郭が交差しているか、辺が短すぎます"));
        Ids.Add(R.Id);
        for (auto W : R.Walls)
        {
            if (!W.Id.IsValid() || Ids.Contains(W.Id) || W.Finish < 0 || W.Finish > 4)
                return Fail(TEXT("壁のIDまたは仕上げが不正です"));
            Ids.Add(W.Id);
        }
        for (int32 J = 0; J < I; ++J)
            if (RoomsOverlap(R, S.Rooms[J]))
                return Fail(TEXT("部屋の内部が重なっています"));
    }
    if (S.StrokeWalls.Num() > 256 || S.FloorCells.Num() > 8192)
        return Fail(TEXT("壁または床の上限を超えています"));
    for (const auto &W : S.StrokeWalls)
    {
        if (!W.Id.IsValid() || Ids.Contains(W.Id) || W.A.ContainsNaN() || W.B.ContainsNaN() ||
            FMath::Max(W.A.GetAbsMax(), W.B.GetAbsMax()) > 600000 || (W.B - W.A).Size() < 50 ||
            !Range(W.Height, 500, 6000) || W.Finish < 0 || W.Finish > 4)
            return Fail(TEXT("壁の線分が不正です"));
        Ids.Add(W.Id);
    }
    TSet<FString> CellKeys;
    for (const auto &C : S.FloorCells)
    {
        const auto *Room = S.Room(C.RoomId);
        const FString Key = C.RoomId.ToString() + FString::Printf(TEXT(":%d:%d"), C.X, C.Z);
        if (!Room || CellKeys.Contains(Key) || C.Finish < 0 || C.Finish > 3 || FMath::Abs(C.X) > 1200 ||
            FMath::Abs(C.Z) > 1200 || FloorCellPolygon(*Room, C.X, C.Z).Num() < 3)
            return Fail(TEXT("床タイルの範囲または部屋が不正です"));
        CellKeys.Add(Key);
    }
    const auto Ws = Walls(S);
    // A stroke may meet another wall at an endpoint, but cannot pass through or overlap it.
    for (const auto &Stroke : S.StrokeWalls)
        for (const auto &Other : Ws)
            if (Stroke.Id != Other.Id)
            {
                const auto A = Stroke.A, B = Stroke.B, C = Other.A, D = Other.B;
                const auto U = B - A, V = D - C;
                const double Den = Cross(U, V);
                if (FMath::Abs(Den) > Eps)
                {
                    const double T = Cross(C - A, V) / Den, Q = Cross(C - A, U) / Den;
                    if (T > Eps / U.Size() && T < 1 - Eps / U.Size() && Q > Eps / V.Size() && Q < 1 - Eps / V.Size())
                        return Fail(TEXT("交差する壁は端点で区切って作成してください"));
                }
                else if (Distance(C, A, B) < Eps || Distance(D, A, B) < Eps || Distance(A, C, D) < Eps ||
                         Distance(B, C, D) < Eps)
                {
                    const auto Along = U.GetSafeNormal();
                    const double C0 = FVector2D::DotProduct(C - A, Along), D0 = FVector2D::DotProduct(D - A, Along);
                    if (FMath::Min(U.Size(), FMath::Max(C0, D0)) - FMath::Max(0., FMath::Min(C0, D0)) > Eps)
                        return Fail(TEXT("重なる位置に壁は作れません"));
                }
            }
    for (const auto &W : Ws)
    {
        const double Length = (W.B - W.A).Size();
        const auto Along = (W.B - W.A) / Length;
        for (const auto &Other : S.Rooms)
            if (Other.Id != W.RoomId)
                for (const auto &Point : Other.Polygon)
                {
                    const double Offset = FVector2D::DotProduct(Point - W.A, Along);
                    if (Offset > Eps && Offset < Length - Eps && (Point - (W.A + Offset * Along)).Size() < Eps)
                        return Fail(TEXT("共有する部屋境界の壁の区切りが不正です"));
                }
    }
    for (const auto &O : S.Openings)
    {
        const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
        if (!O.Id.IsValid() || Ids.Contains(O.Id) || !W || !Range(O.Offset, 0, 60000) || !Range(O.Width, 300, 5000) ||
            !Range(O.Height, 300, 5000) || !Range(O.Sill, 0, 5000) || O.Offset + O.Width > (W->B - W->A).Size() + Eps ||
            O.Sill + O.Height > W->Height + Eps || (O.Kind != EOpeningKind::Door && O.Kind != EOpeningKind::Window) ||
            (O.Kind == EOpeningKind::Window && O.DoorType != EDoorType::Hinged) || uint8(O.DoorType) > uint8(EDoorType::Entrance) ||
            (O.Kind == EOpeningKind::Door && (O.Sill != 0 || O.WindowType != EWindowType::Generic)) ||
            static_cast<uint8>(O.WindowType) > static_cast<uint8>(EWindowType::Casement))
            return Fail(TEXT("開口が壁の範囲外か、寸法が不正です"));
        Ids.Add(O.Id);
        const auto *Opposite = Ws.FindByPredicate(
            [&](const auto &V) { return V.RoomId != W->RoomId && V.A.Equals(W->B, Eps) && V.B.Equals(W->A, Eps); });
        if (Opposite && O.OtherWallId != Opposite->Id)
            return Fail(TEXT("共有壁の開口には隣室の壁を指定してください"));
        if (O.OtherWallId.IsValid())
        {
            const auto *B = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.OtherWallId; });
            if (!B || W->RoomId == B->RoomId || !W->A.Equals(B->B, Eps) || !W->B.Equals(B->A, Eps) ||
                O.Sill + O.Height > B->Height + Eps)
                return Fail(TEXT("共有開口の隣室・壁の対応が不正です"));
        }
        for (const auto &Other : S.Openings)
        {
            if (Other.Id == O.Id)
                continue;
            double D;
            if (OpeningOnWall(S, Other, *W, D) &&
                FMath::Min(O.Offset + O.Width, D + Other.Width) > FMath::Max(O.Offset, D) + Eps &&
                FMath::Min(O.Sill + O.Height, Other.Sill + Other.Height) > FMath::Max(O.Sill, Other.Sill) + Eps)
                return Fail(TEXT("同じ壁の開口が重なっています"));
        }
    }
    if (S.Columns.Num() > 128 || S.Lights.Num() > 64)
        return Fail(TEXT("柱または照明の上限を超えています"));
    for (const auto &C : S.Columns)
    {
        const auto *R = S.Room(C.RoomId);
        if (!C.Id.IsValid() || Ids.Contains(C.Id) || !R || !Range(C.X, -30000, 30000) || !Range(C.Z, -30000, 30000) ||
            !Range(C.Width, 100, 5000) || !Range(C.Depth, 100, 5000) || !Range(C.Height, 100, R->Height) ||
            !FMath::IsFinite(C.Yaw) || C.Finish < 0 || C.Finish > 4 || !ContainsFootprint(*R, ColumnFootprint(C)))
            return Fail(TEXT("柱の寸法・位置・所属する部屋を確認してください"));
        Ids.Add(C.Id);
        FItem I;
        I.X = C.X;
        I.Z = C.Z;
        I.Yaw = C.Yaw;
        auto Shape = Box(I, {0, 0, C.Height / 2}, {C.Width, C.Depth, C.Height});
        for (const auto &Other : S.Columns)
            if (Other.Id != C.Id)
            {
                FItem J;
                J.X = Other.X;
                J.Z = Other.Z;
                J.Yaw = Other.Yaw;
                if (Intersects(Shape, Box(J, {0, 0, Other.Height / 2}, {Other.Width, Other.Depth, Other.Height})))
                    return Fail(TEXT("柱同士が重なっています"));
            }
        for (const auto &O : S.Openings)
        {
            const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
            if (!W)
                continue;
            auto Along = (W->B - W->A).GetSafeNormal();
            auto Center = W->A + Along * (O.Offset + O.Width / 2);
            FItem Door;
            Door.X = Center.X;
            Door.Z = Center.Y;
            Door.Yaw = -FMath::Atan2(Along.Y, Along.X);
            if (Intersects(Shape, Box(Door, {0, 0, O.Sill + O.Height / 2}, {O.Width, 100, O.Height})))
                return Fail(TEXT("柱が窓またはドアの開口に重なります"));
        }
    }
    for (const auto &L : S.Lights)
    {
        const auto *R = S.Room(L.RoomId);
        if (!L.Id.IsValid() || Ids.Contains(L.Id) || !R || !Range(L.X, -30000, 30000) || !Range(L.Z, -30000, 30000) ||
            !Range(L.Height, 100, R->Height) || !Range(L.Intensity, 0, 50000) || !Range(L.Temperature, 1500, 10000) ||
            !Range(L.Pitch, -90, 90) || !FMath::IsFinite(L.Yaw) || !PointInRoom(*R, {L.X, L.Z}) ||
            (L.bPendant && !L.bCeiling) || (L.Diameter != 0 && !Range(L.Diameter, MinLightDiameter, MaxLightDiameter)) ||
            (L.PendantDropMm != 0 && (!L.bPendant || !Range(L.PendantDropMm, MinPendantDrop, MaxPendantDrop))) ||
            (L.bSwitch && (L.bCeiling || L.bPendant || L.bArea)))
            return Fail(TEXT("照明の位置・明るさ・色温度を確認してください"));
        Ids.Add(L.Id);
    }
    for (const auto &I : S.Items)
        if (Ids.Contains(I.Id))
            return Fail(TEXT("シーン内のIDが重複しています"));
    return true;
}
TArray<FWarning> Warnings(const FScene &S)
{
    TArray<FWarning> Out;
    const auto Ws = Walls(S);
    for (int32 I = 0; I < S.Items.Num(); ++I)
    {
        const auto &A = S.Items[I];
        const auto *Asset = S.Asset(A.AssetId);
        const auto *R = S.Room(A.RoomId);
        if (!Asset || !R)
            continue;
        auto Foot = Footprint(A, *Asset);
        const bool Outside = !ContainsFootprint(*R, Foot);
        if (Outside)
            Out.Add({A.Id, {}, TEXT("所属する部屋からのはみ出し候補")});
        for (int32 J = I + 1; J < S.Items.Num(); ++J)
        {
            const auto &B = S.Items[J];
            const auto *Other = S.Asset(B.AssetId);
            if (!Other || !Intersects(Box(A, {0, 0, Asset->Size.Z / 2}, Asset->Size),
                                      Box(B, {0, 0, Other->Size.Z / 2}, Other->Size)))
                continue;
            bool Hit = false;
            for (auto P : Asset->Parts)
            {
                for (auto Q : Other->Parts)
                    if (Intersects(Box(A, P.Center, P.Size), Box(B, Q.Center, Q.Size)))
                    {
                        Hit = true;
                        break;
                    }
                if (Hit)
                    break;
            }
            if (Hit)
                Out.Add({A.Id, B.Id, TEXT("家具の部品形状が干渉する候補（保守的な近似）")});
        }
        for (const auto &C : S.Columns)
        {
            FItem Column;
            Column.X = C.X;
            Column.Z = C.Z;
            Column.Yaw = C.Yaw;
            for (const auto &P : Asset->Parts)
                if (Intersects(Box(A, P.Center, P.Size),
                               Box(Column, {0, 0, C.Height / 2}, {C.Width, C.Depth, C.Height})))
                {
                    Out.Add({A.Id, C.Id, TEXT("柱との干渉候補")});
                    break;
                }
        }
        TSet<FGuid> HitWalls;
        for (const auto &P : WallPieces(S))
        {
            const auto T = (P.B - P.A).GetSafeNormal();
            FItem Wall;
            Wall.X = (P.A.X + P.B.X) / 2;
            Wall.Z = (P.A.Y + P.B.Y) / 2;
            Wall.Yaw = -FMath::Atan2(T.Y, T.X);
            auto WB = Box(Wall, {0, 0, P.Bottom + P.Height / 2}, {(P.B - P.A).Size(), 100, P.Height});
            for (const auto &Part : Asset->Parts)
                if (Intersects(Box(A, Part.Center, Part.Size), WB))
                {
                    HitWalls.Add(P.Wall.Id);
                    break;
                }
        }
        for (auto Wall : HitWalls)
            Out.Add({A.Id, Wall, TEXT("壁との干渉候補（開口を考慮・近似）")});
        for (const auto &O : S.Openings)
            if (O.Kind == EOpeningKind::Door && O.DoorType != EDoorType::Sliding) // a sliding door needs no swing space
            {
                const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
                if (!W)
                    continue;
                auto T = (W->B - W->A).GetSafeNormal(), N = FVector2D(-T.Y, T.X) * (O.SwingInward ? 1. : -1.);
                // Closet doors are two half-width leaves, one hinged at each jamb.
                const bool Pair = O.DoorType == EDoorType::Closet;
                const double Leaf = Pair ? O.Width / 2 : O.Width;
                bool Hit = false;
                for (const bool AtEnd : Pair ? TArray<bool>{false, true} : TArray<bool>{O.HingeAtEnd})
                {
                    auto H = W->A + T * (O.Offset + (AtEnd ? O.Width : 0));
                    auto Along = T * (AtEnd ? -1. : 1.);
                    FItem Sweep;
                    auto C = H + (Along + N) * Leaf / 2;
                    Sweep.X = C.X;
                    Sweep.Z = C.Y;
                    Sweep.Yaw = -FMath::Atan2(Along.Y, Along.X);
                    Hit |= Intersects(Box(A, {0, 0, Asset->Size.Z / 2}, Asset->Size),
                                      Box(Sweep, {0, 0, O.Height / 2}, {Leaf, Leaf, O.Height}));
                }
                if (Hit)
                    Out.Add({A.Id, O.Id, TEXT("ドア開閉スペースへの侵入候補（掃引の外接範囲）")});
            }
    }
    return Out;
}
// ADR-044 section 16.3: "Width" is measured, not approximated by a coarse lattice. A lattice point is free when its true distance to the nearest
// obstacle (wall face, furniture part, column, opened door leaf) is at least Width / 2 -- nothing is added for the lattice. The lattice is fine
// (10mm; coarser only when the scene is very large), so the error is the lattice step itself, a few millimetres, and a path is walked with
// 8-neighbour steps: every lattice point on it keeps the full clearance, and a step of 14mm loses under 1mm, so a diagonal gap narrower than
// Width cannot be squeezed through.
FPassageResult Passage(const FScene &S, FVector2D Start, FVector2D End, double Width)
{
    FPassageResult R;
    if (!Range(Width, 300, 2000) || Start.ContainsNaN() || End.ContainsNaN() || S.Rooms.IsEmpty())
    {
        R.Message = TEXT("通路幅と端点が不正です");
        return R;
    }
    FVector2D Min = S.Rooms[0].Min(), Max = S.Rooms[0].Max();
    for (const auto &Room : S.Rooms)
    {
        Min.X = FMath::Min(Min.X, Room.Min().X);
        Min.Y = FMath::Min(Min.Y, Room.Min().Y);
        Max.X = FMath::Max(Max.X, Room.Max().X);
        Max.Y = FMath::Max(Max.Y, Room.Max().Y);
    }
    constexpr int32 MaxCells = 700000;
    double Grid = 10;
    for (const double Step : {10., 20., 25., 50., 100.})
    {
        Grid = Step;
        if ((int64)(FMath::CeilToInt((Max.X - Min.X) / Grid) + 1) * (FMath::CeilToInt((Max.Y - Min.Y) / Grid) + 1) <= MaxCells)
            break;
    }
    const double Radius = Width / 2;
    const int32 NX = FMath::CeilToInt((Max.X - Min.X) / Grid) + 1, NY = FMath::CeilToInt((Max.Y - Min.Y) / Grid) + 1;
    if ((int64)NX * NY > MaxCells)
    {
        R.Message = TEXT("通路の検査範囲が大きすぎます");
        return R;
    }
    R.GridMm = Grid;
    TArray<TPair<FVector2D, FVector2D>> Segments;
    for (const auto &P : WallPieces(S))
        if (P.Bottom < 1800 && P.Bottom + P.Height > 0)
            Segments.Add({P.A, P.B});
    TArray<FBox2> Parts;
    TArray<uint8> Blocked;
    Blocked.Init(0, NX * NY);
    int64 Visited = 0;
    auto Point = [&](int32 Id) { return Min + FVector2D(Id % NX, Id / NX) * Grid; };
    // marks the lattice points of a bounding box (grown by Margin) for which Hit(point) holds
    auto Mark = [&](FVector2D Low, FVector2D High, double Margin, auto &&Hit) {
        const int32 Xa = FMath::Max(0, FMath::FloorToInt((Low.X - Margin - Min.X) / Grid)), Xb = FMath::Min(NX - 1, FMath::CeilToInt((High.X + Margin - Min.X) / Grid));
        const int32 Ya = FMath::Max(0, FMath::FloorToInt((Low.Y - Margin - Min.Y) / Grid)), Yb = FMath::Min(NY - 1, FMath::CeilToInt((High.Y + Margin - Min.Y) / Grid));
        for (int32 Y = Ya; Y <= Yb; ++Y)
            for (int32 X = Xa; X <= Xb; ++X)
            {
                uint8 &Cell = Blocked[Y * NX + X];
                if (!Cell && Hit(Min + FVector2D(X, Y) * Grid)) Cell = 1;
            }
        Visited += (int64)FMath::Max(0, Xb - Xa + 1) * FMath::Max(0, Yb - Ya + 1);
        return Visited <= 120000000;
    };
    auto AddObstacle = [&](FBox2 Shape) {
        if (Parts.Num() >= 20000)
        {
            R.Message = TEXT("通路検査の形状数が上限を超えます");
            return false;
        }
        FVector2D Low(DBL_MAX, DBL_MAX), High(-DBL_MAX, -DBL_MAX);
        for (auto P : Shape.Points)
        {
            Low.X = FMath::Min(Low.X, P.X);
            Low.Y = FMath::Min(Low.Y, P.Y);
            High.X = FMath::Max(High.X, P.X);
            High.Y = FMath::Max(High.Y, P.Y);
        }
        const int32 Id = Parts.Add(MoveTemp(Shape));
        if (!Mark(Low, High, Radius, [&](FVector2D P) { return PointInBox(P, Parts[Id], Radius); }))
        {
            R.Message = TEXT("通路検査の形状予算を超えます");
            return false;
        }
        return true;
    };
    for (const auto &I : S.Items)
        if (const auto *A = S.Asset(I.AssetId))
            for (const auto &B : A->Parts)
                if (I.BaseHeight + B.Center.Z - B.Size.Z / 2 < 1800 && I.BaseHeight + B.Center.Z + B.Size.Z / 2 > 0 &&
                    !AddObstacle(Box(I, B.Center, B.Size)))
                    return R;
    for (const auto &C : S.Columns)
    {
        FItem I;
        I.X = C.X;
        I.Z = C.Z;
        I.Yaw = C.Yaw;
        if (!AddObstacle(Box(I, {0, 0, C.Height / 2}, {C.Width, C.Depth, C.Height})))
            return R;
    }
    const auto Ws = Walls(S);
    for (const auto &O : S.Openings)
        // Only swinging leaves stand open in the room; sliding panels lie along the wall and closets stay shut.
        if (O.Kind == EOpeningKind::Door && (O.DoorType == EDoorType::Hinged || O.DoorType == EDoorType::Entrance))
        {
            const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
            if (!W)
                continue;
            auto Along = (W->B - W->A).GetSafeNormal(), N = FVector2D(-Along.Y, Along.X) * (O.SwingInward ? 1. : -1.);
            auto Hinge = W->A + Along * (O.Offset + (O.HingeAtEnd ? O.Width : 0));
            auto Center = Hinge + N * O.Width / 2;
            FItem Leaf;
            Leaf.X = Center.X;
            Leaf.Z = Center.Y;
            Leaf.Yaw = -FMath::Atan2(N.Y, N.X);
            if (!AddObstacle(Box(Leaf, {0, 0, O.Height / 2}, {O.Width, 40, O.Height})))
                return R;
        }
    for (const auto &Seg : Segments) // the wall faces: the wall is 100mm thick, so its centre line is 50mm + Width / 2 away
    {
        if ((Seg.Key - Seg.Value).SizeSquared() < 1e-6)
            continue;
        const FVector2D Low(FMath::Min(Seg.Key.X, Seg.Value.X), FMath::Min(Seg.Key.Y, Seg.Value.Y)), High(FMath::Max(Seg.Key.X, Seg.Value.X), FMath::Max(Seg.Key.Y, Seg.Value.Y));
        if (!Mark(Low, High, Radius + 50, [&](FVector2D P) { return Distance(P, Seg.Key, Seg.Value) < Radius + 50; }))
        {
            R.Message = TEXT("通路検査の形状予算を超えます");
            return R;
        }
    }
    auto Inside = [&](FVector2D P) {
        for (const auto &Room : S.Rooms)
            if (PointInRoom(Room, P))
                return true;
        return false;
    };
    // the exact test for the two end points themselves (they are not lattice points)
    auto FreeExact = [&](FVector2D P) {
        if (!Inside(P))
            return false;
        for (auto Seg : Segments)
            if (Distance(P, Seg.Key, Seg.Value) < Radius + 50)
                return false;
        for (const auto &Shape : Parts)
            if (PointInBox(P, Shape, Radius))
                return false;
        return true;
    };
    if (!FreeExact(Start) || !FreeExact(End))
    {
        R.bValid = true;
        R.Message = TEXT("始点または終点に指定幅の余裕がありません");
        return R;
    }
    auto Index = [&](FVector2D P) {
        return FMath::Clamp(FMath::RoundToInt((P.Y - Min.Y) / Grid), 0, NY - 1) * NX +
               FMath::Clamp(FMath::RoundToInt((P.X - Min.X) / Grid), 0, NX - 1);
    };
    TArray<int8> FreeState;
    FreeState.Init(-1, NX * NY);
    auto FreeNode = [&](int32 Id) {
        if (FreeState[Id] < 0)
            FreeState[Id] = !Blocked[Id] && Inside(Point(Id)) ? 1 : 0;
        return FreeState[Id] == 1;
    };
    int32 A = Index(Start), B = Index(End);
    if (!FreeNode(A) || !FreeNode(B))
    {
        // the nearest lattice point is up to half a step off the end point: take a free neighbour of it
        auto Snap = [&](int32 &Id, FVector2D P) {
            if (FreeNode(Id))
                return true;
            double Best = DBL_MAX;
            const int32 X0 = Id % NX, Y0 = Id / NX;
            for (int32 Dy = -2; Dy <= 2; ++Dy)
                for (int32 Dx = -2; Dx <= 2; ++Dx)
                {
                    const int32 X = X0 + Dx, Y = Y0 + Dy;
                    if (X < 0 || Y < 0 || X >= NX || Y >= NY || !FreeNode(Y * NX + X))
                        continue;
                    const double D = FVector2D::DistSquared(Point(Y * NX + X), P);
                    if (D < Best)
                        Best = D, Id = Y * NX + X;
                }
            return Best < DBL_MAX;
        };
        if (!Snap(A, Start) || !Snap(B, End))
        {
            R.bValid = true;
            R.Message = TEXT("始点・終点を壁から少し離してください");
            return R;
        }
    }
    TArray<int32> Parent, Queue;
    Parent.Init(-2, NX * NY);
    Parent[A] = -1;
    Queue.Add(A);
    for (int32 Head = 0; Head < Queue.Num() && Parent[B] == -2; ++Head)
    {
        const int32 At = Queue[Head];
        for (int32 Dy = -1; Dy <= 1; ++Dy)
            for (int32 Dx = -1; Dx <= 1; ++Dx)
            {
                if (!Dx && !Dy)
                    continue;
                const int32 X = At % NX + Dx, Y = At / NX + Dy;
                if (X < 0 || Y < 0 || X >= NX || Y >= NY)
                    continue;
                const int32 Next = Y * NX + X;
                if (Parent[Next] != -2 || !FreeNode(Next))
                    continue;
                Parent[Next] = At;
                Queue.Add(Next);
            }
    }
    R.bValid = true;
    R.bFound = Parent[B] != -2;
    if (R.bFound)
    {
        TArray<FVector2D> Full;
        for (int32 Id = B; Id != -1; Id = Parent[Id])
            Full.Add(Point(Id));
        Algo::Reverse(Full);
        // the path as shown: a point about every 50mm, and the last one
        const int32 Every = FMath::Max(1, FMath::RoundToInt(50 / Grid));
        for (int32 I = 0; I < Full.Num(); I += Every)
            R.Path.Add(Full[I]);
        if (R.Path.Last() != Full.Last())
            R.Path.Add(Full.Last());
        double Clearance = DBL_MAX;
        for (auto P : R.Path)
        {
            for (auto Seg : Segments)
                Clearance = FMath::Min(Clearance, Distance(P, Seg.Key, Seg.Value) - 50);
            for (const auto &Shape : Parts)
                for (int32 I = 0; I < 4; ++I)
                    Clearance = FMath::Min(Clearance, Distance(P, Shape.Points[I], Shape.Points[(I + 1) % 4]));
        }
        R.MinimumWidthMm = FMath::Max(0., 2 * Clearance);
        R.Message = FString::Printf(TEXT("幅 %.0fmmの経路あり / 経路上の最小幅 %.0fmm（%.0fmm格子で実測・誤差は格子の刻み程度）"), Width, R.MinimumWidthMm, Grid);
    }
    else
        R.Message = FString::Printf(TEXT("幅 %.0fmmで通れる経路が見つかりません（%.0fmm格子で実測）"), Width, Grid);
    return R;
}
} // namespace Yohaku
