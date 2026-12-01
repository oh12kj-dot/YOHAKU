#pragma once

#include "CoreMinimal.h"

namespace Yohaku::GenerationJobStorage
{
struct FJobUsage
{
    FString Id, State, Label;
    bool bText = false;
    int64 Bytes = 0, DuplicateBytes = 0;
};
void Finish(const FString &Job, const FString &State);
void RemovePublishedCopies(const FString &Job, const FString &PublishedDirectory);
void RemovePublishedTextCopy(const FString &Job, const FString &PublishedRecipe);
void Expire(const FString &Root);
TArray<FJobUsage> Inspect(const FString &PhotoRoot, const FString &TextRoot);
int64 CleanLegacy(const FString &Root, const FJobUsage &Entry);
}
