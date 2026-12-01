#pragma once
#include "SceneDocument.h"
#include "LocalModels.h"
namespace Yohaku
{
void TextPrimitiveMesh(const FCollisionBox &, const FString &Shape, FGeneratedMesh &,
                       const FRotator &Rotation = FRotator::ZeroRotator, TArray<FVector> *Normals = nullptr,
                       bool bSoftEdges = false);
void TextAssetMesh(const FAsset &, FGeneratedMesh &);
}
