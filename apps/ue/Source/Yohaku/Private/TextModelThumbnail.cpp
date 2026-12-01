#include "TextModelThumbnail.h"
#include "TextPrimitiveMesh.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElementTypes.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
namespace Yohaku
{
namespace
{
// Same finishes the 3D view uses for each recipe material (TextFurnitureProjection.cpp), as flat colours.
FLinearColor MaterialColor(const FString &Material)
{
    if (Material == TEXT("white")) return {.86f, .85f, .82f};
    if (Material == TEXT("black")) return {.10f, .10f, .11f};
    if (Material == TEXT("gray")) return {.50f, .52f, .53f};
    if (Material == TEXT("wood")) return {.45f, .29f, .17f};
    if (Material == TEXT("fabric")) return {.50f, .60f, .47f};
    if (Material == TEXT("glass")) return {.70f, .80f, .86f, .55f};
    if (Material == TEXT("screen")) return {.04f, .05f, .07f};
    return {.6f, .6f, .6f};
}
}
TArray<FThumbnailTriangle> TextModelThumbnail(const FAsset &A)
{
    // Front is local -Y and +X is the viewer's right. The camera stands front-right and above.
    const double Yaw = FMath::DegreesToRadians(30.), Pitch = FMath::DegreesToRadians(24.);
    const FVector Right(FMath::Cos(Yaw), FMath::Sin(Yaw), 0), Forward(-FMath::Sin(Yaw), FMath::Cos(Yaw), 0);
    const FVector View = Forward * FMath::Cos(Pitch) - FVector::UpVector * FMath::Sin(Pitch);
    const FVector Up = Forward * FMath::Sin(Pitch) + FVector::UpVector * FMath::Cos(Pitch);
    const FVector Light = (-View * .5 + FVector::UpVector * .8 - Right * .35).GetSafeNormal();
    struct FRaw { FVector2D P[3]; double Depth; FColor Color; };
    TArray<FRaw> Raw;
    FBox2D Bounds(ForceInit);
    for (int32 I = 0; I < A.TextParts.Num() && I < A.Parts.Num(); ++I)
    {
        FCollisionBox Box = A.Parts[I];
        if (!A.TextParts[I].LocalRenderSize.IsNearlyZero()) Box.Size = A.TextParts[I].LocalRenderSize;
        FGeneratedMesh M;
        TextPrimitiveMesh(Box, A.TextParts[I].Shape, M, A.TextParts[I].Rotation, nullptr,
                          A.TextParts[I].Material == TEXT("fabric"));
        const FLinearColor Base = MaterialColor(A.TextParts[I].Material);
        for (int32 J = 0; J + 2 < M.Triangles.Num(); J += 3)
        {
            const FVector V[3] = {M.Vertices[M.Triangles[J]], M.Vertices[M.Triangles[J + 1]], M.Vertices[M.Triangles[J + 2]]};
            FVector Normal = FVector::CrossProduct(V[1] - V[0], V[2] - V[0]);
            if (!Normal.Normalize()) continue;
            // Parts are convex: orient the normal away from the part centre whatever the mesh winding is.
            const FVector Centroid = (V[0] + V[1] + V[2]) / 3;
            if (FVector::DotProduct(Normal, Centroid - Box.Center) < 0) Normal = -Normal;
            if (FVector::DotProduct(Normal, View) >= 0 && Base.A >= 1) continue;
            const float Shade = .55f + .45f * float(FMath::Max(0., FVector::DotProduct(Normal, Light)));
            FLinearColor C = Base * Shade; C.A = Base.A;
            FRaw T;
            for (int32 K = 0; K < 3; ++K)
            {
                T.P[K] = FVector2D(FVector::DotProduct(V[K], Right), -FVector::DotProduct(V[K], Up));
                Bounds += T.P[K];
            }
            T.Depth = FVector::DotProduct(Centroid, View);
            T.Color = C.ToFColor(true);
            Raw.Add(T);
        }
    }
    TArray<FThumbnailTriangle> Out;
    if (Raw.IsEmpty()) return Out;
    Raw.Sort([](const FRaw &X, const FRaw &Y) { return X.Depth > Y.Depth; });
    const FVector2D Extent = Bounds.GetSize();
    const double Scale = 1. / FMath::Max3(Extent.X, Extent.Y, 1e-6);
    const FVector2D Offset = FVector2D(.5, .5) - Bounds.GetCenter() * Scale;
    for (const auto &T : Raw)
    {
        FThumbnailTriangle R;
        for (int32 K = 0; K < 3; ++K) R.Points[K] = FVector2f(T.P[K] * Scale + Offset);
        R.Color = T.Color;
        Out.Add(R);
    }
    return Out;
}
}
int32 STextModelThumbnail::OnPaint(const FPaintArgs &, const FGeometry &Geometry, const FSlateRect &, FSlateWindowElementList &Elements,
                                   int32 Layer, const FWidgetStyle &, bool) const
{
    if (Triangles.IsEmpty() || !FSlateApplication::IsInitialized()) return Layer;
    const FSlateResourceHandle Handle =
        FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
    const auto Transform = Geometry.GetAccumulatedRenderTransform();
    const FVector2f Size = Geometry.GetLocalSize();
    const float Side = FMath::Min(Size.X, Size.Y) * .92f;
    const FVector2f Origin = (Size - FVector2f(Side, Side)) / 2;
    TArray<FSlateVertex> Vertices;
    TArray<SlateIndex> Indices;
    Vertices.Reserve(Triangles.Num() * 3);
    Indices.Reserve(Triangles.Num() * 3);
    for (const auto &T : Triangles)
        for (int32 K = 0; K < 3 && Vertices.Num() < 60000; ++K) // SlateIndex may be 16-bit
        {
            Indices.Add(SlateIndex(Vertices.Num()));
            Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Origin + T.Points[K] * Side,
                                                                           FVector2f(.5f, .5f), T.Color));
        }
    FSlateDrawElement::MakeCustomVerts(Elements, Layer, Handle, Vertices, Indices, nullptr, 0, 0);
    return Layer + 1;
}
