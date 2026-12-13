#pragma once
#include "CoreMinimal.h"

// ADR-044 section 2.1: the rules of the arrangement recommendation, and their on/off + weight settings.
// The settings live in <LOCALAPPDATA>/Yohaku/Preferences/arrangement-rules.json (written atomically; a broken file is
// ignored in favour of the defaults and is never deleted).
namespace Yohaku
{
enum class ERuleKind : uint8 { Research, RuleOfThumb };
enum class EHandedness : uint8 { Right, Left };

struct FArrangementRuleInfo
{
    const TCHAR *Key;          // English identifier, stable (written to the settings file)
    const TCHAR *Name;         // Japanese name shown in the settings screen and the score breakdown
    ERuleKind Kind;            // the "研究" / "経験則" mark
    bool bDefaultOn;
    bool bUsedInStage2;        // scored by the "今ある家具" mode (ADR-044 section 11, 2-1)
    bool bSetRule;             // scored by the "家具も選ぶ" mode instead of placement (ADR-044 section 13/14)
    const TCHAR *Description;  // one line
};

// All rules of ADR-044 section 2.1, in the order of its table.
YOHAKUCORE_API const TArray<FArrangementRuleInfo> &ArrangementRuleInfos();
YOHAKUCORE_API const FArrangementRuleInfo *FindArrangementRule(const FString &Key);
// ADR-044 section 13: the rules that only the "家具も選ぶ" mode scores (they depend on which furniture the room holds, not on where it stands).
YOHAKUCORE_API bool ArrangementRuleIsSetRule(const FString &Key);
// Scored by the "家具も選ぶ" mode: the set rules and every rule that the "今ある家具" mode scores.
YOHAKUCORE_API bool ArrangementRuleUsedInSelect(const FString &Key);

struct YOHAKUCORE_API FArrangementSettings
{
    TMap<FString, bool> On;
    TMap<FString, double> Weight;
    EHandedness Hand = EHandedness::Right;

    FArrangementSettings();
    bool IsOn(const FString &Key) const;
    double WeightOf(const FString &Key) const;
    // ADR-044 section 14: the learned multiplier of the rule (1.0 when nothing was learned) and the weight the points are multiplied by: weight x multiplier.
    // The multipliers and the taste weights are not part of the rules file; the app sets them from the taste store (FArrangementTasteStore::ApplyTo)
    // before it calls the planner. Reset learning = set them empty again.
    TMap<FString, double> Multiplier;
    TMap<FString, double> TasteWeight; // feature name -> v (section 14); empty: nothing learned, the rule "好み（学習）" scores 0
    double MultiplierOf(const FString &Key) const;
    double EffectiveWeight(const FString &Key) const { return WeightOf(Key) * MultiplierOf(Key); }
    bool HasTaste() const;
    // "規則を初期設定に戻す": only the on/off switches. Learned weights and the handedness stay.
    void ResetOnOff();
    // The settings screen warns when both opposite rules are on (their points are still both counted).
    bool HeightRulesConflict() const;

    static FString DefaultPath();
    // A missing file gives the defaults (true). A broken file gives the defaults, returns false with Error, and is left untouched.
    bool Load(const FString &Path, FString &Error);
    // Temp file + move, so a crash never leaves a half-written file.
    bool Save(const FString &Path, FString &Error) const;
    FString ToJson() const;
    bool FromJson(const FString &Json, FString &Error);
};
} // namespace Yohaku
