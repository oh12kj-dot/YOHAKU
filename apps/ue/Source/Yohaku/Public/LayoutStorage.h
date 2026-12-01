#pragma once
#include "CoreMinimal.h"
namespace Yohaku
{
// Several layouts on this PC. Each layout is one scene file in the Layouts folder; saves.json holds the names and
// which one is open. The original current.yohaku.json stays the first layout (id "current"), so older data needs no move.
struct FLayoutSave
{
    FString Id, Name;
    FDateTime Modified;
};
class FLayoutStorage
{
  public:
    // File of the open layout. Save/Load act on it.
    static FString Path();
    static bool Save(const FString &Json, FString &Error, const FString &ExpectedActiveId = FString(),
                     const TOptional<FString> *ExpectedContents = nullptr, TFunction<bool(FString &)> Validate = {});
    static bool WithWriteLock(TFunctionRef<bool(FString &)> Operation, FString &Error);
    static bool Load(FString &Json, FString &Error);

    static FString Folder();
    static TArray<FLayoutSave> List();
    static FString ActiveId();
    static FString ActiveName();
    static bool LoadId(const FString &Id, FString &Json, FString &Error);
    static bool Exists(const FString &Id);
    static bool SetActive(const FString &Id, FString &Error);
    // Writes and rereads a new layout before optionally setting it active.
    static bool Create(const FString &Name, const FString &Json, FString &OutId, FString &Error,
                       bool bOpen = false, TFunction<bool(FString &)> Validate = {});
    static bool Rename(const FString &Id, const FString &Name, FString &Error);
    // The open layout cannot be removed. The file goes to the Recycle Bin.
    static bool Remove(const FString &Id, FString &Error);
    static FString NextName();
    static bool ValidName(const FString &Name, FString &Error);
    // Tests only: use another folder instead of the command line / user folder.
    static void SetFolderForTest(const FString &Folder);
};
} // namespace Yohaku
