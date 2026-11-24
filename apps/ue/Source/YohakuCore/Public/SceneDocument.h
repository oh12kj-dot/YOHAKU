#pragma once
#include "CoreMinimal.h"
namespace Yohaku
{
enum class ESurface : uint8
{
    Floor,
    North,
    South,
    East,
    West
};
enum class EVariant : uint8
{
    Brown,
    BlueGray
};
enum class EOpeningKind : uint8
{
    Door,
    Window
};
enum class EWindowType : uint8
{
    Generic, SlidingFullHeight, SlidingWaist, Fixed, Casement
};
YOHAKUCORE_API FString WindowTypeName(EWindowType Type);
YOHAKUCORE_API FString WindowTypeKey(EWindowType Type);
// Door styles. Closet doors (double, 観音開き) are fixed: they never open and cannot be walked through.
enum class EDoorType : uint8
{
    Hinged, Sliding, Closet, Entrance
};
YOHAKUCORE_API FString DoorTypeName(EDoorType Type);
// Shape of a pendant light: an open cone or dome shade over a bulb, a large glowing globe, or a fabric drum.
enum class EPendantStyle : uint8
{
    Cone, Dome, Globe, Drum
};
YOHAKUCORE_API FString PendantStyleName(EPendantStyle Style);
YOHAKUCORE_API FString PendantStyleKey(EPendantStyle Style);
YOHAKUCORE_API FString DoorTypeKey(EDoorType Type);
struct FWall
{
    FGuid Id = FGuid::NewGuid();
    int32 Finish = 0;
    bool bBuilt = true;
    bool operator==(const FWall &B) const
    {
        return Id == B.Id && Finish == B.Finish && bBuilt == B.bBuilt;
    }
};
struct YOHAKUCORE_API FRoom
{
    FGuid Id;
    FString Name;
    TArray<FVector2D> Polygon;
    TArray<FWall> Walls;
    double Height = 2600;
    int32 FloorFinish = 0;
    double LightIntensity = 16000, LightTemperature = 5500;
    // Room-wide (hidden) light. Off by default: a room is dark until lights are placed in it.
    bool bRoomLight = false;
    FVector2D Min() const;
    FVector2D Max() const;
    double Width() const
    {
        return Max().X - Min().X;
    }
    double Depth() const
    {
        return Max().Y - Min().Y;
    }
    bool operator==(const FRoom &B) const
    {
        return Id == B.Id && Name == B.Name && Polygon == B.Polygon && Walls == B.Walls && Height == B.Height &&
               FloorFinish == B.FloorFinish && LightIntensity == B.LightIntensity &&
               LightTemperature == B.LightTemperature && bRoomLight == B.bRoomLight;
    }
    static FRoom Rectangle(double X, double Z, double W, double D, const FString &Name);
};
struct FOpening
{
    FGuid Id = FGuid::NewGuid(), WallId, OtherWallId;
    EOpeningKind Kind = EOpeningKind::Door;
    EWindowType WindowType = EWindowType::Generic;
    EDoorType DoorType = EDoorType::Hinged; // doors only; windows keep Hinged
    double Offset = 500, Width = 800, Height = 2000, Sill = 0;
    bool HingeAtEnd = false, SwingInward = true;
    // Door shut in the saved layout (view/walk state, kept with the scene). Windows ignore it.
    bool Closed = false, bPositionLocked = false;
    bool operator==(const FOpening &B) const
    {
        return Id == B.Id && WallId == B.WallId && OtherWallId == B.OtherWallId && Kind == B.Kind && WindowType == B.WindowType &&
               DoorType == B.DoorType &&
               Offset == B.Offset && Width == B.Width && Height == B.Height && Sill == B.Sill &&
               HingeAtEnd == B.HingeAtEnd && SwingInward == B.SwingInward && Closed == B.Closed &&
               bPositionLocked == B.bPositionLocked;
    }
};
YOHAKUCORE_API FOpening WindowDefaults(EWindowType Type);
YOHAKUCORE_API FOpening DoorDefaults(EDoorType Type);
// A door the user can open and close (everything but closet doors).
inline bool IsOpenableDoor(const FOpening &O)
{
    return O.Kind == EOpeningKind::Door && O.DoorType != EDoorType::Closet;
}
struct FCollisionBox
{
    FVector Center = FVector::ZeroVector, Size = FVector::ZeroVector;
    bool operator==(const FCollisionBox &B) const
    {
        return Center == B.Center && Size == B.Size;
    }
};
struct FTextPart
{
    FString Shape, Material, Role;
    FRotator Rotation = FRotator::ZeroRotator;
    FVector LocalRenderSize = FVector::ZeroVector;
};
struct FAsset
{
    FString Id, ManifestHash, MeshHash, MeshFile, ImageFile, Name, SourceUrl, DimensionStatus, MaterialStatus;
    FString BaseColorFile, NormalFile, RoughnessFile, MetallicFile, QualityFile;
    FString DetailNormalFile, DetailRoughnessFile, DetailMaskFile;
    double DetailTiling = 1, DetailNormalStrength = 0, DetailRoughnessStrength = 0;
    FString QualitySummary;
    // Transient library metadata; immutable manifest and scene references are unchanged.
    FString ProductId, ProductName, VariantId, VariantName, GeneratedAt, GeneratorName;
    FString ImageHash;
    TMap<FString, FString> TextureHashes;
    FVector Size = FVector(1500, 870, 820);
    TArray<FCollisionBox> Parts;
    TArray<FTextPart> TextParts;
    bool bGeneratedStudy = false;
    bool operator==(const FAsset &B) const
    {
        return Id == B.Id && ManifestHash == B.ManifestHash;
    }
};
using FAssetResolver = TFunction<bool(const FString &, const FString &, FAsset &, FString &)>;
struct FItem
{
    FGuid Id = FGuid::NewGuid(), RoomId = FGuid(0, 0, 0, 1);
    FString AssetId = TEXT("study-psf-v3-brown");
    double X = 2000, Z = 2000, Yaw = 0, BaseHeight = 0;
    bool bPositionLocked = false;
    int32 PriceYen = -1; // -1 means unpriced; zero is an explicitly entered price.
    bool operator==(const FItem &B) const
    {
        return Id == B.Id && RoomId == B.RoomId && AssetId == B.AssetId && X == B.X && Z == B.Z && Yaw == B.Yaw && BaseHeight == B.BaseHeight &&
               PriceYen == B.PriceYen && bPositionLocked == B.bPositionLocked;
    }
};
struct FColumn
{
    FGuid Id = FGuid::NewGuid(), RoomId = FGuid(0, 0, 0, 1);
    double X = 2000, Z = 2000, Width = 300, Depth = 300, Height = 2600, Yaw = 0;
    int32 Finish = 0;
    bool operator==(const FColumn &B) const
    {
        return Id == B.Id && RoomId == B.RoomId && X == B.X && Z == B.Z && Width == B.Width && Depth == B.Depth &&
               Height == B.Height && Yaw == B.Yaw && Finish == B.Finish;
    }
};
struct FLight
{
    FGuid Id = FGuid::NewGuid(), RoomId = FGuid(0, 0, 0, 1);
    double X = 2000, Z = 2000, Height = 2400, Yaw = 0, Pitch = -90, Intensity = 1500, Temperature = 3500;
    bool bArea = true;
    // Ceiling light: a round fixture on the ceiling that glows and lights the room below; bPendant hangs a shade
    // on a cord instead (PendantDrop mm below the ceiling). bOn switches any light.
    bool bCeiling = false, bPendant = false, bOn = true;
    EPendantStyle PendantStyle = EPendantStyle::Cone; // pendants only
    // Fixture diameter (mm); 0 keeps the standard size of the fixture (StandardLightDiameter).
    double Diameter = 0;
    // A wall switch, not a light: a plate on the wall (Yaw faces the room, Height = plate centre) that switches
    // every light of its room together. bOn mirrors the state it last set.
    bool bSwitch = false;
    static constexpr double PendantDrop = 700;
    static constexpr double SwitchHeight = 1200;
    bool operator==(const FLight &B) const
    {
        return Id == B.Id && RoomId == B.RoomId && X == B.X && Z == B.Z && Height == B.Height && Yaw == B.Yaw &&
               Pitch == B.Pitch && Intensity == B.Intensity && Temperature == B.Temperature && bArea == B.bArea &&
               bCeiling == B.bCeiling && bPendant == B.bPendant && bOn == B.bOn && PendantStyle == B.PendantStyle &&
               Diameter == B.Diameter && bSwitch == B.bSwitch;
    }
};
// Standard fixture diameter (mm) of a light: the size it is drawn at when Diameter is 0.
inline double StandardLightDiameter(const FLight &L)
{
    if (!L.bCeiling) return 120;
    if (!L.bPendant) return 560;
    switch (L.PendantStyle)
    {
    case EPendantStyle::Dome: return 420;
    case EPendantStyle::Globe: return 400;
    case EPendantStyle::Drum: return 440;
    default: return 396;
    }
}
inline double LightDiameter(const FLight &L) { return L.Diameter > 0 ? L.Diameter : StandardLightDiameter(L); }
inline double LightDiameterScale(const FLight &L) { return LightDiameter(L) / StandardLightDiameter(L); }
// Allowed fixture diameters (mm).
constexpr double MinLightDiameter = 50, MaxLightDiameter = 1500;
struct YOHAKUCORE_API FScene
{
    FScene();
    TArray<FRoom> Rooms;
    TArray<FOpening> Openings;
    TArray<FAsset> Assets;
    TArray<FItem> Items;
    TArray<FColumn> Columns;
    TArray<FLight> Lights;
    struct FStrokeWall
    {
        FGuid Id = FGuid::NewGuid();
        FVector2D A, B;
        double Height = 2600;
        int32 Finish = 0;
        bool operator==(const FStrokeWall &V) const
        {
            return Id == V.Id && A == V.A && B == V.B && Height == V.Height && Finish == V.Finish;
        }
    };
    struct FFloorCell
    {
        FGuid RoomId;
        int32 X = 0, Z = 0, Finish = 0;
        bool operator==(const FFloorCell &V) const
        {
            return RoomId == V.RoomId && X == V.X && Z == V.Z && Finish == V.Finish;
        }
    };
    TArray<FStrokeWall> StrokeWalls;
    TArray<FFloorCell> FloorCells;
    const FRoom *Room(const FGuid &Id) const;
    const FAsset *Asset(const FString &Id) const;
    bool UsesAsset(const FString &Id) const;
    bool operator==(const FScene &B) const
    {
        return Rooms == B.Rooms && Openings == B.Openings && Assets == B.Assets && Items == B.Items &&
               Columns == B.Columns && Lights == B.Lights && StrokeWalls == B.StrokeWalls && FloorCells == B.FloorCells;
    }
};
enum class EEditType : uint8
{
    Room,
    Surface,
    Add,
    Move,
    Remove,
    Duplicate,
    Variant,
    AddRoom,
    SetPolygon,
    RemoveRoom,
    Opening,
    RemoveOpening,
    AddAsset,
    Replace,
    MoveWall,
    MoveVertex,
    Column,
    RemoveColumn,
    Light,
    RemoveLight,
    RoomLighting,
    DrawWall,
    EraseWall,
    PaintCells,
    PaintRoomWalls,
    MoveRoom,
    ToggleSwitch, // Target: a switch; every light of its room goes off if any is on, otherwise all go on
    MoveFurnitureSet,
    SetFurniturePrice,
    TogglePositionLock
};
struct FEdit
{
    EEditType Type = EEditType::Room;
    FItem Item;
    FRoom Room;
    FOpening Opening;
    FAsset Asset;
    FColumn Column;
    FLight Light;
    FGuid Target, RoomId = FGuid(0, 0, 0, 1), WallId, AnchorWallId;
    double Width = 5000, Depth = 4000, Height = 2600;
    FVector2D Delta = FVector2D::ZeroVector;
    ESurface Surface = ESurface::Floor;
    int32 Finish = 0;
    FScene::FStrokeWall StrokeWall;
    TArray<FIntPoint> Cells;
    TArray<FItem> FurniturePoses;
};
struct FWarning
{
    FGuid First, Second;
    FString Message;
};
struct FWallSegment
{
    FGuid Id, RoomId;
    FVector2D A, B;
    double Height;
    int32 Finish;
};
struct FWallPiece
{
    FWallSegment Wall;
    FVector2D A, B;
    double Bottom, Height;
};
struct FPassageResult
{
    bool bFound = false, bValid = false;
    double GridMm = 100;
    double MinimumWidthMm = 0;
    TArray<FVector2D> Path;
    FString Message;
};
YOHAKUCORE_API FString VariantId(EVariant);
YOHAKUCORE_API bool IsGeneratedModelFileId(const FString &Id);
YOHAKUCORE_API TArray<FVector2D> FloorCellPolygon(const FRoom &, int32 X, int32 Z);
YOHAKUCORE_API bool ApplyBuildEdit(const FScene &, const FEdit &, FScene &, FString &);
YOHAKUCORE_API bool BuiltinAsset(const FString &, const FString &, FAsset &, FString &);
YOHAKUCORE_API double Normalize(double);
YOHAKUCORE_API bool Validate(const FScene &, FString &);
YOHAKUCORE_API bool Apply(const FScene &, const FEdit &, FScene &, FString &);
YOHAKUCORE_API TArray<FWallSegment> Walls(const FScene &);
// First wall face hit by a ray (origin in mm, any direction length). Walls seen from outside their room are skipped
// unless bAllSides, matching the edit view's cutaway. At is the hit point on the wall line (mm).
YOHAKUCORE_API bool FirstWallOnRay(const TArray<FWallSegment> &Walls, const FVector &OriginMm, const FVector &Direction,
                                   bool bAllSides, FWallSegment &Out, FVector2D &At);
YOHAKUCORE_API TArray<FWallPiece> WallPieces(const FScene &);
YOHAKUCORE_API bool OpeningOnWall(const FScene &, const FOpening &, const FWallSegment &, double &Offset);
YOHAKUCORE_API bool PointInRoom(const FRoom &, const FVector2D &, bool Boundary = true);
YOHAKUCORE_API TArray<FVector2D> Footprint(const FItem &, const FAsset &);
YOHAKUCORE_API bool ContainsFootprint(const FRoom &, const TArray<FVector2D> &);
YOHAKUCORE_API TArray<FVector2D> ColumnFootprint(const FColumn &);
YOHAKUCORE_API TArray<FWarning> Warnings(const FScene &);
// Clear distance from a furniture footprint to the inner faces (wall line + 50mm) of its room's walls.
struct FWallGap
{
    FGuid WallId;
    FVector2D From, To, Normal; // From: footprint point, To: wall face point, Normal: room interior side
    double Gap = 0;             // mm; negative when the footprint overlaps the wall's thickness
};
// The nearest wall in each direction around the item (at most four), up to MaxGap.
YOHAKUCORE_API TArray<FWallGap> WallGaps(const FScene &, const FItem &, const FAsset &, double MaxGap = 3000);
// Pulls the item flush against up to two non-parallel walls whose gap at Probe is within Reach.
// Probe is the unsnapped pointer pose; Item is the grid-snapped pose that gets corrected.
YOHAKUCORE_API FItem SnapToWalls(const FScene &, const FItem &Item, const FItem &Probe, const FAsset &, double Reach = 80);
YOHAKUCORE_API FPassageResult Passage(const FScene &, FVector2D, FVector2D, double);
YOHAKUCORE_API FString Encode(const FScene &);
YOHAKUCORE_API bool Decode(const FString &, FScene &, FString &, const FAssetResolver &Resolver = {});
class YOHAKUCORE_API FDocument
{
  public:
    const FScene &Get() const
    {
        return Scene;
    }
    bool Commit(const FEdit &, FString &);
    bool Undo();
    bool Redo();
    bool CanUndo() const
    {
        return Past.Num() > 0;
    }
    bool CanRedo() const
    {
        return Future.Num() > 0;
    }
    int32 UndoCount() const
    {
        return Past.Num();
    }
    bool Dirty() const
    {
        return Encode(Scene) != SavedJson;
    }
    void MarkSaved()
    {
        SavedJson = Encode(Scene);
    }
    bool ReplaceLoaded(const FString &, FString &);
    bool ReadLayout(const FString &, FScene &, FString &) const;
    void ForgetDeletedAsset(const FString &Id);
    void SetAssetResolver(FAssetResolver);

  private:
    FScene Scene;
    TArray<FScene> Past, Future;
    FString SavedJson;
    FAssetResolver ResolveAsset;
};
} // namespace Yohaku
