#pragma once
#include "CoreMinimal.h"
#include "SceneDocument.h"
#include "HAL/PlatformProcess.h"
namespace Yohaku
{
class FTextModels
{
  public:
    static FString Root();
    static bool Resolve(const FString &, const FString &, FAsset &, FString &, FString *OriginalPrompt = nullptr);
    static bool Publish(const FString &File, FAsset &, FString &);
    static bool DecodeRecipe(const FString &, FAsset &, FString &, FString *OriginalPrompt = nullptr);
    static TArray<FAsset> List();
};
class FTextGeneration
{
  public:
    ~FTextGeneration() { Cancel(); }
    bool Start(const FString &Prompt, FString &Error);
    void Poll();
    void Cancel();
    bool Busy() const { return Handle.IsValid(); }
    FString Status;
    TOptional<FAsset> Result;
  private:
    void CloseProcessGroup();
    void *ProcessGroup = nullptr;
    FProcHandle Handle;
    FString Directory;
    double Started = 0;
};
}
