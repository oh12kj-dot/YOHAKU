#pragma once
#include "Arrangement.h"

// ADR-044 section 14: what the arrangement recommendation has learned about the user's taste, kept in
// <LOCALAPPDATA>/Yohaku/Preferences/arrangement-taste.json (schema 1; written through a temp file; a broken file is not read, is kept as
// "<name>.broken" by the app layer and counts as "nothing learned"). Two kinds of learning:
//   1. a multiplier m_r per scored rule (0.5 .. 2.0, start 1.0), both modes
//   2. a weight v_f per look feature of the furniture set (-3 .. 3, start 0), "家具も選ぶ" mode only (the rule 「好み（学習）」)
// The planner never reads this store: ApplyTo() copies the numbers into FArrangementSettings, the one input of the planner.
namespace Yohaku
{
// The fixed list of look features of a furniture set, in the order of FArrangePlan::Features: one share per taste word of the furniture
// information ("taste:natural", ...), then "lightness", "saturation", "wood_share", "legs_share", "amount".
YOHAKUCORE_API const TArray<FString> &TasteFeatureNames();
YOHAKUCORE_API const TArray<FString> &TasteVocabulary(); // the taste words of furniture_profile.py
YOHAKUCORE_API FString TasteFeatureSentence(const FString &Feature, double Weight); // e.g. "北欧のテイストが好み"; empty when Weight is 0

constexpr double TasteLearnRateMultiplier = 0.05; // eta_m
constexpr double TasteLearnRateWeight = 0.3;      // eta_v
constexpr double TasteMultiplierMin = 0.5, TasteMultiplierMax = 2.0;
constexpr double TasteWeightLimit = 3.0;
constexpr int32 TasteMaxPhotos = 6;

enum class ETasteVerdict : uint8 { Applied, Good, Bad }; // 適用 / 良い / 違う

// One run of the recommendation (one set of cards). A plan is learned from once per run, whichever button was pressed first.
struct FTasteRun
{
    TSet<int32> Learned;
};

// What was read from one room photo: nothing of the photo itself is kept (section 14), only this and the hash of its file name.
struct FTastePhoto
{
    FString Hash;
    TArray<FString> Tastes;       // words of TasteVocabulary()
    double Lightness = 0.5;       // 0..1, the same scale as the feature "lightness"
    double Saturation = 0.5;      // 0..1, the same scale as the feature "saturation"
    FString Amount;               // "few" | "normal" | "many" | "" (not read: no AI)
    TArray<TPair<FString, double>> Colours; // hex, share
};

class YOHAKUCORE_API FArrangementTasteStore
{
public:
    TMap<FString, double> RuleMultipliers; // only rules that moved away from 1.0
    TMap<FString, double> TasteWeights;    // only features that moved away from 0
    TMap<FString, FTastePhoto> Photos;     // by Hash
    int32 Applied = 0, Good = 0, Bad = 0, PhotoCount = 0; // "history"

    static FString DefaultPath();
    // A missing file is "nothing learned" (true). A file that cannot be read gives false with Error, the store is then empty, and the file is
    // left as it is (the app renames it to ".broken" before it writes a new one).
    bool Load(const FString &Path, FString &Error);
    bool Save(const FString &Path, FString &Error) const;
    FString ToJson() const;
    bool FromJson(const FString &Json, FString &Error);
    void Reset() { *this = FArrangementTasteStore(); }
    // True when nothing is learned at all (no multiplier, no weight, no history, no photo).
    bool IsEmpty() const;

    // Copies the multipliers and weights into the settings the planner reads (replacing whatever was there).
    void ApplyTo(FArrangementSettings &Settings) const;

    // Learns from the plan the user chose. Applied / Good: the plan at Index is preferred over every other plan of the run; Bad: the plan is
    // less liked than every other one (the same update, the other way round). Returns false (and changes nothing) when the plan was learned
    // from already in this run, or Index is not a plan.
    bool Learn(const TArray<FArrangePlan> &Plans, int32 Index, ETasteVerdict Verdict, FTasteRun &Run);
    // Adds what a photo showed to the starting point of the look weights. Returns false (and changes nothing) when a photo with this hash was
    // read before.
    bool AddPhoto(const FTastePhoto &Photo);

    // The three things learned most strongly, as sentences (|m_r - 1| and |v_f| compared, largest first); empty when nothing is worth saying.
    TArray<FString> Sentences(int32 Max = 3) const;
};

// Section 14 "写真から学ぶ": reads the output of room_taste.py (its `photos` array). Entries that failed are skipped (listed in Errors).
YOHAKUCORE_API bool ParseTastePhotos(const FString &Json, TArray<FTastePhoto> &Out, TArray<FString> &Errors, FString &AiState);
} // namespace Yohaku
