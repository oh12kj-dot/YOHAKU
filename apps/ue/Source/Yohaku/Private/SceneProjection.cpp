#include "SceneProjection.h"
#include "Components/BoxComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/MeshComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Daylight.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/PointLight.h"
#include "Engine/RectLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FurnitureDefinition.h"
#include "LocalModels.h"
#include "TextureResources.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GeneratedMeshFrames.h"
#include "Materials/MaterialInterface.h"
#include "ProceduralMeshComponent.h"
#include "Async/ParallelFor.h"
#include "Misc/ScopeExit.h"
namespace
{
UMaterialInterface *Finish(bool Floor, int32 Index)
{
    const TCHAR *Floors[] = {TEXT("Oak"), TEXT("Walnut"), TEXT("WhiteOak"), TEXT("Stone")};
    const TCHAR *Walls[] = {TEXT("Ivory"), TEXT("Sage"), TEXT("Clay"), TEXT("Chalk"), TEXT("Slate")};
    const FString Name = Floor ? Floors[FMath::Clamp(Index, 0, 3)] : Walls[FMath::Clamp(Index, 0, 4)];
    return LoadObject<UMaterialInterface>(nullptr, *(TEXT("/Game/Finishes/M_") + Name + TEXT(".M_") + Name));
}
// Named finish material paths: the one spelling, instead of the literal repeated at
// every Piece/Cube/Lathe call site. Loads go through a small cache (Cube is called
// per component; LoadObject per call re-resolves the path every time).
constexpr const TCHAR *kFinishChalk = TEXT("/Game/Finishes/M_Chalk.M_Chalk");
constexpr const TCHAR *kFinishIvory = TEXT("/Game/Finishes/M_Ivory.M_Ivory");
constexpr const TCHAR *kFinishSlate = TEXT("/Game/Finishes/M_Slate.M_Slate");
constexpr const TCHAR *kFinishWhiteWood = TEXT("/Game/Finishes/M_WhiteWood.M_WhiteWood");
constexpr const TCHAR *kFinishWalnut = TEXT("/Game/Finishes/M_Walnut.M_Walnut");
constexpr const TCHAR *kFinishWhiteOak = TEXT("/Game/Finishes/M_WhiteOak.M_WhiteOak");
constexpr const TCHAR *kFinishWindowGlass = TEXT("/Game/Finishes/M_WindowGlass.M_WindowGlass");
constexpr const TCHAR *kFinishMatteSilver = TEXT("/Game/Finishes/M_MatteSilver.M_MatteSilver");
constexpr const TCHAR *kFinishLightDiffuser = TEXT("/Game/Finishes/M_LightDiffuser.M_LightDiffuser");
constexpr const TCHAR *kFinishEditorGrid = TEXT("/Game/Finishes/M_EditorGrid.M_EditorGrid");
UMaterialInterface *LoadFinishMaterial(const TCHAR *Path)
{
    static TMap<FString, UMaterialInterface *> Cache;
    if (auto *Found = Cache.Find(Path))
        return *Found;
    auto *Mat = LoadObject<UMaterialInterface>(nullptr, Path);
    Cache.Add(Path, Mat);
    return Mat;
}
FGuid PickFrom(const TMap<const UPrimitiveComponent *, FGuid> &Map, const UPrimitiveComponent *C)
{
    const auto *Id = Map.Find(C);
    return Id ? *Id : FGuid();
}
TArray<int32> Triangulate(const TArray<FVector2D> &P)
{
    TArray<int32> Remaining, Out;
    for (int32 I = 0; I < P.Num(); ++I)
        Remaining.Add(I);
    auto Cross = [](FVector2D A, FVector2D B) { return A.X * B.Y - A.Y * B.X; };
    for (int32 I = Remaining.Num() - 1; I >= 0 && Remaining.Num() > 3; --I)
    {
        auto A = P[Remaining[(I + Remaining.Num() - 1) % Remaining.Num()]], B = P[Remaining[I]],
             C = P[Remaining[(I + 1) % Remaining.Num()]];
        if (FMath::Abs(Cross(B - A, C - B)) < .001)
            Remaining.RemoveAt(I);
    }
    while (Remaining.Num() > 2)
    {
        bool Found = false;
        for (int32 I = 0; I < Remaining.Num(); ++I)
        {
            int32 A = Remaining[(I + Remaining.Num() - 1) % Remaining.Num()], B = Remaining[I],
                  C = Remaining[(I + 1) % Remaining.Num()];
            if (Cross(P[B] - P[A], P[C] - P[B]) <= 0)
                continue;
            bool Inside = false;
            for (int32 V : Remaining)
                if (V != A && V != B && V != C && Cross(P[B] - P[A], P[V] - P[A]) >= 0 &&
                    Cross(P[C] - P[B], P[V] - P[B]) >= 0 && Cross(P[A] - P[C], P[V] - P[C]) >= 0)
                {
                    Inside = true;
                    break;
                }
            if (Inside)
                continue;
            Out.Append({A, C, B});
            Remaining.RemoveAt(I);
            Found = true;
            break;
        }
        if (!Found)
        {
            Out.Reset();
            break;
        }
    }
    return Out;
}
} // namespace
AYFurnitureActor::AYFurnitureActor()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    PickBounds = CreateDefaultSubobject<UBoxComponent>(TEXT("PickBounds"));
    PickBounds->SetupAttachment(RootComponent);
    PickBounds->SetBoxExtent({75, 43.5, 41});
    PickBounds->SetRelativeLocation({0, 0, 41});
    PickBounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    PickBounds->SetCollisionResponseToAllChannels(ECR_Ignore);
    PickBounds->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
}
void AYFurnitureActor::Build(UFurnitureDefinition *D)
{
    for (auto P : Parts)
        P->DestroyComponent();
    Parts.Reset();
    if (!D)
        return;
    for (const auto &Part : D->Parts)
    {
        auto *C = NewObject<UStaticMeshComponent>(this);
        C->SetupAttachment(RootComponent);
        C->SetStaticMesh(Part.Mesh);
        C->SetMaterial(0, Part.Material);
        C->SetRelativeTransform(Part.Transform);
        C->SetMobility(EComponentMobility::Movable);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->RegisterComponent();
        Parts.Add(C);
    }
    PickBounds->SetBoxExtent({75, 43.5, 41});
    PickBounds->SetRelativeLocation({0, 0, 41});
}
namespace
{
// Meshes read in parallel by AYSceneProjection::Reconcile just before the furniture actors are rebuilt (ADR-041).
// Game thread only; keyed by mesh file and hash, consumed by BuildGenerated and cleared at the end of Reconcile.
TMap<FString, Yohaku::FGeneratedMesh> GPreparedMeshes;
}
bool AYFurnitureActor::BuildGenerated(const Yohaku::FAsset &A, UMaterialInterface *Material)
{
    Yohaku::FGeneratedMesh M;
    FString Error;
    const FString PreparedKey = A.MeshFile + TEXT("|") + A.MeshHash;
    if (const auto *Prepared = GPreparedMeshes.Find(PreparedKey))
        M = *Prepared;
    else if (!Yohaku::FLocalModels::ReadMesh(A, M, Error))
        return false;
    if (!A.BaseColorFile.IsEmpty() && !Material)
        return false;
    for (auto P : Parts)
        P->DestroyComponent();
    Parts.Reset();
    auto *C = NewObject<UProceduralMeshComponent>(this);
    C->SetupAttachment(RootComponent);
    TArray<FVector> V, N;
    TArray<FVector2D> UV;
    TArray<int32> T;
    V.Reserve(M.Vertices.Num());
    for (auto P : M.Vertices)
    {
        V.Add(P / 10);
        N.Add(FVector::ZeroVector);
        UV.Add({P.X / A.Size.X + .5, P.Y / A.Size.Y + .5});
    }
    for (int32 I = 0; I < M.Triangles.Num(); I += 3)
    {
        int32 A0 = M.Triangles[I], B = M.Triangles[I + 1], D = M.Triangles[I + 2];
        auto Normal = FVector::CrossProduct(V[B] - V[A0], V[D] - V[A0]);
        N[A0] += Normal;
        N[B] += Normal;
        N[D] += Normal;
        T.Append({A0, D, B});
    }
    for (auto &Normal : N)
        Normal.Normalize();
    if (!M.UVs.IsEmpty())
        UV = M.UVs;
    TArray<FProcMeshTangent> Tangents;
    Yohaku::GeneratedMeshFrames(V, T, UV, N, Tangents);
    // Glass is the same surface drawn with the window material; its triangles keep the frames of the whole mesh.
    TArray<int32> Solid, Glass;
    for (int32 I = 0, Next = 0; I < T.Num(); I += 3)
    {
        const bool Clear = M.Glass.IsValidIndex(Next) && M.Glass[Next] == I / 3;
        Next += Clear;
        (Clear ? Glass : Solid).Append({T[I], T[I + 1], T[I + 2]});
    }
    C->CreateMeshSection_LinearColor(0, V, Solid, N, UV, M.Colors, Tangents, false);
    if (Glass.Num())
    {
        C->CreateMeshSection_LinearColor(1, V, Glass, N, UV, M.Colors, Tangents, false);
        C->SetMaterial(1, LoadFinishMaterial(kFinishWindowGlass));
    }
    C->SetMaterial(0, Material ? Material
                               : LoadObject<UMaterialInterface>(
                                     nullptr, TEXT("/Game/Finishes/M_GeneratedStudy.M_GeneratedStudy")));
    C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    C->RegisterComponent();
    Parts.Add(C);
    PickBounds->SetBoxExtent(A.Size / 20);
    PickBounds->SetRelativeLocation({0, 0, A.Size.Z / 20});
    return true;
}
void AYFurnitureActor::SetPose(const Yohaku::FItem &I)
{
    InstanceId = I.Id;
    AssetId = I.AssetId;
    SetActorLocationAndRotation({I.X / 10, I.Z / 10, I.BaseHeight / 10}, FRotator(0, -FMath::RadiansToDegrees(I.Yaw), 0));
    SetActorScale3D(FVector::OneVector);
}
void AYFurnitureActor::SetSelected(bool S)
{
    for (auto P : Parts)
    {
        P->SetRenderCustomDepth(S);
        P->SetCustomDepthStencilValue(S ? 1 : 0);
    }
}
AYSceneProjection::AYSceneProjection()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}
bool AYSceneProjection::ResolveBuiltin(const FString &Id, const FString &Hash, Yohaku::FAsset &A, FString &Error)
{
    if (!Yohaku::BuiltinAsset(Id, Hash, A, Error))
        return false;
    auto *D = DefinitionForAsset(Id);
    if (!D)
    {
        Error = TEXT("家具の参照資産がありません");
        return false;
    }
    A.Parts.Reset();
    for (const auto &P : D->Parts)
        if (P.Mesh)
        {
            auto Bounds = P.Mesh->GetBoundingBox().TransformBy(P.Transform);
            A.Parts.Add({Bounds.GetCenter() * 10, Bounds.GetSize() * 10});
        }
    return !A.Parts.IsEmpty();
}
namespace
{
// Pendant shade/globe height (mm, top to bottom): Yohaku::PendantShadeHeight. The bottom hangs LightPendantDrop below the ceiling.
double PendantHeightMm(const Yohaku::FLight &L) { return Yohaku::PendantShadeHeight(L); }
// A globe or a fabric drum glows all round (point light); a cone or dome shade throws light down.
bool PendantOmni(const Yohaku::FLight &L)
{
    return L.bPendant && (L.PendantStyle == Yohaku::EPendantStyle::Globe || L.PendantStyle == Yohaku::EPendantStyle::Drum);
}
double PendantTopMm(const Yohaku::FLight &L, double Ceiling)
{
    return Ceiling + FMath::Min(PendantHeightMm(L) - Yohaku::LightPendantDrop(L), -42.);
}
// Where the light source sits (mm above the floor).
double LightEmitMm(const Yohaku::FLight &L, double Ceiling)
{
    if (!L.bCeiling) return L.Height;
    if (!L.bPendant) return Ceiling - 115; // just below the domed cover
    const double Top = PendantTopMm(L, Ceiling), Height = PendantHeightMm(L);
    switch (L.PendantStyle)
    {
    case Yohaku::EPendantStyle::Globe: return Top - 15 - Height / 2;
    case Yohaku::EPendantStyle::Drum: return Top - Height / 2;
    case Yohaku::EPendantStyle::Dome: return Top - Height + 70;
    default: return Top - Height + 60;
    }
}
const TCHAR *DiffuserMaterial(bool Lit)
{
    return Lit ? kFinishLightDiffuser : kFinishChalk;
}
}
UStaticMeshComponent *AYSceneProjection::Cube(const FVector &Position, const FVector &Size, double Yaw,
                                              const FString &Material, FGuid Wall, FGuid Room)
{
    auto *C = NewObject<UStaticMeshComponent>(this);
    C->SetupAttachment(RootComponent);
    C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    C->SetRelativeLocation(Position);
    C->SetRelativeRotation(FRotator(0, Yaw, 0));
    C->SetRelativeScale3D(Size / 100);
    C->SetMobility(EComponentMobility::Movable);
    C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    C->SetCollisionResponseToAllChannels(ECR_Ignore);
    C->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    if (!Material.IsEmpty())
        C->SetMaterial(0, LoadFinishMaterial(*Material));
    C->RegisterComponent();
    Architecture.Add(C);
    RoomPicks.Add(C, Room);
    if (BuildingOpening.IsValid())
        OpeningPicks.Add(C, BuildingOpening);
    if (Wall.IsValid())
    {
        WallPicks.Add(C, Wall);
        CutawayWalls.Add(C, Wall);
        // A wall cut away for the view still keeps daylight out (see the ceiling).
        C->SetCastHiddenShadow(true);
        C->bAffectIndirectLightingWhileHidden = true;
        C->MarkRenderStateDirty(); // the flag is read when the render state is built; Cube() registered already
    }
    return C;
}
void AYSceneProjection::BuildArchitecture(const Yohaku::FScene &S)
{
    for (auto L : RoomLights)
        if (L)
            L->Destroy();
    RoomLights.Reset();
    WorkLights.Reset(); // same actors as in RoomLights, destroyed above
    for (auto C : Architecture)
        C->DestroyComponent();
    Architecture.Reset();
    CeilingMeshes.Reset();
    WallPicks.Reset();
    OpeningPicks.Reset();
    BuildingOpening.Invalidate();
    RoomPicks.Reset();
    FloorPicks.Reset();
    ColumnPicks.Reset();
    LightPicks.Reset();
    ColumnMeshes.Reset();
    LightFixtures.Reset();
    LightDiffusers.Reset();
    CustomLightActors.Reset();
    CutawayWalls.Reset();
    DoorLeaves.Reset();
    // The saved layout owns which doors are shut; the animation amount survives rebuilds.
    DoorsClosedByUser.Reset();
    for (const auto &O : S.Openings)
        if (O.Kind == Yohaku::EOpeningKind::Door && O.Closed)
            DoorsClosedByUser.Add(O.Id);
    bTransientArchitecture = false;
    CachedWalls = Yohaku::Walls(S);
    BuildFloors(S);
    BuildWalls(S);
    BuildOpenings(S);
    BuildRoomLights(S);
    BuildColumns(S);
    BuildLightFixtures(S);
    BuildGrid(S);
    CachedColumns = S.Columns;
    CachedLights = S.Lights;
    CachedStrokes = S.StrokeWalls;
    CachedCells = S.FloorCells;
    CachedRooms = S.Rooms;
    CachedOpenings = S.Openings;
}
void AYSceneProjection::BuildFloors(const Yohaku::FScene &S)
{
    for (const auto &R : S.Rooms)
    {
        auto *Floor = NewObject<UProceduralMeshComponent>(this);
        Floor->SetupAttachment(RootComponent);
        TArray<FVector> V, N;
        TArray<FVector2D> UV;
        for (auto P : R.Polygon)
        {
            V.Add({P.X / 10, P.Y / 10, 0});
            N.Add(FVector::UpVector);
            UV.Add(P / 1000);
        }
        Floor->CreateMeshSection_LinearColor(0, V, Triangulate(R.Polygon), N, UV, {}, {}, true);
        Floor->bUseComplexAsSimpleCollision = true;
        Floor->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Floor->SetCollisionResponseToAllChannels(ECR_Ignore);
        Floor->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
        Floor->SetMaterial(0, Finish(true, R.FloorFinish));
        Floor->RegisterComponent();
        Architecture.Add(Floor);
        RoomPicks.Add(Floor, R.Id);
        FloorPicks.Add(Floor, R.Id);
        auto *Ceiling = NewObject<UProceduralMeshComponent>(this);
        Ceiling->SetupAttachment(RootComponent);
        auto CeilingTriangles = Triangulate(R.Polygon);
        for (int32 I = 0; I < CeilingTriangles.Num(); I += 3) Swap(CeilingTriangles[I+1], CeilingTriangles[I+2]);
        for (auto &P : V) P.Z = R.Height / 10;
        for (auto &Normal : N) Normal = FVector::DownVector;
        Ceiling->CreateMeshSection_LinearColor(0,V,CeilingTriangles,N,UV,{}, {},false);
        Ceiling->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Ceiling->SetMaterial(0,Finish(false,3));
        // Hidden in the edit views, but it still blocks sun and sky so daylight enters only through windows.
        Ceiling->SetCastHiddenShadow(true); Ceiling->bCastShadowAsTwoSided = true; Ceiling->bAffectIndirectLightingWhileHidden = true;
        Ceiling->RegisterComponent();
        Ceiling->SetVisibility(bFirstPerson);
        Architecture.Add(Ceiling); CeilingMeshes.Add(Ceiling);
        {
            // Lumen traces mesh distance fields, which a procedural ceiling does not have: hidden in the edit views,
            // the sky then lit rooms from above. A never-visible box over the room (static mesh, so it has a distance
            // field) keeps sun and sky out of the roof in every view. No collision: clicks pass through.
            const FVector2D Lo = R.Min(), Hi = R.Max();
            auto *Roof = Cube({(Lo.X + Hi.X) / 20, (Lo.Y + Hi.Y) / 20, R.Height / 10 + 6}, {(Hi.X - Lo.X) / 10 + 20, (Hi.Y - Lo.Y) / 10 + 20, 10}, 0,
                              kFinishChalk, {}, {});
            Roof->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Roof->SetCastHiddenShadow(true);
            Roof->bAffectIndirectLightingWhileHidden = true;
            Roof->SetVisibility(false);
            Roof->MarkRenderStateDirty();
        }
        // Clip each source triangle independently, including concave/disconnected cell intersections.
        const auto SourceTriangles = Triangulate(R.Polygon);
        for (const auto &Cell : S.FloorCells)
            if (Cell.RoomId == R.Id)
            {
                TArray<FVector> CV, CN;
                TArray<FVector2D> CUV;
                TArray<int32> CT;
                for (int32 T = 0; T < SourceTriangles.Num(); T += 3)
                {
                    auto Triangle = R;
                    Triangle.Polygon = {R.Polygon[SourceTriangles[T]], R.Polygon[SourceTriangles[T + 1]],
                                        R.Polygon[SourceTriangles[T + 2]]};
                    const auto Clip = Yohaku::FloorCellPolygon(Triangle, Cell.X, Cell.Z);
                    const int32 Base = CV.Num();
                    for (auto P : Clip)
                    {
                        CV.Add({P.X / 10, P.Y / 10, .03});
                        CN.Add(FVector::UpVector);
                        CUV.Add(P / 1000);
                    }
                    for (int32 J = 1; J + 1 < Clip.Num(); ++J)
                        CT.Append({Base, Base + J, Base + J + 1});
                }
                auto *Overlay = NewObject<UProceduralMeshComponent>(this);
                Overlay->SetupAttachment(RootComponent);
                Overlay->CreateMeshSection_LinearColor(0, CV, CT, CN, CUV, {}, {}, false);
                Overlay->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Overlay->SetMaterial(0, Finish(true, Cell.Finish));
                Overlay->RegisterComponent();
                Architecture.Add(Overlay);
            }
    }
}
void AYSceneProjection::BuildWalls(const Yohaku::FScene &S)
{
    // A centred 10cm wall box that stops at the corner point leaves a 5x5cm notch on the outside of
    // every corner. Extend one of the meeting walls by (just under) half the thickness to close it.
    const auto ExtendAt = [this](const Yohaku::FWallSegment &Self, FVector2D V, bool AsEnd) {
        const auto Dir = (Self.B - Self.A).GetSafeNormal();
        bool Corner = false, CoveredByOther = false;
        for (const auto &O : CachedWalls)
        {
            if (O.Id == Self.Id) continue;
            for (const bool OtherEnd : {false, true})
            {
                if (!(OtherEnd ? O.B : O.A).Equals(V, 1.)) continue;
                const auto OtherDir = (O.B - O.A).GetSafeNormal();
                const double Cross = Dir.X * OtherDir.Y - Dir.Y * OtherDir.X;
                if (FMath::Abs(Cross) < .1)
                {
                    // A wall continuing straight on: extending would overlap it face to face.
                    if (FVector2D::DotProduct(Dir, OtherDir) > 0) return false;
                    continue;
                }
                Corner = true;
                CoveredByOther |= OtherEnd;
            }
        }
        return Corner && (AsEnd || !CoveredByOther);
    };
    for (const auto &Piece : Yohaku::WallPieces(S))
    {
        const auto &W = Piece.Wall;
        auto Delta = Piece.B - Piece.A;
        auto T = Delta.GetSafeNormal();
        auto N = FVector2D(-T.Y, T.X);
        bool Shared = false;
        for (auto Other : CachedWalls)
            if (Other.RoomId != W.RoomId && W.A.Equals(Other.B, .001) && W.B.Equals(Other.A, .001))
            {
                Shared = true;
                break;
            }
        FVector2D From = Piece.A, To = Piece.B;
        if (!Shared)
        {
            constexpr double Half = 49.5;  // mm; a hair under 50 avoids coplanar faces flickering
            if (Piece.A.Equals(W.A, .001) && ExtendAt(W, W.A, false)) From -= T * Half;
            if (Piece.B.Equals(W.B, .001) && ExtendAt(W, W.B, true)) To += T * Half;
            Delta = To - From;
        }
        auto Center = (From + To) / 2 + (Shared ? N * 25 : FVector2D::ZeroVector);
        auto *C = Cube({Center.X / 10, Center.Y / 10, (Piece.Bottom + Piece.Height / 2) / 10},
                       {Delta.Size() / 10, Shared ? 5. : 10., Piece.Height / 10},
                       FMath::RadiansToDegrees(FMath::Atan2(T.Y, T.X)), TEXT(""), W.Id, W.RoomId);
        C->SetMaterial(0, Finish(false, W.Finish));
    }
}
void AYSceneProjection::BuildOpenings(const Yohaku::FScene &S)
{
    for (const auto &O : S.Openings)
    {
        BuildingOpening = O.Id;
        const auto *W = CachedWalls.FindByPredicate([&](const auto &V) { return V.Id == O.WallId; });
        if (!W)
            continue;
        auto T = (W->B - W->A).GetSafeNormal(), N = FVector2D(-T.Y, T.X);
        auto A = W->A + T * O.Offset, B = A + T * O.Width;
        double Yaw = FMath::RadiansToDegrees(FMath::Atan2(T.Y, T.X));
        // Doors are white painted wood (leaf and jamb), the entrance door dark wood; windows keep the light oak frame.
        const FString WhiteWood = kFinishWhiteWood;
        const FString DarkWood = kFinishWalnut;
        const bool Entrance = O.Kind == Yohaku::EOpeningKind::Door && O.DoorType == Yohaku::EDoorType::Entrance;
        FString Frame = O.Kind == Yohaku::EOpeningKind::Door ? (Entrance ? DarkWood : WhiteWood)
                                                             : kFinishWhiteOak;
        for (auto P : {A, B})
            Cube({P.X / 10, P.Y / 10, (O.Sill + O.Height / 2) / 10}, {6, 12, O.Height / 10}, Yaw, Frame, W->Id,
                 W->RoomId);
        auto Mid = (A + B) / 2;
        Cube({Mid.X / 10, Mid.Y / 10, (O.Sill + O.Height) / 10}, {O.Width / 10, 12, 6}, Yaw, Frame, W->Id, W->RoomId);
        if (O.Kind == Yohaku::EOpeningKind::Window)
        {
            Cube({Mid.X / 10, Mid.Y / 10, O.Sill / 10}, {O.Width / 10, 12, 6}, Yaw, Frame, W->Id, W->RoomId);
            const FString Glass = kFinishWindowGlass;
            auto Piece = [&](double X, double Depth, double Z, double Width, double Thickness, double Height,
                             const FString &Material) {
                const auto P = A + T * X + N * Depth;
                return Cube({P.X / 10, P.Y / 10, (O.Sill + Z) / 10}, {Width / 10, Thickness / 10, Height / 10},
                            Yaw, Material, W->Id, W->RoomId);
            };
            auto Sash = [&](double Center, double Width, double Depth) {
                const double Rail = 24;
                Piece(Center, Depth, O.Height / 2, Width - Rail * 2, 8, O.Height - Rail * 2, Glass);
                for (double X : {Center - Width / 2 + Rail / 2, Center + Width / 2 - Rail / 2})
                    Piece(X, Depth, O.Height / 2, Rail, 32, O.Height, Frame);
                for (double Z : {Rail / 2, O.Height - Rail / 2})
                    Piece(Center, Depth, Z, Width, 32, Rail, Frame);
            };
            if (O.WindowType == Yohaku::EWindowType::SlidingFullHeight ||
                O.WindowType == Yohaku::EWindowType::SlidingWaist)
            {
                Sash(O.Width / 4, O.Width / 2 + 18, -18);
                Sash(O.Width * .75, O.Width / 2 + 18, 18);
                for (double X : {O.Width / 2 - 34, O.Width / 2 + 34})
                    Piece(X, 38, O.Height / 2, 10, 12, 100, kFinishSlate);
            }
            else if (O.WindowType == Yohaku::EWindowType::Casement)
            {
                Sash(O.Width / 2, O.Width - 24, 0);
                Piece(O.Width - 66, 28, O.Height / 2, 12, 12, 120, kFinishSlate);
                for (double Z : {O.Height * .2, O.Height * .8})
                    Piece(32, 20, Z, 14, 22, 60, Frame);
            }
            else
                Piece(O.Width / 2, 0, O.Height / 2, O.Width, 10, O.Height, Glass);
        }
        else
        {
            const FString Silver = kFinishMatteSilver;
            const auto Out = N * (O.SwingInward ? 1. : -1.);
            auto YawOf = [](FVector2D D) { return FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)); };
            // Hardware: Local = (along from the leaf origin, out from the leaf centre plane, up), all mm.
            auto Part = [&](FDoorLeaf &Leaf, FVector Local, FVector Size) {
                Leaf.Hardware.Add({Cube(FVector::ZeroVector, Size / 10, 0, Silver, W->Id, W->RoomId), Local});
            };
            auto Leaf0 = [&](FVector2D Origin, FVector2D Along, double Width, double Thickness, const FString &Material) {
                FDoorLeaf Leaf;
                Leaf.Hinge = Origin;
                Leaf.Width = Width;
                Leaf.Height = O.Height - 5;
                Leaf.ClosedYaw = YawOf(Along);
                // Rotate from the closed direction toward the swing side.
                Leaf.OpenSign = Along.X * Out.Y - Along.Y * Out.X >= 0 ? 1. : -1.;
                Leaf.Mesh = Cube(FVector::ZeroVector, {Width / 10, Thickness / 10, Leaf.Height / 10}, 0, Material, W->Id, W->RoomId);
                return Leaf;
            };
            const double HandleZ = FMath::Min(1000., O.Height - 105);
            if (O.DoorType == Yohaku::EDoorType::Closet)
            {
                // 観音開き: two half leaves hinged at each jamb, fixed shut, small knobs on the room side by the seam.
                const double Half = O.Width / 2 - 8;
                // The fixed leaves are set into an opaque recess. The seam and top reveal show its shadow.
                const auto Back = (A + B) * .5 - Out * 32;
                Cube({Back.X / 10, Back.Y / 10, O.Height / 20}, {O.Width / 10, 3, O.Height / 10}, YawOf(T),
                     kFinishSlate, W->Id, W->RoomId);
                for (const bool AtEnd : {false, true})
                {
                    const FVector2D Along = AtEnd ? -T : T;
                    auto Leaf = Leaf0(AtEnd ? B : A, Along, Half, 30, WhiteWood);
                    const double Side = FVector2D::DotProduct(Out, FVector2D(-Along.Y, Along.X)) >= 0 ? 1. : -1.;
                    Part(Leaf, {Half - 45, Side * 27, HandleZ}, {24, 24, 24});
                    PoseDoor(Leaf, 0);
                }
            }
            else if (O.DoorType == Yohaku::EDoorType::Sliding)
            {
                // A panel on the chosen face that slides along the wall toward the chosen side, 20 mm wider each side.
                const FVector2D Dir = O.HingeAtEnd ? T : -T;
                auto Leaf = Leaf0(A - T * 20, T, O.Width + 40, 30, WhiteWood);
                Leaf.bSlide = true;
                Leaf.SlideDir = Dir;
                Leaf.Travel = O.Width - 80; // a hand's width stays in the doorway to pull it shut
                Leaf.Face = 72 * (O.SwingInward ? 1. : -1.);
                const double PullX = O.HingeAtEnd ? 70 : Leaf.Width - 70; // on the edge that stays reachable
                for (const double Side : {1., -1.})
                    Part(Leaf, {PullX, Side * 17, HandleZ}, {22, 6, 160});
                const float Amount = DoorOpenAmount.FindOrAdd(O.Id, DoorsClosedByUser.Contains(O.Id) ? 0.f : 1.f);
                PoseDoor(Leaf, Amount);
                DoorLeaves.Add(O.Id, Leaf);
            }
            else
            {
                const bool Front = O.DoorType == Yohaku::EDoorType::Entrance;
                const auto H = O.HingeAtEnd ? B : A, Latch = O.HingeAtEnd ? A : B;
                const double Thickness = Front ? 60 : 40, Face = Thickness / 2;
                auto Leaf = Leaf0(H, (Latch - H).GetSafeNormal(), O.Width - 10, Thickness, Front ? DarkWood : WhiteWood);
                for (const double Side : {1., -1.})
                    if (Front)
                    {
                        // Long vertical bar handle on two standoffs.
                        const double X = Leaf.Width - 85;
                        Part(Leaf, {X, Side * (Face + 55), HandleZ + 50}, {26, 26, 700});
                        for (const double Dz : {-230., 330.})
                            Part(Leaf, {X, Side * (Face + 22), HandleZ + Dz}, {20, 44, 20});
                    }
                    else
                    {
                        // Lever 65 mm from the latch edge at 1 m: rosette, neck, lever toward the hinge.
                        const double X = Leaf.Width - 65;
                        Part(Leaf, {X, Side * (Face + 6), HandleZ}, {56, 12, 56});
                        Part(Leaf, {X, Side * (Face + 20), HandleZ}, {18, 22, 18});
                        Part(Leaf, {X - 50, Side * (Face + 32), HandleZ}, {120, 16, 18});
                    }
                const float Amount = DoorOpenAmount.FindOrAdd(O.Id, DoorsClosedByUser.Contains(O.Id) ? 0.f : 1.f);
                PoseDoor(Leaf, Amount);
                DoorLeaves.Add(O.Id, Leaf);
            }
        }
    }
    BuildingOpening.Invalidate();
}
void AYSceneProjection::BuildRoomLights(const Yohaku::FScene &S)
{
    for (const auto &Room : S.Rooms)
    {
        auto Center = (Room.Min() + Room.Max()) / 2;
        if (!Yohaku::PointInRoom(Room, Center))
        {
            auto Tri = Triangulate(Room.Polygon);
            if (Tri.Num() >= 3)
                Center = (Room.Polygon[Tri[0]] + Room.Polygon[Tri[1]] + Room.Polygon[Tri[2]]) / 3;
        }
        double Area = 0;
        for (int32 K = 0; K < Room.Polygon.Num(); ++K)
        {
            auto A = Room.Polygon[K], B = Room.Polygon[(K + 1) % Room.Polygon.Num()];
            Area += A.X * B.Y - A.Y * B.X;
        }
        double Power = FMath::Clamp(Area / 40000000., .3, 2.5);
        // Room-wide light off (the default): walking shows the room truly dark unless lights are placed.
        // A room that already has lights shows exactly what they light, in every view, so placement can be judged.
        // Only a room with no lights at all gets a dim, shadowless working light in the edit views (and the
        // view menu can turn that off too).
        const bool WorkOnly = !Room.bRoomLight;
        if (WorkOnly && S.Lights.ContainsByPredicate([&](const Yohaku::FLight &L) { return !L.bSwitch && L.RoomId == Room.Id; }))
            continue;
        for (int32 K = 0; K < 2; ++K)
        {
            FVector Position((Center.X + (K ? .2 : -.18) * Room.Width()) / 10,
                             (Center.Y + (K ? .1 : -.15) * Room.Depth()) / 10, Room.Height / 10 + (K ? 80 : 120));
            FVector Target(Center.X / 10, Center.Y / 10, 40);
            auto *L = GetWorld()->SpawnActor<ARectLight>(Position, (Target - Position).Rotation());
            auto *Light = Cast<URectLightComponent>(L->GetLightComponent());
            Light->SetMobility(EComponentMobility::Movable);
            Light->SetIntensityUnits(ELightUnits::Lumens);
            Light->SetIntensity((K ? .5 : 1.) * (WorkOnly ? WorkLightLumens : Room.LightIntensity) * Power);
            Light->SetUseTemperature(true);
            Light->SetTemperature(WorkOnly ? 5500 : Room.LightTemperature);
            Light->SetSourceWidth(FMath::Clamp(Room.Width() / 18, 100., 700.));
            Light->SetSourceHeight(FMath::Clamp(Room.Depth() / 20, 100., 600.));
            Light->SetAttenuationRadius(3000);
            if (WorkOnly)
            {
                Light->SetCastShadows(false);
                // Hiding the actor does not stop a light from shining; switch the light component itself.
                Light->SetVisibility(!(bFirstPerson || !bWorkLightEnabled));
                WorkLights.Add(L);
            }
            RoomLights.Add(L);
        }
    }
}
void AYSceneProjection::BuildColumns(const Yohaku::FScene &S)
{
    for (const auto &C : S.Columns)
    {
        auto *Mesh = Cube({C.X / 10, C.Z / 10, C.Height / 20}, {C.Width / 10, C.Depth / 10, C.Height / 10},
                          -FMath::RadiansToDegrees(C.Yaw), TEXT(""), {}, C.RoomId);
        Mesh->SetMaterial(0, Finish(false, C.Finish));
        ColumnPicks.Add(Mesh, C.Id);
        ColumnMeshes.Add(C.Id, Mesh);
    }
}
void AYSceneProjection::BuildLightFixtures(const Yohaku::FScene &S)
{
    for (const auto &L : S.Lights)
    {
        if (L.bSwitch)
        {
            // Wall switch: a white plate facing the room with a rocker that sits up when the room's lights are on.
            const FVector Normal(FMath::Cos(L.Yaw), FMath::Sin(L.Yaw), 0);
            const double YawDeg = FMath::RadiansToDegrees(L.Yaw);
            const FVector Plate(L.X / 10, L.Z / 10, L.Height / 10);
            auto *Base = Cube(Plate, {1, 7, 12}, YawDeg, kFinishChalk, {}, L.RoomId);
            auto *Rocker = Cube(Plate + Normal * .8 + FVector(0, 0, L.bOn ? 1.2 : -1.2), {.8, 4, 4}, YawDeg,
                                L.bOn ? kFinishIvory : kFinishSlate, {}, L.RoomId);
            LightPicks.Add(Base, L.Id);
            LightPicks.Add(Rocker, L.Id);
            LightFixtures.Add(L.Id, Base);
            continue;
        }
        const double DiameterScale = Yohaku::LightDiameterScale(L);
        // A ceiling light sits on its room's ceiling (following the room height) and shines down from just below
        // the diffuser; a pendant shines from under its shade.
        const auto *LightRoom = S.Room(L.RoomId);
        const double Ceiling = L.bCeiling && LightRoom ? LightRoom->Height : L.Height;
        const FVector Position(L.X / 10, L.Z / 10, LightEmitMm(L, Ceiling) / 10);
        const FRotator Rotation(L.bCeiling ? -90. : L.Pitch, -FMath::RadiansToDegrees(L.Yaw), 0);
        ALight *Actor = (L.bArea || L.bCeiling) && !PendantOmni(L)
                            ? static_cast<ALight *>(GetWorld()->SpawnActor<ARectLight>(Position, Rotation))
                            : static_cast<ALight *>(GetWorld()->SpawnActor<APointLight>(Position, Rotation));
        auto *Light = Cast<ULocalLightComponent>(Actor->GetLightComponent());
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetIntensity(L.Intensity);
        Light->SetUseTemperature(true);
        Light->SetTemperature(L.Temperature);
        Light->SetAttenuationRadius(L.bCeiling ? 1600 : 1200);
        const bool Lit = !bFirstPerson || L.bOn;
        Light->SetVisibility(Lit);
        if (auto *Rect = Cast<URectLightComponent>(Light))
        {
            const double SourceSize = L.bPendant ? 6 : (L.bCeiling ? 46 : 35) * DiameterScale;
            Rect->SetSourceWidth(SourceSize);
            Rect->SetSourceHeight(SourceSize);
            if (L.bCeiling)
                Rect->SetBarnDoorAngle(L.bPendant ? 70 : 88);
        }
        if (auto *Point = Cast<UPointLightComponent>(Light); Point && PendantOmni(L))
            Point->SetSourceRadius((L.PendantStyle == Yohaku::EPendantStyle::Globe ? 18 : 10) * DiameterScale);
        RoomLights.Add(Actor);
        CustomLightActors.Add(L.Id, Actor);
        UMeshComponent *Fixture = nullptr;
        if (L.bCeiling)
        {
            const TCHAR *Glow = DiffuserMaterial(Lit);
            const TCHAR *White = kFinishChalk;
            auto Register = [&](UMeshComponent *C) {
                C->SetMobility(EComponentMobility::Movable);
                C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
                C->SetCollisionResponseToAllChannels(ECR_Ignore);
                C->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
                C->SetCastShadow(false);
                C->RegisterComponent();
                Architecture.Add(C);
                RoomPicks.Add(C, L.RoomId);
                LightPicks.Add(C, L.Id);
                return C;
            };
            // A surface of revolution from a (radius, height) profile in mm, drawn from both sides so open shades
            // read correctly from inside and below. Placed with its profile origin at TopMm above the floor.
            auto Lathe = [&](const TArray<FVector2D> &Profile, double TopMm, const TCHAR *Material, double RadiusScale = 1.) {
                auto *C = NewObject<UProceduralMeshComponent>(this);
                C->SetupAttachment(RootComponent);
                C->SetRelativeLocation(FVector(L.X / 10, L.Z / 10, TopMm / 10));
                const int32 Segments = 48, Rings = Profile.Num();
                TArray<FVector> V, N;
                TArray<FVector2D> UV;
                TArray<int32> T;
                for (const double Side : {1., -1.})
                {
                    const int32 Base = V.Num();
                    for (int32 I = 0; I < Rings; ++I)
                    {
                        const FVector2D Along = Profile[FMath::Min(I + 1, Rings - 1)] - Profile[FMath::Max(I - 1, 0)];
                        const FVector2D Out = FVector2D(Along.Y, -Along.X).GetSafeNormal() * Side;
                        for (int32 K = 0; K <= Segments; ++K)
                        {
                            const double A = 2 * UE_DOUBLE_PI * K / Segments;
                            V.Add(FVector(Profile[I].X * RadiusScale * FMath::Cos(A), Profile[I].X * RadiusScale * FMath::Sin(A), Profile[I].Y) / 10);
                            N.Add(FVector(Out.X * FMath::Cos(A), Out.X * FMath::Sin(A), Out.Y));
                            UV.Add(FVector2D(double(K) / Segments, double(I) / FMath::Max(1, Rings - 1)));
                        }
                    }
                    for (int32 I = 0; I + 1 < Rings; ++I)
                        for (int32 K = 0; K < Segments; ++K)
                        {
                            const int32 A = Base + I * (Segments + 1) + K, B2 = A + Segments + 1;
                            if (Side > 0) T.Append({A, B2, A + 1, A + 1, B2, B2 + 1});
                            else T.Append({A, A + 1, B2, A + 1, B2 + 1, B2});
                        }
                }
                C->bUseComplexAsSimpleCollision = true;
                // Collision so a click on a ceiling or pendant fixture selects it (it is the only pick target).
                C->CreateMeshSection_LinearColor(0, V, T, N, UV, {}, {}, true);
                C->SetMaterial(0, LoadFinishMaterial(Material));
                return Register(C);
            };
            auto Arc = [](double Radius, double Depth, double FromDeg, double ToDeg, double Z0, int32 Steps) {
                // Profile radius = Radius sin(t), height = Z0 - Depth (1 - cos t): t 0..90 a dome, 0..180 a sphere (Depth = Radius).
                TArray<FVector2D> P;
                for (int32 I = 0; I <= Steps; ++I)
                {
                    const double Tt = FMath::DegreesToRadians(FMath::Lerp(FromDeg, ToDeg, double(I) / Steps));
                    P.Add({Radius * FMath::Sin(Tt), Z0 - Depth * (1 - FMath::Cos(Tt))});
                }
                return P;
            };
            if (!L.bPendant)
            {
                // Japanese round LED ceiling light: a thin white base against the ceiling and a 56 cm domed
                // diffuser cover below it that glows while lit.
                Lathe({{0, 0}, {235, 0}, {245, -8}, {250, -28}}, Ceiling, White, DiameterScale);
                TArray<FVector2D> Cover; // from the lowest centre point out and up to the rim under the base
                for (int32 I = 0; I <= 16; ++I)
                {
                    const double Tt = UE_DOUBLE_HALF_PI * I / 16;
                    Cover.Add({280 * FMath::Sin(Tt), -110 + 82 * (1 - FMath::Cos(Tt))});
                }
                Cover.Add({250, -28});
                Fixture = Lathe(Cover, Ceiling, Glow, DiameterScale);
                LightDiffusers.Add(L.Id, Fixture);
            }
            else
            {
                const double Height = PendantHeightMm(L);
                const double Top = PendantTopMm(L, Ceiling);
                // Ceiling canopy and a thin black cord down to the fixture.
                Lathe({{0, 0}, {55, 0}, {55, -22}, {0, -22}}, Ceiling, White);
                Lathe({{3.5, 0}, {3.5, -(Ceiling - 22 - Top)}}, Ceiling - 22, kFinishSlate);
                auto Bulb = [&](double R) {
                    LightDiffusers.Add(L.Id, Lathe(Arc(R, R, 0, 180, 0, 16), LightEmitMm(L, Ceiling) + R, Glow));
                };
                switch (L.PendantStyle)
                {
                case Yohaku::EPendantStyle::Globe:
                    // Large opal globe without a shade: the whole sphere glows.
                    Lathe({{12, 0}, {12, -15}}, Top, White);
                    Fixture = Lathe(Arc(200 * DiameterScale, 200 * DiameterScale, 0, 180, -15, 32), Top, Glow);
                    LightDiffusers.Add(L.Id, Fixture);
                    break;
                case Yohaku::EPendantStyle::Drum:
                    // Fabric drum shade, open top and bottom, with the bulb glowing inside.
                    Bulb(32);
                    Fixture = Lathe({{220, 0}, {220, -Height}}, Top, kFinishIvory, DiameterScale);
                    break;
                case Yohaku::EPendantStyle::Dome:
                    // Shallow white dome shade open at the bottom; the bulb shows from below.
                    Bulb(35);
                    Fixture = Lathe(Arc(210, Height, 0, 90, 0, 20), Top, White, DiameterScale);
                    break;
                default:
                    // Open cone shade with a small top cap; the bulb sits just inside the rim.
                    Bulb(35);
                    Fixture = Lathe({{0, 0}, {28, 0}, {28, -15}, {195, -Height}, {198, -Height + 3}}, Top, White, DiameterScale);
                    break;
                }
            }
        }
        else
            Fixture = Cube(Position + FVector(0, 0, 3), {12 * DiameterScale, 12 * DiameterScale, 3}, 0, kFinishChalk, {}, L.RoomId);
        LightPicks.Add(Fixture, L.Id);
        LightFixtures.Add(L.Id, Fixture);
    }
}
void AYSceneProjection::BuildGrid(const Yohaku::FScene &S)
{
    auto *Grid = NewObject<UProceduralMeshComponent>(this);
    Grid->SetupAttachment(RootComponent);
    TArray<FVector> GV, GN;
    TArray<FVector2D> GU;
    TArray<int32> GI;
    FVector2D Min = S.Rooms[0].Min(), Max = S.Rooms[0].Max();
    for (const auto &R : S.Rooms)
    {
        Min.X = FMath::Min(Min.X, R.Min().X);
        Min.Y = FMath::Min(Min.Y, R.Min().Y);
        Max.X = FMath::Max(Max.X, R.Max().X);
        Max.Y = FMath::Max(Max.Y, R.Max().Y);
    }
    Min -= FVector2D(1000, 1000);
    Max += FVector2D(1000, 1000);
    auto Strip = [&](FVector2D A, FVector2D B, FVector2D Across) {
        const int32 I = GV.Num();
        for (auto P : {A - Across, A + Across, B + Across, B - Across})
        {
            GV.Add({P.X / 10, P.Y / 10, .2});
            GN.Add(FVector::UpVector);
            GU.Add({0, 0});
        }
        // Same (upward) facing for both line directions: an opaque one-sided material culled one set.
        if (((B - A) ^ Across) < 0) // the order that rendered (measured) for this handedness
            GI.Append({I, I + 2, I + 1, I, I + 3, I + 2});
        else
            GI.Append({I, I + 1, I + 2, I, I + 2, I + 3});
    };
    for (double X = FMath::GridSnap(Min.X, 500.); X <= Max.X; X += 500)
        Strip({X, Min.Y}, {X, Max.Y}, {FMath::IsNearlyZero(FMath::Fmod(X, 1000.)) ? 9. : 5., 0});
    for (double Z = FMath::GridSnap(Min.Y, 500.); Z <= Max.Y; Z += 500)
        Strip({Min.X, Z}, {Max.X, Z}, {0, FMath::IsNearlyZero(FMath::Fmod(Z, 1000.)) ? 9. : 5.});
    Grid->CreateMeshSection_LinearColor(0, GV, GI, GN, GU, {}, {}, false);
    Grid->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Grid->SetCastShadow(false);
    // The translucent M_EditorGrid changed floor pixels by only ~5-20/255 on light wood (measured by diffing
    // grid on/off captures), so it read as "no grid". The opaque slate finish stays legible on every floor.
    auto *GridMaterial = LoadFinishMaterial(kFinishSlate);
    Grid->SetMaterial(0, GridMaterial ? GridMaterial : LoadFinishMaterial(kFinishEditorGrid));
    Grid->RegisterComponent();
    Grid->SetVisibility(bBuildGridVisible);
    Architecture.Add(Grid);
    BuildGridMesh = Grid;
}
void AYSceneProjection::Reconcile(const Yohaku::FScene &S, const FGuid &Selected)
{
    RenderError.Reset();
    if (bTransientArchitecture || CachedRooms != S.Rooms || CachedOpenings != S.Openings ||
        CachedColumns != S.Columns || CachedLights != S.Lights || CachedStrokes != S.StrokeWalls ||
        CachedCells != S.FloorCells)
        BuildArchitecture(S);
    // Preview moves change component transforms without changing the cached document.
    // Always restore authoritative fixture poses on reconcile, including Escape/no-op commits.
    for (const auto &C : S.Columns)
        PreviewColumn(C);
    for (const auto &L : S.Lights)
        PreviewLight(L);
    CurrentAssets = S.Assets;
    TSet<FGuid> Keep;
    {
        // Read the meshes of generated furniture that this pass will rebuild, in parallel. A failed read leaves no
        // entry, so BuildGenerated reads again on the game thread and reports the error exactly as before.
        TArray<const Yohaku::FAsset *> Needed;
        TSet<FString> Seen;
        for (const auto &I : S.Items)
        {
            const auto *A = S.Asset(I.AssetId);
            const auto *Existing = Find(I.Id);
            if (A && A->bGeneratedStudy && !A->Id.StartsWith(TEXT("text-")) && (!Existing || Existing->AssetId != I.AssetId) &&
                !Seen.Contains(A->MeshFile + TEXT("|") + A->MeshHash))
            {
                Seen.Add(A->MeshFile + TEXT("|") + A->MeshHash);
                Needed.Add(A);
            }
        }
        if (Needed.Num() > 1)
        {
            TArray<Yohaku::FGeneratedMesh> Meshes;
            TArray<bool> Ok;
            Meshes.SetNum(Needed.Num());
            Ok.Init(false, Needed.Num());
            ParallelFor(Needed.Num(), [&](int32 Index) {
                FString Ignored;
                Ok[Index] = Yohaku::FLocalModels::ReadMesh(*Needed[Index], Meshes[Index], Ignored);
            });
            for (int32 Index = 0; Index < Needed.Num(); ++Index)
                if (Ok[Index]) GPreparedMeshes.Add(Needed[Index]->MeshFile + TEXT("|") + Needed[Index]->MeshHash, MoveTemp(Meshes[Index]));
        }
    }
    ON_SCOPE_EXIT { GPreparedMeshes.Reset(); };
    for (const auto &I : S.Items)
    {
        const auto *A = S.Asset(I.AssetId);
        if (!A)
            continue;
        Keep.Add(I.Id);
        auto *Actor = Find(I.Id);
        if (!Actor)
        {
            Actor = GetWorld()->SpawnActor<AYFurnitureActor>();
            Furniture.Add(I.Id, Actor);
        }
        if (Actor->AssetId != I.AssetId)
        {
            if (A->Id.StartsWith(TEXT("text-"))) Actor->BuildTextFurniture(*A);
            else if (A->bGeneratedStudy)
            {
                if (!Actor->BuildGenerated(*A, GeneratedMaterial(*A)))
                {
                    Actor->SetActorHiddenInGame(true);
                    RenderError = TEXT("生成試作の形状を読み込めません。別の家具には置き換えていません。");
                    continue;
                }
                Actor->SetActorHiddenInGame(false);
            }
            else
                Actor->Build(DefinitionForAsset(I.AssetId));
        }
        Actor->SetPose(I);
        Actor->SetSelected(I.Id == Selected);
    }
    TArray<FGuid> Removed;
    for (auto Pair : Furniture)
        if (!Keep.Contains(Pair.Key))
        {
            Pair.Value->Destroy();
            Removed.Add(Pair.Key);
        }
    for (auto Id : Removed)
        Furniture.Remove(Id);
    ReleaseUnusedGeneratedMaterials();
}
AYFurnitureActor *AYSceneProjection::Find(const FGuid &Id) const
{
    auto *A = Furniture.Find(Id);
    return A ? A->Get() : nullptr;
}
void AYSceneProjection::PreviewPose(const Yohaku::FItem &I)
{
    if (auto *A = Find(I.Id))
        A->SetPose(I);
}
void AYSceneProjection::ShowGhost(const Yohaku::FItem &I, const Yohaku::FAsset *Pending)
{
    const auto *A = Pending ? Pending : CurrentAssets.FindByPredicate([&](const auto &V) { return V.Id == I.AssetId; });
    if (!A)
        return;
    if (!Ghost)
    {
        Ghost = GetWorld()->SpawnActor<AYFurnitureActor>();
        Ghost->PickBounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    if (Ghost->AssetId != I.AssetId)
    {
        if (A->Id.StartsWith(TEXT("text-"))) Ghost->BuildTextFurniture(*A);
        else if (A->bGeneratedStudy)
        {
            if (!Ghost->BuildGenerated(*A, GeneratedMaterial(*A)))
            {
                Ghost->SetActorHiddenInGame(true);
                RenderError = TEXT("生成試作の形状が欠損または変更されています。");
                return;
            }
        }
        else
            Ghost->Build(DefinitionForAsset(I.AssetId));
    }
    Ghost->SetPose(I);
    Ghost->SetActorHiddenInGame(false);
    Ghost->SetSelected(true);
}
void AYSceneProjection::HideGhost()
{
    if (Ghost)
    {
        Ghost->Destroy();
        Ghost = nullptr;
    }
    ReleaseUnusedGeneratedMaterials();
}
void AYSceneProjection::SetDaylight(bool bOn, int32 Month, double Hour, double NorthDeg)
{
    UWorld *World = GetWorld();
    if (!World)
        return;
    if (!Sun)
    {
        // Created once: sun, physical sky (also the background seen through windows) and its captured sky light.
        Sun = World->SpawnActor<ADirectionalLight>();
        Atmosphere = World->SpawnActor<ASkyAtmosphere>();
        Sky = World->SpawnActor<ASkyLight>();
        if (!Sun || !Atmosphere || !Sky)
            return;
        auto *SunLight = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
        SunLight->SetMobility(EComponentMobility::Movable);
        SunLight->SetAtmosphereSunLight(true);
        SunLight->SetDynamicShadowCascades(3);
        auto *SkyLight = Sky->GetLightComponent();
        SkyLight->SetMobility(EComponentMobility::Movable);
        SkyLight->bRealTimeCapture = true;
        SkyLight->SetLowerHemisphereColor(FLinearColor(.02f, .02f, .02f));
    }
    const auto Position = Yohaku::SunPosition(Month, Hour, NorthDeg);
    const bool Shine = bOn && Position.bAboveHorizon;
    auto *SunLight = Cast<UDirectionalLightComponent>(Sun->GetLightComponent());
    // Light travels from the sun toward the room.
    Sun->SetActorRotation((-Position.ToSun).Rotation());
    // The view uses a fixed manual exposure tuned for room lamps (a few thousand lumens), so daylight is scaled to
    // read as clearly brighter than lamps without washing the room out; low sun is dimmer and warmer.
    const double Height = FMath::Clamp(Position.ElevationDeg / 40.0, 0., 1.);
    float Lux = SunLux, SkyScale = SkyIntensity; // tuning overrides for the visual checks
    FParse::Value(FCommandLine::Get(), TEXT("YohakuSunLux="), Lux);
    FParse::Value(FCommandLine::Get(), TEXT("YohakuSkyIntensity="), SkyScale);
    SunLight->SetIntensity(Shine ? Lux * (.25 + .75 * Height) : 0.f);
    SunLight->SetUseTemperature(true);
    SunLight->SetTemperature(FMath::Lerp(3200.f, 5600.f, float(Height)));
    bSunShines = Shine; // drawn only in walk view (SetFirstPerson)
    Sky->GetLightComponent()->SetIntensity(bOn ? SkyScale * (Position.bAboveHorizon ? 1.f : .05f) : 0.f);

    Sky->GetLightComponent()->RecaptureSky();

    bDaylight = bOn;
    bSunUp = bOn && Position.bAboveHorizon;
    SetFirstPerson(bFirstPerson);
}
void AYSceneProjection::SetFirstPerson(bool Walking)
{
    if (bFirstPerson != Walking)
    {
        for (const auto &L : CachedLights)
        {
            const bool Lit = !Walking || L.bOn;
            if (const auto *Actor = CustomLightActors.Find(L.Id))
                (*Actor)->GetLightComponent()->SetVisibility(Lit);
            if (const auto *Diffuser = LightDiffusers.Find(L.Id))
                (*Diffuser)->SetMaterial(0, LoadFinishMaterial(DiffuserMaterial(Lit)));
        }
    }
    bFirstPerson = Walking;
    for (auto Mesh : CeilingMeshes) if (Mesh) Mesh->SetVisibility(Walking);
    for (auto Light : WorkLights) if (Light) Light->GetLightComponent()->SetVisibility(!(Walking || !bWorkLightEnabled));
    // Daylight is shown in walk view only. In the cut-away edit views it lit rooms evenly from an unidentified path
    // (measured: same brightness with sun and sky at zero), so the edit views keep lamps and the working light.
    if (Sun) Sun->GetLightComponent()->SetVisibility(Walking && bSunShines);
    if (Sky) Sky->GetLightComponent()->SetVisibility(Walking && bDaylight);
    if (Atmosphere) Atmosphere->SetActorHiddenInGame(!(Walking && bDaylight));
}
void AYSceneProjection::Cutaway(const FVector &C)
{
    for (auto Pair : CutawayWalls)
    {
        const auto *W = CachedWalls.FindByPredicate([&](const auto &V) { return V.Id == Pair.Value; });
        if (!W)
            continue;
        auto T = (W->B - W->A).GetSafeNormal();
        bool Visible =
            bFirstPerson || !W->RoomId.IsValid() || FVector2D::DotProduct(FVector2D(C.X * 10, C.Y * 10) - W->A, {-T.Y, T.X}) >= 0;
        const_cast<UPrimitiveComponent *>(Pair.Key)->SetVisibility(Visible);
        const_cast<UPrimitiveComponent *>(Pair.Key)->SetCollisionResponseToChannel(ECC_Visibility,
                                                                                   Visible ? ECR_Block : ECR_Ignore);
    }
}
FGuid AYSceneProjection::PickWall(const UPrimitiveComponent *C) const { return PickFrom(WallPicks, C); }
FGuid AYSceneProjection::PickRoom(const UPrimitiveComponent *C) const { return PickFrom(RoomPicks, C); }

FGuid AYSceneProjection::PickColumn(const UPrimitiveComponent *C) const { return PickFrom(ColumnPicks, C); }
FGuid AYSceneProjection::PickLight(const UPrimitiveComponent *C) const { return PickFrom(LightPicks, C); }

void AYSceneProjection::PreviewColumn(const Yohaku::FColumn &C)
{
    if (!ColumnMeshes.Contains(C.Id))
    {
        auto *Mesh = Cube({C.X / 10, C.Z / 10, C.Height / 20}, {C.Width / 10, C.Depth / 10, C.Height / 10},
                          -FMath::RadiansToDegrees(C.Yaw), TEXT(""), {}, {});
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetMaterial(0, Finish(false, C.Finish));
        ColumnMeshes.Add(C.Id, Mesh);
        bTransientArchitecture = true;
    }
    if (auto *M = ColumnMeshes.Find(C.Id))
    {
        (*M)->SetRelativeLocation({C.X / 10, C.Z / 10, C.Height / 20});
        (*M)->SetRelativeRotation(FRotator(0, -FMath::RadiansToDegrees(C.Yaw), 0));
    }
}
bool AYSceneProjection::LightState(const FGuid &Id, FVector &Location, float &Kelvin) const
{
    const auto *Fixture = LightFixtures.Find(Id);
    if (!Fixture || !*Fixture) return false;
    Location = (*Fixture)->GetRelativeLocation();
    Kelvin = 0;
    if (const auto *Actor = CustomLightActors.Find(Id); Actor && *Actor) Kelvin = (*Actor)->GetLightComponent()->Temperature;
    return true;
}
void AYSceneProjection::PreviewLight(const Yohaku::FLight &L)
{
    const auto *Room = CachedRooms.FindByPredicate([&](const auto &R) { return R.Id == L.RoomId; });
    const double Ceiling = L.bCeiling && Room ? Room->Height : L.Height;
    const FVector Target(L.X / 10, L.Z / 10, L.bSwitch ? L.Height / 10
                    : !L.bCeiling ? L.Height / 10 + 3
                    : L.bPendant ? PendantTopMm(L, Ceiling) / 10 : Ceiling / 10);
    if (!LightFixtures.Contains(L.Id))
    {
        const FVector Size = L.bSwitch ? FVector(1, 7, 12) : FVector(12, 12, 3);
        auto *Mesh = Cube(Target, Size, 0,
                          kFinishChalk, {}, {});
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        LightFixtures.Add(L.Id, Mesh);
        bTransientArchitecture = true;
    }
    // Same placement as BuildArchitecture: a ceiling light keeps its fixture on the ceiling and points down.
    if (auto *A = CustomLightActors.Find(L.Id))
    {
        (*A)->SetActorLocation({L.X / 10, L.Z / 10, LightEmitMm(L, Ceiling) / 10});
        (*A)->SetActorRotation(FRotator(L.bCeiling ? -90. : L.Pitch, -FMath::RadiansToDegrees(L.Yaw), 0));
    }
    auto *Anchor = LightFixtures.FindChecked(L.Id).Get();
    const FVector Origin = Anchor->GetRelativeLocation();
    const double Yaw = FMath::RadiansToDegrees(L.Yaw);
    const double Turn = L.bSwitch ? FMath::FindDeltaAngleDegrees(Anchor->GetRelativeRotation().Yaw, Yaw) : 0.;
    if (Origin.Equals(Target, .001) && FMath::IsNearlyZero(Turn))
        return;
    for (const auto &Part : LightPicks)
        if (Part.Value == L.Id && Part.Key != Anchor)
        {
            auto *Mesh = const_cast<UPrimitiveComponent *>(Part.Key);
            Mesh->SetRelativeLocation(Target + (Mesh->GetRelativeLocation() - Origin).RotateAngleAxis(Turn, FVector::UpVector));
            if (L.bSwitch)
                Mesh->SetRelativeRotation(FRotator(0, Yaw, 0));
        }
    Anchor->SetRelativeLocation(Target);
    if (L.bSwitch)
        Anchor->SetRelativeRotation(FRotator(0, Yaw, 0));
}

FGuid AYSceneProjection::PickOpening(const UPrimitiveComponent *C) const { return PickFrom(OpeningPicks, C); }

UMaterialInterface *AYSceneProjection::GeneratedMaterial(const Yohaku::FAsset &A)
{
    if (A.BaseColorFile.IsEmpty())
        return nullptr;
    const FString Key = A.Id + TEXT(":") + A.ManifestHash;
    if (auto *Found = GeneratedMaterials.Find(Key))
        return Found->Get();
    auto *Parent = LoadObject<UMaterialInterface>(nullptr, A.DetailNormalFile.IsEmpty()?TEXT("/Game/Finishes/M_GeneratedPBR.M_GeneratedPBR"):TEXT("/Game/Finishes/M_GeneratedPBR_Detail.M_GeneratedPBR_Detail"));
    if (!Parent)
    {
        RenderError = TEXT("家具の描画素材が準備できていません");
        return nullptr;
    }
    auto *Material = UMaterialInstanceDynamic::Create(Parent, this);
    // Read, verify and decode every map of this material in parallel, then create the textures on the game thread
    // in the original order (ADR-041). Results and error messages are the same as the former sequential loads.
    struct FMap { FString Role, File; const TCHAR *Parameter; bool SRGB; const FString *Digest; Yohaku::FDecodedTexture Decoded; FString Error; bool Ok = false; };
    TArray<FMap> Maps;
    const TCHAR *Roles[] = {TEXT("baseColor"), TEXT("normal"), TEXT("roughness"), TEXT("metallic")};
    const FString Files[] = {A.BaseColorFile, A.NormalFile, A.RoughnessFile, A.MetallicFile};
    const TCHAR *Parameters[] = {TEXT("BaseColorTexture"), TEXT("NormalTexture"), TEXT("RoughnessTexture"), TEXT("MetallicTexture")};
    for (int32 I = 0; I < 4; ++I) Maps.Add({Roles[I], Files[I], Parameters[I], I == 0, A.TextureHashes.Find(Roles[I])});
    const int32 BaseMaps = Maps.Num();
    if (!A.DetailNormalFile.IsEmpty())
    {
        const TCHAR *Roles2[] = {TEXT("detailNormal"), TEXT("detailRoughness"), TEXT("detailMask")};
        const FString Files2[] = {A.DetailNormalFile, A.DetailRoughnessFile, A.DetailMaskFile};
        const TCHAR *Params[] = {TEXT("DetailNormalTexture"), TEXT("DetailRoughnessTexture"), TEXT("DetailMaskTexture")};
        for (int32 I = 0; I < 3; ++I) Maps.Add({Roles2[I], Files2[I], Params[I], false, A.TextureHashes.Find(Roles2[I])});
    }
    Yohaku::EnsureTextureDecoderLoaded();
    ParallelFor(Maps.Num(), [&](int32 Index) {
        auto &Map = Maps[Index];
        const bool CollapseUniform = Map.Role == TEXT("roughness") || Map.Role == TEXT("metallic");
        if (Map.Digest)
            Map.Ok = Yohaku::DecodeLocalTexture(Map.File, Map.SRGB, 2048, Map.Error, true, *Map.Digest, 0,
                                               Map.Decoded, CollapseUniform);
    });
    for (int32 Index = 0; Index < Maps.Num(); ++Index)
    {
        auto &Map = Maps[Index];
        if (!Map.Digest)
        {
            RenderError = Index < BaseMaps ? TEXT("家具素材の参照が不正です") : TEXT("詳細素材の参照が不正です");
            return nullptr;
        }
        UTexture2D *Texture = Map.Ok ? Yohaku::CreateDecodedTexture(MoveTemp(Map.Decoded)) : nullptr;
        if (!Texture)
        {
            RenderError = Map.Ok ? TEXT("画像を読み込めません。家具は置き換えていません。") : Map.Error;
            return nullptr;
        }
        Material->SetTextureParameterValue(Map.Parameter, Texture);
    }
    if (!A.DetailNormalFile.IsEmpty())
    {
        Material->SetScalarParameterValue(TEXT("DetailTiling"),A.DetailTiling);
        Material->SetScalarParameterValue(TEXT("DetailNormalStrength"),A.DetailNormalStrength);
        Material->SetScalarParameterValue(TEXT("DetailRoughnessStrength"),A.DetailRoughnessStrength);
    }
    GeneratedMaterials.Add(Key, Material);
    return Material;
}
void AYSceneProjection::ReleaseUnusedGeneratedMaterials()
{
    TSet<FString> Active;
    for (const auto &Pair : Furniture)
        if (Pair.Value)
            Active.Add(Pair.Value->AssetId);
    if (Ghost)
        Active.Add(Ghost->AssetId);
    for (auto It = GeneratedMaterials.CreateIterator(); It; ++It)
    {
        const bool Used = CurrentAssets.ContainsByPredicate(
            [&](const auto &A) { return Active.Contains(A.Id) && It.Key() == A.Id + TEXT(":") + A.ManifestHash; });
        if (!Used)
            It.RemoveCurrent();
    }
}

FGuid AYSceneProjection::PickFloor(const UPrimitiveComponent *C) const { return PickFrom(FloorPicks, C); }

UFurnitureDefinition *AYSceneProjection::DefinitionForAsset(const FString &Id)
{
    struct FEntry
    {
        FString Id;
        const TCHAR *Path;
        UFurnitureDefinition **Slot;
    };
    static const TArray<FEntry> Entries = {
        {TEXT("study-psf-v4-brown"), TEXT("/Game/Catalog/PSFV4Brown.PSFV4Brown"), nullptr},
        {TEXT("study-psf-v4-blue-gray"), TEXT("/Game/Catalog/PSFV4BlueGray.PSFV4BlueGray"), nullptr},
        {Yohaku::VariantId(Yohaku::EVariant::Brown), TEXT("/Game/Catalog/PSFBrown.PSFBrown"), nullptr},
        {Yohaku::VariantId(Yohaku::EVariant::BlueGray), TEXT("/Game/Catalog/PSFBlueGray.PSFBlueGray"), nullptr},
    };
    // Slots are bound on first use (member pointers cannot be in the static table above).
    static TObjectPtr<UFurnitureDefinition> AYSceneProjection::*MemberSlots[] = {&AYSceneProjection::BrownV4, &AYSceneProjection::BlueGrayV4,
                                                                     &AYSceneProjection::Brown, &AYSceneProjection::BlueGray};
    for (int32 I = 0; I < Entries.Num(); ++I)
    {
        if (Id != Entries[I].Id)
            continue;
        TObjectPtr<UFurnitureDefinition> &Slot = this->*MemberSlots[I];
        if (!Slot)
            Slot = LoadObject<UFurnitureDefinition>(nullptr, Entries[I].Path);
        return Slot;
    }
    return nullptr;
}

void AYSceneProjection::PoseDoor(const FDoorLeaf &Leaf, float Amount)
{
    if (!Leaf.Mesh.IsValid())
        return;
    const float A = FMath::Clamp(Amount, 0.f, 1.f);
    const double Yaw = Leaf.ClosedYaw + (Leaf.bSlide ? 0. : Leaf.OpenSign * 90. * A);
    const double R = FMath::DegreesToRadians(Yaw);
    const FVector2D Along(FMath::Cos(R), FMath::Sin(R)), Across(-Along.Y, Along.X);
    const FVector2D Origin = Leaf.Hinge + (Leaf.bSlide ? Leaf.SlideDir * Leaf.Travel * A : FVector2D::ZeroVector);
    const auto Center = Origin + Along * Leaf.Width / 2 + Across * Leaf.Face;
    Leaf.Mesh->SetRelativeLocationAndRotation(FVector(Center.X / 10, Center.Y / 10, Leaf.Height / 20),
                                              FRotator(0, Yaw, 0));
    for (const auto &Part : Leaf.Hardware)
        if (Part.Key.IsValid())
        {
            const FVector2D P = Origin + Along * Part.Value.X + Across * (Leaf.Face + Part.Value.Y);
            Part.Key->SetRelativeLocationAndRotation(FVector(P.X / 10, P.Y / 10, Part.Value.Z / 10), FRotator(0, Yaw, 0));
        }
}
bool AYSceneProjection::IsDoor(const FGuid &Id) const
{
    return DoorLeaves.Contains(Id);
}
bool AYSceneProjection::IsDoorOpen(const FGuid &Id) const
{
    return !DoorsClosedByUser.Contains(Id);
}
void AYSceneProjection::TickDoors(float Dt)
{
    for (const auto &Pair : DoorLeaves)
    {
        float &Amount = DoorOpenAmount.FindOrAdd(Pair.Key, 1.f);
        const float Target = DoorsClosedByUser.Contains(Pair.Key) ? 0.f : 1.f;
        if (Amount == Target)
            continue;
        // About 0.6 s for a full swing, eased near the ends.
        const float Step = FMath::Clamp(Dt, 0.f, .1f) / .6f;
        Amount = Amount < Target ? FMath::Min(Target, Amount + Step) : FMath::Max(Target, Amount - Step);
        PoseDoor(Pair.Value, FMath::InterpEaseInOut(0.f, 1.f, Amount, 2.f));
    }
}
TSet<FGuid> AYSceneProjection::ClosedDoors() const
{
    return DoorsClosedByUser;
}
void AYSceneProjection::SetBuildGrid(bool Visible)
{
    bBuildGridVisible = Visible;
    if (BuildGridMesh)
        BuildGridMesh->SetVisibility(Visible);
}
