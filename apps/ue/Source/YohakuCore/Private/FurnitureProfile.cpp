#include "FurnitureProfile.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace Yohaku
{
namespace
{
const TCHAR *const CategoryNames[] = {TEXT("sofa"), TEXT("armchair"), TEXT("chair"), TEXT("stool"), TEXT("dining_table"), TEXT("coffee_table"),
                                       TEXT("side_table"), TEXT("desk"), TEXT("tv_board"), TEXT("tv"), TEXT("open_shelf"), TEXT("cabinet"), TEXT("wardrobe"),
                                       TEXT("bed"), TEXT("lamp"), TEXT("plant"), TEXT("rug"), TEXT("appliance"), TEXT("other")};
static_assert(UE_ARRAY_COUNT(CategoryNames) == static_cast<int32>(EFurnitureCategory::Other) + 1, "one name per category, in enum order");
// traits order: Seat, Storage, WalkTarget, TuckSeat, TuckTop, LoungeSeat, RestPlace, HeightFurniture, CanHaveLegs, InAnyUse
constexpr FFurnitureCategoryTraits CategoryTraits[] = {
    {true, false, true, false, false, true, true, true, true, true}, // Sofa
    {true, false, true, false, false, true, true, true, true, true}, // Armchair
    {true, false, true, true, false, false, false, true, true, true}, // Chair
    {true, false, true, true, false, false, false, true, true, false}, // Stool
    {false, false, false, false, true, false, false, true, true, true}, // DiningTable
    {false, false, false, false, false, false, false, true, true, true}, // CoffeeTable
    {false, false, false, false, false, false, false, true, true, true}, // SideTable
    {false, false, true, false, true, false, false, true, true, true}, // Desk
    {false, true, false, false, false, false, false, true, true, true}, // TvBoard
    {false, false, false, false, false, false, false, false, false, false}, // Tv
    {false, false, false, false, false, false, false, true, true, true}, // OpenShelf
    {false, true, false, false, false, false, false, true, true, true}, // Cabinet
    {false, true, false, false, false, false, false, true, false, true}, // Wardrobe
    {false, false, true, false, false, false, true, true, true, true}, // Bed
    {false, false, false, false, false, false, false, false, false, true}, // Lamp
    {false, false, false, false, false, false, false, false, false, true}, // Plant
    {false, false, false, false, false, false, false, false, false, false}, // Rug
    {false, false, false, false, false, false, false, false, false, false}, // Appliance
    {false, false, false, false, false, false, false, true, false, false}, // Other
};
static_assert(UE_ARRAY_COUNT(CategoryTraits) == static_cast<int32>(EFurnitureCategory::Other) + 1, "one traits row per category, in enum order");
const TCHAR *const MaterialNames[] = {TEXT("wood"), TEXT("fabric"), TEXT("leather"), TEXT("metal"), TEXT("glass"), TEXT("plastic"), TEXT("stone"), TEXT("other")};
const TCHAR *const TasteNames[] = {TEXT("natural"), TEXT("scandinavian"), TEXT("modern"), TEXT("minimal"), TEXT("industrial"),
                                    TEXT("vintage"), TEXT("japanese"), TEXT("midcentury"), TEXT("classic")};

// furniture_profile.py PLACEMENT: the placement that goes with a category (keep the two equal).
EFurniturePlacement DefaultPlacement(EFurnitureCategory C)
{
    switch (C)
    {
    case EFurnitureCategory::TvBoard:
    case EFurnitureCategory::OpenShelf:
    case EFurnitureCategory::Cabinet:
    case EFurnitureCategory::Wardrobe:
    case EFurnitureCategory::Bed: return EFurniturePlacement::Wall;
    case EFurnitureCategory::CoffeeTable:
    case EFurnitureCategory::DiningTable:
    case EFurnitureCategory::Chair:
    case EFurnitureCategory::Stool: return EFurniturePlacement::Free;
    default: return EFurniturePlacement::Either;
    }
}
template <int32 N> bool OneOf(const FString &S, const TCHAR *const (&List)[N])
{
    for (const TCHAR *Name : List)
        if (S == Name) return true;
    return false;
}
bool OnlyKeys(const FJsonObject &O, std::initializer_list<const TCHAR *> Keys, FString *Unknown = nullptr)
{
    for (const auto &Pair : O.Values)
    {
        bool bKnown = false;
        for (const TCHAR *Key : Keys) bKnown |= FCString::Strcmp(*Pair.Key, Key) == 0;
        if (!bKnown)
        {
            if (Unknown) *Unknown = *Pair.Key;
            return false;
        }
    }
    return true;
}
bool NumberOf(const TSharedPtr<FJsonValue> &V, double Min, double Max, double &Out)
{
    return V.IsValid() && V->Type == EJson::Number && V->TryGetNumber(Out) && FMath::IsFinite(Out) && Out >= Min && Out <= Max;
}
bool Number(const FJsonObject &O, const TCHAR *Key, double Min, double Max, double &Out) { return NumberOf(O.TryGetField(Key), Min, Max, Out); }
bool Text(const FJsonObject &O, const TCHAR *Key, FString &Out)
{
    const auto V = O.TryGetField(Key);
    return V.IsValid() && V->Type == EJson::String && V->TryGetString(Out);
}
bool Bool(const FJsonObject &O, const TCHAR *Key, bool &Out)
{
    const auto V = O.TryGetField(Key);
    return V.IsValid() && V->Type == EJson::Boolean && V->TryGetBool(Out);
}
bool Array(const FJsonObject &O, const TCHAR *Key, const TArray<TSharedPtr<FJsonValue>> *&Out)
{
    const auto V = O.TryGetField(Key);
    return V.IsValid() && V->Type == EJson::Array && V->TryGetArray(Out);
}
TSharedPtr<FJsonObject> ObjectOf(const TSharedPtr<FJsonValue> &V)
{
    return V.IsValid() && V->Type == EJson::Object ? V->AsObject() : nullptr;
}
bool IsHex(const FString &S, int32 Length, bool bHash)
{
    if (S.Len() != Length + (bHash ? 1 : 0) || (bHash && S[0] != TEXT('#'))) return false;
    for (int32 I = bHash ? 1 : 0; I < S.Len(); ++I)
        if (!((S[I] >= TEXT('0') && S[I] <= TEXT('9')) || (S[I] >= TEXT('a') && S[I] <= TEXT('f')))) return false;
    return true;
}

bool ReadEntry(const FString &Id, const FJsonObject &O, FFurnitureProfile &P, FString &Why)
{
    auto Fail = [&](const TCHAR *Reason) { Why = Reason; return false; };
    FString Unknown;
    if (!OnlyKeys(O, {TEXT("versionHash"), TEXT("category"), TEXT("placement"), TEXT("front"), TEXT("sizeMm"), TEXT("hasLegs"), TEXT("colours"),
                      TEXT("materials"), TEXT("materialParts"), TEXT("tastes"), TEXT("sources"), TEXT("user"), TEXT("rulesVersion")}, &Unknown))
    {
        Why = TEXT("unknown key ") + Unknown;
        return false;
    }
    P.ModelId = Id;
    if (Id.IsEmpty() || !Text(O, TEXT("versionHash"), P.VersionHash) || !IsHex(P.VersionHash, 64, false)) return Fail(TEXT("versionHash"));
    FString Category, Placement, Front;
    if (!Text(O, TEXT("category"), Category) || !OneOf(Category, CategoryNames)) return Fail(TEXT("category"));
    for (int32 I = 0; I < UE_ARRAY_COUNT(CategoryNames); ++I)
        if (Category == CategoryNames[I]) P.Category = static_cast<EFurnitureCategory>(I);
    if (!Text(O, TEXT("placement"), Placement) || (Placement != TEXT("wall") && Placement != TEXT("free") && Placement != TEXT("either"))) return Fail(TEXT("placement"));
    P.Placement = Placement == TEXT("wall") ? EFurniturePlacement::Wall : Placement == TEXT("free") ? EFurniturePlacement::Free : EFurniturePlacement::Either;
    if (!Text(O, TEXT("front"), Front) || (Front != TEXT("+y") && Front != TEXT("-y"))) return Fail(TEXT("front"));
    P.bFrontPositiveY = Front == TEXT("+y");

    const TArray<TSharedPtr<FJsonValue>> *Values = nullptr;
    double Size[3];
    if (!Array(O, TEXT("sizeMm"), Values) || Values->Num() != 3) return Fail(TEXT("sizeMm"));
    for (int32 I = 0; I < 3; ++I)
        if (!NumberOf((*Values)[I], 0.001, 100000, Size[I])) return Fail(TEXT("sizeMm"));
    P.SizeMm = FVector(Size[0], Size[1], Size[2]);
    if (!Bool(O, TEXT("hasLegs"), P.bHasLegs)) return Fail(TEXT("hasLegs"));

    if (!Array(O, TEXT("colours"), Values) || Values->Num() < 1 || Values->Num() > 4) return Fail(TEXT("colours"));
    for (const auto &V : *Values)
    {
        const TSharedPtr<FJsonObject> C = ObjectOf(V);
        const TArray<TSharedPtr<FJsonValue>> *Lab = nullptr;
        FFurnitureColour Colour;
        if (!C || !OnlyKeys(*C, {TEXT("lab"), TEXT("hex"), TEXT("share"), TEXT("metal")}) || !Array(*C, TEXT("lab"), Lab) || Lab->Num() != 3 ||
            !Text(*C, TEXT("hex"), Colour.Hex) || !IsHex(Colour.Hex, 6, true) || !Number(*C, TEXT("share"), 0.0001, 1, Colour.Share) || !Bool(*C, TEXT("metal"), Colour.bMetal))
            return Fail(TEXT("colours"));
        double L, A, B;
        if (!NumberOf((*Lab)[0], 0, 100, L) || !NumberOf((*Lab)[1], -200, 200, A) || !NumberOf((*Lab)[2], -200, 200, B)) return Fail(TEXT("colours.lab"));
        Colour.L = L, Colour.A = A, Colour.B = B;
        P.Colours.Add(Colour);
    }

    if (!Array(O, TEXT("materials"), Values) || Values->Num() > 8) return Fail(TEXT("materials"));
    for (const auto &V : *Values)
    {
        FString Material;
        if (!V.IsValid() || V->Type != EJson::String || !V->TryGetString(Material) || !OneOf(Material, MaterialNames) || P.Materials.Contains(Material)) return Fail(TEXT("materials"));
        P.Materials.Add(Material);
    }
    if (O.HasField(TEXT("materialParts")))
    {
        // Optional (older files lack it): at most 12 lines of the page's material field, each a known material.
        if (!Array(O, TEXT("materialParts"), Values) || Values->Num() > 12) return Fail(TEXT("materialParts"));
        for (const auto &V : *Values)
        {
            const TSharedPtr<FJsonObject> Row = ObjectOf(V);
            FFurnitureMaterialPart Part;
            if (!Row || !OnlyKeys(*Row, {TEXT("part"), TEXT("material"), TEXT("text")}) || !Text(*Row, TEXT("part"), Part.Part) || Part.Part.Len() > 200 ||
                !Text(*Row, TEXT("material"), Part.Material) || !OneOf(Part.Material, MaterialNames) || !Text(*Row, TEXT("text"), Part.Text) || Part.Text.Len() > 1000)
                return Fail(TEXT("materialParts"));
            P.MaterialParts.Add(Part);
        }
    }
    if (!Array(O, TEXT("tastes"), Values) || Values->Num() > 9) return Fail(TEXT("tastes"));
    for (const auto &V : *Values)
    {
        const TSharedPtr<FJsonObject> T = ObjectOf(V);
        FFurnitureTaste Taste;
        if (!T || !OnlyKeys(*T, {TEXT("name"), TEXT("confidence")}) || !Text(*T, TEXT("name"), Taste.Name) || !OneOf(Taste.Name, TasteNames) ||
            !Number(*T, TEXT("confidence"), 0, 1, Taste.Confidence))
            return Fail(TEXT("tastes"));
        P.Tastes.Add(Taste);
    }

    const TSharedPtr<FJsonObject> Sources = ObjectOf(O.TryGetField(TEXT("sources")));
    if (!Sources || !OnlyKeys(*Sources, {TEXT("category"), TEXT("tastes"), TEXT("colours"), TEXT("materials")}) || !Text(*Sources, TEXT("category"), P.CategorySource) ||
        !Text(*Sources, TEXT("tastes"), P.TastesSource) || !Text(*Sources, TEXT("colours"), P.ColoursSource))
        return Fail(TEXT("sources"));
    if (!(P.CategorySource == TEXT("name") || P.CategorySource == TEXT("text-recipe") || P.CategorySource == TEXT("ai") || P.CategorySource == TEXT("user")) ||
        !(P.TastesSource == TEXT("ai") || P.TastesSource == TEXT("user") || P.TastesSource == TEXT("none")) ||
        !(P.ColoursSource == TEXT("texture") || P.ColoursSource == TEXT("text-recipe")))
        return Fail(TEXT("sources value"));
    if (Sources->HasField(TEXT("materials")))
    {
        if (!Text(*Sources, TEXT("materials"), P.MaterialsSource) ||
            !(P.MaterialsSource == TEXT("page") || P.MaterialsSource == TEXT("ai") || P.MaterialsSource == TEXT("colour") || P.MaterialsSource == TEXT("text-recipe")))
            return Fail(TEXT("sources.materials"));
    }
    if (!P.MaterialParts.IsEmpty() && P.MaterialsSource != TEXT("page")) return Fail(TEXT("materialParts without page source"));
    P.User = ObjectOf(O.TryGetField(TEXT("user")));
    if (!P.User) return Fail(TEXT("user"));
    if (O.HasField(TEXT("rulesVersion")))
    {
        double Version = 0;
        if (!Number(O, TEXT("rulesVersion"), 1, 1000, Version) || Version != FMath::FloorToDouble(Version)) return Fail(TEXT("rulesVersion"));
        P.RulesVersion = int32(Version);
    }
    // Hand-edited values win over the profiler's (2026-12-13 review, item 4). A value the reader does not know is ignored, not an error, so a
    // typo in the user values never throws away the whole entry.
    FString UserCategory, UserFront, UserPlacement;
    if (Text(*P.User, TEXT("category"), UserCategory) && OneOf(UserCategory, CategoryNames))
    {
        for (int32 I = 0; I < UE_ARRAY_COUNT(CategoryNames); ++I)
            if (UserCategory == CategoryNames[I]) P.Category = static_cast<EFurnitureCategory>(I);
        P.Placement = DefaultPlacement(P.Category); // the profiler's placement belonged to its category
        P.CategorySource = TEXT("user");
        P.bUserCategory = true;
    }
    if (Text(*P.User, TEXT("placement"), UserPlacement) && (UserPlacement == TEXT("wall") || UserPlacement == TEXT("free") || UserPlacement == TEXT("either")))
        P.Placement = UserPlacement == TEXT("wall") ? EFurniturePlacement::Wall : UserPlacement == TEXT("free") ? EFurniturePlacement::Free : EFurniturePlacement::Either;
    if (Text(*P.User, TEXT("front"), UserFront) && (UserFront == TEXT("+y") || UserFront == TEXT("-y")))
    {
        P.bFrontPositiveY = UserFront == TEXT("+y");
        P.bUserFront = true;
    }
    return true;
}
}

FString FurnitureCategoryName(EFurnitureCategory C) { return CategoryNames[static_cast<int32>(C)]; }

void AddBuiltinFurnitureProfiles(FFurnitureProfiles &Profiles)
{
    // the size of SceneDocument's built-in asset (FAsset::Size), the front of the photo models (RoomSeating: the cushion is on the +Y side), and
    // the base colour of the upholstery material (tools/study/ue_material_v4.py, linear RGB) as CIE Lab (D65) and sRGB; no tastes are known
    struct FBuiltin
    {
        const TCHAR *Id, *Hash, *Hex;
        double L, A, B;
    };
    static const FBuiltin Builtins[] = {{TEXT("study-psf-v4-brown"), TEXT("builtin-v4"), TEXT("#73462A"), 34.28, 16.19, 24.71},
                                        {TEXT("study-psf-v4-blue-gray"), TEXT("builtin-v4"), TEXT("#3C4952"), 30.31, -2.92, -7.16},
                                        {TEXT("study-psf-v3-brown"), TEXT("builtin-v3"), TEXT("#73462A"), 34.28, 16.19, 24.71},
                                        {TEXT("study-psf-v3-blue-gray"), TEXT("builtin-v3"), TEXT("#3C4952"), 30.31, -2.92, -7.16}};
    for (const FBuiltin &B : Builtins)
    {
        if (Profiles.Find(B.Id, B.Hash)) continue;
        FFurnitureProfile P;
        P.ModelId = B.Id;
        P.VersionHash = B.Hash;
        P.Category = EFurnitureCategory::Sofa;
        P.Placement = DefaultPlacement(P.Category);
        P.bFrontPositiveY = true;
        P.SizeMm = FVector(1500, 870, 820);
        FFurnitureColour Colour;
        Colour.L = B.L, Colour.A = B.A, Colour.B = B.B, Colour.Hex = B.Hex, Colour.Share = 1.0;
        P.Colours.Add(Colour);
        P.Materials.Add(TEXT("fabric"));
        P.CategorySource = P.ColoursSource = TEXT("builtin");
        P.RulesVersion = FurnitureProfileRulesVersion;
        Profiles.Add(P);
    }
}
const FFurnitureCategoryTraits &FurnitureCategoryTraits(EFurnitureCategory C) { return CategoryTraits[static_cast<int32>(C)]; }

bool FFurnitureProfiles::Parse(const FString &Json, FString &Error, TArray<FString> *Rejected)
{
    Profiles.Reset();
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) { Error = TEXT("not JSON"); return false; }
    double Schema = 0;
    const TSharedPtr<FJsonObject> Table = ObjectOf(Root->TryGetField(TEXT("profiles")));
    if (!OnlyKeys(*Root, {TEXT("schema"), TEXT("profiles")}) || !Number(*Root, TEXT("schema"), 1, 1, Schema) || !Table) { Error = TEXT("schema 1 expected"); return false; }
    for (const auto &Pair : Table->Values)
    {
        FFurnitureProfile P;
        FString Why;
        const FString Id(*Pair.Key);
        const TSharedPtr<FJsonObject> Entry = ObjectOf(Pair.Value);
        if (Entry.IsValid() && ReadEntry(Id, *Entry, P, Why))
            Profiles.Add(Id, MoveTemp(P));
        else if (Rejected)
            Rejected->Add(Id + TEXT(": ") + (Why.IsEmpty() ? FString(TEXT("not an object")) : Why));
    }
    return true;
}

const FFurnitureProfile *FFurnitureProfiles::Find(const FString &ModelId, const FString &VersionHash) const
{
    const FFurnitureProfile *P = Profiles.Find(ModelId);
    return P && P->VersionHash == VersionHash ? P : nullptr;
}
}
