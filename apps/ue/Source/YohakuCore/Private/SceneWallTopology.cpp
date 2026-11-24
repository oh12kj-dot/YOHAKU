#include "SceneDocument.h"
#include "Algo/Reverse.h"
namespace Yohaku
{
namespace WallTopology
{
constexpr double Eps = .001;
double Cross(FVector2D A, FVector2D B)
{
    return A.X * B.Y - A.Y * B.X;
}
bool On(FVector2D P, FVector2D A, FVector2D B)
{
    const auto D = B - A;
    const double L = D.Size();
    if (L < Eps)
        return P.Equals(A, Eps);
    const double T = FVector2D::DotProduct(P - A, D) / L;
    return T >= -Eps && T <= L + Eps && FMath::Abs(Cross(D, P - A)) / L <= Eps;
}
double Area(const TArray<FVector2D> &P)
{
    double A = 0;
    for (int32 I = 0; I < P.Num(); ++I)
        A += Cross(P[I], P[(I + 1) % P.Num()]);
    return A / 2;
}
FVector2D Snap(FVector2D P)
{
    return {Normalize(P.X), Normalize(P.Y)};
}
FString PointKey(FVector2D P)
{
    return FString::Printf(TEXT("%.3f:%.3f"), P.X, P.Y);
}
bool Less(FVector2D A, FVector2D B)
{
    return A.X != B.X ? A.X < B.X : A.Y < B.Y;
}
void Canonical(TArray<FVector2D> &P)
{
    int32 Start = 0;
    for (int32 I = 1; I < P.Num(); ++I)
        if (Less(P[I], P[Start]))
            Start = I;
    auto Copy = P;
    for (int32 I = 0; I < P.Num(); ++I)
        P[I] = Copy[(I + Start) % P.Num()];
}
bool SamePolygon(const TArray<FVector2D> &A, const TArray<FVector2D> &B)
{
    if (A.Num() != B.Num())
        return false;
    for (int32 Start = 0; Start < B.Num(); ++Start)
        if (A[0].Equals(B[Start], Eps))
        {
            bool Same = true;
            for (int32 I = 0; I < A.Num(); ++I)
                Same &= A[I].Equals(B[(I + Start) % B.Num()], Eps);
            if (Same)
                return true;
        }
    return false;
}
struct FSource
{
    FVector2D A, B;
    FGuid RoomId;
    FWall Wall;
    double Height;
    bool bStroke = false;
};
struct FFragment
{
    int32 Source;
    FWall Wall;
};
struct FEdge
{
    int32 A, B;
    TArray<FFragment> Refs;
};
struct FGraph
{
    TArray<FSource> Sources;
    TArray<FVector2D> Vertices;
    TArray<FEdge> Edges;
    bool Build(FString &Error)
    {
        auto Fail = [&](const TCHAR *M) {
            Error = M;
            return false;
        };
        if (Sources.Num() > 1024)
            return Fail(TEXT("壁の接続数が上限を超えています"));
        TArray<TArray<FVector2D>> Cuts;
        Cuts.SetNum(Sources.Num());
        for (int32 I = 0; I < Sources.Num(); ++I)
        {
            auto &S = Sources[I];
            S.A = Snap(S.A);
            S.B = Snap(S.B);
            if (S.A.ContainsNaN() || S.B.ContainsNaN() || (S.B - S.A).Size() < 50 || !FMath::IsFinite(S.Height) ||
                S.Height < 500 || S.Height > 6000 || S.Wall.Finish < 0 || S.Wall.Finish > 4)
                return Fail(TEXT("壁の寸法が不正です"));
            Cuts[I] = {S.A, S.B};
        }
        for (int32 I = 0; I < Sources.Num(); ++I)
            for (int32 J = 0; J < I; ++J)
            {
                const auto &A = Sources[I];
                const auto &B = Sources[J];
                const auto U = A.B - A.A, V = B.B - B.A;
                const double Den = Cross(U, V);
                if (FMath::Abs(Den) > 1e-8)
                {
                    const double T = Cross(B.A - A.A, V) / Den, Q = Cross(B.A - A.A, U) / Den;
                    if (T >= -Eps / U.Size() && T <= 1 + Eps / U.Size() && Q >= -Eps / V.Size() &&
                        Q <= 1 + Eps / V.Size())
                    {
                        FVector2D P = Snap(A.A + U * FMath::Clamp(T, 0., 1.));
                        for (auto End : {A.A, A.B, B.A, B.B})
                            if (P.Equals(End, .002))
                                P = End;
                        Cuts[I].AddUnique(P);
                        Cuts[J].AddUnique(P);
                    }
                }
                else if (On(B.A, A.A, A.B) || On(B.B, A.A, A.B) || On(A.A, B.A, B.B) || On(A.B, B.A, B.B))
                {
                    const auto T = U.GetSafeNormal();
                    const double B0 = FVector2D::DotProduct(B.A - A.A, T), B1 = FVector2D::DotProduct(B.B - A.A, T);
                    const double Overlap =
                        FMath::Min(U.Size(), FMath::Max(B0, B1)) - FMath::Max(0., FMath::Min(B0, B1));
                    const bool Allowed = (!A.bStroke && !B.bStroke) || (A.bStroke && !B.bStroke && !B.Wall.bBuilt) ||
                                         (B.bStroke && !A.bStroke && !A.Wall.bBuilt);
                    if (Overlap > Eps && !Allowed)
                        return Fail(TEXT("重なる位置に壁は作れません"));
                    for (auto P : {A.A, A.B, B.A, B.B})
                        if (On(P, A.A, A.B) && On(P, B.A, B.B))
                        {
                            Cuts[I].AddUnique(P);
                            Cuts[J].AddUnique(P);
                        }
                }
            }
        TMap<FString, int32> VertexIds, EdgeIds;
        auto Vertex = [&](FVector2D P) {
            const FString K = PointKey(P);
            if (const auto *Id = VertexIds.Find(K))
                return *Id;
            const int32 Id = Vertices.Add(P);
            VertexIds.Add(K, Id);
            return Id;
        };
        for (int32 I = 0; I < Sources.Num(); ++I)
        {
            const auto &S = Sources[I];
            Cuts[I].Sort([&](auto A, auto B) {
                return FVector2D::DotProduct(A - S.A, S.B - S.A) < FVector2D::DotProduct(B - S.A, S.B - S.A);
            });
            for (int32 J = 0; J + 1 < Cuts[I].Num(); ++J)
            {
                const auto A = Cuts[I][J], B = Cuts[I][J + 1];
                const double L = (B - A).Size();
                if (L < Eps)
                    continue;
                if (L < (S.bStroke ? 50. : 100.) - Eps)
                    return Fail(TEXT("接続点で壁が短すぎる片に分かれます"));
                const int32 VA = Vertex(A), VB = Vertex(B);
                const FString Key = FString::Printf(TEXT("%d:%d"), FMath::Min(VA, VB), FMath::Max(VA, VB));
                FWall W = S.Wall;
                if (J > 0)
                    W.Id = FGuid::NewGuid();
                const auto *Found = EdgeIds.Find(Key);
                int32 EI;
                if (Found)
                    EI = *Found;
                else
                {
                    EI = Edges.Add({VA, VB, {}});
                    EdgeIds.Add(Key, EI);
                }
                Edges[EI].Refs.Add({I, W});
                if (Edges.Num() > 2048 || Vertices.Num() > 2048)
                    return Fail(TEXT("壁の交点数が上限を超えています"));
            }
        }
        return true;
    }
};
struct FFace
{
    TArray<int32> Vertices, Edges;
    FRoom Room;
    int32 Owner = INDEX_NONE;
    double Size = 0;
    FVector2D Sample;
};
bool Faces(const FGraph &G, TArray<FFace> &Out, FString &Error)
{
    TArray<TArray<int32>> Adj;
    Adj.SetNum(G.Vertices.Num());
    for (int32 I = 0; I < G.Edges.Num(); ++I)
    {
        Adj[G.Edges[I].A].Add(I);
        Adj[G.Edges[I].B].Add(I);
    }
    TArray<int32> Depth, Low;
    Depth.Init(-1, G.Vertices.Num());
    Low = Depth;
    TSet<int32> Bridges;
    int32 Clock = 0;
    TFunction<void(int32, int32)> Visit = [&](int32 V, int32 Parent) {
        Depth[V] = Low[V] = Clock++;
        for (int32 EI : Adj[V])
            if (EI != Parent)
            {
                const auto &E = G.Edges[EI];
                int32 W = E.A == V ? E.B : E.A;
                if (Depth[W] < 0)
                {
                    Visit(W, EI);
                    Low[V] = FMath::Min(Low[V], Low[W]);
                    if (Low[W] > Depth[V])
                        Bridges.Add(EI);
                }
                else
                    Low[V] = FMath::Min(Low[V], Depth[W]);
            }
    };
    for (int32 I = 0; I < G.Vertices.Num(); ++I)
        if (Depth[I] < 0)
            Visit(I, INDEX_NONE);
    struct FHalf
    {
        int32 From, To, Edge, Twin;
    };
    TArray<FHalf> H;
    TArray<TArray<int32>> Fan;
    Fan.SetNum(G.Vertices.Num());
    for (int32 I = 0; I < G.Edges.Num(); ++I)
        if (!Bridges.Contains(I))
        {
            const auto &E = G.Edges[I];
            int32 At = H.Num();
            H.Add({E.A, E.B, I, At + 1});
            H.Add({E.B, E.A, I, At});
            Fan[E.A].Add(At);
            Fan[E.B].Add(At + 1);
        }
    for (int32 V = 0; V < Fan.Num(); ++V)
        Fan[V].Sort([&](int32 A, int32 B) {
            auto U = G.Vertices[H[A].To] - G.Vertices[V], W = G.Vertices[H[B].To] - G.Vertices[V];
            return FMath::Atan2(U.Y, U.X) < FMath::Atan2(W.Y, W.X);
        });
    TSet<int32> Seen;
    for (int32 Start = 0; Start < H.Num(); ++Start)
        if (!Seen.Contains(Start))
        {
            FFace F;
            int32 At = Start;
            do
            {
                if (Seen.Contains(At))
                {
                    Error = TEXT("壁の接続が曖昧です");
                    return false;
                }
                Seen.Add(At);
                F.Vertices.Add(H[At].From);
                F.Edges.Add(H[At].Edge);
                const auto &Ring = Fan[H[At].To];
                const int32 Index = Ring.Find(H[At].Twin);
                At = Ring[(Index + Ring.Num() - 1) % Ring.Num()];
            } while (At != Start);
            for (int32 V : F.Vertices)
                F.Room.Polygon.Add(G.Vertices[V]);
            F.Size = Area(F.Room.Polygon);
            if (F.Size <= .01)
                continue;
            if (F.Vertices.Num() > 32)
            {
                Error = TEXT("一つの部屋の角は32点までです");
                return false;
            }
            TSet<int32> Unique;
            for (int32 V : F.Vertices)
            {
                if (Unique.Contains(V))
                {
                    Error = TEXT("穴または自己接触のある部屋は作れません");
                    return false;
                }
                Unique.Add(V);
            }
            bool Sampled = false;
            for (int32 I = 0; I < F.Room.Polygon.Num() && !Sampled; ++I)
            {
                auto A = F.Room.Polygon[I], B = F.Room.Polygon[(I + 1) % F.Room.Polygon.Num()],
                     D = (B - A).GetSafeNormal();
                F.Sample = (A + B) / 2 + FVector2D(-D.Y, D.X) * .01;
                Sampled = PointInRoom(F.Room, F.Sample, false);
            }
            if (!Sampled)
            {
                Error = TEXT("部屋の内部を認識できません");
                return false;
            }
            Out.Add(MoveTemp(F));
        }
    for (int32 I = 0; I < Out.Num(); ++I)
        for (int32 J = 0; J < I; ++J)
            if (PointInRoom(Out[I].Room, Out[J].Sample, false) || PointInRoom(Out[J].Room, Out[I].Sample, false))
            {
                Error = TEXT("穴や入れ子の部屋はまだ作れません");
                return false;
            }
    return true;
}
bool RemapOpenings(const FScene &Before, FScene &After, FString &Error)
{
    const auto Old = Walls(Before), Next = Walls(After);
    After.Openings.Reset();
    for (auto O : Before.Openings)
    {
        const auto *W = Old.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
        if (!W)
        {
            Error = TEXT("変更前の開口参照が不正です");
            return false;
        }
        const auto T = (W->B - W->A).GetSafeNormal(), A = W->A + T * O.Offset, B = A + T * O.Width;
        TArray<const FWallSegment *> Matches;
        for (const auto &V : Next)
            if (On(A, V.A, V.B) && On(B, V.A, V.B))
                Matches.Add(&V);
        if (Matches.IsEmpty())
        {
            Error = TEXT("開口を分断する変更です。開口を移動してください");
            return false;
        }
        const FWallSegment *Target = Matches[0];
        int32 Best = -1;
        for (auto *V : Matches)
        {
            const int32 Score = (V->Id == W->Id ? 8 : 0) + (V->RoomId == W->RoomId ? 4 : 0) +
                                (FVector2D::DotProduct(V->B - V->A, T) > 0 ? 2 : 0);
            if (Score > Best)
            {
                Best = Score;
                Target = V;
            }
        }
        const bool Reverse = FVector2D::DotProduct(Target->B - Target->A, T) < 0;
        O.WallId = Target->Id;
        O.OtherWallId.Invalidate();
        O.Offset =
            Normalize(FVector2D::DotProduct((Reverse ? B : A) - Target->A, (Target->B - Target->A).GetSafeNormal()));
        if (Reverse)
        {
            O.HingeAtEnd = !O.HingeAtEnd;
            O.SwingInward = !O.SwingInward;
        }
        for (auto *V : Matches)
            if (V->RoomId != Target->RoomId && V->A.Equals(Target->B, Eps) && V->B.Equals(Target->A, Eps))
                O.OtherWallId = V->Id;
        After.Openings.Add(O);
    }
    return true;
}
bool Draw(const FScene &Before, const FEdit &E, FScene &After, FString &Error)
{
    FGraph G;
    for (const auto &R : Before.Rooms)
        for (int32 I = 0; I < R.Polygon.Num(); ++I)
            G.Sources.Add({R.Polygon[I], R.Polygon[(I + 1) % R.Polygon.Num()], R.Id, R.Walls[I], R.Height, false});
    auto Strokes = Before.StrokeWalls;
    Strokes.Add(E.StrokeWall);
    for (const auto &W : Strokes)
    {
        FWall Meta;
        Meta.Id = W.Id;
        Meta.Finish = W.Finish;
        G.Sources.Add({W.A, W.B, {}, Meta, W.Height, true});
    }
    if (!G.Build(Error))
        return false;
    TArray<FFace> Found;
    if (!Faces(G, Found, Error))
        return false;
    TArray<TArray<int32>> Owned;
    Owned.SetNum(Before.Rooms.Num());
    for (int32 I = 0; I < Found.Num(); ++I)
    {
        auto &F = Found[I];
        for (int32 RI = 0; RI < Before.Rooms.Num(); ++RI)
            if (PointInRoom(Before.Rooms[RI], F.Sample, false))
            {
                if (F.Owner != INDEX_NONE)
                {
                    Error = TEXT("部屋の所有先が曖昧です");
                    return false;
                }
                F.Owner = RI;
            }
        if (F.Owner != INDEX_NONE)
            Owned[F.Owner].Add(I);
    }
    for (int32 RI = 0; RI < Owned.Num(); ++RI)
    {
        double Sum = 0;
        for (int32 I : Owned[RI])
            Sum += Found[I].Size;
        if (FMath::Abs(Sum - Area(Before.Rooms[RI].Polygon)) > .1)
        {
            Error = TEXT("元の床領域を保持できない変更です");
            return false;
        }
        Owned[RI].Sort([&](int32 A, int32 B) {
            if (FMath::Abs(Found[A].Size - Found[B].Size) > .001)
                return Found[A].Size > Found[B].Size;
            auto PA = Found[A].Room.Polygon, PB = Found[B].Room.Polygon;
            Canonical(PA);
            Canonical(PB);
            return Less(PA[0], PB[0]);
        });
    }
    After = Before;
    After.Rooms.Reset();
    After.StrokeWalls.Reset();
    After.FloorCells.Reset();
    TSet<int32> Consumed;
    auto BuildFace = [&](int32 FI, bool Keep) -> bool {
        auto &F = Found[FI];
        const auto P = F.Room.Polygon;
        FRoom R = F.Owner != INDEX_NONE ? Before.Rooms[F.Owner] : Before.Rooms[0];
        R.Polygon = P;
        R.Walls.Reset();
        if (!Keep)
        {
            R.Id = FGuid::NewGuid();
            R.Name = F.Owner == INDEX_NONE ? FString::Printf(TEXT("部屋%d"), Before.Rooms.Num() + FI + 1)
                                           : R.Name.Left(96) + TEXT("・分割");
        }
        if (F.Owner == INDEX_NONE)
            R.FloorFinish = 0;
        double Height = -1;
        for (int32 I = 0; I < F.Edges.Num(); ++I)
        {
            const auto &Edge = G.Edges[F.Edges[I]];
            const FFragment *Ref = nullptr;
            for (const auto &V : Edge.Refs)
                if (G.Sources[V.Source].RoomId == (F.Owner == INDEX_NONE ? FGuid() : Before.Rooms[F.Owner].Id) &&
                    !G.Sources[V.Source].bStroke)
                {
                    Ref = &V;
                    break;
                }
            if (!Ref)
                Ref = &Edge.Refs[0];
            FWall W = Ref->Wall;
            const FFragment *Stroke =
                Edge.Refs.FindByPredicate([&](const auto &V) { return G.Sources[V.Source].bStroke; });
            if (Stroke)
            {
                if (!G.Sources[Ref->Source].bStroke)
                {
                    W.bBuilt = true;
                    if (!Ref->Wall.bBuilt)
                        W.Finish = Stroke->Wall.Finish;
                }
                else
                    W = Stroke->Wall;
            }
            const auto &S = G.Sources[Ref->Source];
            // An existing room owns its side's identity; an attached external face needs a distinct side.
            if ((S.bStroke && !P[I].Equals(G.Vertices[Edge.A], Eps)) ||
                (!S.bStroke && (F.Owner == INDEX_NONE || S.RoomId != Before.Rooms[F.Owner].Id)))
                W.Id = FGuid::NewGuid();
            if (F.Owner == INDEX_NONE)
            {
                if (!W.bBuilt)
                    return true;
                const double H = Stroke ? G.Sources[Stroke->Source].Height : S.Height;
                if (Height >= 0 && FMath::Abs(Height - H) > Eps)
                {
                    Error = TEXT("異なる高さの壁では部屋を閉じられません");
                    return false;
                }
                Height = H;
            }
            R.Walls.Add(W);
        }
        if (F.Owner == INDEX_NONE)
            R.Height = Height;
        // Preserve original cyclic start and ordering for unchanged polygons.
        if (Keep && SamePolygon(R.Polygon, Before.Rooms[F.Owner].Polygon))
        {
            auto Copy = R;
            R = Before.Rooms[F.Owner];
            for (int32 I = 0; I < R.Polygon.Num(); ++I)
            {
                int32 At = Copy.Polygon.IndexOfByPredicate([&](auto V) { return V.Equals(R.Polygon[I], Eps); });
                R.Walls[I] = Copy.Walls[At];
            }
        }
        for (int32 EI : F.Edges)
            Consumed.Add(EI);
        F.Room = R;
        After.Rooms.Add(R);
        return true;
    };
    for (int32 RI = 0; RI < Owned.Num(); ++RI)
        for (int32 J = 0; J < Owned[RI].Num(); ++J)
            if (!BuildFace(Owned[RI][J], J == 0))
                return false;
    for (int32 I = 0; I < Found.Num(); ++I)
        if (Found[I].Owner == INDEX_NONE)
            if (!BuildFace(I, false))
                return false;
    if (After.Rooms.Num() > 16)
    {
        Error = TEXT("部屋は16室までです");
        return false;
    }
    for (int32 EI = 0; EI < G.Edges.Num(); ++EI)
        if (!Consumed.Contains(EI))
            for (const auto &Ref : G.Edges[EI].Refs)
                if (G.Sources[Ref.Source].bStroke)
                {
                    const auto &S = G.Sources[Ref.Source];
                    const auto &Edge = G.Edges[EI];
                    auto A = G.Vertices[Edge.A], B = G.Vertices[Edge.B];
                    if (FVector2D::DotProduct(B - A, S.B - S.A) < 0)
                        Swap(A, B);
                    After.StrokeWalls.Add({Ref.Wall.Id, A, B, S.Height, Ref.Wall.Finish});
                    break;
                }
    auto Owner = [&](FGuid Old, const TArray<FVector2D> &Foot, FVector2D Point, bool Whole) -> FGuid {
        const int32 RI = Before.Rooms.IndexOfByPredicate([&](const auto &R) { return R.Id == Old; });
        if (RI == INDEX_NONE)
            return {};
        if (Owned[RI].Num() == 1)
            return Found[Owned[RI][0]].Room.Id;
        FGuid Id;
        for (int32 I : Owned[RI])
            if (Whole ? ContainsFootprint(Found[I].Room, Foot) : PointInRoom(Found[I].Room, Point, false))
            {
                if (Id.IsValid())
                    return {};
                Id = Found[I].Room.Id;
            }
        return Id;
    };
    for (auto &I : After.Items)
    {
        I.RoomId = Owner(I.RoomId, Footprint(I, *After.Asset(I.AssetId)), {}, true);
        if (!I.RoomId.IsValid())
        {
            Error = TEXT("家具を横切る位置に壁は作れません");
            return false;
        }
    }
    for (auto &C : After.Columns)
    {
        C.RoomId = Owner(C.RoomId, ColumnFootprint(C), {}, true);
        if (!C.RoomId.IsValid())
        {
            Error = TEXT("柱を横切る位置に壁は作れません");
            return false;
        }
    }
    for (auto &L : After.Lights)
    {
        L.RoomId = Owner(L.RoomId, {}, FVector2D(L.X, L.Z), false);
        if (!L.RoomId.IsValid())
        {
            Error = TEXT("照明の直下を横切る壁です。照明を移動してください");
            return false;
        }
    }
    for (const auto &C : Before.FloorCells)
        for (const auto &F : Found)
            if (F.Owner != INDEX_NONE && Before.Rooms[F.Owner].Id == C.RoomId &&
                FloorCellPolygon(F.Room, C.X, C.Z).Num() >= 3)
                After.FloorCells.Add({F.Room.Id, C.X, C.Z, C.Finish});
    return RemapOpenings(Before, After, Error) && Validate(After, Error);
}
struct FBoundary
{
    FVector2D A, B;
    FWall Wall;
    int32 Owner;
};
bool Erase(const FScene &Before, const FEdit &E, FScene &After, FString &Error)
{
    const auto Ws = Walls(Before);
    const auto *Selected = Ws.FindByPredicate([&](const auto &W) { return W.Id == E.WallId; });
    if (!Selected)
        return false;
    TArray<int32> Owners;
    for (int32 RI = 0; RI < Before.Rooms.Num(); ++RI)
        for (int32 I = 0; I < Before.Rooms[RI].Walls.Num(); ++I)
            if (On(Selected->A, Before.Rooms[RI].Polygon[I],
                   Before.Rooms[RI].Polygon[(I + 1) % Before.Rooms[RI].Polygon.Num()]) &&
                On(Selected->B, Before.Rooms[RI].Polygon[I],
                   Before.Rooms[RI].Polygon[(I + 1) % Before.Rooms[RI].Polygon.Num()]))
                Owners.AddUnique(RI);
    for (const auto &O : Before.Openings)
    {
        const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
        if (W && On(W->A, Selected->A, Selected->B) && On(W->B, Selected->A, Selected->B))
        {
            Error = TEXT("開口のある壁です。先にドアや窓を移動・削除してください");
            return false;
        }
    }
    After = Before;
    if (Owners.Num() != 2)
    {
        for (auto &R : After.Rooms)
            for (int32 I = 0; I < R.Walls.Num(); ++I)
                if (R.Walls[I].Id == Selected->Id || (R.Polygon[I].Equals(Selected->B, Eps) &&
                                                      R.Polygon[(I + 1) % R.Polygon.Num()].Equals(Selected->A, Eps)))
                    R.Walls[I].bBuilt = false;
        After.StrokeWalls.RemoveAll([&](const auto &W) { return W.Id == Selected->Id; });
        return Validate(After, Error);
    }
    if (Before.Rooms[Owners[1]].Id.ToString() < Before.Rooms[Owners[0]].Id.ToString())
        Swap(Owners[0], Owners[1]);
    const auto A = Before.Rooms[Owners[0]], B = Before.Rooms[Owners[1]];
    if (A.Height != B.Height || A.LightIntensity != B.LightIntensity || A.LightTemperature != B.LightTemperature)
    {
        Error = TEXT("天井高と室内照明を同じ設定にしてから統合してください");
        return false;
    }
    TArray<FBoundary> Edges;
    for (int32 Owner = 0; Owner < 2; ++Owner)
    {
        const auto &R = Owner == 0 ? A : B;
        const auto &Other = Owner == 0 ? B : A;
        for (int32 I = 0; I < R.Polygon.Num(); ++I)
        {
            auto P = R.Polygon[I], Q = R.Polygon[(I + 1) % R.Polygon.Num()];
            TArray<FVector2D> Cuts{P, Q};
            for (auto V : Other.Polygon)
                if (On(V, P, Q))
                    Cuts.AddUnique(V);
            Cuts.Sort([&](auto X, auto Y) { return (X - P).SizeSquared() < (Y - P).SizeSquared(); });
            for (int32 J = 0; J + 1 < Cuts.Num(); ++J)
            {
                auto W = R.Walls[I];
                if (J > 0)
                    W.Id = FGuid::NewGuid();
                Edges.Add({Cuts[J], Cuts[J + 1], W, Owner});
            }
        }
    }
    TSet<int32> Common;
    TArray<FScene::FStrokeWall> Retained;
    for (int32 I = 0; I < Edges.Num(); ++I)
        if (!Common.Contains(I))
            for (int32 J = I + 1; J < Edges.Num(); ++J)
                if (Edges[I].Owner != Edges[J].Owner && Edges[I].A.Equals(Edges[J].B, Eps) &&
                    Edges[I].B.Equals(Edges[J].A, Eps))
                {
                    Common.Add(I);
                    Common.Add(J);
                    const auto &X = Edges[I];
                    const auto &Y = Edges[J];
                    if (!(On(X.A, Selected->A, Selected->B) && On(X.B, Selected->A, Selected->B)) &&
                        (X.Wall.bBuilt || Y.Wall.bBuilt))
                    {
                        if (X.Wall.bBuilt && Y.Wall.bBuilt && X.Wall.Finish != Y.Wall.Finish)
                        {
                            Error = TEXT("残る間仕切りの両面の仕上げが異なるため統合できません");
                            return false;
                        }
                        const auto &Keep = X.Wall.bBuilt ? X : Y;
                        Retained.Add({Keep.Wall.Id, Keep.A, Keep.B, A.Height, Keep.Wall.Finish});
                    }
                    break;
                }
    TArray<int32> Outer;
    for (int32 I = 0; I < Edges.Num(); ++I)
        if (!Common.Contains(I))
            Outer.Add(I);
    if (Outer.IsEmpty())
    {
        Error = TEXT("統合する外周が不正です");
        return false;
    }
    int32 Start = Outer[0];
    for (int32 I : Outer)
        if (Less(Edges[I].A, Edges[Start].A))
            Start = I;
    FRoom M = A;
    M.Polygon.Reset();
    M.Walls.Reset();
    TSet<int32> Used;
    int32 At = Start;
    do
    {
        if (Used.Contains(At))
        {
            Error = TEXT("穴や自己接触のある領域は統合できません");
            return false;
        }
        Used.Add(At);
        M.Polygon.Add(Edges[At].A);
        M.Walls.Add(Edges[At].Wall);
        int32 Next = INDEX_NONE;
        for (int32 I : Outer)
            if (Edges[I].A.Equals(Edges[At].B, Eps))
            {
                if (Next != INDEX_NONE)
                {
                    Error = TEXT("統合する境界が曖昧です");
                    return false;
                }
                Next = I;
            }
        if (Next == INDEX_NONE)
        {
            Error = TEXT("統合する境界が閉じていません");
            return false;
        }
        At = Next;
    } while (At != Start);
    if (Used.Num() != Outer.Num() || M.Polygon.Num() > 32)
    {
        Error = TEXT("穴または角の上限を超える部屋は統合できません");
        return false;
    }
    const int32 Anchor = Owners[0], Removed = Owners[1];
    After.Rooms[Anchor] = M;
    After.Rooms.RemoveAt(Removed);
    After.StrokeWalls.Append(Retained);
    for (auto &I : After.Items)
        if (I.RoomId == B.Id)
            I.RoomId = A.Id;
    for (auto &C : After.Columns)
        if (C.RoomId == B.Id)
            C.RoomId = A.Id;
    for (auto &L : After.Lights)
        if (L.RoomId == B.Id)
            L.RoomId = A.Id;
    After.FloorCells.RemoveAll([&](const auto &C) { return C.RoomId == A.Id || C.RoomId == B.Id; });
    auto Finish = [&](const FRoom &R, int32 X, int32 Z) {
        const auto *Cell =
            Before.FloorCells.FindByPredicate([&](const auto &C) { return C.RoomId == R.Id && C.X == X && C.Z == Z; });
        return Cell ? Cell->Finish : R.FloorFinish;
    };
    if (M.Width() > 30000 || M.Depth() > 30000)
    {
        Error = TEXT("統合後の部屋の寸法が上限を超えます");
        return false;
    }
    for (int32 X = FMath::FloorToInt32(M.Min().X / 500); X < FMath::CeilToInt32(M.Max().X / 500); ++X)
        for (int32 Z = FMath::FloorToInt32(M.Min().Y / 500); Z < FMath::CeilToInt32(M.Max().Y / 500); ++Z)
        {
            int32 Color = INDEX_NONE;
            for (const auto *R : {&A, &B})
                if (FloorCellPolygon(*R, X, Z).Num() >= 3)
                {
                    const int32 V = Finish(*R, X, Z);
                    if (Color != INDEX_NONE && Color != V)
                    {
                        Error = TEXT("50cmの一マス内に複数の床材があり、塗り分けを保って統合できません");
                        return false;
                    }
                    Color = V;
                }
            if (Color != INDEX_NONE && Color != M.FloorFinish)
                After.FloorCells.Add({M.Id, X, Z, Color});
        }
    return RemapOpenings(Before, After, Error) && Validate(After, Error);
}
} // namespace WallTopology
bool ApplyWallTopology(const FScene &Before, const FEdit &Edit, FScene &After, FString &Error)
{
    return Edit.Type == EEditType::DrawWall ? WallTopology::Draw(Before, Edit, After, Error)
                                            : WallTopology::Erase(Before, Edit, After, Error);
}
} // namespace Yohaku
