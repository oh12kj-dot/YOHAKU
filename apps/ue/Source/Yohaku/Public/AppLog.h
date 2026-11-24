#pragma once
#include "CoreMinimal.h"

// A small diagnostic log that also works in the packaged app, where Shipping compiles UE_LOG out.
// One file per day next to the model library (<LOCALAPPDATA>/Yohaku/Logs/yohaku-YYYYMMDD.log).
// Retention: 14 days and 50 MB in total; one day's file stops growing at 5 MB. Nothing leaves the PC.
namespace YohakuLog
{
constexpr int32 KeepDays = 14;
constexpr int64 MaxTotalBytes = 50ll * 1024 * 1024;
constexpr int64 MaxDayBytes = 5ll * 1024 * 1024;
FString Directory();
// Appends one entry to today's file (prunes old files on the first write of the process).
void Write(const FString &Category, const FString &Message);
// Same as Write, with an explicit folder and clock (tests).
void WriteTo(const FString &Dir, const FDateTime &Now, const FString &Category, const FString &Message);
// Deletes yohaku-YYYYMMDD.log files older than MaxAgeDays, then the oldest until the total fits.
// Today's file and any other file in the folder are never deleted.
void Prune(const FString &Dir, const FDateTime &Now, int32 MaxAgeDays, int64 TotalBytes);
// The last MaxChars characters of a text file (empty when missing), for copying worker errors into the log.
FString Tail(const FString &Path, int32 MaxChars);
}
