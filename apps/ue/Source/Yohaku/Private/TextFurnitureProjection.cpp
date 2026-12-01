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
            const auto &Part = A.TextParts[I];
            Yohaku::FGeneratedMesh M;
            TArray<FVector> N;
            Yohaku::TextPrimitiveMesh(RenderBox, Part.Shape, M, Part.Rotation, &N, Part.Material == TEXT("fabric"));
            for (auto &P : M.Vertices) P /= 10;
            for (int32 J = 0; J < M.Triangles.Num(); J += 3)
                Swap(M.Triangles[J+1], M.Triangles[J+2]);
            TArray<FProcMeshTangent> Tangents;
            Yohaku::GeneratedMeshFrames(M.Vertices, M.Triangles, M.UVs, N, Tangents, true);
            auto *C = NewObject<UProceduralMeshComponent>(this); C->SetupAttachment(RootComponent);
            C->CreateMeshSection_LinearColor(0, M.Vertices, M.Triangles, N, M.UVs, {}, Tangents, false);
            UMaterialInterface *Finish = nullptr;
            if (Part.Material == TEXT("wood"))
                Finish = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Finishes/M_TextWood.M_TextWood"));
            else if (Part.Material == TEXT("fabric"))
                Finish = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Finishes/M_TextFabric.M_TextFabric"));
            else if (Part.Material == TEXT("gray") && (Part.Role.Contains(TEXT("metal")) ||
                     Part.Role == TEXT("door ring") || Part.Role == TEXT("dial") || A.Name.Contains(TEXT("金属")) ||
                     A.Name.Contains(TEXT("スチール")) || A.Name.Contains(TEXT("ステンレス")) ||
                     A.Name.Contains(TEXT("steel")) || A.Name.Contains(TEXT("metal"))))
                Finish = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Finishes/M_MatteSilver.M_MatteSilver"));
            if (!Finish)
            {
                const auto Material = Palette.FindChecked(Part.Material);
                Finish = LoadObject<UMaterialInterface>(nullptr, *(TEXT("/Game/Finishes/M_") + Material + TEXT(".M_") + Material));
            }
            C->SetMaterial(0, Finish);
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
