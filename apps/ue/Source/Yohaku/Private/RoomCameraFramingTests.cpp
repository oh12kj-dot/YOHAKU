#include "RoomCameraFraming.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoomCameraFramingContract, "Yohaku.Native.CameraFraming",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRoomCameraFramingContract::RunTest(const FString &)
{
    const double TanV = FMath::Tan(FMath::DegreesToRadians(24.)) / (16. / 9.);
    for (double Aspect : {16. / 9., 1.6, 2.4, 2. / 3.})
        for (double Pitch : {54., 89.})
            for (const auto Box : {FBox(FVector(-8, -8, 0), FVector(508, 408, 250)),
                                   FBox(FVector(-1000, 2000, 0), FVector(2000, 3500, 600))})
                for (const auto Canvas : {FBox2D(FVector2D(.03, .10), FVector2D(.97, .76)),
                                          FBox2D(FVector2D(.03, .16), FVector2D(.65, .64))})
                {
                    const FRotator Rotation(-Pitch, 90, 0);
                    const double TanH = TanV * Aspect;
                    const auto Fit = YohakuUI::FrameRoom(Box, Rotation, TanH, TanV, Canvas);
                    const auto Basis = FRotationMatrix(Rotation);
                    const auto Forward = Basis.GetUnitAxis(EAxis::X), Right = Basis.GetUnitAxis(EAxis::Y),
                               Up = Basis.GetUnitAxis(EAxis::Z);
                    const auto Camera = Fit.Target - Forward * Fit.Distance;
                    TestTrue(TEXT("Finite positive camera distance"),
                             FMath::IsFinite(Fit.Distance) && Fit.Distance >= 120);
                    for (int32 I = 0; I < 8; ++I)
                    {
                        const FVector P((I & 1) ? Box.Max.X : Box.Min.X, (I & 2) ? Box.Max.Y : Box.Min.Y,
                                        (I & 4) ? Box.Max.Z : Box.Min.Z);
                        const auto Delta = P - Camera;
                        const double Depth = FVector::DotProduct(Delta, Forward);
                        const FVector2D Screen(.5 + FVector::DotProduct(Delta, Right) / (2 * Depth * TanH),
                                               .5 - FVector::DotProduct(Delta, Up) / (2 * Depth * TanV));
                        TestTrue(TEXT("Corner in front of near plane"), Depth >= 20);
                        TestTrue(TEXT("Corner inside unobscured canvas"), Canvas.IsInside(Screen));
                    }
                }
    return true;
}
#endif
