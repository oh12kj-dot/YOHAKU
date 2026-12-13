#pragma once
#include "CoreMinimal.h"
class UTexture2D;
namespace Yohaku
{
// CPU-side result of reading, verifying and decoding an image (BGRA8, mip chain when requested).
struct FDecodedTexture
{
    int32 Width = 0, Height = 0;
    bool SRGB = false;
    TArray<TArray64<uint8>> Mips;
};
// Safe to call from worker threads once the ImageWrapper module is loaded (EnsureTextureDecoderLoaded on the game thread).
bool DecodeLocalTexture(const FString& Path, bool SRGB, int32 MaxEdge, FString& Error, bool Mips, const FString& ExpectedHash,
                        int32 ThumbnailEdge, FDecodedTexture& Out, bool CollapseUniform = false);
void EnsureTextureDecoderLoaded();
// Game thread only.
UTexture2D* CreateDecodedTexture(FDecodedTexture&& Decoded);
UTexture2D* LoadLocalTexture(const FString& Path, bool SRGB, int32 MaxEdge, FString& Error, bool Mips = true, const FString& ExpectedHash = FString(), int32 ThumbnailEdge = 0);
}
