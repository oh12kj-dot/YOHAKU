#include "LayoutStorage.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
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
namespace
{
const TCHAR *Suffix = TEXT(".yohaku.json");
const TCHAR *FirstId = TEXT("current");
FString TestFolder;

bool ValidId(const FString &Id)
{
    if (Id == FirstId) return true;
    if (Id.Len() != 32) return false;
    for (TCHAR C : Id)
        if (!FChar::IsHexDigit(C)) return false;
    return true;
}
FString FileOf(const FString &Id) { return FLayoutStorage::Folder() / Id + Suffix; }
FString IndexPath() { return FLayoutStorage::Folder() / TEXT("saves.json"); }

FString LayoutLockName()
{
    FString Folder = FPaths::ConvertRelativePathToFull(FLayoutStorage::Folder());
    FPaths::NormalizeDirectoryName(Folder);
    FPaths::CollapseRelativeDirectories(Folder);
    return FString::Printf(TEXT("Yohaku.Layouts.%08x"), GetTypeHash(Folder.ToLower()));
}

bool WriteAtomic(const FString &Dest, const FString &Text, FString &Error, bool bReplace = true)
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
    return true;
}

struct FIndex
{
    FString Active;
    TArray<FLayoutSave> Saves;
};

// Index on disk, reconciled with the files that exist. An unreadable index only loses names, never layouts.
FIndex ReadIndex()
{
    FIndex Out;
    TMap<FString, FString> Names;
    TArray<FString> Order;
    FString Json;
    TSharedPtr<FJsonObject> O;
    if (IFileManager::Get().FileSize(*IndexPath()) <= 1024 * 1024 && FFileHelper::LoadFileToString(Json, *IndexPath()) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) && O.IsValid())
    {
        FString Format;
        double Version = 0;
        const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
        if (O->TryGetStringField(TEXT("format"), Format) && Format == TEXT("yohaku-layout-saves") &&
            O->TryGetNumberField(TEXT("version"), Version) && Version == 1 && O->TryGetArrayField(TEXT("saves"), Rows))
        {
            O->TryGetStringField(TEXT("active"), Out.Active);
            for (const auto &Row : *Rows)
            {
                const TSharedPtr<FJsonObject> *R = nullptr;
                FString Id, Name, Ignored;
                if (Row && Row->TryGetObject(R) && (*R)->TryGetStringField(TEXT("id"), Id) &&
                    (*R)->TryGetStringField(TEXT("name"), Name) && ValidId(Id) && !Names.Contains(Id) &&
                    FLayoutStorage::ValidName(Name, Ignored))
                {
                    Names.Add(Id, Name);
                    Order.Add(Id);
                }
            }
        }
    }
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(FLayoutStorage::Folder() / FString(TEXT("*")) + Suffix), true, false);
    TSet<FString> OnDisk;
    for (const auto &F : Files)
    {
        const FString Id = F.LeftChop(FCString::Strlen(Suffix));
        if (ValidId(Id)) OnDisk.Add(Id);
    }
    TArray<FString> Extra = OnDisk.Array();
    Extra.Sort([](const FString &A, const FString &B) { return A == FirstId || (B != FirstId && A < B); });
    for (const auto &Id : Extra)
        if (!Names.Contains(Id)) Order.Add(Id);
    TSet<FString> Used;
    for (const auto &[Id, Name] : Names) Used.Add(Name.ToLower());
    for (const auto &Id : Order)
    {
        if (!OnDisk.Contains(Id)) continue;
        FLayoutSave S;
        S.Id = Id;
        if (const FString *Name = Names.Find(Id))
            S.Name = *Name;
        else
        {
            for (int32 N = 1; S.Name.IsEmpty(); ++N)
            {
                const FString Candidate = FString::Printf(TEXT("レイアウト%d"), N);
                if (!Used.Contains(Candidate.ToLower())) { S.Name = Candidate; Used.Add(Candidate.ToLower()); }
            }
        }
        S.Modified = IFileManager::Get().GetTimeStamp(*FileOf(Id));
        Out.Saves.Add(S);
    }
    if (!Out.Saves.ContainsByPredicate([&](const FLayoutSave &S) { return S.Id == Out.Active; }))
        Out.Active = Out.Saves.ContainsByPredicate([](const FLayoutSave &S) { return S.Id == FirstId; }) || Out.Saves.IsEmpty()
                         ? FString(FirstId) : Out.Saves[0].Id;
    return Out;
}

bool WriteIndex(const FIndex &Index, FString &Error)
{
    auto O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("format"), TEXT("yohaku-layout-saves"));
    O->SetNumberField(TEXT("version"), 1);
    O->SetStringField(TEXT("active"), Index.Active);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const auto &S : Index.Saves)
    {
        auto R = MakeShared<FJsonObject>();
        R->SetStringField(TEXT("id"), S.Id);
        R->SetStringField(TEXT("name"), S.Name);
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    O->SetArrayField(TEXT("saves"), Rows);
    FString Text;
    FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Text));
    if (!WriteAtomic(IndexPath(), Text, Error))
    {
        Error = TEXT("レイアウトの一覧を保存できません");
        return false;
    }
    return true;
}
FLayoutSave *Find(FIndex &Index, const FString &Id)
{
    return Index.Saves.FindByPredicate([&](const FLayoutSave &S) { return S.Id == Id; });
}
bool NameTaken(const FIndex &Index, const FString &Name, const FString &Except)
{
    return Index.Saves.ContainsByPredicate([&](const FLayoutSave &S) { return S.Id != Except && S.Name.ToLower() == Name.ToLower(); });
}
} // namespace

void FLayoutStorage::SetFolderForTest(const FString &Folder) { TestFolder = Folder; }

FString FLayoutStorage::Folder()
{
    FString Root = TestFolder;
    if (Root.IsEmpty() && !FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root))
        Root = FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/Layouts");
    return FPaths::ConvertRelativePathToFull(Root);
}
FString FLayoutStorage::Path() { return FileOf(ActiveId()); }
FString FLayoutStorage::ActiveId() { return ReadIndex().Active; }
FString FLayoutStorage::ActiveName()
{
    FIndex Index = ReadIndex();
    const FLayoutSave *S = Find(Index, Index.Active);
    return S ? S->Name : NextName();
}
TArray<FLayoutSave> FLayoutStorage::List() { return ReadIndex().Saves; }

bool FLayoutStorage::ValidName(const FString &Name, FString &Error)
{
    const FString Trimmed = Name.TrimStartAndEnd();
    if (Trimmed.IsEmpty() || Trimmed.Len() > 40 || Trimmed != Name)
    {
        Error = TEXT("レイアウトの名前は1〜40文字にしてください");
        return false;
    }
    for (TCHAR C : Name)
        if (C < 32 || C == 127)
        {
            Error = TEXT("レイアウトの名前に使えない文字があります");
            return false;
        }
    return true;
}
FString FLayoutStorage::NextName()
{
    const FIndex Index = ReadIndex();
    for (int32 N = Index.Saves.Num() + 1;; ++N)
    {
        const FString Name = FString::Printf(TEXT("レイアウト%d"), N);
        if (!NameTaken(Index, Name, FString())) return Name;
    }
}

bool FLayoutStorage::WithWriteLock(TFunctionRef<bool(FString &)> Operation, FString &Error)
{
    const FSystemWideCriticalSection Lock(LayoutLockName(), FTimespan::FromSeconds(1));
    if (!Lock.IsValid()) { Error = TEXT("別のウィンドウでレイアウトを処理しています"); return false; }
    return Operation(Error);
}
bool FLayoutStorage::Save(const FString &Json, FString &Error, const FString &ExpectedActiveId,
                          const TOptional<FString> *ExpectedContents, TFunction<bool(FString &)> Validate)
{
    return WithWriteLock([&](FString &Failure) {
        FIndex Index = ReadIndex();
        const FString Id = ExpectedActiveId.IsEmpty() ? Index.Active : ExpectedActiveId;
        if (!ValidId(Id) || (!Find(Index, Id) && Id != FirstId))
        {
            Failure = TEXT("編集しているレイアウトが見つかりません");
            return false;
        }
        if (ExpectedContents && ExpectedContents->IsSet())
        {
            FString Current;
            if (!LoadId(Id, Current, Failure) || Current != ExpectedContents->GetValue())
            {
                Failure = TEXT("保存先の内容が変わりました。元の保存データを保護するため上書きできません");
                return false;
            }
        }
        if (Validate && !Validate(Failure)) return false;
        if (FTCHARToUTF8(*Json).Length() > 4 * 1024 * 1024)
        { Failure = TEXT("レイアウトが保存上限の4 MiBを超えています"); return false; }
        const bool Known = Find(Index, Id) != nullptr;
        if (!WriteAtomic(FileOf(Id), Json, Failure, !ExpectedContents || ExpectedContents->IsSet())) return false;
        if (!Known)
        {
            FString Ignored;
            WriteIndex(ReadIndex(), Ignored);
        }
        Failure.Reset();
        return true;
    }, Error);
}
bool FLayoutStorage::LoadId(const FString &Id, FString &Json, FString &Error)
{
    const FString Source = FileOf(Id);
    const int64 Size = IFileManager::Get().FileSize(*Source);
    if (!ValidId(Id) || Size < 0 || Size > 4 * 1024 * 1024 || !FFileHelper::LoadFileToString(Json, *Source))
    {
        Error = TEXT("保存ファイルがないか、読み込めません");
        return false;
    }
    return true;
}
bool FLayoutStorage::Exists(const FString &Id)
{
    return ValidId(Id) && IFileManager::Get().FileExists(*FileOf(Id));
}
bool FLayoutStorage::Load(FString &Json, FString &Error) { return LoadId(ActiveId(), Json, Error); }

bool FLayoutStorage::SetActive(const FString &Id, FString &Error)
{
    const FSystemWideCriticalSection Lock(LayoutLockName(), FTimespan::FromSeconds(1));
    if (!Lock.IsValid()) { Error = TEXT("別のウィンドウでレイアウトを処理しています"); return false; }
    FIndex Index = ReadIndex();
    if (!Find(Index, Id))
    {
        Error = TEXT("そのレイアウトは見つかりません");
        return false;
    }
    Index.Active = Id;
    return WriteIndex(Index, Error);
}
bool FLayoutStorage::Create(const FString &Name, const FString &Json, FString &OutId, FString &Error,
                            bool bOpen, TFunction<bool(FString &)> Validate)
{
    if (!ValidName(Name, Error)) return false;
    const FSystemWideCriticalSection Lock(LayoutLockName(), FTimespan::FromSeconds(1));
    if (!Lock.IsValid()) { Error = TEXT("別のウィンドウでレイアウトを処理しています"); return false; }
    FIndex Index = ReadIndex();
    if (NameTaken(Index, Name, FString()))
    {
        Error = TEXT("同じ名前のレイアウトがあります");
        return false;
    }
    if (Validate && !Validate(Error)) return false;
    if (FTCHARToUTF8(*Json).Length() > 4 * 1024 * 1024)
    { Error = TEXT("レイアウトが保存上限の4 MiBを超えています"); return false; }
    const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    if (!WriteAtomic(FileOf(Id), Json, Error, false)) return false;
    FString ReadBack;
    if (!LoadId(Id, ReadBack, Error) || ReadBack != Json)
    {
        IFileManager::Get().Delete(*FileOf(Id));
        Error = TEXT("新しいレイアウトの保存内容を読み戻せません");
        return false;
    }
    Index = ReadIndex();
    if (FLayoutSave *S = Find(Index, Id)) S->Name = Name;
    if (bOpen) Index.Active = Id;
    if (!WriteIndex(Index, Error))
    {
        IFileManager::Get().Delete(*FileOf(Id));
        return false;
    }
    OutId = Id;
    return true;
}
bool FLayoutStorage::Rename(const FString &Id, const FString &Name, FString &Error)
{
    if (!ValidName(Name, Error)) return false;
    const FSystemWideCriticalSection Lock(LayoutLockName(), FTimespan::FromSeconds(1));
    if (!Lock.IsValid()) { Error = TEXT("別のウィンドウでレイアウトを処理しています"); return false; }
    FIndex Index = ReadIndex();
    FLayoutSave *S = Find(Index, Id);
    if (!S)
    {
        Error = TEXT("そのレイアウトは見つかりません");
        return false;
    }
    if (NameTaken(Index, Name, Id))
    {
        Error = TEXT("同じ名前のレイアウトがあります");
        return false;
    }
    S->Name = Name;
    return WriteIndex(Index, Error);
}
bool FLayoutStorage::Remove(const FString &Id, FString &Error)
{
    const FSystemWideCriticalSection Lock(LayoutLockName(), FTimespan::FromSeconds(1));
    if (!Lock.IsValid()) { Error = TEXT("別のウィンドウでレイアウトを処理しています"); return false; }
    FIndex Index = ReadIndex();
    if (!Find(Index, Id))
    {
        Error = TEXT("そのレイアウトは見つかりません");
        return false;
    }
    if (Id == Index.Active)
    {
        Error = TEXT("開いているレイアウトは削除できません。別のレイアウトに切り替えてから削除してください");
        return false;
    }
    const FString File = FPaths::ConvertRelativePathToFull(FileOf(Id)).Replace(TEXT("/"), TEXT("\\"));
    bool Ok = false;
#if PLATFORM_WINDOWS
    // Recycle Bin, so a mistaken delete can be restored from Windows.
    TArray<TCHAR> From;
    From.Append(*File, File.Len());
    From.Add(0);
    From.Add(0);
    SHFILEOPSTRUCTW Op = {};
    Op.wFunc = FO_DELETE;
    Op.pFrom = From.GetData();
    Op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    Ok = ::SHFileOperationW(&Op) == 0 && !Op.fAnyOperationsAborted && !IFileManager::Get().FileExists(*File);
#else
    Ok = IFileManager::Get().Delete(*File);
#endif
    if (!Ok)
    {
        Error = TEXT("レイアウトのファイルを削除できません");
        return false;
    }
    Index.Saves.RemoveAll([&](const FLayoutSave &S) { return S.Id == Id; });
    FString Ignored;
    WriteIndex(Index, Ignored);
    return true;
}
} // namespace Yohaku
