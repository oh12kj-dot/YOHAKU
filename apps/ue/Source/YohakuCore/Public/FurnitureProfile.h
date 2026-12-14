#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Per-model furniture information written by apps/ue/Tools/furniture_profile.py (ADR-044 sections 9 and 10).
// The file lives next to the models as furniture-profiles.json; this reader never writes it.
namespace Yohaku
{
enum class EFurnitureCategory : uint8
{
    Sofa, Armchair, Chair, Stool, DiningTable, CoffeeTable, SideTable, Desk, TvBoard, Tv, OpenShelf, Cabinet, Wardrobe, Bed, Lamp, Plant, Rug, Appliance, Other
};
enum class EFurniturePlacement : uint8 { Wall, Free, Either };

struct FFurnitureColour
{
    double L = 0, A = 0, B = 0;
    FString Hex;
    double Share = 0;
    bool bMetal = false;
};
struct FFurnitureTaste
{
    FString Name;
    double Confidence = 0;
};
// One line of the product page's material field ("張地：ポリエステル" -> part 張地, fabric), ADR-044 section 10.
struct FFurnitureMaterialPart
{
    FString Part, Material, Text;
};
struct FFurnitureProfile
{
    FString ModelId, VersionHash;
    EFurnitureCategory Category = EFurnitureCategory::Other;
    EFurniturePlacement Placement = EFurniturePlacement::Either;
    bool bFrontPositiveY = true; // photo models +Y, text models -Y
    FVector SizeMm = FVector::ZeroVector; // width, depth, height
    bool bHasLegs = false;
    TArray<FFurnitureColour> Colours;
    TArray<FString> Materials;
    TArray<FFurnitureTaste> Tastes;
    FString CategorySource, TastesSource, ColoursSource;
    FString MaterialsSource; // page | ai | colour | text-recipe; empty in files written before ADR-044 section 10
    TArray<FFurnitureMaterialPart> MaterialParts; // only when MaterialsSource is page
    TSharedPtr<FJsonObject> User; // hand-edited values; never overwritten by the profiler
    // The version of the profiler's name rules that wrote the entry (0: written before the version was recorded). An entry older than
    // FurnitureProfileRulesVersion is still used, but the app asks the profiler to rebuild it (its user values survive).
    int32 RulesVersion = 0;
    // The category and/or front came from the user values (user.category, user.front) instead of the profiler.
    bool bUserCategory = false, bUserFront = false;
};
// furniture_profile.py RULES_VERSION: keep the two equal.
constexpr int32 FurnitureProfileRulesVersion = 2;

class YOHAKUCORE_API FFurnitureProfiles
{
public:
    // Reads schema 1. A bad file is rejected as a whole (false, Error); a bad entry is rejected alone and listed in Rejected.
    bool Parse(const FString &Json, FString &Error, TArray<FString> *Rejected = nullptr);
    // Null unless the id exists and its versionHash equals VersionHash (a changed model has no profile until rebuilt).
    const FFurnitureProfile *Find(const FString &ModelId, const FString &VersionHash) const;
    // True when the model has a current profile: Find succeeds and it was written by the current name rules.
    bool IsCurrent(const FString &ModelId, const FString &VersionHash) const
    {
        const FFurnitureProfile *P = Find(ModelId, VersionHash);
        return P && P->RulesVersion >= FurnitureProfileRulesVersion;
    }
    int32 Num() const { return Profiles.Num(); }
    // For tests that need information about models whose version hash is not a file digest (the built-in models). Replaces an entry of the same model.
    void Add(const FFurnitureProfile &Profile) { Profiles.Add(Profile.ModelId, Profile); }

private:
    TMap<FString, FFurnitureProfile> Profiles;
};

YOHAKUCORE_API FString FurnitureCategoryName(EFurnitureCategory);
// ADR-046 section 6: the furniture information of the built-in models (the PSF sofa, revisions 3 and 4, brown and blue-gray), which the profiler
// does not write (their version hash is not a file digest). A model that already has an entry for its version keeps it.
YOHAKUCORE_API void AddBuiltinFurnitureProfiles(FFurnitureProfiles &Profiles);
// Category traits in enum order (see FurnitureProfile.cpp): the seat/storage/walk/tuck/
// lounge/height/legs/in-any-use classifications that were previously hand-written
// predicates scattered across Arrangement.cpp and ArrangementSelect.cpp.
struct FFurnitureCategoryTraits
{
    bool bSeat = false, bStorage = false, bWalkTarget = false, bTuckSeat = false, bTuckTop = false;
    bool bLoungeSeat = false, bRestPlace = false, bHeightFurniture = false, bCanHaveLegs = false, bInAnyUse = false;
};
YOHAKUCORE_API const FFurnitureCategoryTraits &FurnitureCategoryTraits(EFurnitureCategory);
}
