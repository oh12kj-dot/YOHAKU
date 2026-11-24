#include "Daylight.h"

namespace Yohaku
{
FSunPosition SunPosition(int32 Month, double Hour, double NorthDeg, double LatitudeDeg)
{
    FSunPosition Out;
    Month = FMath::Clamp(Month, 1, 12);
    Hour = FMath::Clamp(Hour, 0., 24.);
    // Day of year at the 15th of the month; declination by Cooper's approximation.
    const int32 Starts[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const double Day = Starts[Month - 1] + 15;
    const double Decl = FMath::DegreesToRadians(23.44 * FMath::Sin(FMath::DegreesToRadians(360.0 / 365.0 * (284 + Day))));
    const double Lat = FMath::DegreesToRadians(LatitudeDeg), H = FMath::DegreesToRadians(15.0 * (Hour - 12.0));
    const double SinE = FMath::Sin(Lat) * FMath::Sin(Decl) + FMath::Cos(Lat) * FMath::Cos(Decl) * FMath::Cos(H);
    const double E = FMath::Asin(FMath::Clamp(SinE, -1., 1.));
    // Azimuth clockwise from north: positive (east) in the morning, west in the afternoon.
    const double A = FMath::Atan2(-FMath::Sin(H) * FMath::Cos(Decl),
                                  FMath::Cos(Lat) * FMath::Sin(Decl) - FMath::Sin(Lat) * FMath::Cos(Decl) * FMath::Cos(H));
    Out.ElevationDeg = FMath::RadiansToDegrees(E);
    Out.AzimuthDeg = FMath::Fmod(FMath::RadiansToDegrees(A) + 360.0, 360.0);
    Out.bAboveHorizon = Out.ElevationDeg > 0;
    // Plan view: up = +Y, right = -X. North lies NorthDeg clockwise from up; east is 90 degrees further.
    const double Nd = FMath::DegreesToRadians(NorthDeg);
    const FVector Up(0, 1, 0), Right(-1, 0, 0);
    const FVector North = Up * FMath::Cos(Nd) + Right * FMath::Sin(Nd);
    const FVector East = Right * FMath::Cos(Nd) - Up * FMath::Sin(Nd);
    const FVector Horizontal = North * FMath::Cos(A) + East * FMath::Sin(A);
    Out.ToSun = (Horizontal * FMath::Cos(E) + FVector::UpVector * FMath::Sin(E)).GetSafeNormal();
    return Out;
}
}
