#include "Daylight.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuDaylight, "Yohaku.Core.Daylight",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuDaylight::RunTest(const FString &)
{
    using namespace Yohaku;
    // Tokyo (35.7N): noon sun about 78 degrees high in June, 31 in December, due south.
    const auto June = SunPosition(6, 12, 0), December = SunPosition(12, 12, 0);
    TestTrue(TEXT("June noon elevation"), FMath::IsNearlyEqual(June.ElevationDeg, 77.7, 1.5));
    TestTrue(TEXT("December noon elevation"), FMath::IsNearlyEqual(December.ElevationDeg, 31.1, 1.5));
    TestTrue(TEXT("Noon sun is due south"), FMath::IsNearlyEqual(June.AzimuthDeg, 180., .5));
    // Morning sun in the east, afternoon in the west; night below the horizon.
    const auto Morning = SunPosition(3, 9, 0), Afternoon = SunPosition(3, 15, 0), Night = SunPosition(3, 23, 0);
    TestTrue(TEXT("Morning east"), Morning.AzimuthDeg > 90 && Morning.AzimuthDeg < 180 && Morning.bAboveHorizon);
    TestTrue(TEXT("Afternoon west"), Afternoon.AzimuthDeg > 180 && Afternoon.AzimuthDeg < 270 && Afternoon.bAboveHorizon);
    TestFalse(TEXT("Night below horizon"), Night.bAboveHorizon);
    // World mapping with north up on the plan view: south is world -Y; east (screen right) is world -X.
    TestTrue(TEXT("Noon sun toward -Y"), June.ToSun.Y < -.1 && FMath::Abs(June.ToSun.X) < .01 && June.ToSun.Z > .9);
    TestTrue(TEXT("Morning sun toward -X"), Morning.ToSun.X < 0);
    // Turning the plan so north points right moves the noon sun to the left (world +X).
    const auto Turned = SunPosition(12, 12, 90);
    TestTrue(TEXT("North to the right puts the noon sun on the left"), Turned.ToSun.X > .5);
    TestTrue(TEXT("Unit vector"), FMath::IsNearlyEqual(June.ToSun.Size(), 1., 1e-6));
    return true;
}
#endif
