#pragma once
#include "SceneDocument.h"
namespace Yohaku
{
constexpr double WalkRadius = 200.;
// ClosedDoors: door openings currently shut in the view; they block like a wall. Null = all doors open.
YOHAKUCORE_API bool CanWalk(const FScene &, FVector2D Position, double BodyHeight, const TSet<FGuid> *ClosedDoors = nullptr);
YOHAKUCORE_API bool FindWalkStart(const FScene &, FGuid Room, double BodyHeight, FVector2D &Out,
                                  const TSet<FGuid> *ClosedDoors = nullptr);
YOHAKUCORE_API FVector2D MoveWalk(const FScene &, FVector2D Start, FVector2D Delta, double BodyHeight,
                                  const TSet<FGuid> *ClosedDoors = nullptr);
}
