#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
// Shared harness for the *Smoke.cpp command-line scenarios. Each smoke file previously
// re-implemented the same PASS/FAIL check collector and evidence-JSON writer
// (256 Check call sites across the layer). Files keep their scenarios; the plumbing
// is here.
namespace YohakuSmoke
{
struct FCheckLog
{
    TArray<FString> Rows;
    bool bPassed = true;
    bool Check(bool bOk, const TCHAR *Label)
    {
        Rows.Add(FString(bOk ? TEXT("PASS ") : TEXT("FAIL ")) + Label);
        bPassed &= bOk;
        return bOk;
    }
    void AddRaw(const FString &Row) { Rows.Add(Row); }
    TArray<TSharedPtr<FJsonValue>> RowsJson() const
    {
        TArray<TSharedPtr<FJsonValue>> Out;
        for (const auto &Row : Rows)
            Out.Add(MakeShared<FJsonValueString>(Row));
        return Out;
    }
};
inline bool WriteJsonFile(const FString &Path, const TSharedPtr<FJsonObject> &Obj)
{
    FString Text;
    FJsonSerializer::Serialize(Obj, TJsonWriterFactory<>::Create(&Text));
    return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
inline void QuitSmoke(APlayerController *Controller)
{
    UKismetSystemLibrary::QuitGame(Controller, Controller, EQuitPreference::Quit, false);
}
} // namespace YohakuSmoke
