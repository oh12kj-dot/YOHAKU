#pragma once
#include "CoreMinimal.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
// Range-checked GameUserSettings reads and guarded writes shared by the controller
// files. The reads previously repeated GetDouble + IsFinite + bounds at every site
// (door widths, walk settings); the writes repeated
// `if (GConfig && !FApp::IsUnattended()) { Set…; Flush…; }`.
namespace YohakuSettings
{
// Reads Section/Key into InOut only when the saved value is finite and within
// [Lo, Hi]; otherwise InOut keeps its current (default) value.
inline bool SavedRangedDouble(const TCHAR *Section, const TCHAR *Key, double &InOut, double Lo, double Hi)
{
    double V = InOut;
    if (GConfig && GConfig->GetDouble(Section, Key, V, GGameUserSettingsIni) && FMath::IsFinite(V) && V >= Lo && V <= Hi)
    {
        InOut = V;
        return true;
    }
    return false;
}
inline bool ConfigWritable() { return GConfig && !FApp::IsUnattended(); }
inline void FlushConfig()
{
    if (GConfig)
        GConfig->Flush(false, GGameUserSettingsIni);
}
// Sets one double and flushes (the single-field write sites).
inline bool StoreDouble(const TCHAR *Section, const TCHAR *Key, double V)
{
    if (!ConfigWritable())
        return false;
    GConfig->SetDouble(Section, Key, V, GGameUserSettingsIni);
    FlushConfig();
    return true;
}
} // namespace YohakuSettings
