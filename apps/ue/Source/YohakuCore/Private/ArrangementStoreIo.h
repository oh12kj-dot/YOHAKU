#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
// Shared IO boilerplate for the three preference stores (rules / taste / choices),
// whose Save/Load/DefaultPath/schema-1-header code was byte-identical in triplicate.
namespace Yohaku
{
inline FString PreferencesPath(const TCHAR *FileName)
{
    return FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/Preferences/") + FileName);
}

// Atomic save: temp file in the same directory, then replace.
inline bool SaveStoreJson(const FString &Path, const FString &Json, FString &Error)
{
    IFileManager &Files = IFileManager::Get();
    Files.MakeDirectory(*FPaths::GetPath(Path), true);
    const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("cannot write");
        return false;
    }
    if (!Files.Move(*Path, *Temp, true, true, false, true))
    {
        Files.Delete(*Temp, false, true, true);
        Error = TEXT("cannot replace");
        return false;
    }
    Error.Reset();
    return true;
}

enum class EStoreRead
{
    Loaded,
    Missing, // no file yet: caller keeps defaults
    Failed   // Error set ("unreadable")
};
inline EStoreRead ReadStoreJson(const FString &Path, FString &OutJson, FString &Error)
{
    Error.Reset();
    if (!IFileManager::Get().FileExists(*Path))
        return EStoreRead::Missing;
    if (!FFileHelper::LoadFileToString(OutJson, *Path))
    {
        Error = TEXT("unreadable");
        return EStoreRead::Failed;
    }
    return EStoreRead::Loaded;
}

// Parses JSON and requires schema == 1. Error texts match the stores' originals.
inline bool ParseSchema1Root(const FString &Json, TSharedPtr<FJsonObject> &Root, FString &Error)
{
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid())
    {
        Error = TEXT("not JSON");
        return false;
    }
    double Schema = 0;
    if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1)
    {
        Error = TEXT("schema 1 expected");
        return false;
    }
    return true;
}
} // namespace Yohaku
