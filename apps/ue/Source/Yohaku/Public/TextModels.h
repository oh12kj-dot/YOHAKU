#pragma once
#include "CoreMinimal.h"
#include "SceneDocument.h"
#include "HAL/PlatformProcess.h"
#include "WorkerProcess.h"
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
    bool Busy() const { return Worker.Busy(); }
    FString Status;
    TOptional<FAsset> Result;
  private:
    FYohakuWorkerProcess Worker;
    FString Directory;
};
}
