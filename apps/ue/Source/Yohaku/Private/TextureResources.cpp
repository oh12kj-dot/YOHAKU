#include "TextureResources.h"
#include "ProductSource.h"
#include "Engine/Texture2D.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Modules/ModuleManager.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Async/ParallelFor.h"
namespace Yohaku
{
void EnsureTextureDecoderLoaded()
{
    FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
}
bool DecodeLocalTexture(const FString &Path, bool SRGB, int32 MaxEdge, FString &Error, bool Mips,
                        const FString &ExpectedHash, int32 ThumbnailEdge, FDecodedTexture &Out, bool CollapseUniform)
{
    auto Fail = [&]() {
        Error = TEXT("画像を読み込めません。家具は置き換えていません。");
        return false;
    };
    const int64 Bytes = IFileManager::Get().FileSize(*Path);
    if (Bytes <= 0 || Bytes > 16 * 1024 * 1024)
        return Fail();
    TArray<uint8> File;
    if (!FFileHelper::LoadFileToArray(File, *Path) || (!ExpectedHash.IsEmpty() && Sha256(File) != ExpectedHash))
        return Fail();
    auto &Images = IsInGameThread() ? FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"))
                                    : FModuleManager::GetModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    const auto Format = Images.DetectImageFormat(File.GetData(), File.Num());
    if (Format == EImageFormat::Invalid)
        return Fail();
    auto Decoder = Images.CreateImageWrapper(Format);
    if (!Decoder.IsValid() || !Decoder->SetCompressed(File.GetData(), File.Num()))
        return Fail();
    int32 W = Decoder->GetWidth(), H = Decoder->GetHeight();
    if (W <= 0 || H <= 0 || W > MaxEdge || H > MaxEdge || int64(W) * H > 16000000)
        return Fail();
    TArray64<uint8> Pixels;
    if (!Decoder->GetRaw(ERGBFormat::BGRA, 8, Pixels) || Pixels.Num() != int64(W) * H * 4)
        return Fail();
    if (ThumbnailEdge > 0 && FMath::Max(W, H) > ThumbnailEdge)
    {
        const double Scale = double(ThumbnailEdge) / FMath::Max(W, H);
        const int32 TW = FMath::Max(1, FMath::RoundToInt(W * Scale)), TH = FMath::Max(1, FMath::RoundToInt(H * Scale));
        TArray64<uint8> Small;
        Small.SetNumUninitialized(int64(TW) * TH * 4);
        for (int32 Y = 0; Y < TH; ++Y)
            for (int32 X = 0; X < TW; ++X)
            {
                const int32 SX = FMath::Min(W - 1, FMath::FloorToInt((X + .5) * W / TW)),
                            SY = FMath::Min(H - 1, FMath::FloorToInt((Y + .5) * H / TH));
                FMemory::Memcpy(Small.GetData() + (int64(Y) * TW + X) * 4, Pixels.GetData() + (int64(SY) * W + SX) * 4,
                                4);
            }
        Pixels = MoveTemp(Small);
        W = TW;
        H = TH;
    }
    FDecodedTexture Result;
    Result.Width = W;
    Result.Height = H;
    Result.SRGB = SRGB;
    // A single-colour map (44% of generated maps: constant metallic/roughness/normal) yields a single-colour mip
    // whose value is the same 2x2 average every pixel computes, so it is computed once per level (ADR-041).
    bool Uniform = Mips && Pixels.Num() >= 4;
    if (Uniform)
    {
        const uint32 *Words = reinterpret_cast<const uint32 *>(Pixels.GetData());
        for (int64 I = 1, N = Pixels.Num() / 4; I < N && Uniform; ++I) Uniform = Words[I] == Words[0];
    }
    // Only opt-in linear material maps use one texel. File validation still uses the original image.
    if (CollapseUniform && Uniform && !SRGB)
    {
        Result.Width = Result.Height = 1;
        auto &Texel = Result.Mips.AddDefaulted_GetRef();
        Texel.Append(Pixels.GetData(), 4);
        Out = MoveTemp(Result);
        return true;
    }
    auto Average = [SRGB](const uint8 *Q[4]) {
        FLinearColor Sum(0, 0, 0, 0);
        for (int32 K = 0; K < 4; ++K)
        {
            FColor C(Q[K][2], Q[K][1], Q[K][0], Q[K][3]);
            Sum += SRGB ? FLinearColor(C) : FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
        }
        return (Sum * .25f).ToFColor(SRGB);
    };
    int32 Width = W, Height = H;
    while (Mips && (Width > 1 || Height > 1))
    {
        const int32 NextWidth = FMath::Max(1, Width / 2), NextHeight = FMath::Max(1, Height / 2);
        TArray64<uint8> Next;
        Next.SetNumUninitialized(int64(NextWidth) * NextHeight * 4);
        if (Uniform)
        {
            const uint8 *Q[4] = {Pixels.GetData(), Pixels.GetData(), Pixels.GetData(), Pixels.GetData()};
            const auto C = Average(Q);
            const uint8 Value[4] = {C.B, C.G, C.R, C.A};
            for (int64 At = 0; At < Next.Num(); At += 4) FMemory::Memcpy(Next.GetData() + At, Value, 4);
        }
        else
            // Rows are independent; the per-pixel arithmetic and order are unchanged.
            ParallelFor(NextHeight, [&](int32 Y) {
                for (int32 X = 0; X < NextWidth; ++X)
                {
                    const uint8 *Q[4];
                    for (int32 DY = 0; DY < 2; ++DY)
                        for (int32 DX = 0; DX < 2; ++DX)
                            Q[DY * 2 + DX] = Pixels.GetData() +
                                (int64(FMath::Min(Height - 1, Y * 2 + DY)) * Width + FMath::Min(Width - 1, X * 2 + DX)) * 4;
                    const auto C = Average(Q);
                    const int64 At = (int64(Y) * NextWidth + X) * 4;
                    Next[At] = C.B;
                    Next[At + 1] = C.G;
                    Next[At + 2] = C.R;
                    Next[At + 3] = C.A;
                }
            });
        Result.Mips.Add(MoveTemp(Pixels));
        Width = NextWidth;
        Height = NextHeight;
        Pixels = MoveTemp(Next);
    }
    Result.Mips.Add(MoveTemp(Pixels));
    Out = MoveTemp(Result);
    return true;
}
UTexture2D *CreateDecodedTexture(FDecodedTexture &&Decoded)
{
    check(IsInGameThread());
    if (Decoded.Mips.IsEmpty() || Decoded.Mips[0].Num() != int64(Decoded.Width) * Decoded.Height * 4)
        return nullptr;
    auto *Texture = UTexture2D::CreateTransient(Decoded.Width, Decoded.Height, PF_B8G8R8A8);
    if (!Texture)
        return nullptr;
    auto *Data = Texture->GetPlatformData();
    auto &First = Data->Mips[0];
    void *FirstBytes = First.BulkData.Lock(LOCK_READ_WRITE);
    FMemory::Memcpy(FirstBytes, Decoded.Mips[0].GetData(), Decoded.Mips[0].Num());
    First.BulkData.Unlock();
    int32 Width = Decoded.Width, Height = Decoded.Height;
    for (int32 Level = 1; Level < Decoded.Mips.Num(); ++Level)
    {
        Width = FMath::Max(1, Width / 2);
        Height = FMath::Max(1, Height / 2);
        auto *Mip = new FTexture2DMipMap();
        Mip->SizeX = Width;
        Mip->SizeY = Height;
        Mip->SizeZ = 1;
        Data->Mips.Add(Mip);
        Mip->BulkData.Lock(LOCK_READ_WRITE);
        void *Target = Mip->BulkData.Realloc(Decoded.Mips[Level].Num());
        FMemory::Memcpy(Target, Decoded.Mips[Level].GetData(), Decoded.Mips[Level].Num());
        Mip->BulkData.Unlock();
    }
    Texture->SRGB = Decoded.SRGB;
    Texture->NeverStream = true;
    Texture->UpdateResource();
    return Texture;
}
UTexture2D *LoadLocalTexture(const FString &Path, bool SRGB, int32 MaxEdge, FString &Error, bool Mips,
                             const FString &ExpectedHash, int32 ThumbnailEdge)
{
    FDecodedTexture Decoded;
    if (!DecodeLocalTexture(Path, SRGB, MaxEdge, Error, Mips, ExpectedHash, ThumbnailEdge, Decoded))
        return nullptr;
    if (auto *Texture = CreateDecodedTexture(MoveTemp(Decoded)))
        return Texture;
    Error = TEXT("画像を読み込めません。家具は置き換えていません。");
    return nullptr;
}
} // namespace Yohaku
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuMipIdentityTest, "Yohaku.Rendering.MipIdentity",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuMipIdentityTest::RunTest(const FString &)
{
    // The former sequential mip loop, kept here as the reference the faster paths must match byte for byte.
    auto Reference = [](TArray64<uint8> Pixels, int32 Width, int32 Height, bool SRGB) {
        TArray<TArray64<uint8>> Out;
        while (Width > 1 || Height > 1)
        {
            const int32 NW = FMath::Max(1, Width / 2), NH = FMath::Max(1, Height / 2);
            TArray64<uint8> Next; Next.SetNumUninitialized(int64(NW) * NH * 4);
            for (int32 Y = 0; Y < NH; ++Y)
                for (int32 X = 0; X < NW; ++X)
                {
                    FLinearColor Sum(0, 0, 0, 0);
                    for (int32 DY = 0; DY < 2; ++DY)
                        for (int32 DX = 0; DX < 2; ++DX)
                        {
                            const int64 At = (int64(FMath::Min(Height - 1, Y * 2 + DY)) * Width + FMath::Min(Width - 1, X * 2 + DX)) * 4;
                            FColor C(Pixels[At + 2], Pixels[At + 1], Pixels[At], Pixels[At + 3]);
                            Sum += SRGB ? FLinearColor(C) : FLinearColor(C.R / 255.f, C.G / 255.f, C.B / 255.f, C.A / 255.f);
                        }
                    const auto C = (Sum * .25f).ToFColor(SRGB);
                    const int64 At = (int64(Y) * NW + X) * 4;
                    Next[At] = C.B; Next[At + 1] = C.G; Next[At + 2] = C.R; Next[At + 3] = C.A;
                }
            Out.Add(Next); Pixels = MoveTemp(Next); Width = NW; Height = NH;
        }
        return Out;
    };
    auto &Images = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
    const FString Folder = FPaths::ProjectSavedDir() / TEXT("MipIdentityTest");
    IFileManager::Get().MakeDirectory(*Folder, true);
    FRandomStream Random(7);
    struct FCase { int32 W, H; bool Uniform, SRGB; };
    for (const FCase Case : {FCase{257, 129, false, true}, FCase{256, 256, false, false}, FCase{300, 77, true, true}, FCase{64, 64, true, false}})
    {
        TArray64<uint8> Rgba; Rgba.SetNumUninitialized(int64(Case.W) * Case.H * 4);
        for (int64 I = 0; I < Rgba.Num(); ++I) Rgba[I] = Case.Uniform ? uint8(I % 4 == 3 ? 255 : 37 + 50 * (I % 4)) : uint8(Random.RandRange(0, 255));
        auto Encoder = Images.CreateImageWrapper(EImageFormat::PNG);
        Encoder->SetRaw(Rgba.GetData(), Rgba.Num(), Case.W, Case.H, ERGBFormat::RGBA, 8);
        const TArray64<uint8> &Png = Encoder->GetCompressed();
        const FString Path = Folder / FString::Printf(TEXT("case-%dx%d.png"), Case.W, Case.H);
        FFileHelper::SaveArrayToFile(TArrayView<const uint8>(Png.GetData(), int32(Png.Num())), *Path);
        Yohaku::FDecodedTexture Decoded; FString Error;
        if (!Yohaku::DecodeLocalTexture(Path, Case.SRGB, 4096, Error, true, FString(), 0, Decoded)) { AddError(Error); continue; }
        const auto Expected = Reference(Decoded.Mips[0], Case.W, Case.H, Case.SRGB);
        bool Same = Expected.Num() + 1 == Decoded.Mips.Num();
        for (int32 Level = 0; Same && Level < Expected.Num(); ++Level) Same = Expected[Level] == Decoded.Mips[Level + 1];
        TestTrue(FString::Printf(TEXT("Mips identical %dx%d uniform=%d srgb=%d"), Case.W, Case.H, Case.Uniform, Case.SRGB), Same);

        Yohaku::FDecodedTexture Compact;
        if (!Yohaku::DecodeLocalTexture(Path, Case.SRGB, 4096, Error, true, FString(), 0, Compact, true))
        {
            AddError(Error);
            continue;
        }
        if (Case.Uniform && !Case.SRGB)
            TestTrue(TEXT("Uniform linear map keeps the exact texel in one mip"),
                     Compact.Width == 1 && Compact.Height == 1 && Compact.Mips.Num() == 1 &&
                         Compact.Mips[0].Num() == 4 &&
                         FMemory::Memcmp(Compact.Mips[0].GetData(), Decoded.Mips[0].GetData(), 4) == 0);
        else
            TestTrue(TEXT("Nonuniform and sRGB maps keep all original mips"),
                     Compact.Width == Case.W && Compact.Height == Case.H && Compact.Mips == Decoded.Mips);
    }
    IFileManager::Get().DeleteDirectory(*Folder, false, true);
    return true;
}
#endif
