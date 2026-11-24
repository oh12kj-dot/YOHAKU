#include "FurnitureDefinition.h"
#include "Engine/StaticMesh.h"
#if WITH_EDITOR
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#endif
bool UFurnitureDefinition::PrepareSurfaceGeometry()
{
#if WITH_EDITOR
    TArray<FVector> Vertices;
    TArray<int32> Triangles;
    for (const auto &Part : Parts)
    {
        if (!Part.Mesh)
            return false;
        const auto *Source = Part.Mesh->GetMeshDescription(0);
        if (!Source)
            return false;
        const FStaticMeshConstAttributes Attributes(*Source);
        const auto Positions = Attributes.GetVertexPositions();
        TMap<FVertexID, int32> Map;
        for (const auto Id : Source->Vertices().GetElementIDs())
        {
            Map.Add(Id, Vertices.Num());
            Vertices.Add(Part.Transform.TransformPosition(FVector(Positions[Id])) * 10);
        }
        for (const auto Id : Source->Triangles().GetElementIDs())
        {
            const auto Instances = Source->GetTriangleVertexInstances(Id);
            const int32 A = Map[Source->GetVertexInstanceVertex(Instances[0])],
                        B = Map[Source->GetVertexInstanceVertex(Instances[1])],
                        C = Map[Source->GetVertexInstanceVertex(Instances[2])];
            if (FVector::CrossProduct(Vertices[B] - Vertices[A], Vertices[C] - Vertices[A]).SizeSquared() >= 1e-12)
                Triangles.Append({A, B, C});
        }
    }
    if (Vertices.IsEmpty() || Vertices.Num() > 500000 || Triangles.IsEmpty() || Triangles.Num() > 3000000)
        return false;
    SurfaceVerticesMm = MoveTemp(Vertices);
    SurfaceTriangles = MoveTemp(Triangles);
    return true;
#else
    return false;
#endif
}
