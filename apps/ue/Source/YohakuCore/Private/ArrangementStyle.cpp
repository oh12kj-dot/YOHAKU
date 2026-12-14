#include "ArrangementStyle.h"
#include "SceneMath.h"

// ADR-046 section 3.1. Every function here has a twin of the same name in tools/style_metrics.py; keep the two the same.
namespace Yohaku
{
namespace
{
using FV = FVector2D;
using EC = EFurnitureCategory;
constexpr double Grid = 50.0;
const TCHAR *const Tastes[] = {TEXT("natural"), TEXT("scandinavian"), TEXT("modern"), TEXT("minimal"), TEXT("industrial"),
                               TEXT("vintage"), TEXT("japanese"), TEXT("midcentury"), TEXT("classic")};
constexpr int32 NumTastes = 9;
struct FTarget { const TCHAR *Name; double V[NumTastes]; double Sigma; };
// the primary styles (ADR-046 section 2): natural 1 + scandinavian 1; minimal 1 + modern 1; japanese 1 + natural 0.5
const FTarget Targets[3] = {{TEXT("natural_nordic"), {1, 1, 0, 0, 0, 0, 0, 0, 0}, 0.5},
                            {TEXT("minimal"), {0, 0, 1, 1, 0, 0, 0, 0, 0}, 0.8},
                            {TEXT("japanese"), {0.5, 0, 0, 0, 0, 0, 1, 0, 0}, 0.6}};
const double WeightsExisting[StyleMetricCount] = {0.15, 0.10, 0.15, 0.12, 0.06, 0.10, 0.10, 0.10, 0.07, 0.05, 0.0};
const double WeightsSelect[StyleMetricCount] = {0.12, 0.08, 0.12, 0.10, 0.05, 0.08, 0.08, 0.08, 0.05, 0.10, 0.14};
const TCHAR *const ComfortKeys[] = {TEXT("circulation"), TEXT("clearances"), TEXT("conversation_distance"), TEXT("coffee_table"), TEXT("tv_glare"),
                                    TEXT("desk_window"), TEXT("kitchen_dining_distance"), TEXT("fridge_door"), TEXT("no_back_to_door"),
                                    TEXT("tall_near_door"), TEXT("window_low"), TEXT("pendant_over_table"), TEXT("light_colour_temp"), TEXT("light_wall_wash")};

double D2(const FV &A, const FV &B) { return A.X * B.X + A.Y * B.Y; }
double C2(const FV &A, const FV &B) { return A.X * B.Y - A.Y * B.X; }
FV Unit(const FV &A)
{
    const double N = A.Size();
    return N > 1e-12 ? A / N : FV(0, 0);
}
double Trap(double X, double A, double B, double C, double D, double E)
{
    if (X <= A) return 0;
    if (X < B) return (X - A) / (B - A);
    if (X <= C) return 1;
    if (X < D) return 1 + (E - 1) * (X - C) / (D - C);
    return E;
}
// a value that may not have been measured
struct FOpt
{
    double V = 0;
    bool bHas = false;
    FOpt() {}
    FOpt(double X) : V(X), bHas(true) {}
};
struct FPart
{
    double W;
    FOpt V;
};
// the weighted mean of the parts that could be measured (none: not measured)
FOpt Mix(std::initializer_list<FPart> Parts)
{
    double W = 0, S = 0;
    for (const FPart &P : Parts)
        if (P.V.bHas) W += P.W, S += P.W * P.V.V;
    return W > 0 ? FOpt(S / W) : FOpt();
}
double LabDistance(const FVector &A, const FVector &B) { return (A - B).Size(); }

struct FSI // one item, as tools/style_metrics.py Item
{
    EC Cat = EC::Other;
    FV C, Ex, Ey, F;
    double SX = 0, SY = 0, H = 0, Base = 0, Top = 0, Area = 0;
    bool bLocked = false, bFloor = true;
    TArray<FVector4> Labs; // shares add up to 1
    double TasteV[NumTastes] = {0};
    double TasteSum = 0;
    FV Local(const FV &P) const { const FV D = P - C; return FV(D2(D, Ex), D2(D, Ey)); }
    void Corners(FV Out[4]) const
    {
        const double Hx = SX / 2, Hy = SY / 2;
        const int32 Sx[4] = {-1, 1, 1, -1}, Sy[4] = {-1, -1, 1, 1};
        for (int32 K = 0; K < 4; ++K) Out[K] = C + Ex * (Sx[K] * Hx) + Ey * (Sy[K] * Hy);
    }
    bool Contains(const FV &P) const
    {
        const FV L = Local(P);
        return FMath::Abs(L.X) <= SX / 2 && FMath::Abs(L.Y) <= SY / 2;
    }
    double Dist(const FV &P) const
    {
        const FV L = Local(P);
        return FMath::Sqrt(FMath::Square(FMath::Max(FMath::Abs(L.X) - SX / 2, 0.0)) + FMath::Square(FMath::Max(FMath::Abs(L.Y) - SY / 2, 0.0)));
    }
    double Lightness() const
    {
        if (Labs.IsEmpty()) return 50.0;
        double L = 0;
        for (const FVector4 &V : Labs) L += V.X * V.W;
        return L;
    }
    double Weight() const { return Area * (0.5 + Top / 2000.0) * (1.0 + 0.5 * (1.0 - Lightness() / 100.0)); }
};

bool RayBox(const FV &P, const FV &D, const FSI &It, double &T)
{
    const FV O = It.Local(P), V(D2(D, It.Ex), D2(D, It.Ey));
    double T0 = 0, T1 = TNumericLimits<double>::Max();
    const double H[2] = {It.SX / 2, It.SY / 2}, Ov[2] = {O.X, O.Y}, Vv[2] = {V.X, V.Y};
    for (int32 K = 0; K < 2; ++K)
    {
        if (FMath::Abs(Vv[K]) < 1e-12)
        {
            if (FMath::Abs(Ov[K]) > H[K]) return false;
            continue;
        }
        double A = (-H[K] - Ov[K]) / Vv[K], B = (H[K] - Ov[K]) / Vv[K];
        if (A > B) Swap(A, B);
        T0 = FMath::Max(T0, A), T1 = FMath::Min(T1, B);
        if (T0 > T1) return false;
    }
    T = T0;
    return true;
}
bool SegmentHits(const FV &P, const FV &Q, const FSI &It)
{
    const FV D = Q - P;
    const double N = D.Size();
    if (N < 1e-9) return It.Contains(P);
    double T = 0;
    return RayBox(P, D / N, It, T) && T <= N;
}
double SegDist(const FV &P, const FV &A, const FV &B)
{
    const FV Ab = B - A;
    const double L2 = D2(Ab, Ab);
    const double T = L2 > 1e-12 ? Clamp01(D2(P - A, Ab) / L2) : 0.0;
    return (P - (A + Ab * T)).Size();
}
bool Overlap(const FSI &A, const FSI &B)
{
    FV Ca[4], Cb[4];
    A.Corners(Ca), B.Corners(Cb);
    for (const FV &Axis : {A.Ex, A.Ey, B.Ex, B.Ey})
    {
        double A0 = TNumericLimits<double>::Max(), A1 = -A0, B0 = A0, B1 = -A0;
        for (int32 K = 0; K < 4; ++K)
        {
            A0 = FMath::Min(A0, D2(Ca[K], Axis)), A1 = FMath::Max(A1, D2(Ca[K], Axis));
            B0 = FMath::Min(B0, D2(Cb[K], Axis)), B1 = FMath::Max(B1, D2(Cb[K], Axis));
        }
        if (A1 < B0 || B1 < A0) return false;
    }
    return true;
}
double Gap(const FSI &A, const FSI &B)
{
    if (Overlap(A, B)) return 0;
    FV Ca[4], Cb[4];
    A.Corners(Ca), B.Corners(Cb);
    double Best = TNumericLimits<double>::Max();
    for (int32 K = 0; K < 4; ++K) Best = FMath::Min(Best, FMath::Min(B.Dist(Ca[K]), A.Dist(Cb[K])));
    return Best;
}
double PolyArea(const TArray<FV> &P)
{
    if (P.Num() < 3) return 0;
    double A = 0;
    for (int32 I = 0; I < P.Num(); ++I) A += C2(P[I], P[(I + 1) % P.Num()]);
    return FMath::Abs(A) / 2;
}
bool Inside(const FV &P, const TArray<FV> &Poly) // even-odd
{
    bool R = false;
    for (int32 I = 0, N = Poly.Num(); I < N; ++I)
    {
        const FV &A = Poly[I], &B = Poly[(I + 1) % N];
        if ((A.Y > P.Y) != (B.Y > P.Y))
        {
            const double X = A.X + (P.Y - A.Y) * (B.X - A.X) / (B.Y - A.Y);
            if (P.X < X) R = !R;
        }
    }
    return R;
}
TArray<FV> Hull(TArray<FV> Pts) // counter-clockwise, monotone chain (points rounded to 1e-6 by the caller)
{
    Pts.Sort([](const FV &A, const FV &B) { return A.X < B.X || (A.X == B.X && A.Y < B.Y); });
    TArray<FV> U;
    for (const FV &P : Pts)
        if (U.IsEmpty() || U.Last() != P) U.Add(P);
    if (U.Num() < 3) return U;
    TArray<FV> Lo, Hi;
    for (const FV &P : U)
    {
        while (Lo.Num() >= 2 && C2(Lo.Last() - Lo[Lo.Num() - 2], P - Lo[Lo.Num() - 2]) <= 0) Lo.Pop();
        Lo.Add(P);
    }
    for (int32 I = U.Num() - 1; I >= 0; --I)
    {
        const FV &P = U[I];
        while (Hi.Num() >= 2 && C2(Hi.Last() - Hi[Hi.Num() - 2], P - Hi[Hi.Num() - 2]) <= 0) Hi.Pop();
        Hi.Add(P);
    }
    Lo.Pop();
    Hi.Pop();
    Lo.Append(Hi);
    return Lo;
}
TArray<FV> Clip(const TArray<FV> &Subject, const TArray<FV> &Clipper) // Sutherland-Hodgman by a convex counter-clockwise polygon
{
    TArray<FV> Out = Subject;
    for (int32 I = 0; I < Clipper.Num(); ++I)
    {
        const FV A = Clipper[I], B = Clipper[(I + 1) % Clipper.Num()];
        const TArray<FV> Src = Out;
        Out.Reset();
        if (Src.IsEmpty()) break;
        for (int32 J = 0; J < Src.Num(); ++J)
        {
            const FV P = Src[J], Q = Src[(J + 1) % Src.Num()];
            const bool bPin = C2(B - A, P - A) >= 0, bQin = C2(B - A, Q - A) >= 0;
            if (bPin) Out.Add(P);
            if (bPin != bQin)
            {
                const FV D = Q - P;
                const double Den = C2(B - A, D);
                if (FMath::Abs(Den) > 1e-12) Out.Add(P + D * (-C2(B - A, P - A) / Den));
            }
        }
    }
    return Out;
}
FV Round6(const FV &P) { return FV(FMath::RoundToDouble(P.X * 1e6) / 1e6, FMath::RoundToDouble(P.Y * 1e6) / 1e6); }

struct FEdgeS { FV A, B, T, N; double L = 0; };
struct FFocus { FV C, T; double W = 0; const FSI *Item = nullptr; int32 Kind = 0; }; // Kind 0 tv, 1 window, 2 base
struct FZone { int32 Name = 0; TArray<const FSI *> Items; TArray<FV> Hull; double Area = 0; };

class FStyle // tools/style_metrics.py Scene
{
  public:
    FStyle(const FStyleScene &In, bool bSel) : S(In), bSelect(bSel)
    {
        const int32 N = S.Polygon.Num();
        Area = 0;
        double A2 = 0, Cx = 0, Cz = 0;
        for (int32 I = 0; I < N; ++I)
        {
            const FV P = S.Polygon[I], Q = S.Polygon[(I + 1) % N];
            const double C = C2(P, Q);
            A2 += C, Cx += (P.X + Q.X) * C, Cz += (P.Y + Q.Y) * C;
        }
        Area = FMath::Abs(A2) / 2;
        Centroid = FMath::Abs(A2) > 1e-6 ? FV(Cx / (3 * A2), Cz / (3 * A2)) : (N > 0 ? S.Polygon[0] : FV(0, 0));
        for (int32 I = 0; I < N; ++I)
        {
            const FV A = S.Polygon[I], B = S.Polygon[(I + 1) % N];
            const double L = (B - A).Size();
            if (L < 1 || !(S.Built.IsValidIndex(I) ? S.Built[I] : true)) continue;
            FEdgeS E;
            E.A = A, E.B = B, E.L = L, E.T = Unit(B - A), E.N = FV(-E.T.Y, E.T.X);
            if (!Inside(FV((A.X + B.X) / 2 + E.N.X * 15, (A.Y + B.Y) / 2 + E.N.Y * 15), S.Polygon)) E.N = -E.N;
            Edges.Add(E);
        }
        for (const FStyleItem &In2 : S.Items)
        {
            FSI It;
            It.Cat = In2.Cat, It.C = In2.C, It.SX = In2.SX, It.SY = In2.SY, It.H = In2.H, It.Base = In2.Base, It.bLocked = In2.bLocked;
            It.Top = It.Base + It.H;
            It.Ex = FV(FMath::Cos(In2.Yaw), -FMath::Sin(In2.Yaw)), It.Ey = FV(FMath::Sin(In2.Yaw), FMath::Cos(In2.Yaw));
            It.F = It.Ey * (In2.bFrontPositiveY ? 1.0 : -1.0);
            double Total = 0;
            for (const FVector4 &V : In2.Labs) Total += V.W;
            if (Total > 0)
                for (const FVector4 &V : In2.Labs) It.Labs.Add(FVector4(V.X, V.Y, V.Z, V.W / Total));
            else It.Labs = In2.Labs;
            for (int32 K = 0; K < NumTastes; ++K)
                if (const double *V = In2.Tastes.Find(FString(Tastes[K]))) It.TasteV[K] = *V, It.TasteSum += *V;
            It.Area = It.SX * It.SY / 1e6;
            It.bFloor = It.Base <= 1.0;
            Items.Add(It);
        }
        for (const FSI &It : Items)
            if (It.Cat != EC::Rug) Solid.Add(&It);
        double Best = -1;
        for (const FStyleOpening &D : S.Doors)
            if (D.bOpenable && D.W > Best + 1e-9) Best = D.W, Eye = D.C + D.N * 300.0, bEye = true;
        Base = BaseItem();
        FindFocus();
    }
    FOpt M1() const;
    FOpt M2() const;
    FOpt M3() const;
    FOpt M4() const;
    FOpt M5(double Sigma) const;
    FOpt M6() const;
    FOpt M7() const;
    FOpt M8() const;
    FOpt M9() const;
    FOpt M10() const;
    FOpt M11(const FString &Target) const;
    const TArray<FSI> &All() const { return Items; }
    TArray<const FSI *> Solid;

  private:
    const FStyleScene &S;
    const bool bSelect;
    double Area = 0;
    FV Centroid, Eye;
    bool bEye = false;
    TArray<FEdgeS> Edges;
    TArray<FSI> Items;
    const FSI *Base = nullptr;
    FFocus Focus;
    bool bFocus = false;

    const FSI *Largest(EC Cat) const
    {
        const FSI *Best = nullptr;
        for (const FSI &It : Items)
            if (It.Cat == Cat && (!Best || It.SX * It.SY > Best->SX * Best->SY + 1e-9)) Best = &It;
        return Best;
    }
    const FSI *BaseItem() const
    {
        for (const EC Cat : {EC::Sofa, EC::Armchair, EC::Bed, EC::Desk, EC::DiningTable})
            if (const FSI *It = Largest(Cat)) return It;
        return nullptr;
    }
    void FindFocus()
    {
        const FSI *Tv = Largest(EC::Tv);
        if (!Tv) Tv = Largest(EC::TvBoard);
        if (Tv)
        {
            Focus.C = Tv->C, Focus.W = Tv->SX, Focus.T = Tv->Ex, Focus.Item = Tv, Focus.Kind = 0, bFocus = true;
            return;
        }
        bool bLiving = false;
        for (const FSI &It : Items) bLiving |= It.Cat == EC::Sofa || It.Cat == EC::Armchair;
        if (bLiving && !S.Windows.IsEmpty())
        {
            const FStyleOpening *W = nullptr;
            for (const FStyleOpening &X : S.Windows)
                if (!W || X.W > W->W + 1e-9) W = &X;
            Focus.C = W->C, Focus.W = W->W, Focus.T = W->T, Focus.Item = nullptr, Focus.Kind = 1, bFocus = true;
            return;
        }
        if (Base) Focus.C = Base->C, Focus.W = Base->SX, Focus.T = Base->Ex, Focus.Item = Base, Focus.Kind = 2, bFocus = true;
    }
    bool Blocked(const FV &P, const FV &Q, const TArray<const FSI *> &Skip) const
    {
        for (const FSI *It : Solid)
            if (It->Top > 1100 && !Skip.Contains(It) && SegmentHits(P, Q, *It)) return true;
        return false;
    }
    const FEdgeS *BackedEdge(const FSI &It) const
    {
        const FV Back = It.C - It.F * (It.SY / 2);
        for (const FEdgeS &E : Edges)
            if (D2(It.F, E.N) >= 0.99 && SegDist(Back, E.A, E.B) <= 100.0) return &E;
        return nullptr;
    }
    TArray<FZone> Zones() const;
    double RayWalls(const FV &P, const FV &D) const
    {
        double Best = TNumericLimits<double>::Max();
        const int32 N = S.Polygon.Num();
        for (int32 I = 0; I < N; ++I)
        {
            const FV A = S.Polygon[I], E = S.Polygon[(I + 1) % N] - A;
            const double Den = C2(D, E);
            if (FMath::Abs(Den) < 1e-12) continue;
            const double T = C2(A - P, E) / Den, U = C2(A - P, D) / Den;
            if (T > 1e-6 && U >= -1e-9 && U <= 1 + 1e-9) Best = FMath::Min(Best, T);
        }
        return Best;
    }
};

FOpt FStyle::M1() const
{
    if (!bFocus) return FOpt();
    FOpt Face, Ctr, Vis;
    if (Focus.Kind != 2)
    {
        double Sum = 0;
        int32 Count = 0;
        const double C45 = FMath::Cos(UE_DOUBLE_PI / 4);
        for (const FSI &It : Items)
            if (It.Cat == EC::Sofa || It.Cat == EC::Armchair) Sum += Clamp01((D2(It.F, Unit(Focus.C - It.C)) - C45) / (1 - C45)), ++Count;
        if (Count > 0) Face = FOpt(Sum / Count);
        if (Base && Base != Focus.Item && Focus.W > 0) Ctr = FOpt(1 - Clamp01(FMath::Abs(D2(Base->C - Focus.C, Focus.T)) / (0.15 * Focus.W)));
    }
    if (bEye)
    {
        TArray<const FSI *> Skip;
        for (const FSI *It : Solid)
            if (It == Focus.Item || It->Contains(Focus.C)) Skip.Add(It);
        int32 Seen = 0;
        for (int32 K = 0; K < 9; ++K)
            if (!Blocked(Eye, Focus.C + Focus.T * (Focus.W * (K / 8.0 - 0.5)), Skip)) ++Seen;
        Vis = FOpt(Seen / 9.0);
    }
    return Mix({{0.4, Face}, {0.3, Vis}, {0.3, Ctr}});
}

FOpt FStyle::M2() const
{
    if (!bEye) return FOpt();
    const FV Target = bFocus ? Focus.C : Centroid;
    const FV A = Unit(Target - Eye);
    if (A.IsZero()) return FOpt();
    double Lo = TNumericLimits<double>::Max(), Hi = -Lo, Depth = -Lo;
    for (const FV &V : S.Polygon) Lo = FMath::Min(Lo, C2(A, V - Eye)), Hi = FMath::Max(Hi, C2(A, V - Eye)), Depth = FMath::Max(Depth, D2(A, V - Eye));
    const double W = Hi - Lo;
    double Sw = 0, Tau = 0, Rho = 0;
    for (const FSI *It : Solid) Sw += It->Weight();
    if (Sw <= 0 || W <= 0 || Depth <= 0) return FOpt();
    for (const FSI *It : Solid)
    {
        const double Wi = It->Weight();
        Tau += Wi * C2(A, It->C - Eye);
        Rho += Wi * (1 - Clamp01(D2(A, It->C - Eye) / Depth));
    }
    Tau = FMath::Abs(Tau) / (Sw * W / 2), Rho /= Sw;
    return FOpt(0.7 * (1 - Clamp01(Tau / 0.35)) + 0.3 * (1 - Clamp01((Rho - 0.5) / 0.3)));
}

FOpt FStyle::M3() const
{
    double X0 = TNumericLimits<double>::Max(), Z0 = X0, X1 = -X0, Z1 = -X0;
    for (const FV &P : S.Polygon) X0 = FMath::Min(X0, P.X), Z0 = FMath::Min(Z0, P.Y), X1 = FMath::Max(X1, P.X), Z1 = FMath::Max(Z1, P.Y);
    const int32 NX = FMath::CeilToInt((X1 - X0) / Grid), NZ = FMath::CeilToInt((Z1 - Z0) / Grid);
    if (NX <= 0 || NZ <= 0) return FOpt();
    TArray<uint8> Free;
    Free.Init(0, NX * NZ);
    for (int32 J = 0; J < NZ; ++J)
        for (int32 I = 0; I < NX; ++I)
        {
            const FV P(X0 + (I + 0.5) * Grid, Z0 + (J + 0.5) * Grid);
            bool bFree = Inside(P, S.Polygon);
            for (int32 K = 0; bFree && K < Solid.Num(); ++K) bFree = !Solid[K]->Contains(P);
            Free[J * NX + I] = bFree ? 1 : 0;
        }
    const double Inf = 1e18, Dg1 = Grid, Dg2 = Grid * FMath::Sqrt(2.0);
    TArray<double> D;
    D.SetNum(NX * NZ);
    for (int32 K = 0; K < NX * NZ; ++K) D[K] = Free[K] ? Inf : 0.0;
    auto At = [&](int32 I, int32 J) { return I >= 0 && I < NX && J >= 0 && J < NZ ? D[J * NX + I] : 0.0; };
    for (int32 J = 0; J < NZ; ++J)
        for (int32 I = 0; I < NX; ++I)
            if (D[J * NX + I] > 0)
                D[J * NX + I] = FMath::Min(FMath::Min(D[J * NX + I], At(I - 1, J) + Dg1), FMath::Min(FMath::Min(At(I - 1, J - 1) + Dg2, At(I, J - 1) + Dg1), At(I + 1, J - 1) + Dg2));
    for (int32 J = NZ - 1; J >= 0; --J)
        for (int32 I = NX - 1; I >= 0; --I)
            if (D[J * NX + I] > 0)
                D[J * NX + I] = FMath::Min(FMath::Min(D[J * NX + I], At(I + 1, J) + Dg1), FMath::Min(FMath::Min(At(I + 1, J + 1) + Dg2, At(I, J + 1) + Dg1), At(I - 1, J + 1) + Dg2));
    int32 Cells = 0, Open = 0;
    for (int32 K = 0; K < NX * NZ; ++K)
        if (Free[K]) ++Cells, Open += D[K] >= 450.0 ? 1 : 0;
    if (Cells == 0) return FOpt();
    const FOpt QOpen(double(Open) / Cells);
    TArray<int32> RunX, RunZ;
    RunX.Init(0, NX * NZ), RunZ.Init(0, NX * NZ);
    for (int32 J = 0; J < NZ; ++J)
        for (int32 I = 0; I < NX;)
        {
            if (!Free[J * NX + I]) { ++I; continue; }
            int32 K = I;
            while (K < NX && Free[J * NX + K]) ++K;
            for (int32 M = I; M < K; ++M) RunX[J * NX + M] = K - I;
            I = K;
        }
    for (int32 I = 0; I < NX; ++I)
        for (int32 J = 0; J < NZ;)
        {
            if (!Free[J * NX + I]) { ++J; continue; }
            int32 K = J;
            while (K < NZ && Free[K * NX + I]) ++K;
            for (int32 M = J; M < K; ++M) RunZ[M * NX + I] = K - J;
            J = K;
        }
    int32 Sliver = 0;
    for (int32 K = 0; K < NX * NZ; ++K)
        if (Free[K])
        {
            const double Run = FMath::Min(RunX[K], RunZ[K]) * Grid;
            if (Run >= 100.0 && Run <= 300.0) ++Sliver;
        }
    const FOpt QSliver = Area > 0 ? FOpt(1 - Clamp01(Sliver * Grid * Grid / (0.05 * Area))) : FOpt();
    int32 Usable = 0, Bare = 0;
    for (const FEdgeS &E : Edges)
    {
        const int32 Count = FMath::FloorToInt(E.L / Grid);
        for (int32 M = 0; M < Count; ++M)
        {
            const FV P = E.A + E.T * ((M + 0.5) * Grid);
            bool bOpening = false;
            for (const TArray<FStyleOpening> *List : {&S.Doors, &S.Windows})
                for (const FStyleOpening &O : *List)
                    bOpening |= SegDist(O.C, E.A, E.B) <= 100.0 && FMath::Abs(D2(P - O.C, E.T)) <= O.W / 2;
            if (bOpening) continue;
            ++Usable;
            const FV Q = P + E.N * 100.0;
            bool bNear = false;
            for (const FSI *It : Solid) bNear |= It->Dist(Q) <= 100.0;
            if (!bNear) ++Bare;
        }
    }
    const FOpt QWall = Usable ? FOpt(Trap(double(Bare) / Usable, 0.20, 0.35, 0.65, 0.85, 0.5)) : FOpt();
    if (!bSelect) return Mix({{0.45, QOpen}, {0.30, QSliver}, {0.25, QWall}});
    double Covered = 0;
    for (const FSI *It : Solid)
        if (It->bFloor) Covered += It->SX * It->SY;
    const FOpt QCover(Trap(Area > 0 ? Covered / Area : 0.0, 0.05, 0.20, 0.33, 0.45, 0.0));
    return Mix({{0.35, QOpen}, {0.20, QSliver}, {0.20, QWall}, {0.25, QCover}});
}

FOpt FStyle::M4() const
{
    double Sum = 0;
    int32 Count = 0;
    auto Rel = [&](double Delta, double Tol) { Sum += Delta <= Tol ? 1.0 : Delta < 150.0 ? 0.0 : 0.6, ++Count; };
    if (const FSI *Sofa = Largest(EC::Sofa))
    {
        TArray<const FSI *> Others;
        for (const FSI &It : Items)
            if (It.Cat == EC::CoffeeTable) Others.Add(&It);
        bool bTv = false;
        for (const FSI &It : Items) bTv |= It.Cat == EC::Tv;
        for (const FSI &It : Items)
            if (It.Cat == (bTv ? EC::Tv : EC::TvBoard)) Others.Add(&It);
        if (const FSI *Rug = Largest(EC::Rug)) Others.Add(Rug);
        for (const FSI *O : Others)
            if ((O->C - Sofa->C).Size() <= 4000.0) Rel(FMath::Abs(D2(O->C - Sofa->C, Sofa->Ex)), 30.0);
    }
    for (const FSI &It : Items)
        if (It.Cat == EC::Sofa || It.Cat == EC::Bed || It.Cat == EC::TvBoard || It.Cat == EC::Desk)
            if (const FEdgeS *E = BackedEdge(It))
            {
                double Best = FMath::Abs(D2(It.C - (E->A + E->B) / 2, E->T));
                for (const FStyleOpening &W : S.Windows)
                    if (SegDist(W.C, E->A, E->B) <= 100.0) Best = FMath::Min(Best, FMath::Abs(D2(It.C - W.C, E->T)));
                Rel(Best, 30.0);
            }
    for (int32 K = 0; K < Edges.Num(); ++K)
    {
        TArray<double> Fronts;
        for (const FSI &It : Items)
            if ((It.Cat == EC::OpenShelf || It.Cat == EC::Cabinet || It.Cat == EC::Wardrobe || It.Cat == EC::TvBoard) && BackedEdge(It) == &Edges[K])
                Fronts.Add(D2(It.C - Edges[K].A, Edges[K].N) + It.SY / 2);
        for (int32 I = 0; I < Fronts.Num(); ++I)
            for (int32 J = I + 1; J < Fronts.Num(); ++J) Rel(FMath::Abs(Fronts[I] - Fronts[J]), 20.0);
    }
    TArray<const FSI *> Low;
    for (const FSI *It : Solid)
        if (It->bFloor && It->Top < 1200.0) Low.Add(It);
    for (int32 I = 0; I < Low.Num(); ++I)
        for (int32 J = I + 1; J < Low.Num(); ++J)
            if (Gap(*Low[I], *Low[J]) <= 300.0) Rel(FMath::Abs(Low[I]->Top - Low[J]->Top), 20.0);
    return Count ? FOpt(Sum / Count) : FOpt();
}

FOpt FStyle::M5(double Sigma) const
{
    if (!Base) return FOpt();
    TArray<const FSI *> Members;
    for (const FSI *It : Solid)
        if (It != Base && (It->C - Base->C).Size() <= 3000.0) Members.Add(It);
    if (Members.IsEmpty()) return FOpt();
    double Sum = 0;
    for (const FSI *It : Members)
    {
        const FV R = It->C - Base->Ex * (2.0 * D2(It->C - Base->C, Base->Ex));
        double Best = TNumericLimits<double>::Max();
        for (const FSI *O : Members)
            if (O->Cat == It->Cat) Best = FMath::Min(Best, (R - O->C).Size());
        Sum += Clamp01(Best / 600.0);
    }
    const double QSym = 1 - Sum / Members.Num();
    return FOpt(1 - Clamp01(FMath::Abs(QSym - Sigma) / 0.5));
}

TArray<FZone> FStyle::Zones() const
{
    TArray<const FSI *> Z[4]; // relax, dine, work, sleep
    for (const FSI &It : Items)
    {
        switch (It.Cat)
        {
        case EC::Sofa:
        case EC::Armchair:
        case EC::CoffeeTable:
        case EC::TvBoard:
        case EC::Tv: Z[0].Add(&It); break;
        case EC::DiningTable: Z[1].Add(&It); break;
        case EC::Desk: Z[2].Add(&It); break;
        case EC::Bed: Z[3].Add(&It); break;
        case EC::Chair:
        case EC::Stool:
        {
            bool bTable = false, bDesk = false;
            for (const FSI &T : Items)
            {
                if (T.Cat == EC::DiningTable && T.Dist(It.C) <= 1200.0) bTable = true;
                if (T.Cat == EC::Desk && T.Dist(It.C) <= 1200.0) bDesk = true;
            }
            if (bTable) Z[1].Add(&It);
            else if (bDesk) Z[2].Add(&It);
            break;
        }
        case EC::SideTable:
        {
            const FSI *Best = nullptr;
            double Bd = 1500.0;
            for (const FSI &O : Items)
                if (O.Cat == EC::Sofa || O.Cat == EC::Bed)
                {
                    const double Dd = (O.C - It.C).Size();
                    if (Dd <= Bd + 1e-9 && (!Best || Dd < Bd - 1e-9)) Best = &O, Bd = Dd;
                }
            if (Best) Z[Best->Cat == EC::Sofa ? 0 : 3].Add(&It);
            break;
        }
        default: break;
        }
    }
    TArray<FZone> Out;
    for (int32 K = 0; K < 4; ++K)
    {
        if (Z[K].IsEmpty()) continue;
        TArray<FV> Pts;
        for (const FSI *It : Z[K])
        {
            FV Cs[4];
            It->Corners(Cs);
            for (const FV &P : Cs) Pts.Add(Round6(P));
            const double Use = (It->Cat == EC::Sofa || It->Cat == EC::Armchair || It->Cat == EC::Chair) ? 600.0 : It->Cat == EC::Desk ? 750.0 : 0.0;
            if (Use > 0)
            {
                const FV Fc = It->C + It->F * (It->SY / 2 + Use / 2);
                const int32 Sx[4] = {-1, 1, 1, -1}, Sy[4] = {-1, -1, 1, 1};
                for (int32 M = 0; M < 4; ++M) Pts.Add(Round6(Fc + It->Ex * (Sx[M] * It->SX / 2) + It->F * (Sy[M] * Use / 2)));
            }
        }
        FZone Zn;
        Zn.Name = K, Zn.Items = Z[K], Zn.Hull = Hull(Pts), Zn.Area = PolyArea(Zn.Hull);
        Out.Add(Zn);
    }
    return Out;
}

FOpt FStyle::M6() const
{
    const TArray<FZone> Zs = Zones();
    if (Zs.Num() < 2 || Area <= 0) return FOpt();
    double Kap = 0;
    for (const FZone &Z : Zs)
    {
        double A = 0;
        for (const FSI *It : Z.Items) A += It->SX * It->SY;
        Kap += Clamp01((Z.Area > 0 ? A / Z.Area : 0.0) / 0.5);
    }
    Kap /= Zs.Num();
    double O = 0;
    for (int32 I = 0; I < Zs.Num(); ++I)
        for (int32 J = I + 1; J < Zs.Num(); ++J)
            if (Zs[I].Hull.Num() >= 3 && Zs[J].Hull.Num() >= 3) O += PolyArea(Clip(Zs[I].Hull, Zs[J].Hull));
    return FOpt(0.5 * Kap + 0.5 * (1 - Clamp01(O / (0.1 * Area))));
}

FOpt FStyle::M7() const
{
    FOpt Depth, View;
    if (bEye)
    {
        const FV D0 = Unit(Centroid - Eye);
        if (!D0.IsZero())
        {
            double Tot = 0, TotW = 0;
            for (int32 K = 0; K < 31; ++K)
            {
                const double Ang = FMath::DegreesToRadians(-45.0 + 3.0 * K);
                const FV D(D0.X * FMath::Cos(Ang) - D0.Y * FMath::Sin(Ang), D0.X * FMath::Sin(Ang) + D0.Y * FMath::Cos(Ang));
                const double Lw = RayWalls(Eye, D);
                if (Lw == TNumericLimits<double>::Max()) continue;
                double Li = Lw;
                for (const FSI *It : Solid)
                {
                    double T = 0;
                    if (It->Top > 1100 && RayBox(Eye, D, *It, T)) Li = FMath::Min(Li, T);
                }
                Tot += Li, TotW += Lw;
            }
            if (TotW > 0) Depth = FOpt(FMath::Min(1.0, Tot / TotW));
        }
    }
    if (Base && !S.Windows.IsEmpty())
    {
        const FV Sp = Base->Cat == EC::Desk ? Base->C + Base->F * (Base->SY / 2 + 400.0) : Base->C;
        int32 Seen = 0;
        const TArray<const FSI *> Skip = {Base};
        for (const FStyleOpening &W : S.Windows)
            for (int32 K = 0; K < 9; ++K)
            {
                const FV P = W.C + W.T * (W.W * (K / 8.0 - 0.5));
                if (D2(Base->F, Unit(P - Sp)) >= 0.5 && !Blocked(Sp, P, Skip)) ++Seen;
            }
        View = FOpt(Seen / (9.0 * S.Windows.Num()));
    }
    return Mix({{0.6, Depth}, {0.4, View}});
}

FOpt FStyle::M8() const
{
    const FSI *Sofa = Largest(EC::Sofa), *Rug = Largest(EC::Rug);
    FOpt QRug;
    if (Sofa && Rug)
    {
        bool bAll = true, bAny = false;
        for (const FSI &It : Items)
            if ((It.Cat == EC::Sofa || It.Cat == EC::Armchair) && (It.C - Rug->C).Size() <= 3000.0)
            {
                const bool bOn = Rug->Contains(It.C + It.F * (It.SY / 2 - 150.0));
                bAll &= bOn, bAny |= bOn;
            }
        const double C1 = (bAll || !bAny) ? 1.0 : 0.0;
        const double C2v = FMath::Abs(D2(Rug->C - Sofa->C, Sofa->Ex)) <= 50.0 ? 1.0 : 0.0;
        double Margin = TNumericLimits<double>::Max();
        FV Cs[4];
        Rug->Corners(Cs);
        for (const FEdgeS &E : Edges)
            for (const FV &C : Cs) Margin = FMath::Min(Margin, SegDist(C, E.A, E.B));
        for (const FV &V : S.Polygon) Margin = FMath::Min(Margin, Rug->Dist(V));
        const double C3 = Margin >= 200.0 && Margin <= 600.0 ? 1.0 : 0.0;
        const double C4 = FMath::Abs(D2(Sofa->Ex, Rug->Ex)) * Rug->SX + FMath::Abs(D2(Sofa->Ex, Rug->Ey)) * Rug->SY >= 0.8 * Sofa->SX ? 1.0 : 0.0;
        QRug = FOpt((C1 + C2v + C3 + C4) / 4.0);
    }
    else if (Sofa && bSelect) QRug = FOpt(0.0);
    TArray<const FSI *> Near;
    for (const FSI &It : Items)
        if (It.Cat == EC::Sofa || It.Cat == EC::Armchair || It.Cat == EC::Desk || It.Cat == EC::Bed) Near.Add(&It);
    bool bCeiling = false, bTask = false, bAccent = false;
    TArray<FV> Points;
    for (const FStyleLight &L : S.Lights)
    {
        Points.Add(L.C);
        if (L.bCeiling || L.bPendant) bCeiling = true;
        else
        {
            bool bNear = false;
            for (const FSI *It : Near) bNear |= It->Dist(L.C) <= 300.0;
            (bNear ? bTask : bAccent) = true;
        }
    }
    for (const FSI &It : Items)
        if (It.Cat == EC::Lamp)
        {
            Points.Add(It.C);
            bool bNear = false;
            for (const FSI *O : Near) bNear |= Gap(It, *O) <= 300.0;
            (bNear ? bTask : bAccent) = true;
        }
    FOpt QLight;
    if (!Points.IsEmpty())
    {
        double Tri = 0;
        for (int32 I = 0; I < Points.Num(); ++I)
            for (int32 J = I + 1; J < Points.Num(); ++J)
                for (int32 K = J + 1; K < Points.Num(); ++K) Tri = FMath::Max(Tri, FMath::Abs(C2(Points[J] - Points[I], Points[K] - Points[I])) / 2);
        const TArray<FZone> Zs = Zones();
        const double ZoneArea = Zs.IsEmpty() ? 0.0 : Zs[0].Area;
        const int32 Layers = int32(bCeiling) + int32(bTask) + int32(bAccent);
        QLight = FOpt(Layers / 3.0 * (ZoneArea > 0 ? Clamp01(Tri / (0.25 * ZoneArea)) : 0.0));
    }
    else if (bSelect) QLight = FOpt(0.0);
    return Mix({{0.5, QRug}, {0.5, QLight}});
}

FOpt FStyle::M9() const
{
    TArray<const FSI *> Floor;
    for (const FSI *It : Solid)
        if (It->bFloor) Floor.Add(It);
    double CvSum = 0;
    int32 CvCount = 0;
    for (const FEdgeS &E : Edges)
    {
        TArray<double> Tops;
        for (const FSI *It : Floor)
        {
            FV Cs[4];
            It->Corners(Cs);
            double Dmin = TNumericLimits<double>::Max();
            for (const FV &C : Cs) Dmin = FMath::Min(Dmin, SegDist(C, E.A, E.B));
            if (Dmin <= 100.0) Tops.Add(It->Top);
        }
        if (Tops.Num() < 2) continue;
        double Mean = 0, Var = 0;
        for (const double T : Tops) Mean += T;
        Mean /= Tops.Num();
        for (const double T : Tops) Var += FMath::Square(T - Mean);
        const double Sd = FMath::Sqrt(Var / Tops.Num());
        CvSum += Trap(Mean > 0 ? Sd / Mean : 0.0, 0.15, 0.3, 0.6, 0.9, 0.5), ++CvCount;
    }
    const FOpt QVar = CvCount ? FOpt(CvSum / CvCount) : FOpt();
    int32 Pairs = 0, Good = 0;
    for (int32 I = 0; I < Floor.Num(); ++I)
        for (int32 J = I + 1; J < Floor.Num(); ++J)
            if (Gap(*Floor[I], *Floor[J]) <= 300.0)
            {
                ++Pairs;
                const double Dt = FMath::Abs(Floor[I]->Top - Floor[J]->Top);
                Good += (Dt <= 20.0 || Dt >= 150.0) ? 1 : 0;
            }
    const FOpt QTops = Pairs ? FOpt(double(Good) / Pairs) : FOpt();
    TArray<const FSI *> Tall;
    for (const FSI *It : Solid)
        if (It->Top >= 1500.0) Tall.Add(It);
    FOpt QCorner;
    if (!Tall.IsEmpty())
    {
        int32 Ok = 0;
        for (const FSI *It : Tall)
        {
            double Dmin = TNumericLimits<double>::Max();
            for (const FV &V : S.Polygon) Dmin = FMath::Min(Dmin, It->Dist(V));
            if (Dmin <= 600.0) { ++Ok; continue; }
            if (bFocus)
            {
                const double A = D2(It->C - Focus.C, Focus.T);
                for (const FSI *O : Tall)
                {
                    const double B = D2(O->C - Focus.C, Focus.T);
                    if (O != It && FMath::Abs(O->Top - It->Top) <= 100.0 && A * B < 0 && FMath::Abs(FMath::Abs(A) - FMath::Abs(B)) <= 300.0) { ++Ok; break; }
                }
            }
        }
        QCorner = FOpt(double(Ok) / Tall.Num());
    }
    return Mix({{0.4, QVar}, {0.35, QTops}, {0.25, QCorner}});
}

FOpt FStyle::M10() const
{
    bool bAny = false;
    for (const FSI &It : Items) bAny |= !It.Labs.IsEmpty();
    if (!bAny) return FOpt();
    struct FPatch { FVector Lab; double Area; };
    TArray<FPatch> Patches;
    if (S.bFloorLab)
    {
        double Covered = 0;
        for (const FSI &It : Items)
            if (It.bFloor) Covered += It.SX * It.SY;
        Patches.Add({S.FloorLab, FMath::Max(0.0, Area - Covered)});
    }
    for (const FVector4 &W : S.Walls) Patches.Add({FVector(W.X, W.Y, W.Z), W.W * S.Height * 0.5});
    for (const FSI &It : Items)
    {
        const double Vis = It.Cat == EC::Rug ? It.SX * It.SY : It.SX * It.H + It.SX * It.SY;
        for (const FVector4 &V : It.Labs) Patches.Add({FVector(V.X, V.Y, V.Z), Vis * V.W});
    }
    TArray<int32> Order;
    for (int32 K = 0; K < Patches.Num(); ++K) Order.Add(K);
    Order.Sort([&](int32 A, int32 B) { return Patches[A].Area > Patches[B].Area || (Patches[A].Area == Patches[B].Area && A < B); });
    struct FClusterC { FVector Sum; double Area; FVector Mean() const { return Sum / Area; } };
    TArray<FClusterC> Cs;
    for (const int32 K : Order)
    {
        const FPatch &P = Patches[K];
        if (P.Area <= 0) continue;
        FClusterC *Into = nullptr;
        for (FClusterC &C : Cs)
            if (LabDistance(C.Mean(), P.Lab) < 10.0) { Into = &C; break; }
        if (Into) Into->Sum += P.Lab * P.Area, Into->Area += P.Area;
        else Cs.Add({P.Lab * P.Area, P.Area});
    }
    if (Cs.IsEmpty()) return FOpt();
    Cs.StableSort([](const FClusterC &A, const FClusterC &B) { return A.Area > B.Area; });
    double Top[3] = {0, 0, 0}, TopSum = 0, Total = 0;
    for (int32 K = 0; K < 3 && K < Cs.Num(); ++K) Top[K] = Cs[K].Area, TopSum += Cs[K].Area;
    for (const FClusterC &C : Cs) Total += C.Area;
    const FOpt Q6031(1 - (FMath::Abs(Top[0] / TopSum - 0.6) + FMath::Abs(Top[1] / TopSum - 0.3) + FMath::Abs(Top[2] / TopSum - 0.1)) / 1.2);
    FOpt QRep;
    const FClusterC *Accent = nullptr;
    for (const FClusterC &C : Cs)
        if (FMath::Sqrt(FMath::Square(C.Mean().Y) + FMath::Square(C.Mean().Z)) >= 30.0 && C.Area / Total <= 0.10) { Accent = &C; break; }
    if (Accent)
    {
        TArray<const FSI *> Car;
        for (const FSI *It : Solid)
        {
            bool bHas = false;
            for (const FVector4 &V : It->Labs) bHas |= LabDistance(Accent->Mean(), FVector(V.X, V.Y, V.Z)) < 10.0 && V.W >= 0.1;
            if (bHas) Car.Add(It);
        }
        const int32 N = Car.Num();
        if (N <= 1) QRep = FOpt(0.3);
        else if (N == 2) QRep = FOpt((Car[0]->C - Car[1]->C).Size() >= 1000.0 ? 1.0 : 0.7);
        else if (N == 3)
        {
            bool bFar = true;
            for (int32 I = 0; I < 3; ++I)
                for (int32 J = I + 1; J < 3; ++J) bFar &= (Car[I]->C - Car[J]->C).Size() >= 1000.0;
            const double Tri = FMath::Abs(C2(Car[1]->C - Car[0]->C, Car[2]->C - Car[0]->C)) / 2;
            QRep = FOpt(bFar && Tri >= 0.5e6 ? 1.0 : 0.7);
        }
        else QRep = FOpt(0.6);
    }
    TArray<FVector> Woods;
    for (const FSI *It : Solid)
    {
        if (It->Labs.IsEmpty()) continue;
        const FVector4 *Main = &It->Labs[0];
        for (const FVector4 &V : It->Labs)
            if (V.W > Main->W) Main = &V;
        const double Hue = FMath::RadiansToDegrees(FMath::Atan2(Main->Z, Main->Y)), Ch = FMath::Sqrt(FMath::Square(Main->Y) + FMath::Square(Main->Z));
        if (Hue >= 20.0 && Hue <= 90.0 && Ch >= 10.0 && Ch <= 60.0 && Main->X >= 20.0 && Main->X <= 80.0) Woods.Add(FVector(Main->X, Main->Y, Main->Z));
    }
    FOpt QWood;
    if (!Woods.IsEmpty())
    {
        TArray<TPair<FVector, int32>> Groups;
        for (const FVector &W : Woods)
        {
            bool bIn = false;
            for (TPair<FVector, int32> &G : Groups)
                if (LabDistance(G.Key / G.Value, W) < 10.0) { G.Key += W, ++G.Value, bIn = true; break; }
            if (!bIn) Groups.Add({W, 1});
        }
        const double Part1 = Groups.Num() <= 3 ? 1.0 : 0.0;
        if (S.bFloorWood && S.bFloorLab)
        {
            int32 Ok = 0;
            for (const FVector &W : Woods)
            {
                const double D = LabDistance(W, S.FloorLab);
                Ok += (D <= 5.0 || D >= 12.0) ? 1 : 0;
            }
            QWood = FOpt(0.5 * Part1 + 0.5 * double(Ok) / Woods.Num());
        }
        else QWood = FOpt(Part1);
    }
    return Mix({{0.4, Q6031}, {0.3, QRep}, {0.3, QWood}});
}

const FTarget &TargetOf(const FString &Name)
{
    for (const FTarget &T : Targets)
        if (Name == T.Name) return T;
    return Targets[0];
}
double Cosine(const double *A, const double *B)
{
    double Ab = 0, Aa = 0, Bb = 0;
    for (int32 K = 0; K < NumTastes; ++K) Ab += A[K] * B[K], Aa += A[K] * A[K], Bb += B[K] * B[K];
    return Aa > 0 && Bb > 0 ? Ab / (FMath::Sqrt(Aa) * FMath::Sqrt(Bb)) : 0.0;
}

FOpt FStyle::M11(const FString &Target) const
{
    if (!bSelect) return FOpt();
    const FTarget &T = TargetOf(Target);
    double Num = 0, Den = 0, Mass[NumTastes] = {0};
    for (const FSI *It : Solid)
    {
        if (It->TasteSum <= 0) continue;
        double V[NumTastes];
        for (int32 K = 0; K < NumTastes; ++K) V[K] = It->TasteV[K] / It->TasteSum;
        const double W = It->Weight();
        Num += W * Cosine(V, T.V), Den += W;
        for (int32 K = 0; K < NumTastes; ++K) Mass[K] += W * V[K];
    }
    if (Den <= 0) return FOpt();
    double M = Num / Den;
    int32 Big = 0;
    for (int32 K = 0; K < NumTastes; ++K) Big += Mass[K] / Den >= 0.25 ? 1 : 0;
    if (Big >= 3) M *= 0.8;
    return FOpt(M);
}
} // namespace

FStyleScene MakeStyleScene(const FScene &Scene, const FRoom &Room, const FFurnitureProfiles *Profiles)
{
    // the same values, in the same order, as DumpState / DumpRoom of the real-layout test
    FStyleScene Out;
    Out.Polygon = Room.Polygon;
    Out.Height = Room.Height;
    for (int32 I = 0; I < Room.Polygon.Num(); ++I) Out.Built.Add(Room.Walls.IsValidIndex(I) && Room.Walls[I].bBuilt);
    const TArray<FWallSegment> Ws = Walls(Scene);
    for (const FOpening &Op : Scene.Openings)
    {
        const FWallSegment *Primary = Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == Op.WallId; });
        if (!Primary) continue;
        const FWallSegment *Mine = Primary->RoomId == Room.Id ? Primary : Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == Op.OtherWallId && W.RoomId == Room.Id; });
        double Offset = 0;
        if (!Mine || !OpeningOnWall(Scene, Op, *Mine, Offset)) continue;
        const FVector2D Tm = (Mine->B - Mine->A).GetSafeNormal();
        FVector2D Nm(-Tm.Y, Tm.X);
        if (!PointInRoom(Room, (Mine->A + Mine->B) / 2 + Nm * 15, false)) Nm = -Nm;
        FStyleOpening O;
        O.C = Mine->A + Tm * (Offset + Op.Width / 2), O.N = Nm, O.T = Tm, O.W = Op.Width;
        if (Op.Kind == EOpeningKind::Window)
        {
            O.bExit = Op.WindowType == EWindowType::SlidingFullHeight || (Op.Sill <= 100 && Op.Height >= 1800);
            Out.Windows.Add(O);
        }
        else
        {
            O.bOpenable = IsOpenableDoor(Op);
            Out.Doors.Add(O);
        }
    }
    for (const FItem &I : Scene.Items)
    {
        if (I.RoomId != Room.Id) continue;
        const FAsset *A = Scene.Asset(I.AssetId);
        if (!A) continue;
        const FFurnitureProfile *P = Profiles ? Profiles->Find(A->Id, A->ManifestHash) : nullptr;
        FStyleItem It;
        It.Cat = P ? P->Category : EFurnitureCategory::Other;
        It.C = FVector2D(I.X, I.Z), It.Yaw = I.Yaw, It.SX = A->Size.X, It.SY = A->Size.Y, It.H = A->Size.Z, It.Base = I.BaseHeight;
        It.bFrontPositiveY = P ? P->bFrontPositiveY : !I.AssetId.StartsWith(TEXT("text-"));
        It.bLocked = I.bPositionLocked;
        if (P)
        {
            for (const FFurnitureColour &C : P->Colours) It.Labs.Add(FVector4(C.L, C.A, C.B, C.Share));
            for (const FFurnitureTaste &T : P->Tastes) It.Tastes.Add(T.Name, T.Confidence);
        }
        Out.Items.Add(It);
    }
    for (const FLight &L : Scene.Lights)
        if (L.RoomId == Room.Id && !L.bSwitch)
        {
            FStyleLight Sl;
            Sl.C = FVector2D(L.X, L.Z), Sl.bPendant = L.bPendant, Sl.bCeiling = L.bCeiling;
            Out.Lights.Add(Sl);
        }
    // the finishes (ADR-044 section 13 colours: the same table as ArrangementSelect.cpp FloorLab / WallLab)
    auto LabOfHex = [](uint32 Rgb) {
        auto Lin = [](double V) { V /= 255.0; return V <= 0.04045 ? V / 12.92 : FMath::Pow((V + 0.055) / 1.055, 2.4); };
        const double R = Lin((Rgb >> 16) & 255), G = Lin((Rgb >> 8) & 255), B = Lin(Rgb & 255);
        const double X = (0.4124564 * R + 0.3575761 * G + 0.1804375 * B) / 0.95047, Y = 0.2126729 * R + 0.7151522 * G + 0.0721750 * B,
                     Z = (0.0193339 * R + 0.1191920 * G + 0.9503041 * B) / 1.08883;
        auto F = [](double T) { return T > 0.008856 ? FMath::Pow(T, 1.0 / 3.0) : 7.787 * T + 16.0 / 116.0; };
        return FVector(116 * F(Y) - 16, 500 * (F(X) - F(Y)), 200 * (F(Y) - F(Z)));
    };
    static const uint32 Floors[] = {0xC49A6C, 0x5C4033, 0xD9C7A7, 0x9A9A98}; // Oak, Walnut, WhiteOak, Stone
    static const uint32 WallColours[] = {0xF3EBD8, 0xA9B79C, 0xC48B6B, 0xF5F5F2, 0x5E6B78}; // Ivory, Sage, Clay, Chalk, Slate
    const int32 Floor = FMath::Clamp(Room.FloorFinish, 0, 3);
    Out.bFloorLab = true, Out.FloorLab = LabOfHex(Floors[Floor]), Out.bFloorWood = Floor <= 2;
    for (int32 I = 0; I < Room.Polygon.Num(); ++I)
        if (Room.Walls.IsValidIndex(I) && Room.Walls[I].bBuilt)
        {
            const FVector Lab = LabOfHex(WallColours[FMath::Clamp(Room.Walls[I].Finish, 0, 4)]);
            Out.Walls.Add(FVector4(Lab.X, Lab.Y, Lab.Z, (Room.Polygon[(I + 1) % Room.Polygon.Num()] - Room.Polygon[I]).Size()));
        }
    return Out;
}

FString StyleTargetOf(const FStyleScene &Scene)
{
    const FStyle St(Scene, false);
    double M[NumTastes] = {0}, Sum = 0;
    for (const FSI *It : St.Solid)
        if (It->TasteSum > 0)
            for (int32 K = 0; K < NumTastes; ++K) M[K] += It->Weight() * It->TasteV[K] / It->TasteSum;
    for (int32 K = 0; K < NumTastes; ++K) Sum += M[K];
    if (Sum <= 0) return FString(Targets[0].Name);
    const FTarget *Best = &Targets[0];
    double Bc = -2;
    for (const FTarget &T : Targets)
    {
        const double C = Cosine(M, T.V);
        if (C > Bc + 1e-12) Best = &T, Bc = C;
    }
    return FString(Best->Name);
}

double StyleMetricWeight(int32 Metric, bool bSelect)
{
    return Metric >= 0 && Metric < StyleMetricCount ? (bSelect ? WeightsSelect : WeightsExisting)[Metric] : 0.0;
}

FString StyleMetricPhrase(int32 Metric)
{
    static const TCHAR *const Phrases[StyleMetricCount] = {
        TEXT("座る場所が見せ場を向いています"), TEXT("左右の重さがつり合っています"), TEXT("まとまった空きが残ります"), TEXT("中心線や前面がそろっています"),
        TEXT("スタイルに合った対称さです"), TEXT("使い方ごとの場所がまとまっています"), TEXT("入口から奥まで見通せます"), TEXT("ラグと明かりが団らんをまとめます"),
        TEXT("家具の高さにリズムがあります"), TEXT("色の配分が整っています"), TEXT("家具のテイストがそろっています")};
    return Metric >= 0 && Metric < StyleMetricCount ? FString(Phrases[Metric]) : FString();
}

namespace
{
// C: the comfort rules that were scored, (q + 1) / 2 averaged with their weights (1 when none was scored); T: 0.1 q of the learned taste rule
// ("家具も選ぶ" only, the first scored row)
void ComfortAndTaste(const TArray<FRuleScore> &Rules, bool bSelect, double &C, double &T)
{
    double CNum = 0, CDen = 0;
    bool bLearned = false;
    T = 0;
    for (const FRuleScore &R : Rules)
    {
        bool bComfort = false;
        for (const TCHAR *K : ComfortKeys) bComfort |= R.Key == K;
        if (bComfort && R.State == ERuleState::Scored && R.Weight > 0)
            CNum += R.Weight * (FMath::Clamp(R.Raw / 10.0, -1.0, 1.0) + 1.0) / 2.0, CDen += R.Weight;
        if (bSelect && !bLearned && R.Key == TEXT("taste_learned") && R.State == ERuleState::Scored)
            T = 0.1 * FMath::Clamp(R.Raw / 10.0, -1.0, 1.0), bLearned = true;
    }
    C = CDen > 0 ? CNum / CDen : 1.0;
}
} // namespace

FStyleScore ScoreStyle(const FStyleScene &Scene, bool bSelect, const FString &Target, const TArray<FRuleScore> &Rules)
{
    FStyleScore Out;
    Out.Target = Target.IsEmpty() ? StyleTargetOf(Scene) : Target;
    const FStyle St(Scene, bSelect);
    const FOpt Ms[StyleMetricCount] = {St.M1(), St.M2(), St.M3(), St.M4(), St.M5(TargetOf(Out.Target).Sigma), St.M6(), St.M7(), St.M8(), St.M9(), St.M10(), St.M11(Out.Target)};
    double Num = 0, Den = 0;
    for (int32 K = 0; K < StyleMetricCount; ++K)
    {
        Out.M[K] = Ms[K].V, Out.bHas[K] = Ms[K].bHas;
        const double W = StyleMetricWeight(K, bSelect);
        if (Ms[K].bHas && W > 0) Num += W * Ms[K].V, Den += W;
    }
    Out.S = Den > 0 ? Num / Den : 0.5;
    ComfortAndTaste(Rules, bSelect, Out.C, Out.T);
    Out.J = Out.S + 0.3 * Out.C + Out.T;
    return Out;
}

void SetPlanStyle(FArrangePlan &Plan, const FStyleScore &Score)
{
    Plan.Style = Score.S, Plan.Comfort = Score.C, Plan.Rank = Score.J, Plan.StyleTarget = Score.Target;
    Plan.Metrics.SetNum(StyleMetricCount);
    for (int32 K = 0; K < StyleMetricCount; ++K) Plan.Metrics[K] = Score.bHas[K] ? Score.M[K] : -1.0;
}

void JudgePlanStyle(const FScene &Scene, const FRoom &Room, const FFurnitureProfiles *Profiles, bool bSelect, const FString &Target, FArrangePlan &Plan)
{
    FScene After = Scene;
    After.Items.RemoveAll([&](const FItem &I) { return Plan.RemovedItemIds.Contains(I.Id); });
    for (const FItem &P : Plan.Poses)
        if (FItem *It = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == P.Id; })) It->X = P.X, It->Z = P.Z, It->Yaw = P.Yaw;
    ApplyArrangementLights(After, Plan);
    SetPlanStyle(Plan, ScoreStyle(MakeStyleScene(After, Room, Profiles), bSelect, Target, Plan.Breakdown));
}

void RescorePlanStyle(FArrangePlan &Plan, bool bSelect)
{
    if (Plan.Style < 0) return;
    double C = 1, T = 0;
    ComfortAndTaste(Plan.Breakdown, bSelect, C, T);
    Plan.Comfort = C;
    Plan.Rank = Plan.Style + 0.3 * C + T;
}
} // namespace Yohaku
