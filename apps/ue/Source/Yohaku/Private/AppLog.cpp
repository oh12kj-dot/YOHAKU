#include "AppLog.h"
#include "LocalModels.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

namespace
{
FCriticalSection LogLock;
FDateTime DayOf(const FDateTime &T)
{
    return FDateTime(T.GetYear(), T.GetMonth(), T.GetDay());
}
FString DayFile(const FString &Dir, const FDateTime &Now)
{
    return Dir / FString::Printf(TEXT("yohaku-%04d%02d%02d.log"), Now.GetYear(), Now.GetMonth(), Now.GetDay());
}
// Only exact yohaku-YYYYMMDD.log names with a real date count as log files.
bool ParseDay(const FString &Name, FDateTime &Out)
{
    if (Name.Len() != 19 || !Name.StartsWith(TEXT("yohaku-")) || !Name.EndsWith(TEXT(".log")))
        return false;
    const FString D = Name.Mid(7, 8);
    for (const TCHAR Ch : D)
        if (!FChar::IsDigit(Ch))
            return false;
    const int32 Y = FCString::Atoi(*D.Left(4)), M = FCString::Atoi(*D.Mid(4, 2)), Day = FCString::Atoi(*D.Mid(6, 2));
    if (!FDateTime::Validate(Y, M, Day, 0, 0, 0, 0))
        return false;
    Out = FDateTime(Y, M, Day);
    return true;
}
void PruneLocked(const FString &Dir, const FDateTime &Now, int32 MaxAgeDays, int64 TotalBytes)
{
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(Dir / TEXT("yohaku-*.log")), true, false);
    struct FDayFile
    {
        FString Path;
        FDateTime Day;
        int64 Bytes;
    };
    TArray<FDayFile> Days;
    const FDateTime Today = DayOf(Now);
    for (const FString &Name : Files)
    {
        FDateTime Day;
        if (!ParseDay(Name, Day))
            continue;
        const FString Path = Dir / Name;
        if (Day < Today && (Today - Day).GetTotalDays() >= MaxAgeDays)
        {
            IFileManager::Get().Delete(*Path);
            continue;
        }
        Days.Add({Path, Day, FMath::Max<int64>(0, IFileManager::Get().FileSize(*Path))});
    }
    Days.Sort([](const FDayFile &A, const FDayFile &B) { return A.Day < B.Day; });
    int64 Total = 0;
    for (const auto &D : Days)
        Total += D.Bytes;
    for (const auto &D : Days)
    {
        if (Total <= TotalBytes || D.Day >= Today)
            break;
        if (IFileManager::Get().Delete(*D.Path))
            Total -= D.Bytes;
    }
}
}

FString YohakuLog::Directory()
{
    return FPaths::GetPath(Yohaku::FLocalModels::Root()) / TEXT("Logs");
}
void YohakuLog::Prune(const FString &Dir, const FDateTime &Now, int32 MaxAgeDays, int64 TotalBytes)
{
    FScopeLock Lock(&LogLock);
    PruneLocked(Dir, Now, MaxAgeDays, TotalBytes);
}
void YohakuLog::WriteTo(const FString &Dir, const FDateTime &Now, const FString &Category, const FString &Message)
{
    FScopeLock Lock(&LogLock);
    const FString Path = DayFile(Dir, Now);
    if (IFileManager::Get().FileSize(*Path) > MaxDayBytes)
        return;
    // Multi-line details (tracebacks) stay readable and clearly belong to their entry.
    FString Body = Message.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\r"), TEXT("\n"));
    Body.TrimEndInline();
    Body.ReplaceInline(TEXT("\n"), TEXT("\r\n    "));
    const FString Line = FString::Printf(TEXT("%s [%s] %s\r\n"), *Now.ToString(TEXT("%Y-%m-%d %H:%M:%S")), *Category, *Body);
    IFileManager::Get().MakeDirectory(*Dir, true);
    FFileHelper::SaveStringToFile(Line, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(),
                                  FILEWRITE_Append);
}
void YohakuLog::Write(const FString &Category, const FString &Message)
{
    static bool bPruned = false;
    const FString Dir = Directory();
    const FDateTime Now = FDateTime::Now();
    {
        FScopeLock Lock(&LogLock);
        if (!bPruned)
        {
            bPruned = true;
            PruneLocked(Dir, Now, KeepDays, MaxTotalBytes);
        }
    }
    WriteTo(Dir, Now, Category, Message);
}
FString YohakuLog::Tail(const FString &Path, int32 MaxChars)
{
    const int64 Size = IFileManager::Get().FileSize(*Path);
    if (Size <= 0 || Size > 64ll * 1024 * 1024)
        return FString();
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *Path))
        return FString();
    Text.TrimEndInline();
    return Text.Len() > MaxChars ? TEXT("…") + Text.Right(MaxChars) : Text;
}
