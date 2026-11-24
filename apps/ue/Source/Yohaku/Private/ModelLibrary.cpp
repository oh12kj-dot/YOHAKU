#include "LocalModels.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/SecureHash.h"
#include "Internationalization/Regex.h"
#include "Windows/WindowsHWrapper.h"
namespace Yohaku
{
namespace
{
bool ValidId(const FString &Id)
{
    FRegexMatcher M(FRegexPattern(TEXT("^study-(hy3d|triposr|analytic|mv)-[0-9a-f]{32}$")), Id);
    return M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == Id.Len();
}
}
TArray<FModelProduct> GroupModelLibrary(const TArray<FAsset> &Assets)
{
    TArray<FModelProduct> Groups;
    for (const auto &A : Assets)
    {
        const FString Key = A.ProductId.IsEmpty() ? A.Id : TEXT("flymee:") + A.ProductId +
            FString::Printf(TEXT(":%.6f:%.6f:%.6f"), A.Size.X, A.Size.Y, A.Size.Z);
        auto *Group = Groups.FindByPredicate([&](const auto &G) { return G.Key == Key; });
        if (!Group) { const int32 Index = Groups.AddDefaulted(); Group = &Groups[Index]; Group->Key = Key; Group->Name = A.ProductName.IsEmpty() ? A.Name : A.ProductName; }
        const FString ColorKey = A.VariantId.IsEmpty() ? A.Id : A.VariantId;
        auto *Color = Group->Colors.FindByPredicate([&](const auto &V) { return V.Key == ColorKey; });
        if (!Color) { const int32 Index = Group->Colors.AddDefaulted(); Color = &Group->Colors[Index]; Color->Key = ColorKey; Color->Name = A.VariantName.IsEmpty() ? A.Name : A.VariantName; }
        if (!Color->Versions.ContainsByPredicate([&](const auto &V) { return V.Id == A.Id; })) Color->Versions.Add(A);
    }
    for (auto &Group : Groups)
    {
        Group.Colors.Sort([](const FModelColor &A, const FModelColor &B) { return A.Name == B.Name ? A.Key < B.Key : A.Name < B.Name; });
        for (auto &Color : Group.Colors)
            Color.Versions.Sort([](const FAsset &A, const FAsset &B) { return A.GeneratedAt == B.GeneratedAt ? A.Id < B.Id : A.GeneratedAt > B.GeneratedAt; });
    }
    Groups.Sort([](const FModelProduct &A, const FModelProduct &B) { return A.Name == B.Name ? A.Key < B.Key : A.Name < B.Name; });
    return Groups;
}
bool FLocalModels::ReadHidden(TSet<FString> &Ids, FString &Error)
{
    Ids.Reset();
    const FString Path = Root() / TEXT("library-state.json");
    if (!FPaths::FileExists(Path)) return true;
    FString Json;
    TSharedPtr<FJsonObject> O;
    const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
    FString Format; double Version;
    bool Ok = IFileManager::Get().FileSize(*Path) <= 1024 * 1024 && FFileHelper::LoadFileToString(Json, *Path) && Json.Len() <= 1024 * 1024 &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) && O.IsValid() && O->Values.Num() == 3 &&
        O->TryGetStringField(TEXT("format"), Format) && Format == TEXT("yohaku-model-library") &&
        O->TryGetNumberField(TEXT("version"), Version) && Version == 1 && O->TryGetArrayField(TEXT("hidden"), Rows) && Rows->Num() <= 10000;
    if (Ok) for (const auto &Row : *Rows)
    {
        FString Id;
        if (!Row || !Row->TryGetString(Id) || !ValidId(Id) || Ids.Contains(Id)) { Ok = false; break; }
        Ids.Add(Id);
    }
    if (!Ok) { Error = TEXT("家具一覧の管理情報を読めません。既存のモデルと配置は保持しています。"); return false; }
    return true;
}
bool FLocalModels::SetLibraryHidden(const TArray<FString> &Ids, bool Hidden, FString &Error)
{
    HANDLE Mutex = ::CreateMutexW(nullptr, false, *(TEXT("Local\\YohakuModelLibrary-") + FMD5::HashAnsiString(*Root().ToLower())));
    if (!Mutex) { Error = TEXT("家具一覧を更新できません"); return false; }
    const DWORD Wait = ::WaitForSingleObject(Mutex, 0);
    const bool Owned = Wait == WAIT_OBJECT_0 || Wait == WAIT_ABANDONED;
    if (!Owned) { ::CloseHandle(Mutex); Error = TEXT("別の処理が家具一覧を更新中です"); return false; }
    TSet<FString> Saved;
    bool Ok = ReadHidden(Saved, Error);
    if (Ok) for (const auto &Id : Ids)
    {
        if (!ValidId(Id)) { Error = TEXT("家具IDが不正です"); Ok = false; break; }
        if (Hidden) Saved.Add(Id); else Saved.Remove(Id);
    }
    if (Saved.Num() > 10000) { Error = TEXT("家具一覧の管理上限を超えました"); Ok = false; }
    if (Ok)
    {
        auto O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("format"), TEXT("yohaku-model-library")); O->SetNumberField(TEXT("version"), 1);
        auto Sorted = Saved.Array(); Sorted.Sort();
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const auto &Id : Sorted) Rows.Add(MakeShared<FJsonValueString>(Id));
        O->SetArrayField(TEXT("hidden"), Rows);
        FString Json; FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
        const FString Dest = Root() / TEXT("library-state.json"), Temp = Root() / (TEXT("library-state-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp"));
        Ok = FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
            ::MoveFileExW(*Temp, *Dest, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!Ok) Error = TEXT("家具一覧を保存できません。変更前の一覧を保持しました。");
    }
    ::ReleaseMutex(Mutex); ::CloseHandle(Mutex);
    return Ok;
}
}
