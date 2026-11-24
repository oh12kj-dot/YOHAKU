#include "TextPrimitiveMesh.h"
namespace Yohaku
{
void TextPrimitiveMesh(const FCollisionBox &B, const FString &Shape, FGeneratedMesh &M, const FRotator &Rotation)
{
    M = FGeneratedMesh();
    auto Vertex = [&](FVector P) { M.Vertices.Add(B.Center + Rotation.RotateVector(P * B.Size)); M.UVs.Add({P.X + .5, P.Z + .5}); return M.Vertices.Num() - 1; };
    if (Shape == TEXT("ellipsoid") || Shape == TEXT("roundedbox"))
    {
        constexpr int32 Lat = 16, Lon = 32;
        const double Exponent = Shape == TEXT("roundedbox") ? .25 : 1.;
        auto PowSigned = [Exponent](double V) { return FMath::Sign(V) * FMath::Pow(FMath::Abs(V), Exponent); };
        // Avoid duplicate poles: each cap uses a triangle fan.
        const int32 Bottom = Vertex({0,0,-.5});
        for (int32 J=1; J<Lat; ++J)
        {
            const double Phi = -UE_DOUBLE_PI/2 + UE_DOUBLE_PI*J/Lat;
            for (int32 I=0; I<Lon; ++I)
            {
                const double Theta=UE_DOUBLE_TWO_PI*I/Lon;
                Vertex({.5*PowSigned(FMath::Cos(Phi))*PowSigned(FMath::Cos(Theta)),
                        .5*PowSigned(FMath::Cos(Phi))*PowSigned(FMath::Sin(Theta)), .5*PowSigned(FMath::Sin(Phi))});
            }
        }
        const int32 Top=Vertex({0,0,.5});
        for (int32 I=0; I<Lon; ++I)
        {
            const int32 Next=(I+1)%Lon;
            M.Triangles.Append({Bottom,1+Next,1+I});
            for (int32 J=0; J<Lat-2; ++J)
            {
                const int32 A=1+J*Lon+I, B1=1+J*Lon+Next, C=A+Lon, D=B1+Lon;
                M.Triangles.Append({A,B1,C,B1,D,C});
            }
            const int32 Last=1+(Lat-2)*Lon;
            M.Triangles.Append({Top,Last+I,Last+Next});
        }
    }
    else if (Shape == TEXT("cylinder"))
    {
        constexpr int32 N = 32;
        const int32 Bottom = Vertex({0,0,-.5}), Top = Vertex({0,0,.5});
        for (int32 I = 0; I < N; ++I)
        {
            const double A = I * UE_DOUBLE_TWO_PI / N, C = (I + 1) * UE_DOUBLE_TWO_PI / N;
            const int32 P = Vertex({FMath::Cos(A)*.5,FMath::Sin(A)*.5,-.5});
            const int32 Q = Vertex({FMath::Cos(C)*.5,FMath::Sin(C)*.5,-.5});
            const int32 R = Vertex({FMath::Cos(A)*.5,FMath::Sin(A)*.5,.5});
            const int32 S = Vertex({FMath::Cos(C)*.5,FMath::Sin(C)*.5,.5});
            M.Triangles.Append({P,Q,R,Q,S,R,Bottom,Q,P,Top,R,S});
        }
    }
    else
    {
        const FVector Faces[6][4] = {
            {{-.5,-.5,-.5},{-.5,-.5,.5},{-.5,.5,.5},{-.5,.5,-.5}},
            {{.5,-.5,-.5},{.5,.5,-.5},{.5,.5,.5},{.5,-.5,.5}},
            {{-.5,-.5,-.5},{.5,-.5,-.5},{.5,-.5,.5},{-.5,-.5,.5}},
            {{-.5,.5,-.5},{-.5,.5,.5},{.5,.5,.5},{.5,.5,-.5}},
            {{-.5,-.5,-.5},{-.5,.5,-.5},{.5,.5,-.5},{.5,-.5,-.5}},
            {{-.5,-.5,.5},{.5,-.5,.5},{.5,.5,.5},{-.5,.5,.5}}};
        for (auto &Face : Faces)
        {
            const int32 Start = M.Vertices.Num();
            for (auto P : Face) Vertex(P);
            M.Triangles.Append({Start,Start+1,Start+2,Start,Start+2,Start+3});
        }
    }
}
void TextAssetMesh(const FAsset &A, FGeneratedMesh &M)
{
    M = FGeneratedMesh();
    for (int32 I = 0; I < A.Parts.Num(); ++I)
    {
        FGeneratedMesh Part;
        FCollisionBox RenderBox = A.Parts[I];
        if (A.TextParts.IsValidIndex(I) && !A.TextParts[I].LocalRenderSize.IsNearlyZero())
            RenderBox.Size = A.TextParts[I].LocalRenderSize;
        TextPrimitiveMesh(RenderBox, A.TextParts.IsValidIndex(I) ? A.TextParts[I].Shape : TEXT("box"), Part, A.TextParts.IsValidIndex(I) ? A.TextParts[I].Rotation : FRotator::ZeroRotator);
        const int32 Offset = M.Vertices.Num(); M.Vertices.Append(Part.Vertices);
        for (int32 T : Part.Triangles) M.Triangles.Add(T+Offset);
    }
}
}
