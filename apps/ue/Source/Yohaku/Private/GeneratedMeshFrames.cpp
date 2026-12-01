#include "GeneratedMeshFrames.h"
namespace Yohaku
{
void GeneratedMeshFrames(const TArray<FVector> &V, const TArray<int32> &T, const TArray<FVector2D> &UV,
                         TArray<FVector> &N, TArray<FProcMeshTangent> &Tangents, bool bUseInputNormals)
{
    TMap<FVector, FVector> Smooth;
    if (!bUseInputNormals)
        Smooth.Reserve(V.Num());
    TArray<FVector> U, W;
    U.SetNumZeroed(V.Num());
    W.SetNumZeroed(V.Num());
    for (int32 I = 0; I < T.Num(); I += 3)
    {
        const int32 A = T[I], B = T[I + 1], C = T[I + 2];
        const auto E1 = V[B] - V[A], E2 = V[C] - V[A];
        if (!bUseInputNormals)
        {
            const auto Face = FVector::CrossProduct(E2, E1);
            for (int32 Index : {A, B, C})
                Smooth.FindOrAdd(V[Index], FVector::ZeroVector) += Face;
        }
        const auto D1 = UV[B] - UV[A], D2 = UV[C] - UV[A];
        const double Det = D1.X * D2.Y - D1.Y * D2.X;
        if (FMath::Abs(Det) > 1e-12)
        {
            const auto X = (E1 * D2.Y - E2 * D1.Y) / Det, Y = (E2 * D1.X - E1 * D2.X) / Det;
            for (int32 Index : {A, B, C})
            {
                U[Index] += X;
                W[Index] += Y;
            }
        }
    }
    N.SetNum(V.Num());
    Tangents.SetNum(V.Num());
    for (int32 I = 0; I < V.Num(); ++I)
    {
        const auto Normal = bUseInputNormals ? N[I] : Smooth.FindRef(V[I]).GetSafeNormal(SMALL_NUMBER, FVector::UpVector);
        auto X = (U[I] - Normal * FVector::DotProduct(Normal, U[I])).GetSafeNormal();
        if (X.IsNearlyZero())
            X = FVector::CrossProduct(FMath::Abs(Normal.Z) < .9 ? FVector::UpVector : FVector::RightVector, Normal)
                    .GetSafeNormal();
        N[I] = Normal;
        Tangents[I] = FProcMeshTangent(X, FVector::DotProduct(FVector::CrossProduct(Normal, X), W[I]) < 0);
    }
}
} // namespace Yohaku
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuMeshFrameTest, "Yohaku.Rendering.GeneratedFrames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuMeshFrameTest::RunTest(const FString &)
{
    const TArray<FVector> V{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}, {0, 1, 0}, {-1, 0, 0}};
    const TArray<int32> T{0, 2, 1, 3, 5, 4};
    const TArray<FVector2D> UV{{0, 0}, {1, 0}, {0, 1}, {0, 0}, {0, 1}, {1, 0}};
    TArray<FVector> N;
    TArray<FProcMeshTangent> Tangents;
    Yohaku::GeneratedMeshFrames(V, T, UV, N, Tangents);
    TestTrue(TEXT("Outward UE winding"), N[0].Equals(FVector::UpVector));
    TestTrue(TEXT("Seam normals agree"), N[0].Equals(N[3]));
    TestTrue(TEXT("Original UV tangent"), Tangents[0].TangentX.Equals(FVector::ForwardVector));
    TestTrue(TEXT("Mirrored UV tangent retained"), Tangents[3].TangentX.Equals(-FVector::ForwardVector));
    TestTrue(TEXT("Mirrored handedness retained"), Tangents[0].bFlipTangentY != Tangents[3].bFlipTangentY);
    for (int32 I = 0; I < N.Num(); ++I)
        TestTrue(TEXT("Orthonormal frames"), FMath::Abs(FVector::DotProduct(N[I], Tangents[I].TangentX)) < 1e-6);
    auto Degenerate = UV;
    for (auto &P : Degenerate)
        P = FVector2D::ZeroVector;
    Yohaku::GeneratedMeshFrames(V, T, Degenerate, N, Tangents);
    TestTrue(TEXT("Degenerate UV has finite fallback"),
             !Tangents[0].TangentX.ContainsNaN() && Tangents[0].TangentX.IsNormalized());
    return true;
}
#endif
