#include "SceneDocument.h"
#include "SceneMath.h"
#include "FurnitureSupport.h"
#include "TextFurniture.h"
namespace Yohaku
{
namespace
{
// One traits table per classification enum: key, display name and defaults derive from
// it, so adding a value means adding one row (count asserted against the enum size).
struct FWindowTraits { EWindowType Type; const TCHAR *Key; const TCHAR *Name; double W, H, Sill; };
constexpr FWindowTraits WindowTraits[] = {
    {EWindowType::Generic, TEXT("generic"), TEXT("標準窓（従来）"), 800, 1200, 900},
    {EWindowType::SlidingFullHeight, TEXT("sliding-full-height"), TEXT("掃き出し引違い窓"), 1800, 2000, 0},
    {EWindowType::SlidingWaist, TEXT("sliding-waist"), TEXT("腰高引違い窓"), 1600, 1100, 900},
    {EWindowType::Fixed, TEXT("fixed"), TEXT("FIX窓"), 900, 1200, 900},
    {EWindowType::Casement, TEXT("casement"), TEXT("縦すべり出し窓"), 600, 900, 1200},
};
static_assert(UE_ARRAY_COUNT(WindowTraits) == 5, "WindowTraits must cover every EWindowType");
struct FDoorTraits { EDoorType Type; const TCHAR *Key; const TCHAR *Name; double W, H, Sill; };
constexpr FDoorTraits DoorTraits[] = {
    {EDoorType::Hinged, TEXT("hinged"), TEXT("開き戸"), 800, 2000, 0},
    {EDoorType::Sliding, TEXT("sliding"), TEXT("引き戸"), 800, 2000, 0},
    {EDoorType::Closet, TEXT("closet"), TEXT("クローゼット（観音開き）"), 1200, 2000, 0},
    {EDoorType::Entrance, TEXT("entrance"), TEXT("玄関ドア"), 900, 2200, 0},
};
static_assert(UE_ARRAY_COUNT(DoorTraits) == 4, "DoorTraits must cover every EDoorType");
struct FPendantTraits { EPendantStyle Style; const TCHAR *Key; const TCHAR *Name; double Diameter; double ShadeHeight; };
constexpr FPendantTraits PendantTraits[] = {
    {EPendantStyle::Cone, TEXT("cone"), TEXT("円錐シェード"), 396, 230},
    {EPendantStyle::Dome, TEXT("dome"), TEXT("ドームシェード"), 420, 170},
    {EPendantStyle::Globe, TEXT("globe"), TEXT("大きい丸型（傘なし）"), 400, 400},
    {EPendantStyle::Drum, TEXT("drum"), TEXT("ドラム（布シェード）"), 440, 250},
};
static_assert(UE_ARRAY_COUNT(PendantTraits) == 4, "PendantTraits must cover every EPendantStyle");
template <typename Traits, typename E> const Traits *FindTraits(const Traits *Table, int32 Count, E Value)
{
    for (int32 I = 0; I < Count; ++I)
        if (Table[I].Type == Value) return &Table[I];
    return &Table[0];
}
template <typename Traits> const Traits *FindTraitsByKey(const Traits *Table, int32 Count, const FString &Key)
{
    for (int32 I = 0; I < Count; ++I)
        if (Key == Table[I].Key) return &Table[I];
    return nullptr;
}
} // namespace

FString WindowTypeName(EWindowType Type) { return FindTraits(WindowTraits, UE_ARRAY_COUNT(WindowTraits), Type)->Name; }
FString WindowTypeKey(EWindowType Type) { return FindTraits(WindowTraits, UE_ARRAY_COUNT(WindowTraits), Type)->Key; }
bool WindowTypeFromKey(const FString &Key, EWindowType &Out)
{
    const auto *T = FindTraitsByKey(WindowTraits, UE_ARRAY_COUNT(WindowTraits), Key);
    if (!T) return false;
    Out = T->Type;
    return true;
}
FString DoorTypeName(EDoorType Type) { return FindTraits(DoorTraits, UE_ARRAY_COUNT(DoorTraits), Type)->Name; }
FString DoorTypeKey(EDoorType Type) { return FindTraits(DoorTraits, UE_ARRAY_COUNT(DoorTraits), Type)->Key; }
bool DoorTypeFromKey(const FString &Key, EDoorType &Out)
{
    const auto *T = FindTraitsByKey(DoorTraits, UE_ARRAY_COUNT(DoorTraits), Key);
    if (!T) return false;
    Out = T->Type;
    return true;
}
FString PendantStyleName(EPendantStyle Style)
{
    for (const auto &T : PendantTraits)
        if (T.Style == Style) return T.Name;
    return PendantTraits[0].Name;
}
FString PendantStyleKey(EPendantStyle Style)
{
    for (const auto &T : PendantTraits)
        if (T.Style == Style) return T.Key;
    return PendantTraits[0].Key;
}
bool PendantStyleFromKey(const FString &Key, EPendantStyle &Out)
{
    for (const auto &T : PendantTraits)
        if (Key == T.Key) { Out = T.Style; return true; }
    return false;
}
FOpening DoorDefaults(EDoorType Type)
{
    const auto *T = FindTraits(DoorTraits, UE_ARRAY_COUNT(DoorTraits), Type);
    FOpening O;
    O.Kind = EOpeningKind::Door;
    O.DoorType = Type;
    O.Width = T->W; O.Height = T->H; O.Sill = T->Sill;
    return O;
}
FOpening WindowDefaults(EWindowType Type)
{
    const auto *T = FindTraits(WindowTraits, UE_ARRAY_COUNT(WindowTraits), Type);
    FOpening O;
    O.Kind = EOpeningKind::Window;
    O.WindowType = Type;
    O.Width = T->W; O.Height = T->H; O.Sill = T->Sill;
    return O;
}
double PendantStyleDiameter(EPendantStyle Style)
{
    for (const auto &T : PendantTraits)
        if (T.Style == Style) return T.Diameter;
    return PendantTraits[0].Diameter;
}
double PendantStyleShadeHeight(EPendantStyle Style)
{
    for (const auto &T : PendantTraits)
        if (T.Style == Style) return T.ShadeHeight;
    return PendantTraits[0].ShadeHeight;
}

bool ValidateGeometry(const FScene &, FString &);
bool SplitSharedWalls(FScene &, FString &);
double Normalize(double V)
{
    return FMath::RoundToDouble(V * 1000.0) / 1000.0;
}

void NormalizeScene(FScene &Scene)
{
    for (auto &Room : Scene.Rooms)
    {
        Room.Height = Normalize(Room.Height);
        for (auto &P : Room.Polygon)
        {
            P.X = Normalize(P.X);
            P.Y = Normalize(P.Y);
        }
    }
    for (auto &C : Scene.Columns)
    {
        C.X = Normalize(C.X);
        C.Z = Normalize(C.Z);
        C.Width = Normalize(C.Width);
        C.Depth = Normalize(C.Depth);
        C.Height = Normalize(C.Height);
        C.Yaw = WrapPi(C.Yaw);
    }
    for (auto &L : Scene.Lights)
    {
        L.X = Normalize(L.X);
        L.Z = Normalize(L.Z);
        L.Height = Normalize(L.Height);
        L.Yaw = WrapPi(L.Yaw);
    }
    for (auto &O : Scene.Openings)
    {
        O.Offset = Normalize(O.Offset);
        O.Width = Normalize(O.Width);
        O.Height = Normalize(O.Height);
        O.Sill = Normalize(O.Sill);
    }
    for (auto &I : Scene.Items)
    {
        I.X = Normalize(I.X);
        I.Z = Normalize(I.Z);
        I.BaseHeight = Normalize(I.BaseHeight);
        I.Yaw = WrapPi(I.Yaw);
    }
}
static bool Range(double V, double L, double H)
{
    return FMath::IsFinite(V) && V >= L && V <= H;
}
static bool RemapWalls(const FScene &Scene, const FRoom &Old, FRoom &Room, FString &Error)
{
    const int32 Count = Room.Polygon.Num(), OldCount = Old.Polygon.Num();
    if (Count < 3 || OldCount != Old.Walls.Num())
        return false;
    if (Room.Polygon == Old.Polygon)
    {
        Room.Walls = Old.Walls;
        return true;
    }
    // An anchored cyclic correspondence preserves the meaning of changed edges, including moved corners.
    if (Count == OldCount)
    {
        int32 Offset = INDEX_NONE, Anchors = 0;
        bool Consistent = true;
        for (int32 I = 0; I < Count; ++I)
            for (int32 J = 0; J < OldCount; ++J)
                if (Room.Polygon[I].Equals(Old.Polygon[J], .001))
                {
                    const int32 Candidate = (I - J + Count) % Count;
                    if (Offset != INDEX_NONE && Candidate != Offset)
                        Consistent = false;
                    Offset = Candidate;
                    ++Anchors;
                }
        if (Consistent && Anchors >= 2)
        {
            Room.Walls.SetNum(Count);
            for (int32 I = 0; I < Count; ++I)
                Room.Walls[I] = Old.Walls[(I - Offset + Count) % Count];
            return true;
        }
    }
    Room.Walls.Reset();
    Room.Walls.SetNum(Count);
    TSet<int32> Matched;
    for (int32 I = 0; I < Count; ++I)
        for (int32 J = 0; J < OldCount; ++J)
            if (!Matched.Contains(J) && Room.Polygon[I].Equals(Old.Polygon[J], .001) &&
                Room.Polygon[(I + 1) % Count].Equals(Old.Polygon[(J + 1) % OldCount], .001))
            {
                Room.Walls[I] = Old.Walls[J];
                Matched.Add(J);
                break;
            }
    for (int32 I = 0; I < OldCount; ++I)
        if (!Matched.Contains(I))
        {
            const auto &Wall = Old.Walls[I];
            const bool HasOpening = Scene.Openings.ContainsByPredicate(
                [&](const auto &O) { return O.WallId == Wall.Id || O.OtherWallId == Wall.Id; });
            if (Wall.Finish != 0 || HasOpening)
            {
                Error = TEXT("塗った壁や開口の対応を特定できません。壁・角のドラッグで形を変えてください。");
                return false;
            }
        }
    return true;
}
FString VariantId(EVariant V)
{
    return V == EVariant::Brown ? TEXT("study-psf-v3-brown") : TEXT("study-psf-v3-blue-gray");
}
bool BuiltinAsset(const FString &Id, const FString &Hash, FAsset &A, FString &Error)
{
    if (Id.StartsWith(TEXT("text-"))) return ResolveTextFurniture(Id, Hash, A, Error);
    const bool V4 = Id == TEXT("study-psf-v4-brown") || Id == TEXT("study-psf-v4-blue-gray");
    const FString ExpectedHash = V4 ? TEXT("builtin-v4") : TEXT("builtin-v3");
    if ((!V4 && Id != VariantId(EVariant::Brown) && Id != VariantId(EVariant::BlueGray)) ||
        (!Hash.IsEmpty() && Hash != ExpectedHash))
    {
        Error = TEXT("未対応または内容が変わった家具版です");
        return false;
    }
    A = FAsset();
    A.Id = Id;
    A.ManifestHash = ExpectedHash;
    A.Name = V4 ? TEXT("PSF SOFA 2P / 写真参照 v4") : TEXT("PSF SOFA 2P / v3");
    A.SourceUrl = TEXT("https://flymee.jp/product/106294/");
    A.DimensionStatus = TEXT("single-source-unverified");
    A.MaterialStatus = TEXT("photo-referenced-study");
    A.Parts = {{{0, 0, 185}, {1500, 870, 130}},     {{0, -45, 330}, {1230, 700, 164}},
               {{-675, 0, 400}, {150, 870, 530}},   {{675, 0, 400}, {150, 870, 530}},
               {{-320, 285, 610}, {630, 250, 420}}, {{320, 285, 610}, {630, 250, 420}},
               {{0, 0, 65}, {1340, 730, 130}}};
    return true;
}
FRoom FRoom::Rectangle(double X, double Z, double W, double D, const FString &N)
{
    FRoom R;
    R.Id = FGuid::NewGuid();
    R.Name = N;
    R.Polygon = {{X, Z}, {X + W, Z}, {X + W, Z + D}, {X, Z + D}};
    R.Walls.SetNum(4);
    return R;
}
FVector2D FRoom::Min() const
{
    FVector2D P(DBL_MAX, DBL_MAX);
    for (auto V : Polygon)
    {
        P.X = FMath::Min(P.X, V.X);
        P.Y = FMath::Min(P.Y, V.Y);
    }
    return P;
}
FVector2D FRoom::Max() const
{
    FVector2D P(-DBL_MAX, -DBL_MAX);
    for (auto V : Polygon)
    {
        P.X = FMath::Max(P.X, V.X);
        P.Y = FMath::Max(P.Y, V.Y);
    }
    return P;
}
FScene::FScene()
{
    FRoom R = FRoom::Rectangle(0, 0, 5000, 4000, TEXT("部屋1"));
    R.Id = FGuid(0, 0, 0, 1);
    R.Walls[0].Id = FGuid(0, 0, 0, 3);
    R.Walls[1].Id = FGuid(0, 0, 0, 4);
    R.Walls[2].Id = FGuid(0, 0, 0, 2);
    R.Walls[3].Id = FGuid(0, 0, 0, 5);
    Rooms.Add(R);
    for (auto V : {EVariant::Brown, EVariant::BlueGray})
    {
        FAsset A;
        FString E;
        BuiltinAsset(VariantId(V), TEXT(""), A, E);
        Assets.Add(A);
    }
}
const FRoom *FScene::Room(const FGuid &Id) const
{
    return Rooms.FindByPredicate([&](const FRoom &R) { return R.Id == Id; });
}
const FAsset *FScene::Asset(const FString &Id) const
{
    return Assets.FindByPredicate([&](const FAsset &A) { return A.Id == Id; });
}
bool FScene::UsesAsset(const FString &Id) const
{
    return Items.ContainsByPredicate([&](const FItem &Item) { return Item.AssetId == Id; });
}
bool IsGeneratedModelFileId(const FString &Id)
{
    for (const auto Prefix : {TEXT("text-v2-"), TEXT("study-hy3d-"), TEXT("study-triposr-"),
                              TEXT("study-analytic-"), TEXT("study-mv-")})
    {
        if (!Id.StartsWith(Prefix, ESearchCase::CaseSensitive))
            continue;
        const int32 Start = FCString::Strlen(Prefix);
        const int32 SuffixLength = Start == 8 ? 64 : 32; // text-v2 uses SHA-256; study ids use 32 hex characters
        if (Id.Len() != Start + SuffixLength)
            return false;
        for (int32 Index = Start; Index < Id.Len(); ++Index)
        {
            const TCHAR Ch = Id[Index];
            if (!(Ch >= TEXT('0') && Ch <= TEXT('9')) && !(Ch >= TEXT('a') && Ch <= TEXT('f')))
                return false;
        }
        return true;
    }
    return false;
}
bool Validate(const FScene &S, FString &Error)
{
    Error = TEXT("部屋・家具・開口の値または参照が不正です");
    if (S.Assets.Num() < 2 || S.Assets.Num() > 100 || S.Items.Num() > 200 || !S.Asset(VariantId(EVariant::Brown)) ||
        !S.Asset(VariantId(EVariant::BlueGray)))
        return false;
    TSet<FString> AssetIds;
    for (const auto &A : S.Assets)
    {
        if (A.Id.IsEmpty() || A.Id.Len() > 100 || AssetIds.Contains(A.Id) || A.ManifestHash.IsEmpty() ||
            A.Parts.IsEmpty() || A.Parts.Num() > 2048)
            return false;
        AssetIds.Add(A.Id);
        for (double V : {A.Size.X, A.Size.Y, A.Size.Z})
            if (!Range(V, 1, 30000))
                return false;
        for (const auto &P : A.Parts)
            for (double V : {P.Center.X, P.Center.Y, P.Center.Z, P.Size.X, P.Size.Y, P.Size.Z})
                if (!Range(V, -60000, 60000))
                    return false;
        for (const auto &P : A.Parts)
            if (P.Size.X <= 0 || P.Size.Y <= 0 || P.Size.Z <= 0)
                return false;
    }
    TSet<FGuid> Ids;
    for (const auto &I : S.Items)
    {
        if (!I.Id.IsValid() || Ids.Contains(I.Id) || !S.Room(I.RoomId) || !S.Asset(I.AssetId) ||
            I.PriceYen < -1 || !Range(I.X, -100000, 100000) || !Range(I.Z, -100000, 100000) || !FMath::IsFinite(I.Yaw) || !Range(I.BaseHeight, 0, 30000))
            return false;
        if (I.BaseHeight > 0 && (I.BaseHeight + S.Asset(I.AssetId)->Size.Z > S.Room(I.RoomId)->Height + .001 ||
            !ContainsFootprint(*S.Room(I.RoomId), Footprint(I, *S.Asset(I.AssetId)))))
        { Error = TEXT("家具の高さが天井を超えるか、部屋の外に出ています"); return false; }
        Ids.Add(I.Id);
    }
    if (!ValidateGeometry(S, Error))
        return false;
    Error.Reset();
    return true;
}
namespace
{
bool PreservesLockedPositions(const FScene &Before, const FScene &After, FString &Error)
{
    for (const FItem &Old : Before.Items)
        if (Old.bPositionLocked)
        {
            const FItem *Next = After.Items.FindByPredicate([&](const FItem &Item) { return Item.Id == Old.Id; });
            if (Next && (Old.X != Next->X || Old.Z != Next->Z || Old.BaseHeight != Next->BaseHeight || Old.Yaw != Next->Yaw))
            {
                Error = TEXT("移動するには家具の配置ロックを解除してください");
                return false;
            }
        }
    if (!Before.Openings.ContainsByPredicate([](const FOpening &Opening) { return Opening.bPositionLocked; }))
        return true;

    const auto BeforeWalls = Walls(Before), AfterWalls = Walls(After);
    for (const FOpening &Old : Before.Openings)
        if (Old.bPositionLocked)
        {
            const FOpening *Next = After.Openings.FindByPredicate([&](const FOpening &Opening) { return Opening.Id == Old.Id; });
            if (!Next) continue;
            const auto *OldWall = BeforeWalls.FindByPredicate([&](const FWallSegment &Wall) { return Wall.Id == Old.WallId; });
            const auto *NewWall = AfterWalls.FindByPredicate([&](const FWallSegment &Wall) { return Wall.Id == Next->WallId; });
            if (!OldWall || !NewWall) return false;
            const FVector2D OldDirection = (OldWall->B - OldWall->A).GetSafeNormal();
            const FVector2D NewDirection = (NewWall->B - NewWall->A).GetSafeNormal();
            const FVector2D OldStart = OldWall->A + OldDirection * Old.Offset;
            const FVector2D NewStart = NewWall->A + NewDirection * Next->Offset;
            if (!OldStart.Equals(NewStart, .001) || !OldDirection.Equals(NewDirection, .000001) || Old.Sill != Next->Sill)
            {
                Error = TEXT("移動するにはドア・窓の配置ロックを解除してください");
                return false;
            }
        }
    return true;
}
} // namespace

namespace
{
// Upsert-by-id and remove-by-id for the scene collections (Column/Light/Opening cases
// of Apply previously repeated the FindByPredicate -> assign-or-Add idiom verbatim).
template <typename T> void UpsertById(TArray<T> &Array, const T &Value)
{
    if (auto *Existing = Array.FindByPredicate([&](const T &X) { return X.Id == Value.Id; }))
        *Existing = Value;
    else
        Array.Add(Value);
}
template <typename T> bool RemoveById(TArray<T> &Array, const FGuid &Id)
{
    return Array.RemoveAll([&](const T &X) { return X.Id == Id; }) > 0;
}
} // namespace
bool Apply(const FScene &Before, const FEdit &E, FScene &After, FString &Error)
{
    After = Before;
    int32 At = After.Items.IndexOfByPredicate([&](const FItem &I) { return I.Id == E.Target; });
    auto *R = After.Rooms.FindByPredicate([&](const FRoom &X) { return X.Id == E.RoomId; });
    auto Fail = [&](const TCHAR *M) {
        Error = M;
        return false;
    };
    if (E.Type == EEditType::DrawWall || E.Type == EEditType::EraseWall || E.Type == EEditType::PaintCells ||
        E.Type == EEditType::PaintRoomWalls || E.Type == EEditType::MoveRoom)
        return ApplyBuildEdit(Before, E, After, Error) && PreservesLockedPositions(Before, After, Error);
    switch (E.Type)
    {
    case EEditType::Room: {
        if (!R || R->Polygon.Num() != 4)
            return Fail(TEXT("長方形の部屋を選択してください"));
        auto Min = R->Min();
        R->Polygon = {{Min.X, Min.Y},
                      {Min.X + Normalize(E.Width), Min.Y},
                      {Min.X + Normalize(E.Width), Min.Y + Normalize(E.Depth)},
                      {Min.X, Min.Y + Normalize(E.Depth)}};
        R->Height = Normalize(E.Height);
        if (!SplitSharedWalls(After, Error))
            return false;
        break;
    }
    case EEditType::AddRoom:
        After.Rooms.Add(E.Room);
        if (!SplitSharedWalls(After, Error))
            return false;
        break;
    case EEditType::SetPolygon:
        if (!R)
            return false;
        {
            auto Old = *R;
            *R = E.Room;
            R->Id = Old.Id;
            if (!RemapWalls(Before, Old, *R, Error))
                return false;
        }
        if (!SplitSharedWalls(After, Error))
            return false;
        break;
    case EEditType::MoveWall:
    case EEditType::MoveVertex: {
        const auto OriginalWalls = Walls(Before);
        const auto *W = OriginalWalls.FindByPredicate([&](const auto &V) { return V.Id == E.WallId; });
        if (!W || E.Delta.ContainsNaN() || E.Delta.Size() > 60000)
            return Fail(TEXT("動かす壁または移動量が不正です"));
        auto Along = (W->B - W->A).GetSafeNormal();
        auto Normal = FVector2D(-Along.Y, Along.X);
        auto Shift = E.Type == EEditType::MoveVertex ? E.Delta : Normal * FVector2D::DotProduct(E.Delta, Normal);
        for (auto &Stroke : After.StrokeWalls)
        {
            if (Stroke.A.Equals(W->A, .001) || (E.Type == EEditType::MoveWall && Stroke.A.Equals(W->B, .001)))
                Stroke.A += Shift;
            if (Stroke.B.Equals(W->A, .001) || (E.Type == EEditType::MoveWall && Stroke.B.Equals(W->B, .001)))
                Stroke.B += Shift;
        }
        for (auto &Room : After.Rooms)
            for (auto &P : Room.Polygon)
                if (P.Equals(W->A, .001) || (E.Type == EEditType::MoveWall && P.Equals(W->B, .001)))
                    P += Shift;
        if (!SplitSharedWalls(After, Error))
            return false;
        for (const auto &I : Before.Items)
        {
            const auto *OldRoom = Before.Room(I.RoomId);
            const auto *NewRoom = After.Room(I.RoomId);
            const auto *A = Before.Asset(I.AssetId);
            if (OldRoom && NewRoom && A && ContainsFootprint(*OldRoom, Footprint(I, *A)) &&
                !ContainsFootprint(*NewRoom, Footprint(I, *A)))
                return Fail(TEXT("壁を動かすと家具が部屋の外に出ます。家具の位置を先に変更してください"));
        }
        break;
    }
    case EEditType::Column:
        UpsertById(After.Columns, E.Column);
        break;
    case EEditType::RemoveColumn:
        if (!RemoveById(After.Columns, E.Target))
            return false;
        break;
    case EEditType::Light:
        UpsertById(After.Lights, E.Light);
        break;
    case EEditType::RemoveLight:
        if (!RemoveById(After.Lights, E.Target))
            return false;
        break;
    case EEditType::ToggleSwitch: {
        auto *Switch = After.Lights.FindByPredicate([&](const auto &L) { return L.Id == E.Target && L.bSwitch; });
        if (!Switch)
            return false;
        const FGuid Room = Switch->RoomId;
        bool AnyLight = false, AnyOn = false;
        for (const auto &L : After.Lights)
            if (!L.bSwitch && L.RoomId == Room)
            {
                AnyLight = true;
                AnyOn |= L.bOn;
            }
        if (!AnyLight)
            return Fail(TEXT("このスイッチの部屋に照明がありません"));
        for (auto &L : After.Lights)
            if (L.RoomId == Room)
                L.bOn = L.bSwitch ? (L.Id == E.Target ? !AnyOn : L.bOn) : !AnyOn;
        // Every switch of the room shows the new state.
        for (auto &L : After.Lights)
            if (L.bSwitch && L.RoomId == Room)
                L.bOn = !AnyOn;
        break;
    }
    case EEditType::RoomLighting:
        if (!R)
            return false;
        R->LightIntensity = E.Room.LightIntensity;
        R->LightTemperature = E.Room.LightTemperature;
        R->bRoomLight = E.Room.bRoomLight;
        break;
    case EEditType::RemoveRoom:
        if (!R || After.Rooms.Num() == 1)
            return Fail(TEXT("最後の部屋は削除できません"));
        for (const auto &C : After.Columns)
            if (C.RoomId == R->Id)
                return Fail(TEXT("柱のある部屋は削除できません"));
        for (const auto &L : After.Lights)
            if (L.RoomId == R->Id)
                return Fail(TEXT("照明のある部屋は削除できません"));
        for (const auto &I : After.Items)
            if (I.RoomId == R->Id)
                return Fail(TEXT("家具のある部屋は削除できません"));
        {
            TSet<FGuid> Removed;
            for (auto W : R->Walls)
                Removed.Add(W.Id);
            for (auto O : After.Openings)
                if (Removed.Contains(O.WallId) || Removed.Contains(O.OtherWallId))
                    return Fail(TEXT("開口のある部屋は削除できません"));
            After.FloorCells.RemoveAll([&](const auto &C) { return C.RoomId == E.RoomId; });
            After.Rooms.RemoveAll([&](const FRoom &X) { return X.Id == E.RoomId; });
        }
        break;
    case EEditType::Surface:
        if (auto *Stroke = After.StrokeWalls.FindByPredicate([&](const auto &V) { return V.Id == E.WallId; }))
        {
            Stroke->Finish = E.Finish;
            break;
        }
        if (!R)
            return false;
        if (!E.WallId.IsValid() && E.Surface == ESurface::Floor)
        {
            R->FloorFinish = E.Finish;
            After.FloorCells.RemoveAll([&](const auto &C) { return C.RoomId == R->Id; });
        }
        else
        {
            FGuid W = E.WallId;
            if (!W.IsValid() && R->Walls.Num() == 4)
            {
                const int32 Map[] = {0, 2, 0, 1, 3};
                if (static_cast<uint8>(E.Surface) > 4)
                    return false;
                W = R->Walls[Map[static_cast<int32>(E.Surface)]].Id;
            }
            auto *Wall = R->Walls.FindByPredicate([&](const FWall &V) { return V.Id == W; });
            if (Wall)
                Wall->Finish = E.Finish;
            else if (auto *Stroke = After.StrokeWalls.FindByPredicate([&](const auto &V) { return V.Id == W; }))
                Stroke->Finish = E.Finish;
            else
                return false;
        }
        break;
    case EEditType::Opening: {
        auto *O = After.Openings.FindByPredicate([&](const FOpening &V) { return V.Id == E.Opening.Id; });
        if (O)
        {
            const bool bLocked = O->bPositionLocked;
            *O = E.Opening;
            O->bPositionLocked = bLocked;
        }
        else
            After.Openings.Add(E.Opening);
        break;
    }
    case EEditType::RemoveOpening:
        if (!RemoveById(After.Openings, E.Target))
            return false;
        break;
    case EEditType::AddAsset:
        if (After.Asset(E.Asset.Id))
            return Fail(TEXT("同じ家具版は登録済みです"));
        After.Assets.Add(E.Asset);
        break;
    case EEditType::Add:
        if (!After.Asset(E.Item.AssetId) && E.Asset.Id == E.Item.AssetId && !E.Asset.Id.IsEmpty())
            After.Assets.Add(E.Asset);
        After.Items.Add(E.Item);
        break;
    case EEditType::Move:
        if (At == INDEX_NONE)
            return false;
        After.Items[At].X = E.Item.X;
        After.Items[At].Z = E.Item.Z;
        After.Items[At].BaseHeight = E.Item.BaseHeight;
        After.Items[At].Yaw = E.Item.Yaw;
        After.Items[At].RoomId = E.Item.RoomId;
        break;
    case EEditType::MoveFurnitureSet: {
        if (E.FurniturePoses.Num() < 2 || E.FurniturePoses.Num() > After.Items.Num())
            return Fail(TEXT("移動する家具を2点以上選択してください"));
        TSet<FGuid> Seen;
        for (const FItem &Pose : E.FurniturePoses)
        {
            FItem *Item = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == Pose.Id; });
            const FRoom *Room = After.Room(Pose.RoomId);
            if (!Item || Seen.Contains(Pose.Id) || !Room)
                return false;
            FItem Moved = *Item;
            Moved.X = Pose.X;
            Moved.Z = Pose.Z;
            Moved.RoomId = Pose.RoomId;
            if (!ContainsFootprint(*Room, Footprint(Moved, *After.Asset(Item->AssetId))))
                return Fail(TEXT("選択したすべての家具が部屋に収まる位置を選んでください"));
            Seen.Add(Pose.Id);
            *Item = Moved;
        }
        break;
    }
    case EEditType::ArrangeFurniture: {
        // One edit for a whole recommended arrangement (ADR-044 section 11, 2-1). Position, facing and room change; the
        // height an item stands at does not (a stacked item moves together with its base, so its support is kept).
        if ((E.FurniturePoses.IsEmpty() && E.AddedItems.IsEmpty() && E.RemovedItems.IsEmpty()) || E.FurniturePoses.Num() > After.Items.Num())
            return Fail(TEXT("配置する家具を1点以上指定してください"));
        // Section 13: take out, then bring in. A removal must name a piece of the layout that is not locked.
        {
            TSet<FGuid> Gone;
            for (const FGuid &Id : E.RemovedItems)
            {
                const FItem *Old = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == Id; });
                if (!Old || Gone.Contains(Id)) return Fail(TEXT("外す家具が見つかりません"));
                if (Old->bPositionLocked) return Fail(TEXT("ロックした家具は外せません"));
                Gone.Add(Id);
            }
            After.Items.RemoveAll([&](const FItem &I) { return Gone.Contains(I.Id); });
            for (const FAsset &Asset : E.AddedAssets)
            {
                const FAsset *Have = After.Asset(Asset.Id);
                if (Have && Have->ManifestHash != Asset.ManifestHash) return Fail(TEXT("同じ家具の別の版が登録されています"));
                if (!Have) After.Assets.Add(Asset);
            }
        }
        TSet<FGuid> Seen;
        for (const FItem &Pose : E.FurniturePoses)
        {
            FItem *Item = After.Items.FindByPredicate([&](const FItem &I) { return I.Id == Pose.Id; });
            const FRoom *Room = After.Room(Pose.RoomId);
            if (!Item || Seen.Contains(Pose.Id) || !Room)
                return Fail(TEXT("配置する家具または部屋が見つかりません"));
            if (!FMath::IsFinite(Pose.X) || !FMath::IsFinite(Pose.Z) || !FMath::IsFinite(Pose.Yaw))
                return Fail(TEXT("配置の値が不正です"));
            if (Item->bPositionLocked && (Item->X != Pose.X || Item->Z != Pose.Z || Item->Yaw != Pose.Yaw || Item->RoomId != Pose.RoomId))
                return Fail(TEXT("移動するには家具の配置ロックを解除してください"));
            FItem Moved = *Item;
            Moved.X = Pose.X;
            Moved.Z = Pose.Z;
            Moved.Yaw = Pose.Yaw;
            Moved.RoomId = Pose.RoomId;
            if (!ContainsFootprint(*Room, Footprint(Moved, *After.Asset(Item->AssetId))))
                return Fail(TEXT("選択したすべての家具が部屋に収まる位置を選んでください"));
            Seen.Add(Pose.Id);
            *Item = Moved;
        }
        for (const FItem &New : E.AddedItems)
        {
            const FRoom *Room = After.Room(New.RoomId);
            const FAsset *Asset = After.Asset(New.AssetId);
            if (!Room || !Asset || !New.Id.IsValid() || Seen.Contains(New.Id) || After.Items.ContainsByPredicate([&](const FItem &I) { return I.Id == New.Id; }))
                return Fail(TEXT("加える家具または部屋が見つかりません"));
            if (!FMath::IsFinite(New.X) || !FMath::IsFinite(New.Z) || !FMath::IsFinite(New.Yaw) || New.bPositionLocked)
                return Fail(TEXT("配置の値が不正です"));
            FItem Placed = New;
            Placed.X = Normalize(New.X);
            Placed.Z = Normalize(New.Z);
            Placed.Yaw = WrapPi(New.Yaw);
            if (!ContainsFootprint(*Room, Footprint(Placed, *Asset)))
                return Fail(TEXT("加える家具が部屋に収まる位置を選んでください"));
            Seen.Add(New.Id);
            After.Items.Add(Placed);
        }
        for (const FItem &New : E.AddedItems) // what stands on something has to stand on something (after every piece is in place)
            if (New.BaseHeight > 0 && !After.Items.ContainsByPredicate([&](const FItem &Under) { return FurnitureSupports(After, Under, New, *After.Asset(New.AssetId)); }))
                return Fail(TEXT("加える家具を載せる台がありません"));
        // Section 12: lights. An existing light may only change position, colour temperature and pendant length; at most one
        // new (non-switch) light may be added. Ranges and the room are checked by Validate() below.
        int32 Added = 0;
        TSet<FGuid> SeenLights;
        for (const FLight &Pose : E.LightPoses)
        {
            if (SeenLights.Contains(Pose.Id)) return Fail(TEXT("同じ照明が複数指定されています"));
            SeenLights.Add(Pose.Id);
            FLight *Existing = After.Lights.FindByPredicate([&](const FLight &L) { return L.Id == Pose.Id; });
            if (!Existing)
            {
                if (Pose.bSwitch || ++Added > 1) return Fail(TEXT("追加できる照明は1つまでです"));
                After.Lights.Add(Pose);
                continue;
            }
            FLight Expected = *Existing;
            Expected.X = Pose.X;
            Expected.Z = Pose.Z;
            Expected.Temperature = Pose.Temperature;
            Expected.PendantDropMm = Pose.PendantDropMm;
            if (Existing->bSwitch || !(Expected == Pose) || (!Existing->bPendant && Pose.PendantDropMm != Existing->PendantDropMm))
                return Fail(TEXT("照明は位置・色温度・吊り下げの長さだけ変えられます"));
            *Existing = Pose;
        }
        break;
    }
    case EEditType::TogglePositionLock:
        if (At != INDEX_NONE)
            After.Items[At].bPositionLocked = !After.Items[At].bPositionLocked;
        else if (auto *Opening = After.Openings.FindByPredicate([&](const FOpening &O) { return O.Id == E.Target; }))
            Opening->bPositionLocked = !Opening->bPositionLocked;
        else
            return false;
        break;
    case EEditType::SetFurniturePrice:
        if (At == INDEX_NONE || E.Item.PriceYen < -1)
            return false;
        After.Items[At].PriceYen = E.Item.PriceYen;
        break;
    case EEditType::Remove:
        if (At == INDEX_NONE)
            return false;
        After.Items.RemoveAt(At);
        break;
    case EEditType::Variant:
    case EEditType::Replace: {
        if (At == INDEX_NONE)
            return Fail(TEXT("交換する家具がありません"));
        if (!After.Asset(E.Item.AssetId) && E.Asset.Id == E.Item.AssetId && !E.Asset.Id.IsEmpty())
            After.Assets.Add(E.Asset);
        if (!After.Asset(E.Item.AssetId))
            return Fail(TEXT("交換先の家具版がありません"));
        auto &I = After.Items[At];
        FItem Old = I;
        if (I.AssetId != E.Item.AssetId)
            I.PriceYen = -1;
        I.AssetId = E.Item.AssetId;
        if (E.AnchorWallId.IsValid())
        {
            const auto Ws = Walls(After);
            const auto *W = Ws.FindByPredicate(
                [&](const FWallSegment &V) { return V.Id == E.AnchorWallId && V.RoomId == I.RoomId; });
            if (!W)
                return Fail(TEXT("基準壁が変更されています"));
            const auto T = (W->B - W->A).GetSafeNormal();
            const FVector2D N(-T.Y, T.X);
            auto MinDistance = [&](const FItem &V) {
                double D = DBL_MAX;
                for (auto P : Footprint(V, *After.Asset(V.AssetId)))
                    D = FMath::Min(D, FVector2D::DotProduct(N, P - W->A));
                return D;
            };
            double Delta = MinDistance(Old) - MinDistance(I);
            I.X += N.X * Delta;
            I.Z += N.Y * Delta;
        }
        break;
    }
    default:
        return Fail(TEXT("未知の編集コマンドです"));
    }
    for (const auto &I : After.Items)
    {
        if (!FMath::IsFinite(I.Yaw))
            return Fail(TEXT("角度が不正です"));
    }
    NormalizeScene(After);
    if (E.Type == EEditType::Room || E.Type == EEditType::SetPolygon || E.Type == EEditType::MoveWall ||
        E.Type == EEditType::MoveVertex)
        After.FloorCells.RemoveAll([&](const auto &C) {
            const auto *Room = After.Room(C.RoomId);
            return Room && FloorCellPolygon(*Room, C.X, C.Z).Num() < 3;
        });
    if (!PreservesFurnitureSupport(Before, After, Error)) return false;
    return Validate(After, Error) && PreservesLockedPositions(Before, After, Error);
}
bool FDocument::Commit(const FEdit &E, FString &Error)
{
    FScene Next;
    if (!Apply(Scene, E, Next, Error))
        return false;
    if (Next == Scene)
        return true;
    Past.Add(Scene);
    if (Past.Num() > 100)
        Past.RemoveAt(0);
    Future.Reset();
    Scene = MoveTemp(Next);
    return true;
}
bool FDocument::Undo()
{
    if (Past.IsEmpty())
        return false;
    Future.Add(Scene);
    Scene = Past.Pop();
    return true;
}
bool FDocument::Redo()
{
    if (Future.IsEmpty())
        return false;
    Past.Add(Scene);
    Scene = Future.Pop();
    return true;
}
bool FDocument::ReplaceLoaded(const FString &Json, FString &Error)
{
    FScene Next;
    if (!ReadLayout(Json, Next, Error))
        return false;
    ApplyLoaded(MoveTemp(Next));
    return true;
}
void FDocument::ApplyLoaded(FScene &&ValidatedScene)
{
    Scene = MoveTemp(ValidatedScene);
    Past.Reset();
    Future.Reset();
    MarkSaved();
}
bool FDocument::ReadLayout(const FString &Json, FScene &Out, FString &Error) const
{
    return Decode(Json, Out, Error, ResolveAsset);
}
void FDocument::ForgetDeletedAsset(const FString &Id)
{
    check(!Scene.UsesAsset(Id));
    // Both stacks are newest-to-apply at their end. Stop at the first state that needs the file.
    for (auto *Stack : {&Past, &Future})
    {
        const int32 LastUsing = Stack->FindLastByPredicate([&](const FScene &State) { return State.UsesAsset(Id); });
        if (LastUsing != INDEX_NONE)
            Stack->RemoveAt(0, LastUsing + 1);
        for (auto &State : *Stack)
            State.Assets.RemoveAll([&](const FAsset &Asset) { return Asset.Id == Id; });
    }
    Scene.Assets.RemoveAll([&](const FAsset &Asset) { return Asset.Id == Id; });
}
void FDocument::SetAssetResolver(FAssetResolver R)
{
    ResolveAsset = MoveTemp(R);
    for (auto &A : Scene.Assets)
    {
        FAsset B;
        FString E;
        if (ResolveAsset && ResolveAsset(A.Id, A.ManifestHash, B, E))
            A = MoveTemp(B);
    }
}
} // namespace Yohaku
