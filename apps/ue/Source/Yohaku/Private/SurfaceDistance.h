#pragma once
#include "CoreMinimal.h"
#include "SceneDocument.h"
namespace Yohaku
{
struct FSurfaceMesh { TArray<FVector> Vertices; TArray<int32> Triangles; };
struct FSurfaceMeasurement
{
    bool bValid=false,bBudgetExceeded=false;
    double Millimeters=0;
    FVector FirstPoint=FVector::ZeroVector,SecondPoint=FVector::ZeroVector;
};
// Unsigned distance between render/source triangle surfaces. It is not a closed-volume or safety test.
FSurfaceMeasurement MeasureSurfaces(const FSurfaceMesh&,const FItem&,const FSurfaceMesh&,const FItem&,double Deadline);
}
