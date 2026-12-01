#include "Dom/JsonObject.h"
#include "SceneDocument.h"
#include "Serialization/JsonSerializer.h"
namespace Yohaku
{
namespace
{
using Object = TSharedPtr<FJsonObject>;
bool Keys(const Object &O, std::initializer_list<const TCHAR *> Names, const TCHAR *Extra = nullptr)
{
    if (!O || O->Values.Num() != int32(Names.size()) + (Extra ? 1 : 0) || (Extra && !O->HasField(Extra)))
        return false;
    for (auto K : Names)
        if (!O->HasField(K))
            return false;
    return true;
}
FString Guid(FGuid Id)
{
    return Id.IsValid() ? Id.ToString(EGuidFormats::DigitsWithHyphens) : TEXT("");
}
bool Id(const Object &O, const TCHAR *Key, FGuid &Out, bool Optional = false)
{
    FString V;
    if (!O->TryGetStringField(Key, V))
        return false;
    if (Optional && V.IsEmpty())
    {
        Out.Invalidate();
        return true;
    }
    return FGuid::ParseExact(V, EGuidFormats::DigitsWithHyphens, Out) && Out.IsValid();
}
bool Integer(const Object &O, const TCHAR *Key, int32 &Out, int32 Max)
{
    double V;
    if (!O->TryGetNumberField(Key, V) || !FMath::IsFinite(V) || V < 0 || V > Max || V != FMath::FloorToDouble(V))
        return false;
    Out = int32(V);
    return true;
}
bool Array(const Object &O, const TCHAR *Key, const TArray<TSharedPtr<FJsonValue>> *&Out, int32 Max)
{
    return O->TryGetArrayField(Key, Out) && Out->Num() <= Max;
}
bool Row(const TSharedPtr<FJsonValue> &V, Object &Out)
{
    if (!V || V->Type != EJson::Object)
        return false;
    Out = V->AsObject();
    return Out.IsValid();
}
TSharedRef<FJsonValue> Value(const Object &O)
{
    return MakeShared<FJsonValueObject>(O);
}
bool Resolve(const FAssetResolver &Resolver, const FString &Id, const FString &Hash, FAsset &A, FString &E)
{
    return Resolver ? Resolver(Id, Hash, A, E) : BuiltinAsset(Id, Hash, A, E);
}
bool GeneratedReference(const FString &Id, const FString &Hash)
{
    if (!IsGeneratedModelFileId(Id) || Hash.Len() != 64)
        return false;
    if (Id.StartsWith(TEXT("text-v2-")))
        return Id.EndsWith(Hash, ESearchCase::CaseSensitive);
    for (const TCHAR Ch : Hash)
        if (!(Ch >= TEXT('0') && Ch <= TEXT('9')) && !(Ch >= TEXT('a') && Ch <= TEXT('f')))
            return false;
    return true;
}
bool Legacy(const Object &Root, FScene &S, FString &E, const FAssetResolver &Resolver)
{
    if (!Keys(Root, {TEXT("format"), TEXT("version"), TEXT("room"), TEXT("finishes"), TEXT("furniture")}))
        return false;
    const Object *Room;
    double W, D, H;
    if (!Root->TryGetObjectField(TEXT("room"), Room) ||
        !Keys(*Room, {TEXT("widthMm"), TEXT("depthMm"), TEXT("heightMm")}) ||
        !(*Room)->TryGetNumberField(TEXT("widthMm"), W) || !(*Room)->TryGetNumberField(TEXT("depthMm"), D) ||
        !(*Room)->TryGetNumberField(TEXT("heightMm"), H))
        return false;
    const TArray<TSharedPtr<FJsonValue>> *F, *Items;
    if (!Array(Root, TEXT("finishes"), F, 5) || F->Num() != 5 || !Array(Root, TEXT("furniture"), Items, 200))
        return false;
    auto &R = S.Rooms[0];
    R.Polygon = {{0, 0}, {W, 0}, {W, D}, {0, D}};
    R.Height = H;
    int32 Map[] = {-1, 2, 0, 1, 3};
    for (int32 I = 0; I < 5; ++I)
    {
        double V;
        if (!(*F)[I]->TryGetNumber(V) || !FMath::IsFinite(V) || V < 0 || V > (I == 0 ? 3 : 4) ||
            V != FMath::FloorToDouble(V))
            return false;
        if (!I)
            R.FloorFinish = int32(V);
        else
            R.Walls[Map[I]].Finish = int32(V);
    }
    for (const auto &V : *Items)
    {
        Object O;
        FItem I;
        if (!Row(V, O) || !Keys(O, {TEXT("id"), TEXT("assetVersionId"), TEXT("xMm"), TEXT("zMm"), TEXT("yawRad")}) ||
            !Id(O, TEXT("id"), I.Id) || !O->TryGetStringField(TEXT("assetVersionId"), I.AssetId) ||
            !O->TryGetNumberField(TEXT("xMm"), I.X) || !O->TryGetNumberField(TEXT("zMm"), I.Z) ||
            !O->TryGetNumberField(TEXT("yawRad"), I.Yaw) || !S.Asset(I.AssetId))
            return false;
        S.Items.Add(I);
    }
    for (auto &A : S.Assets)
    {
        FAsset Loaded;
        if (!Resolve(Resolver, A.Id, A.ManifestHash, Loaded, E))
            return false;
        A = MoveTemp(Loaded);
    }
    return true;
}
} // namespace
FString Encode(const FScene &S)
{
    auto O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("format"), TEXT("yohaku-local-study"));
    // v8: door type, ceiling light / on-off, room-wide light switch. v9: pendant shape. v10: light diameter, wall switch.
    const bool HasPrices = S.Items.ContainsByPredicate([](const FItem &Item) { return Item.PriceYen >= 0; });
    const auto IsLocked = [](const auto &Entity) { return Entity.bPositionLocked; };
    const bool HasLocks = S.Items.ContainsByPredicate(IsLocked) || S.Openings.ContainsByPredicate(IsLocked);
    // v13: pendant length (only written when a pendant has its own length, so a layout without one stays readable by v12).
    const bool HasDrops = S.Lights.ContainsByPredicate([](const FLight &L) { return L.PendantDropMm != 0; });
    O->SetNumberField(TEXT("version"), HasDrops ? 13 : HasLocks ? 12 : HasPrices ? 11 : 10);
    TArray<TSharedPtr<FJsonValue>> Rooms, Openings, Assets, Items, Columns, Lights;
    for (const auto &R : S.Rooms)
    {
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("id"), Guid(R.Id));
        Row->SetStringField(TEXT("name"), R.Name);
        Row->SetNumberField(TEXT("heightMm"), R.Height);
        Row->SetNumberField(TEXT("floorFinish"), R.FloorFinish);
        Row->SetNumberField(TEXT("lightIntensity"), R.LightIntensity);
        Row->SetNumberField(TEXT("lightTemperature"), R.LightTemperature);
        Row->SetBoolField(TEXT("roomLight"), R.bRoomLight);
        TArray<TSharedPtr<FJsonValue>> Points, WallRows;
        for (auto P : R.Polygon)
        {
            TArray<TSharedPtr<FJsonValue>> Pair{MakeShared<FJsonValueNumber>(P.X), MakeShared<FJsonValueNumber>(P.Y)};
            Points.Add(MakeShared<FJsonValueArray>(Pair));
        }
        for (auto W : R.Walls)
        {
            auto Wall = MakeShared<FJsonObject>();
            Wall->SetStringField(TEXT("id"), Guid(W.Id));
            Wall->SetNumberField(TEXT("finish"), W.Finish);
            Wall->SetBoolField(TEXT("built"), W.bBuilt);
            WallRows.Add(Value(Wall));
        }
        Row->SetArrayField(TEXT("polygon"), Points);
        Row->SetArrayField(TEXT("walls"), WallRows);
        Rooms.Add(Value(Row));
    }
    for (const auto &P : S.Openings)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), Guid(P.Id));
        R->SetStringField(TEXT("wallId"), Guid(P.WallId));
        R->SetStringField(TEXT("otherWallId"), Guid(P.OtherWallId));
        R->SetStringField(TEXT("kind"), P.Kind == EOpeningKind::Door ? TEXT("door") : TEXT("window"));
        R->SetNumberField(TEXT("offsetMm"), P.Offset);
        R->SetNumberField(TEXT("widthMm"), P.Width);
        R->SetNumberField(TEXT("heightMm"), P.Height);
        R->SetNumberField(TEXT("sillMm"), P.Sill);
        R->SetStringField(TEXT("windowType"), WindowTypeKey(P.WindowType));
        R->SetBoolField(TEXT("hingeAtEnd"), P.HingeAtEnd);
        R->SetBoolField(TEXT("swingInward"), P.SwingInward);
        R->SetBoolField(TEXT("closed"), P.Closed);
        R->SetStringField(TEXT("doorType"), DoorTypeKey(P.DoorType));
        if (HasLocks || HasDrops) R->SetBoolField(TEXT("positionLocked"), P.bPositionLocked);
        Openings.Add(Value(R));
    }
    for (const auto &A : S.Assets)
    {
        if (GeneratedReference(A.Id, A.ManifestHash) && !S.UsesAsset(A.Id))
            continue;
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), A.Id);
        R->SetStringField(TEXT("manifestHash"), A.ManifestHash);
        Assets.Add(Value(R));
    }
    for (const auto &I : S.Items)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), Guid(I.Id));
        R->SetStringField(TEXT("roomId"), Guid(I.RoomId));
        R->SetStringField(TEXT("assetVersionId"), I.AssetId);
        R->SetNumberField(TEXT("xMm"), I.X);
        R->SetNumberField(TEXT("zMm"), I.Z);
        R->SetNumberField(TEXT("yawRad"), I.Yaw);
        R->SetNumberField(TEXT("baseHeightMm"), I.BaseHeight);
        if (HasPrices || HasLocks || HasDrops) R->SetNumberField(TEXT("priceYen"), I.PriceYen);
        if (HasLocks || HasDrops) R->SetBoolField(TEXT("positionLocked"), I.bPositionLocked);
        Items.Add(Value(R));
    }
    for (const auto &C : S.Columns)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), Guid(C.Id));
        R->SetStringField(TEXT("roomId"), Guid(C.RoomId));
        R->SetNumberField(TEXT("xMm"), C.X);
        R->SetNumberField(TEXT("zMm"), C.Z);
        R->SetNumberField(TEXT("widthMm"), C.Width);
        R->SetNumberField(TEXT("depthMm"), C.Depth);
        R->SetNumberField(TEXT("heightMm"), C.Height);
        R->SetNumberField(TEXT("yawRad"), C.Yaw);
        R->SetNumberField(TEXT("finish"), C.Finish);
        Columns.Add(Value(R));
    }
    for (const auto &L : S.Lights)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), Guid(L.Id));
        R->SetStringField(TEXT("roomId"), Guid(L.RoomId));
        R->SetNumberField(TEXT("xMm"), L.X);
        R->SetNumberField(TEXT("zMm"), L.Z);
        R->SetNumberField(TEXT("heightMm"), L.Height);
        R->SetNumberField(TEXT("yawRad"), L.Yaw);
        R->SetNumberField(TEXT("pitchDegrees"), L.Pitch);
        R->SetNumberField(TEXT("lumens"), L.Intensity);
        R->SetNumberField(TEXT("kelvin"), L.Temperature);
        R->SetBoolField(TEXT("area"), L.bArea);
        R->SetBoolField(TEXT("ceiling"), L.bCeiling);
        R->SetBoolField(TEXT("pendant"), L.bPendant);
        R->SetBoolField(TEXT("on"), L.bOn);
        R->SetStringField(TEXT("pendantStyle"), PendantStyleKey(L.PendantStyle));
        R->SetNumberField(TEXT("diameterMm"), L.Diameter);
        R->SetBoolField(TEXT("switch"), L.bSwitch);
        if (HasDrops) R->SetNumberField(TEXT("pendantDropMm"), L.PendantDropMm);
        Lights.Add(Value(R));
    }
    O->SetArrayField(TEXT("columns"), Columns);
    O->SetArrayField(TEXT("lights"), Lights);
    O->SetArrayField(TEXT("rooms"), Rooms);
    O->SetArrayField(TEXT("openings"), Openings);
    O->SetArrayField(TEXT("assets"), Assets);
    O->SetArrayField(TEXT("furniture"), Items);
    TArray<TSharedPtr<FJsonValue>> Strokes, Cells;
    for (const auto &W : S.StrokeWalls)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), Guid(W.Id));
        R->SetNumberField(TEXT("ax"), W.A.X);
        R->SetNumberField(TEXT("az"), W.A.Y);
        R->SetNumberField(TEXT("bx"), W.B.X);
        R->SetNumberField(TEXT("bz"), W.B.Y);
        R->SetNumberField(TEXT("heightMm"), W.Height);
        R->SetNumberField(TEXT("finish"), W.Finish);
        Strokes.Add(Value(R));
    }
    for (const auto &C : S.FloorCells)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("roomId"), Guid(C.RoomId));
        R->SetNumberField(TEXT("x"), C.X);
        R->SetNumberField(TEXT("z"), C.Z);
        R->SetNumberField(TEXT("finish"), C.Finish);
        Cells.Add(Value(R));
    }
    O->SetArrayField(TEXT("strokeWalls"), Strokes);
    O->SetArrayField(TEXT("floorCells"), Cells);
    FString Json;
    FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
    return Json;
}
bool Decode(const FString &Json, FScene &Out, FString &E, const FAssetResolver &Resolver)
{
    E = TEXT("保存形式・寸法・家具版が不正です。現在のシーンを保持しました");
    if (Json.Len() > 4 * 1024 * 1024)
        return false;
    Object O;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) || !O)
        return false;
    FString Format;
    double Version;
    if (!O->TryGetStringField(TEXT("format"), Format) || Format != TEXT("yohaku-local-study") ||
        !O->TryGetNumberField(TEXT("version"), Version))
        return false;
    FScene S;
    if (Version == 1)
    {
        if (!Legacy(O, S, E, Resolver))
            return false;
    }
    else if (Version == 2 || Version == 3 || Version == 4 || Version == 5 || Version == 6 || Version == 7 || Version == 8 || Version == 9 || Version == 10 || Version == 11 || Version == 12 || Version == 13)
    {
        const bool RootKeys = Version == 2 ? Keys(O, {TEXT("format"), TEXT("version"), TEXT("rooms"), TEXT("openings"),
                                                      TEXT("assets"), TEXT("furniture")})
                              : Version == 3
                                  ? Keys(O, {TEXT("format"), TEXT("version"), TEXT("rooms"), TEXT("openings"),
                                             TEXT("assets"), TEXT("furniture"), TEXT("columns"), TEXT("lights")})
                                  : Keys(O, {TEXT("format"), TEXT("version"), TEXT("rooms"), TEXT("openings"),
                                             TEXT("assets"), TEXT("furniture"), TEXT("columns"), TEXT("lights"),
                                             TEXT("strokeWalls"), TEXT("floorCells")});
        if (!RootKeys)
            return false;
        const TArray<TSharedPtr<FJsonValue>> *Rooms, *Openings, *Assets, *Items;
        if (!Array(O, TEXT("rooms"), Rooms, 16) || !Array(O, TEXT("openings"), Openings, 128) ||
            !Array(O, TEXT("assets"), Assets, 100) || !Array(O, TEXT("furniture"), Items, 200))
            return false;
        S.Rooms.Reset();
        S.Assets.Reset();
        for (const auto &V : *Rooms)
        {
            Object R;
            FRoom Room;
            const TArray<TSharedPtr<FJsonValue>> *Points, *WallRows;
            if (!Row(V, R) ||
                !(Version == 2
                      ? Keys(R, {TEXT("id"), TEXT("name"), TEXT("heightMm"), TEXT("floorFinish"), TEXT("polygon"),
                                 TEXT("walls")})
                  : Version >= 8
                      ? Keys(R, {TEXT("id"), TEXT("name"), TEXT("heightMm"), TEXT("floorFinish"), TEXT("polygon"),
                                 TEXT("walls"), TEXT("lightIntensity"), TEXT("lightTemperature"), TEXT("roomLight")})
                      : Keys(R, {TEXT("id"), TEXT("name"), TEXT("heightMm"), TEXT("floorFinish"), TEXT("polygon"),
                                 TEXT("walls"), TEXT("lightIntensity"), TEXT("lightTemperature")})) ||
                !Id(R, TEXT("id"), Room.Id) || !R->TryGetStringField(TEXT("name"), Room.Name) ||
                !R->TryGetNumberField(TEXT("heightMm"), Room.Height) ||
                !Integer(R, TEXT("floorFinish"), Room.FloorFinish, 3) || !Array(R, TEXT("polygon"), Points, 32) ||
                !Array(R, TEXT("walls"), WallRows, 32))
                return false;
            for (const auto &P : *Points)
            {
                const TArray<TSharedPtr<FJsonValue>> *Pair;
                FVector2D Point;
                if (!P->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Point.X) ||
                    !(*Pair)[1]->TryGetNumber(Point.Y))
                    return false;
                Room.Polygon.Add(Point);
            }
            for (const auto &W : *WallRows)
            {
                Object Wall;
                FWall Item;
                if (!Row(W, Wall) ||
                    !(Version >= 4 ? Keys(Wall, {TEXT("id"), TEXT("finish"), TEXT("built")})
                                   : Keys(Wall, {TEXT("id"), TEXT("finish")})) ||
                    !Id(Wall, TEXT("id"), Item.Id) || !Integer(Wall, TEXT("finish"), Item.Finish, 4))
                    return false;
                if (Version >= 4 && !Wall->TryGetBoolField(TEXT("built"), Item.bBuilt))
                    return false;
                Room.Walls.Add(Item);
            }
            if (Version >= 3 && (!R->TryGetNumberField(TEXT("lightIntensity"), Room.LightIntensity) ||
                                 !R->TryGetNumberField(TEXT("lightTemperature"), Room.LightTemperature)))
                return false;
            // Older layouts had no switch; the room-wide light now starts off (lights come from ceiling lights).
            if (Version >= 8 && !R->TryGetBoolField(TEXT("roomLight"), Room.bRoomLight))
                return false;
            if (Version == 2)
                for (int32 I = 0; I < Room.Polygon.Num(); ++I)
                {
                    auto A = Room.Polygon[I], B = Room.Polygon[(I + 1) % Room.Polygon.Num()];
                    if (!((A.X == B.X) ^ (A.Y == B.Y)))
                        return false;
                }
            S.Rooms.Add(Room);
        }
        for (const auto &V : *Openings)
        {
            Object R;
            FOpening P;
            FString Kind;
            if (!Row(V, R) ||
                !(Version >= 8
                  ? Keys(R, {TEXT("id"), TEXT("wallId"), TEXT("otherWallId"), TEXT("kind"), TEXT("offsetMm"), TEXT("widthMm"),
                       TEXT("heightMm"), TEXT("sillMm"), TEXT("hingeAtEnd"), TEXT("swingInward"), TEXT("windowType"), TEXT("closed"),
                       TEXT("doorType")}, Version >= 12 ? TEXT("positionLocked") : nullptr)
                  : Version >= 7
                  ? Keys(R, {TEXT("id"), TEXT("wallId"), TEXT("otherWallId"), TEXT("kind"), TEXT("offsetMm"), TEXT("widthMm"),
                       TEXT("heightMm"), TEXT("sillMm"), TEXT("hingeAtEnd"), TEXT("swingInward"), TEXT("windowType"), TEXT("closed")})
                  : Version >= 5
                  ? Keys(R, {TEXT("id"), TEXT("wallId"), TEXT("otherWallId"), TEXT("kind"), TEXT("offsetMm"), TEXT("widthMm"),
                       TEXT("heightMm"), TEXT("sillMm"), TEXT("hingeAtEnd"), TEXT("swingInward"), TEXT("windowType")})
                  : Keys(R, {TEXT("id"), TEXT("wallId"), TEXT("otherWallId"), TEXT("kind"), TEXT("offsetMm"), TEXT("widthMm"),
                       TEXT("heightMm"), TEXT("sillMm"), TEXT("hingeAtEnd"), TEXT("swingInward")})) ||
                !Id(R, TEXT("id"), P.Id) || !Id(R, TEXT("wallId"), P.WallId) ||
                !Id(R, TEXT("otherWallId"), P.OtherWallId, true) || !R->TryGetStringField(TEXT("kind"), Kind) ||
                (Kind != TEXT("door") && Kind != TEXT("window")) || !R->TryGetNumberField(TEXT("offsetMm"), P.Offset) ||
                !R->TryGetNumberField(TEXT("widthMm"), P.Width) || !R->TryGetNumberField(TEXT("heightMm"), P.Height) ||
                !R->TryGetNumberField(TEXT("sillMm"), P.Sill) ||
                !R->TryGetBoolField(TEXT("hingeAtEnd"), P.HingeAtEnd) ||
                !R->TryGetBoolField(TEXT("swingInward"), P.SwingInward))
                return false;
            if (Version >= 12 && !R->TryGetBoolField(TEXT("positionLocked"), P.bPositionLocked)) return false;
            if (Version >= 7 && !R->TryGetBoolField(TEXT("closed"), P.Closed))
                return false;
            P.Kind = Kind == TEXT("door") ? EOpeningKind::Door : EOpeningKind::Window;
            if (Version >= 5)
            {
                FString Type;
                if (!R->TryGetStringField(TEXT("windowType"), Type)) return false;
                bool Found = false;
                for (const auto Candidate : {EWindowType::Generic, EWindowType::SlidingFullHeight, EWindowType::SlidingWaist,
                                            EWindowType::Fixed, EWindowType::Casement})
                    if (Type == WindowTypeKey(Candidate)) { P.WindowType = Candidate; Found = true; }
                if (!Found) return false;
            }
            if (Version >= 8)
            {
                FString Type;
                if (!R->TryGetStringField(TEXT("doorType"), Type)) return false;
                bool Found = false;
                for (const auto Candidate : {EDoorType::Hinged, EDoorType::Sliding, EDoorType::Closet, EDoorType::Entrance})
                    if (Type == DoorTypeKey(Candidate)) { P.DoorType = Candidate; Found = true; }
                if (!Found || (P.Kind == EOpeningKind::Window && P.DoorType != EDoorType::Hinged)) return false;
            }
            S.Openings.Add(P);
        }
        for (const auto &V : *Items)
        {
            Object R;
            FItem I;
            if (!Row(V, R) ||
                !(Version >= 11 ? Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("assetVersionId"), TEXT("xMm"), TEXT("zMm"),
                                           TEXT("yawRad"), TEXT("baseHeightMm"), TEXT("priceYen")},
                                          Version >= 12 ? TEXT("positionLocked") : nullptr)
                  : Version >= 6 ? Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("assetVersionId"), TEXT("xMm"), TEXT("zMm"), TEXT("yawRad"), TEXT("baseHeightMm")})
                    : Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("assetVersionId"), TEXT("xMm"), TEXT("zMm"), TEXT("yawRad")})) ||
                !Id(R, TEXT("id"), I.Id) || !Id(R, TEXT("roomId"), I.RoomId) ||
                !R->TryGetStringField(TEXT("assetVersionId"), I.AssetId) || !R->TryGetNumberField(TEXT("xMm"), I.X) ||
                !R->TryGetNumberField(TEXT("zMm"), I.Z) || !R->TryGetNumberField(TEXT("yawRad"), I.Yaw))
                return false;
            if (Version >= 6 && !R->TryGetNumberField(TEXT("baseHeightMm"), I.BaseHeight)) return false;
            if (Version >= 12 && !R->TryGetBoolField(TEXT("positionLocked"), I.bPositionLocked)) return false;
            if (Version >= 11)
            {
                double Price = 0;
                if (!R->TryGetNumberField(TEXT("priceYen"), Price) || !FMath::IsFinite(Price) ||
                    Price < -1 || Price > MAX_int32 || Price != FMath::FloorToDouble(Price)) return false;
                I.PriceYen = static_cast<int32>(Price);
            }
            S.Items.Add(I);
        }
        TSet<FString> AssetIds;
        for (const auto &V : *Assets)
        {
            Object R;
            FString Id, Hash;
            if (!Row(V, R) || !Keys(R, {TEXT("id"), TEXT("manifestHash")}) || !R->TryGetStringField(TEXT("id"), Id) ||
                Id.IsEmpty() || Id.Len() > 100 || AssetIds.Contains(Id) ||
                !R->TryGetStringField(TEXT("manifestHash"), Hash) || Hash.IsEmpty())
                return false;
            AssetIds.Add(Id);
            // Older saves kept registrations after the last instance was removed. They don't need those files.
            if (GeneratedReference(Id, Hash) && !S.UsesAsset(Id))
                continue;
            FAsset A;
            if (!Resolve(Resolver, Id, Hash, A, E) || A.Id != Id || A.ManifestHash != Hash)
                return false;
            S.Assets.Add(MoveTemp(A));
        }
    }
    else
        return false;
    if (Version >= 3)
    {
        const TArray<TSharedPtr<FJsonValue>> *Columns, *Lights;
        if (!Array(O, TEXT("columns"), Columns, 128) || !Array(O, TEXT("lights"), Lights, 64))
            return false;
        for (const auto &V : *Columns)
        {
            Object R;
            FColumn C;
            if (!Row(V, R) ||
                !Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("xMm"), TEXT("zMm"), TEXT("widthMm"), TEXT("depthMm"),
                          TEXT("heightMm"), TEXT("yawRad"), TEXT("finish")}) ||
                !Id(R, TEXT("id"), C.Id) || !Id(R, TEXT("roomId"), C.RoomId) ||
                !Integer(R, TEXT("finish"), C.Finish, 4) || !R->TryGetNumberField(TEXT("xMm"), C.X) ||
                !R->TryGetNumberField(TEXT("zMm"), C.Z) || !R->TryGetNumberField(TEXT("widthMm"), C.Width) ||
                !R->TryGetNumberField(TEXT("depthMm"), C.Depth) || !R->TryGetNumberField(TEXT("heightMm"), C.Height) ||
                !R->TryGetNumberField(TEXT("yawRad"), C.Yaw))
                return false;
            S.Columns.Add(C);
        }
        for (const auto &V : *Lights)
        {
            Object R;
            FLight L;
            if (!Row(V, R) ||
                !(Version >= 10
                      ? Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("xMm"), TEXT("zMm"), TEXT("heightMm"), TEXT("yawRad"),
                                 TEXT("pitchDegrees"), TEXT("lumens"), TEXT("kelvin"), TEXT("area"), TEXT("ceiling"),
                                 TEXT("pendant"), TEXT("on"), TEXT("pendantStyle"), TEXT("diameterMm"), TEXT("switch")},
                                Version >= 13 ? TEXT("pendantDropMm") : nullptr)
                  : Version >= 9
                      ? Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("xMm"), TEXT("zMm"), TEXT("heightMm"), TEXT("yawRad"),
                                 TEXT("pitchDegrees"), TEXT("lumens"), TEXT("kelvin"), TEXT("area"), TEXT("ceiling"),
                                 TEXT("pendant"), TEXT("on"), TEXT("pendantStyle")})
                  : Version >= 8
                      ? Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("xMm"), TEXT("zMm"), TEXT("heightMm"), TEXT("yawRad"),
                                 TEXT("pitchDegrees"), TEXT("lumens"), TEXT("kelvin"), TEXT("area"), TEXT("ceiling"),
                                 TEXT("pendant"), TEXT("on")})
                      : Keys(R, {TEXT("id"), TEXT("roomId"), TEXT("xMm"), TEXT("zMm"), TEXT("heightMm"), TEXT("yawRad"),
                                 TEXT("pitchDegrees"), TEXT("lumens"), TEXT("kelvin"), TEXT("area")})) ||
                !Id(R, TEXT("id"), L.Id) || !Id(R, TEXT("roomId"), L.RoomId) ||
                !R->TryGetBoolField(TEXT("area"), L.bArea) || !R->TryGetNumberField(TEXT("xMm"), L.X) ||
                !R->TryGetNumberField(TEXT("zMm"), L.Z) || !R->TryGetNumberField(TEXT("heightMm"), L.Height) ||
                !R->TryGetNumberField(TEXT("yawRad"), L.Yaw) || !R->TryGetNumberField(TEXT("pitchDegrees"), L.Pitch) ||
                !R->TryGetNumberField(TEXT("lumens"), L.Intensity) ||
                !R->TryGetNumberField(TEXT("kelvin"), L.Temperature))
                return false;
            if (Version >= 8 && (!R->TryGetBoolField(TEXT("ceiling"), L.bCeiling) || !R->TryGetBoolField(TEXT("pendant"), L.bPendant) ||
                                 !R->TryGetBoolField(TEXT("on"), L.bOn) || (L.bPendant && !L.bCeiling)))
                return false;
            if (Version >= 9)
            {
                FString Style;
                bool Found = false;
                if (!R->TryGetStringField(TEXT("pendantStyle"), Style)) return false;
                for (const auto Candidate : {EPendantStyle::Cone, EPendantStyle::Dome, EPendantStyle::Globe, EPendantStyle::Drum})
                    if (Style == PendantStyleKey(Candidate)) { L.PendantStyle = Candidate; Found = true; }
                if (!Found) return false;
            }
            if (Version >= 10 && (!R->TryGetNumberField(TEXT("diameterMm"), L.Diameter) ||
                                  !R->TryGetBoolField(TEXT("switch"), L.bSwitch)))
                return false;
            if (Version >= 13 && (!R->TryGetNumberField(TEXT("pendantDropMm"), L.PendantDropMm) || !FMath::IsFinite(L.PendantDropMm)))
                return false;
            S.Lights.Add(L);
        }
    }
    if (Version >= 4)
    {
        const TArray<TSharedPtr<FJsonValue>> *Strokes, *Cells;
        if (!Array(O, TEXT("strokeWalls"), Strokes, 256) || !Array(O, TEXT("floorCells"), Cells, 8192))
            return false;
        for (const auto &V : *Strokes)
        {
            Object R;
            FScene::FStrokeWall W;
            if (!Row(V, R) ||
                !Keys(R,
                      {TEXT("id"), TEXT("ax"), TEXT("az"), TEXT("bx"), TEXT("bz"), TEXT("heightMm"), TEXT("finish")}) ||
                !Id(R, TEXT("id"), W.Id) || !R->TryGetNumberField(TEXT("ax"), W.A.X) ||
                !R->TryGetNumberField(TEXT("az"), W.A.Y) || !R->TryGetNumberField(TEXT("bx"), W.B.X) ||
                !R->TryGetNumberField(TEXT("bz"), W.B.Y) || !R->TryGetNumberField(TEXT("heightMm"), W.Height) ||
                !Integer(R, TEXT("finish"), W.Finish, 4))
                return false;
            S.StrokeWalls.Add(W);
        }
        for (const auto &V : *Cells)
        {
            Object R;
            FScene::FFloorCell C;
            double X, Z;
            if (!Row(V, R) || !Keys(R, {TEXT("roomId"), TEXT("x"), TEXT("z"), TEXT("finish")}) ||
                !Id(R, TEXT("roomId"), C.RoomId) || !R->TryGetNumberField(TEXT("x"), X) ||
                !R->TryGetNumberField(TEXT("z"), Z) || !FMath::IsFinite(X) || !FMath::IsFinite(Z) ||
                FMath::Abs(X) > 1200 || FMath::Abs(Z) > 1200 || FMath::FloorToDouble(X) != X ||
                FMath::FloorToDouble(Z) != Z || !Integer(R, TEXT("finish"), C.Finish, 3))
                return false;
            C.X = int32(X);
            C.Z = int32(Z);
            S.FloorCells.Add(C);
        }
    }
    if (!Validate(S, E))
        return false;
    for (auto &R : S.Rooms)
    {
        R.Height = Normalize(R.Height);
        for (auto &P : R.Polygon)
        {
            P.X = Normalize(P.X);
            P.Y = Normalize(P.Y);
        }
    }
    for (auto &I : S.Items)
    {
        I.X = Normalize(I.X);
        I.Z = Normalize(I.Z);
        I.BaseHeight = Normalize(I.BaseHeight);
        I.Yaw = FMath::Fmod(I.Yaw, UE_DOUBLE_TWO_PI);
        if (I.Yaw > UE_DOUBLE_PI)
            I.Yaw -= UE_DOUBLE_TWO_PI;
        if (I.Yaw < -UE_DOUBLE_PI)
            I.Yaw += UE_DOUBLE_TWO_PI;
    }
    auto CanonicalYaw = [](double Yaw) {
        Yaw = FMath::Fmod(Yaw, UE_DOUBLE_TWO_PI);
        if (Yaw > UE_DOUBLE_PI)
            Yaw -= UE_DOUBLE_TWO_PI;
        if (Yaw < -UE_DOUBLE_PI)
            Yaw += UE_DOUBLE_TWO_PI;
        return Yaw;
    };
    for (auto &C : S.Columns)
    {
        C.X = Normalize(C.X);
        C.Z = Normalize(C.Z);
        C.Width = Normalize(C.Width);
        C.Depth = Normalize(C.Depth);
        C.Height = Normalize(C.Height);
        C.Yaw = CanonicalYaw(C.Yaw);
    }
    for (auto &L : S.Lights)
    {
        L.X = Normalize(L.X);
        L.Z = Normalize(L.Z);
        L.Height = Normalize(L.Height);
        L.Yaw = CanonicalYaw(L.Yaw);
    }
    if (!Validate(S, E))
        return false;
    Out = MoveTemp(S);
    E.Reset();
    return true;
}
} // namespace Yohaku
