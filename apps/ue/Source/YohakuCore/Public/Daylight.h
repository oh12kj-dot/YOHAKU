#pragma once
#include "CoreMinimal.h"

namespace Yohaku
{
// Where the sun is for a day of the year (mid-month) and a local solar time, in world space.
// NorthDeg: where north lies on the plan view, clockwise from the top of the screen (0 = up is north).
// Plan-view up is world +Y and plan-view right is world -X (camera yaw 90 looking down).
struct FSunPosition
{
    FVector ToSun = FVector::UpVector; // unit vector from the room toward the sun
    double ElevationDeg = 0, AzimuthDeg = 0; // azimuth clockwise from north (90 = east)
    bool bAboveHorizon = false;
};
YOHAKUCORE_API FSunPosition SunPosition(int32 Month, double Hour, double NorthDeg, double LatitudeDeg = 35.7);
}
