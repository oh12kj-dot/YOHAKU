#include "FileJson.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProductSource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif
namespace Yohaku
{
bool WriteAtomic(const FString &Dest, const FString &Text, FString &Error, bool bReplace)
{
    const FString Temp = Dest + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Dest), true);
    if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("一時ファイルへ保存できません");
        return false;
    }
    bool Ok = false;
#if PLATFORM_WINDOWS
    Ok = ::MoveFileExW(*Temp, *Dest, (bReplace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH) != 0;
#else
    Ok = IFileManager::Get().Move(*Dest, *Temp, bReplace, true) == COPY_OK;
#endif
    if (!Ok)
    {
        IFileManager::Get().Delete(*Temp);
        Error = TEXT("保存ファイルを置換できません。元ファイルは保持しました");
        return false;
    }
    Error.Reset();
    return true;
}

bool ReadStrictUtf8File(const FString &Path, int64 MaxBytes, FString &OutText, FString *Digest)
{
    TArray<uint8> Bytes;
    const int64 Size = IFileManager::Get().FileSize(*Path);
    if (Size < 1 || Size > MaxBytes || !FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() > MaxBytes ||
        Bytes.Contains(0))
        return false;
    if (Digest)
        *Digest = Sha256(Bytes);
    const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    OutText = FString(Decoded.Length(), Decoded.Get());
    const FTCHARToUTF8 Encoded(*OutText);
    return Encoded.Length() == Bytes.Num() && FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()) == 0;
}

bool ReadJsonObjectFile(const FString &Path, int64 MaxBytes, TSharedPtr<FJsonObject> &Out, FString *Digest)
{
    FString Text;
    if (!ReadStrictUtf8File(Path, MaxBytes, Text, Digest))
        return false;
    return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out) && Out.IsValid();
}
} // namespace Yohaku
