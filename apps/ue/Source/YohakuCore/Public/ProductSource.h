#pragma once
#include "CoreMinimal.h"
class FJsonObject;

namespace Yohaku
{
constexpr int32 ProductBodyLimit = 2 * 1024 * 1024;
struct YOHAKUCORE_API FProductImage
{
    FString Id, Url, Caption;
};
struct YOHAKUCORE_API FProductVariant
{
    FString Id, Name, ImageUrl, GroupName, ImageNote;
    FString SourceIdKind, SourceGroupId, SourceId;
    double WidthMm = 0, DepthMm = 0, HeightMm = 0;
    TArray<FProductImage> Images;
};
struct FProductDimensionEvidence
{
    FString Url, Hash, RetrievedAt, Unit;
    FVector Mm = FVector::ZeroVector;
};
struct YOHAKUCORE_API FProductSource
{
    FString ProductId, Name, Brand, SourceUrl, RetrievedAt, ContentHash, AlternateConfiguration;
    // The page's material field ("張地：ポリエステル\nフレーム：アイアン"), lines separated by "\n", at most 1000 characters.
    // Empty when the page has none (and for records saved before schema 5). Not part of the 3D generation cache key.
    FString MaterialText;
    double WidthMm = 0, DepthMm = 0, HeightMm = 0;
    TArray<FProductVariant> Variants;
    TOptional<FProductDimensionEvidence> DimensionEvidence;
    bool bDimensionsUnresolved = false;
};
// FLYMEe (https://flymee.jp/product/<n>/) or unico (https://www.unico-fan.co.jp/products/<handle>, also under
// /collections/<c>/). Canonical is the form stored with the product.
YOHAKUCORE_API bool ValidateProductUrl(const FString &Input, FString &Canonical, FString &Error);
// unico pages refuse non-browser clients, so they are read from the page the in-app browser loaded.
constexpr int32 UnicoPageLimit = 16 * 1024 * 1024;
YOHAKUCORE_API bool IsUnicoProductUrl(const FString &CanonicalUrl);
YOHAKUCORE_API bool IsUnicoProductId(const FString &ProductId);
YOHAKUCORE_API bool ParseProduct(const TArray<uint8> &Bytes, const FString &Url, FProductSource &Out, FString &Error);
YOHAKUCORE_API FString OfficialDimensionUrl(const FProductSource &Product);
YOHAKUCORE_API bool ParseOfficialDimensionEvidence(const TArray<uint8> &Bytes, FProductSource &Product);
YOHAKUCORE_API FString DescribeDimensionEvidence(const FProductSource &Product, const FProductVariant *Variant = nullptr);
YOHAKUCORE_API FString ProductGenerationBlock(const FProductSource &Product);
YOHAKUCORE_API FString EncodeProduct(const FProductSource &Product);
YOHAKUCORE_API FString Sha256(const TArray<uint8>& Bytes);
YOHAKUCORE_API TSharedRef<FJsonObject> ProductToJson(const FProductSource &Product);
YOHAKUCORE_API bool DecodeProduct(const TSharedPtr<FJsonObject> &Json, FProductSource &Out);
// The user's own furniture ("own-<32hex>"): measured size plus photos copied into the local library as
// "<32hex>.<jpg|png|webp>", addressed as yohaku-own://<32hex>/<file>. No web page is behind it.
YOHAKUCORE_API bool IsOwnedProductId(const FString &ProductId);
YOHAKUCORE_API FString OwnedSourceUrl(const FString &ProductId);
YOHAKUCORE_API bool MakeOwnedProduct(const FString &OwnedId, const FString &Name, double WidthMm, double DepthMm, double HeightMm,
                                     const TArray<FString> &PhotoFiles, const FString &ContentHash, FProductSource &Out,
                                     FString &Error, int32 ReferencePhoto = 0);
} // namespace Yohaku
