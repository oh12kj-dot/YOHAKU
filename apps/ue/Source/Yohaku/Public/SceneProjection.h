#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SceneDocument.h"
#include "SceneProjection.generated.h"
class UFurnitureDefinition;
class UBoxComponent;
class UMeshComponent;
class UPrimitiveComponent;
class UStaticMeshComponent;
class ALight;
class UMaterialInterface;
class UMaterialInstanceDynamic;
UCLASS() class YOHAKU_API AYFurnitureActor : public AActor
{
    GENERATED_BODY()
  public:
    AYFurnitureActor();
    void Build(UFurnitureDefinition *);
    void BuildTextFurniture(const Yohaku::FAsset &);
    bool BuildGenerated(const Yohaku::FAsset &, UMaterialInterface *Material = nullptr);
    void SetPose(const Yohaku::FItem &);
    void SetSelected(bool);
    FGuid InstanceId;
    FString AssetId;
    UPROPERTY() TObjectPtr<UBoxComponent> PickBounds;
    UPROPERTY() TArray<TObjectPtr<UMeshComponent>> Parts;
};
UCLASS() class YOHAKU_API AYSceneProjection : public AActor
{
    GENERATED_BODY()
  public:
    AYSceneProjection();
    void Reconcile(const Yohaku::FScene &, const FGuid &);
    void PreviewPose(const Yohaku::FItem &);
    void ShowGhost(const Yohaku::FItem &, const Yohaku::FAsset *Pending = nullptr);
    void HideGhost();
    void SetBuildGrid(bool);
    void Cutaway(const FVector &);
    void SetFirstPerson(bool);
    const TArray<TObjectPtr<ALight>> &WorkingLights() const { return WorkLights; }
    // Daylight: sun and sky for a month and solar time; NorthDeg is where north lies on the plan (clockwise from up).
    void SetDaylight(bool bOn, int32 Month, double Hour, double NorthDeg);
    bool bDaylight = false, bSunUp = false, bSunShines = false;
    UPROPERTY() TObjectPtr<class ADirectionalLight> Sun;
    UPROPERTY() TObjectPtr<class ASkyAtmosphere> Atmosphere;
    UPROPERTY() TObjectPtr<class ASkyLight> Sky;
    static constexpr float SunLux = 1500.f;
    static constexpr float SkyIntensity = 10.f;
    // Working light for rooms without lights (edit views only). Off shows only the real lighting everywhere.
    bool bWorkLightEnabled = true;
    bool bFirstPerson = false;
    UPROPERTY() TArray<TObjectPtr<UMeshComponent>> CeilingMeshes;
    AYFurnitureActor *Find(const FGuid &) const;
    bool ResolveBuiltin(const FString &, const FString &, Yohaku::FAsset &, FString &);
    FGuid PickWall(const UPrimitiveComponent *) const;
    FGuid PickFloor(const UPrimitiveComponent *) const;
    FGuid PickRoom(const UPrimitiveComponent *) const;
    FGuid PickColumn(const UPrimitiveComponent *) const;
    FGuid PickLight(const UPrimitiveComponent *) const;
    FGuid PickOpening(const UPrimitiveComponent *) const;
    void PreviewColumn(const Yohaku::FColumn &);
    // Interactive doors: FOpening::Closed in the saved layout decides which way each leaf animates.
    bool IsDoor(const FGuid &) const;
    bool IsDoorOpen(const FGuid &) const;
    void TickDoors(float Dt);
    TSet<FGuid> ClosedDoors() const;
    void PreviewLight(const Yohaku::FLight &);
    // Where the fixture of a light stands in the 3D view (cm) and the colour temperature its light shines with; false when it has none.
    bool LightState(const FGuid &Id, FVector &Location, float &Kelvin) const;
    FString RenderError;
    UPROPERTY() TMap<FGuid, TObjectPtr<AYFurnitureActor>> Furniture;
    UPROPERTY() TObjectPtr<AYFurnitureActor> Ghost;
    UFurnitureDefinition *DefinitionForAsset(const FString &);
    UPROPERTY() TObjectPtr<UFurnitureDefinition> BrownV4;
    UPROPERTY() TObjectPtr<UFurnitureDefinition> BlueGrayV4;
    UPROPERTY() TObjectPtr<UFurnitureDefinition> Brown;
    UPROPERTY() TObjectPtr<UFurnitureDefinition> BlueGray;

  private:
    UPROPERTY() TObjectPtr<UMeshComponent> BuildGridMesh;
    bool bBuildGridVisible = false;
    bool bTransientArchitecture = false;
    void BuildArchitecture(const Yohaku::FScene &);
    // BuildArchitecture sections (split from one 581-line body; pure relocation).
    void BuildFloors(const Yohaku::FScene &);
    void BuildWalls(const Yohaku::FScene &);
    void BuildOpenings(const Yohaku::FScene &);
    void BuildRoomLights(const Yohaku::FScene &);
    void BuildColumns(const Yohaku::FScene &);
    void BuildLightFixtures(const Yohaku::FScene &);
    void BuildGrid(const Yohaku::FScene &);
    UStaticMeshComponent *Cube(const FVector &, const FVector &, double, const FString &, FGuid, FGuid);
    UPROPERTY() TArray<TObjectPtr<UMeshComponent>> Architecture;
    UPROPERTY() TArray<TObjectPtr<ALight>> RoomLights;
    // Dim working light of rooms whose room-wide light is off: shown in the edit views, hidden while walking.
    UPROPERTY() TArray<TObjectPtr<ALight>> WorkLights;
    static constexpr double WorkLightLumens = 4000;
    UPROPERTY() TMap<FGuid, TObjectPtr<UMeshComponent>> ColumnMeshes;
    UPROPERTY() TMap<FGuid, TObjectPtr<UMeshComponent>> LightFixtures;
    UPROPERTY() TMap<FGuid, TObjectPtr<UMeshComponent>> LightDiffusers;
    UPROPERTY() TMap<FGuid, TObjectPtr<ALight>> CustomLightActors;
    UPROPERTY() TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> GeneratedMaterials;
    UMaterialInterface *GeneratedMaterial(const Yohaku::FAsset &);
    void ReleaseUnusedGeneratedMaterials();
    TMap<const UPrimitiveComponent *, FGuid> WallPicks, RoomPicks, FloorPicks, ColumnPicks, LightPicks;
    TMap<const UPrimitiveComponent *, FGuid> OpeningPicks;
    FGuid BuildingOpening;
    TArray<Yohaku::FScene::FStrokeWall> CachedStrokes;
    TArray<Yohaku::FScene::FFloorCell> CachedCells;
    TArray<Yohaku::FRoom> CachedRooms;
    TArray<Yohaku::FOpening> CachedOpenings;
    TArray<Yohaku::FColumn> CachedColumns;
    TArray<Yohaku::FLight> CachedLights;
    TArray<Yohaku::FWallSegment> CachedWalls;
    TMap<const UPrimitiveComponent *, FGuid> CutawayWalls;
    struct FDoorLeaf
    {
        TWeakObjectPtr<UStaticMeshComponent> Mesh;
        FVector2D Hinge;
        double ClosedYaw = 0, OpenSign = 1, Width = 0, Height = 0;
        // Sliding panels keep their yaw and move along SlideDir by Travel * amount; Face shifts the panel off the wall line.
        bool bSlide = false;
        FVector2D SlideDir = FVector2D::ZeroVector;
        double Travel = 0, Face = 0;
        // Lever handles: positions in the leaf's own frame (mm: X from the hinge, Y across, Z up), posed with the leaf.
        TArray<TPair<TWeakObjectPtr<UStaticMeshComponent>, FVector>> Hardware;
    };
    TMap<FGuid, FDoorLeaf> DoorLeaves;
    TMap<FGuid, float> DoorOpenAmount;
    TSet<FGuid> DoorsClosedByUser;
    void PoseDoor(const FDoorLeaf &, float Amount);
    TArray<Yohaku::FAsset> CurrentAssets;
};
