#include "SurfaceDistance.h"
#include "MeshAdapter.h"
#include "Spatial/MeshAABBTree3.h"
#include "Distance/DistTriangle3Triangle3.h"
#include "HAL/PlatformTime.h"
namespace Yohaku
{
namespace
{
bool Valid(const FSurfaceMesh &M)
{
    if (M.Vertices.Num() < 3 || M.Vertices.Num() > 500000 || M.Triangles.Num() < 3 || M.Triangles.Num() > 3000000 ||
        M.Triangles.Num() % 3)
        return false;
    for (auto V : M.Vertices)
        if (V.ContainsNaN() || V.GetAbsMax() > 60000)
            return false;
    for (auto I : M.Triangles)
        if (!M.Vertices.IsValidIndex(I))
            return false;
    for (int32 I = 0; I < M.Triangles.Num(); I += 3)
        if (FVector::CrossProduct(M.Vertices[M.Triangles[I + 1]] - M.Vertices[M.Triangles[I]],
                                  M.Vertices[M.Triangles[I + 2]] - M.Vertices[M.Triangles[I]])
                .SizeSquared() < 1e-12)
            return false;
    return true;
}
UE::Geometry::FTriangleMeshAdapterd Adapter(const FSurfaceMesh &M, const FItem &Pose)
{
    using namespace UE::Geometry;
    FTriangleMeshAdapterd A;
    A.IsTriangle = [&M](int32 I) { return I >= 0 && I < M.Triangles.Num() / 3; };
    A.IsVertex = [&M](int32 I) { return M.Vertices.IsValidIndex(I); };
    A.TriangleCount = A.MaxTriangleID = [&M]() { return M.Triangles.Num() / 3; };
    A.VertexCount = A.MaxVertexID = [&M]() { return M.Vertices.Num(); };
    A.GetChangeStamp = []() { return uint64(0); };
    A.GetTriangle = [&M](int32 I) {
        return FIndex3i(M.Triangles[3 * I], M.Triangles[3 * I + 1], M.Triangles[3 * I + 2]);
    };
    const double C = FMath::Cos(Pose.Yaw), S = FMath::Sin(Pose.Yaw);
    A.GetVertex = [&M, Pose, C, S](int32 I) {
        const auto V = M.Vertices[I];
        return FVector3d(V.X * C + V.Y * S + Pose.X, -V.X * S + V.Y * C + Pose.Z, V.Z + Pose.BaseHeight);
    };
    return A;
}
} // namespace
FSurfaceMeasurement MeasureSurfaces(const FSurfaceMesh &A, const FItem &AP, const FSurfaceMesh &B, const FItem &BP,
                                    double Deadline)
{
    using namespace UE::Geometry;
    FSurfaceMeasurement Out;
    for (double V : {AP.X, AP.Z, AP.Yaw, AP.BaseHeight, BP.X, BP.Z, BP.Yaw, BP.BaseHeight})
        if (!FMath::IsFinite(V))
            return Out;
    if (FPlatformTime::Seconds() >= Deadline)
    {
        Out.bBudgetExceeded = true;
        return Out;
    }
    if (!Valid(A) || !Valid(B))
        return Out;
    auto AM = Adapter(A, AP), BM = Adapter(B, BP);
    TMeshAABBTree3<FTriangleMeshAdapterd> AT(&AM), BT(&BM);
    auto WithinBudget = [&](int32) { return FPlatformTime::Seconds() < Deadline; };
    IMeshSpatial::FQueryOptions Options(WithinBudget);
    double Distance;
    const auto Pair = AT.FindNearestTriangles(BT, {}, Distance, Options, Options);
    if (FPlatformTime::Seconds() >= Deadline)
    {
        Out.bBudgetExceeded = true;
        return Out;
    }
    if (Pair.A < 0 || Pair.B < 0 || !FMath::IsFinite(Distance))
        return Out;
    FTriangle3d First, Second;
    AM.GetTriVertices(Pair.A, First.V[0], First.V[1], First.V[2]);
    BM.GetTriVertices(Pair.B, Second.V[0], Second.V[1], Second.V[2]);
    FDistTriangle3Triangle3d Query(First, Second);
    Out.Millimeters = Query.Get();
    Out.FirstPoint = Query.TriangleClosest[0];
    Out.SecondPoint = Query.TriangleClosest[1];
    Out.bValid = true;
    return Out;
}
} // namespace Yohaku
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuSurfaceDistanceTest, "Yohaku.Rendering.SurfaceDistance",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuSurfaceDistanceTest::RunTest(const FString &)
{
    using namespace Yohaku;
    FSurfaceMesh A;
    A.Vertices = {{0, 0, 0}, {200, 0, 0}, {0, 200, 0}};
    A.Triangles = {0, 1, 2};
    auto B = A;
    for (auto &V : B.Vertices)
        V.Z += 250;
    FItem P;
    P.X = P.Z = 0;
    P.Yaw = 0;
    auto Measure = [&](const auto &X, const auto &Pose) {
        return MeasureSurfaces(A, P, X, Pose, FPlatformTime::Seconds() + 2);
    };
    auto R = Measure(B, P);
    TestTrue(TEXT("Parallel triangle distance"), R.bValid && FMath::Abs(R.Millimeters - 250) < 1e-6);
    TestTrue(TEXT("Witness points agree"), FMath::Abs((R.FirstPoint - R.SecondPoint).Size() - 250) < 1e-6);
    B.Vertices = {{50, 50, -100}, {50, 50, 100}, {150, 50, 0}};
    R = Measure(B, P);
    TestTrue(TEXT("Intersecting surfaces"), R.bValid && R.Millimeters < 1e-6);
    auto Rotated = P;
    Rotated.X = 1000;
    Rotated.Yaw = UE_DOUBLE_PI / 2;
    R = Measure(A, Rotated);
    TestTrue(TEXT("Same pose convention as renderer"), R.bValid && FMath::Abs(R.Millimeters - 800) < 1e-6);
    B.Triangles = {0, 1, 99};
    R = Measure(B, P);
    TestFalse(TEXT("Invalid topology fails closed"), R.bValid);
    R = MeasureSurfaces(A, P, A, P, FPlatformTime::Seconds() - 1);
    TestTrue(TEXT("Budget exhaustion is not zero clearance"), !R.bValid && R.bBudgetExceeded);
    return true;
}
#endif
