#include "TextPrimitiveMesh.h"
namespace Yohaku
{
void TextPrimitiveMesh(const FCollisionBox &B, const FString &Shape, FGeneratedMesh &M, const FRotator &Rotation,
                       TArray<FVector> *Normals, bool bSoftEdges)
{
    M = FGeneratedMesh();
    if (Normals)
        Normals->Reset();
    const FVector Half = B.Size / 2;
    auto Vertex = [&](const FVector &Point, const FVector2D &UV, const FVector &Normal) {
        M.UVs.Add(UV / 10); // millimetres to centimetres
        if (Normals)
            Normals->Add(Rotation.RotateVector(Normal));
        return M.Vertices.Add(B.Center + Rotation.RotateVector(Point));
    };
    if (Shape == TEXT("ellipsoid"))
    {
        constexpr int32 Lat = 16, Lon = 32, Stride = Lon + 1;
        const double Around = UE_DOUBLE_PI * (Half.X + Half.Y);
        const double Along = UE_DOUBLE_PI * Half.Z;
        for (int32 J = 1; J < Lat; ++J)
        {
            const double Phi = -UE_DOUBLE_PI / 2 + UE_DOUBLE_PI * J / Lat;
            for (int32 I = 0; I <= Lon; ++I)
            {
                const double Theta = UE_DOUBLE_TWO_PI * (I % Lon) / Lon;
                const FVector Unit(FMath::Cos(Phi) * FMath::Cos(Theta), FMath::Cos(Phi) * FMath::Sin(Theta), FMath::Sin(Phi));
                Vertex(Unit * Half, {Around * I / Lon, Along * J / Lat}, (Unit / Half).GetSafeNormal());
            }
        }
        for (int32 I = 0; I < Lon; ++I)
        {
            const double U = Around * (I + .5) / Lon;
            const int32 Bottom = Vertex({0, 0, -Half.Z}, {U, 0}, -FVector::UpVector);
            const int32 Top = Vertex({0, 0, Half.Z}, {U, Along}, FVector::UpVector);
            M.Triangles.Append({Bottom, I + 1, I});
            for (int32 J = 0; J < Lat - 2; ++J)
            {
                const int32 P = J * Stride + I;
                M.Triangles.Append({P, P + 1, P + Stride, P + 1, P + Stride + 1, P + Stride});
            }
            const int32 Last = (Lat - 2) * Stride + I;
            M.Triangles.Append({Top, Last, Last + 1});
        }
    }
    else if (Shape == TEXT("cylinder"))
    {
        constexpr int32 Segments = 64;
        const double Around = UE_DOUBLE_PI * (Half.X + Half.Y);
        auto SideUV = [&](double U, double Z) {
            return B.Size.Z > Around ? FVector2D(Z, U) : FVector2D(U, Z);
        };
        for (int32 I = 0; I <= Segments; ++I)
        {
            const double Angle = UE_DOUBLE_TWO_PI * (I % Segments) / Segments;
            const double X = FMath::Cos(Angle), Y = FMath::Sin(Angle), U = Around * I / Segments;
            const FVector Normal = FVector(X / Half.X, Y / Half.Y, 0).GetSafeNormal();
            Vertex({X * Half.X, Y * Half.Y, -Half.Z}, SideUV(U, 0), Normal);
            Vertex({X * Half.X, Y * Half.Y, Half.Z}, SideUV(U, B.Size.Z), Normal);
            if (I < Segments)
            {
                const int32 P = 2 * I;
                M.Triangles.Append({P, P + 2, P + 1, P + 2, P + 3, P + 1});
            }
        }
        for (double Sign : {-1., 1.})
        {
            const FVector Normal = FVector::UpVector * Sign;
            const int32 Center = Vertex({0, 0, Half.Z * Sign}, {0, 0}, Normal);
            for (int32 I = 0; I < Segments; ++I)
            {
                const double Angle = UE_DOUBLE_TWO_PI * I / Segments;
                const FVector2D P(Half.X * FMath::Cos(Angle), Half.Y * FMath::Sin(Angle));
                Vertex({P.X, P.Y, Half.Z * Sign}, P, Normal);
            }
            for (int32 I = 0; I < Segments; ++I)
            {
                const int32 P = Center + 1 + I, Q = Center + 1 + (I + 1) % Segments;
                if (Sign > 0) M.Triangles.Append({Center, P, Q});
                else M.Triangles.Append({Center, Q, P});
            }
        }
    }
    else
    {
        const double Radius = Shape == TEXT("roundedbox") ?
            FMath::Min(B.Size.GetMin() * (bSoftEdges ? .31 : .13), bSoftEdges ? 64. : 32.) : 0;
        const FVector Core = Half - FVector(Radius);
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
            auto Samples = [Radius](double Extent) -> TArray<double> {
                if (Radius == 0)
                    return {-Extent, Extent};
                return {-Extent, -Extent + Radius * .45, -Extent + Radius,
                          Extent - Radius, Extent - Radius * .45, Extent};
            };
            const auto X = Samples(Half[U]), Y = Samples(Half[V]);
            for (double Sign : {-1., 1.})
            {
                const int32 Start = M.Vertices.Num();
                for (double YValue : Y)
                {
                    for (double XValue : X)
                    {
                        FVector P = FVector::ZeroVector, Normal = FVector::ZeroVector;
                        P[Axis] = Half[Axis] * Sign;
                        P[U] = XValue;
                        P[V] = YValue;
                        Normal[Axis] = Sign;
                        if (Radius > 0)
                        {
                            const FVector Closest(FMath::Clamp(P.X, -Core.X, Core.X),
                                                  FMath::Clamp(P.Y, -Core.Y, Core.Y),
                                                  FMath::Clamp(P.Z, -Core.Z, Core.Z));
                            Normal = (P - Closest).GetSafeNormal();
                            P = Closest + Normal * Radius;
                        }
                        const FVector2D UV = B.Size[U] >= B.Size[V] ? FVector2D(P[U], P[V]) : FVector2D(P[V], P[U]);
                        Vertex(P, UV, Normal);
                    }
                }
                for (int32 J = 0; J < Y.Num() - 1; ++J)
                    for (int32 I = 0; I < X.Num() - 1; ++I)
                    {
                        const int32 P = Start + J * X.Num() + I, Q = P + 1, R = P + X.Num(), S = R + 1;
                        if (Sign > 0) M.Triangles.Append({P, Q, R, Q, S, R});
                        else M.Triangles.Append({P, R, Q, Q, R, S});
                    }
            }
        }
    }
}
void TextAssetMesh(const FAsset &A, FGeneratedMesh &M)
{
    M = FGeneratedMesh();
    for (int32 I = 0; I < A.Parts.Num(); ++I)
    {
        const auto *Definition = A.TextParts.IsValidIndex(I) ? &A.TextParts[I] : nullptr;
        FGeneratedMesh Part;
        FCollisionBox RenderBox = A.Parts[I];
        if (Definition && !Definition->LocalRenderSize.IsNearlyZero())
            RenderBox.Size = Definition->LocalRenderSize;
        TextPrimitiveMesh(RenderBox, Definition ? Definition->Shape : TEXT("box"), Part,
                          Definition ? Definition->Rotation : FRotator::ZeroRotator, nullptr,
                          Definition && Definition->Material == TEXT("fabric"));
        const int32 Offset = M.Vertices.Num(); M.Vertices.Append(Part.Vertices);
        for (int32 T : Part.Triangles) M.Triangles.Add(T+Offset);
    }
}
}
