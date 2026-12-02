#pragma once
#include "Arrangement.h"

// ADR-044 section 13: "必ず使う" / "使わない" per piece of furniture and per library model, kept per layout in
// <LOCALAPPDATA>/Yohaku/Preferences/arrangement-choices.json (the layout files are not changed). A missing file is empty; a broken
// file is ignored (and left alone); saving writes a temp file and moves it over.
namespace Yohaku
{
class YOHAKUCORE_API FArrangementChoiceStore
{
public:
    static FString DefaultPath();
    // false (with Error) when the file exists but cannot be read: the store is then empty and the file is left as it is.
    bool Load(const FString &Path, FString &Error);
    bool Save(const FString &Path, FString &Error) const;
    FUseChoices Get(const FString &LayoutKey) const;
    // Replaces the layout's choices (Auto entries are not kept). Item choices for items not in KnownItems are dropped when it is given.
    void Set(const FString &LayoutKey, const FString &LayoutName, const FUseChoices &Choices, const TSet<FGuid> *KnownItems = nullptr);
    FString ToJson() const;
    bool FromJson(const FString &Json, FString &Error);

private:
    struct FEntry
    {
        FString Name;
        FUseChoices Choices;
    };
    TMap<FString, FEntry> Layouts;
};
} // namespace Yohaku
