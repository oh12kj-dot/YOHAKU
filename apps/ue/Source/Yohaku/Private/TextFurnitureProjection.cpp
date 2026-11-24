#include "SceneProjection.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "TextPrimitiveMesh.h"
#include "GeneratedMeshFrames.h"

void AYFurnitureActor::BuildTextFurniture(const Yohaku::FAsset &A)
{
    for (auto P : Parts) P->DestroyComponent();
    Parts.Reset();
    if (!A.TextParts.IsEmpty())
    {
        const TMap<FString,FString> Palette = {{TEXT("white"),TEXT("Chalk")},{TEXT("black"),TEXT("TVBody")},
            {TEXT("gray"),TEXT("Slate")},{TEXT("wood"),TEXT("Walnut")},{TEXT("fabric"),TEXT("Sage")},
            {TEXT("glass"),TEXT("WindowGlass")},{TEXT("screen"),TEXT("TVScreen")}};
        for (int32 I = 0; I < A.Parts.Num(); ++I)
        {
            Yohaku::FCollisionBox RenderBox = A.Parts[I];
            if (!A.TextParts[I].LocalRenderSize.IsNearlyZero()) RenderBox.Size = A.TextParts[I].LocalRenderSize;
            Yohaku::FGeneratedMesh M; Yohaku::TextPrimitiveMesh(RenderBox, A.TextParts[I].Shape, M, A.TextParts[I].Rotation);
            TArray<FVector> V, N; TArray<int32> T;
            for (auto P : M.Vertices) { V.Add(P / 10); N.Add(FVector::ZeroVector); }
            for (int32 J = 0; J < M.Triangles.Num(); J += 3)
            {
                const int32 X = M.Triangles[J], Y = M.Triangles[J+1], Z = M.Triangles[J+2];
                const auto Normal = FVector::CrossProduct(V[Y]-V[X],V[Z]-V[X]);
                N[X] += Normal; N[Y] += Normal; N[Z] += Normal; T.Append({X,Z,Y});
            }
            for (auto &Normal : N) Normal.Normalize();
            TArray<FProcMeshTangent> Tangents; Yohaku::GeneratedMeshFrames(V,T,M.UVs,N,Tangents);
            auto *C = NewObject<UProceduralMeshComponent>(this); C->SetupAttachment(RootComponent);
            C->CreateMeshSection_LinearColor(0,V,T,N,M.UVs,{},Tangents,false);
            const auto Material = Palette.FindChecked(A.TextParts[I].Material);
            C->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,*(TEXT("/Game/Finishes/M_")+Material+TEXT(".M_")+Material)));
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision); C->RegisterComponent(); Parts.Add(C);
        }
        PickBounds->SetBoxExtent(A.Size / 20); PickBounds->SetRelativeLocation({0,0,A.Size.Z / 20});
        return;
    }
    const bool TV = A.Id.StartsWith(TEXT("text-v1-tv-"));
    FString Finish = A.Id.EndsWith(TEXT("-1")) ? TEXT("Chalk") : A.Id.EndsWith(TEXT("-2")) ? TEXT("Slate") : TEXT("Walnut");
    auto Box = [&](FVector Center, FVector Size, FString Material) {
        auto *C = NewObject<UStaticMeshComponent>(this);
        C->SetupAttachment(RootComponent);
        C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        C->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, *(TEXT("/Game/Finishes/M_") + Material + TEXT(".M_") + Material)));
        C->SetRelativeLocation(Center / 10);
        C->SetRelativeScale3D(Size / 1000);
        C->SetMobility(EComponentMobility::Movable);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->RegisterComponent(); Parts.Add(C);
    };
    for (const auto &B : A.Parts) Box(B.Center, B.Size, TV ? TEXT("TVBody") : Finish);
    if (TV)
        Box({0, A.Size.Y * .2 - A.Size.Y * .125 - 1, (A.Size.Z + 80) / 2},
            {A.Size.X - 20, 2, A.Size.Z - 100}, TEXT("TVScreen"));
    PickBounds->SetBoxExtent(A.Size / 20);
    PickBounds->SetRelativeLocation({0, 0, A.Size.Z / 20});
}
