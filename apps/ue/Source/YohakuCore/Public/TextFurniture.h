#pragma once
#include "SceneDocument.h"
namespace Yohaku
{
// Versioned recipes are self-contained asset references in existing scene files.
YOHAKUCORE_API bool ResolveTextFurniture(const FString &Id, const FString &Hash, FAsset &Out, FString &Error);
YOHAKUCORE_API bool ParseTextFurniture(const FString &Text, FAsset &Out, FString &Error);
}
