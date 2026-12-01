#pragma once
#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
namespace Yohaku
{
// Positions in a baked atlas are duplicated exactly at chart seams. Smooth normals by position,
// while retaining separate tangent frames for each UV chart. Input indices use UE winding.
void GeneratedMeshFrames(const TArray<FVector>& Vertices,const TArray<int32>& Triangles,
                         const TArray<FVector2D>& UVs,TArray<FVector>& Normals,TArray<FProcMeshTangent>& Tangents,
                         bool bUseInputNormals = false);
}
