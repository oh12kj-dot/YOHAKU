#include "TextModels.h"
#include "ProductSource.h"
#include "GenerationJobStorage.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
namespace Yohaku
{
namespace
{
using Object = TSharedPtr<FJsonObject>;
bool Keys(const Object &O, std::initializer_list<const TCHAR *> Names)
{
    if (!O || O->Values.Num() != int32(Names.size())) return false;
    for (auto K : Names) if (!O->HasField(K)) return false;
    return true;
}
bool Vector(const Object &O, const TCHAR *Key, FVector &V, double Low, double High)
{
    const TArray<TSharedPtr<FJsonValue>> *A;
    if (!O->TryGetArrayField(Key, A) || A->Num() != 3) return false;
    for (int32 I = 0; I < 3; ++I)
        if (!(*A)[I]->TryGetNumber(V[I]) || !FMath::IsFinite(V[I]) || V[I] < Low || V[I] > High) return false;
    return true;
}
bool File(const FString &Path, FString &Json, FString *Hash = nullptr)
{
    TArray<uint8> Bytes;
    if (IFileManager::Get().FileSize(*Path) > 131072 || !FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.IsEmpty() || Bytes.Contains(0)) return false;
    if (Hash) *Hash = Sha256(Bytes);
    FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    Json = FString(Decoded.Length(), Decoded.Get());
    FTCHARToUTF8 Encoded(*Json);
    return Encoded.Length() == Bytes.Num() && !FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num());
}
FString Profile() { return FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/LocalGeneration/runtime.json"); }
}
FString FTextModels::Root()
{
    FString Override;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuTextModelRoot="), Override)) return FPaths::ConvertRelativePathToFull(Override);
    return FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/TextModels");
}
bool FTextModels::DecodeRecipe(const FString &Json, FAsset &Out, FString &Error, FString *OriginalPrompt)
{
    Error = TEXT("文章生成モデルの形式・寸法・部品が不正です");
    Object O;
    if (Json.Len() > 131072 || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) || !O.IsValid()) return false;
    FString Format, Prompt, Generator;
    double Version;
    const Object *R;
    const TArray<TSharedPtr<FJsonValue>> *Axes, *Parts;
    if (!O->TryGetStringField(TEXT("format"), Format) || Format != TEXT("yohaku-text-geometry") ||
        !O->TryGetNumberField(TEXT("version"), Version) || (Version != 1 && Version != 2 && Version != 3) ||
        !O->TryGetStringField(TEXT("prompt"), Prompt) || Prompt.Len() < 1 || Prompt.Len() > 1000 ||
        !O->TryGetStringField(TEXT("generator"), Generator) || (Version == 1 ? Generator != TEXT("Qwen3-VL-4B / primitives-v1") : Generator != TEXT("Qwen3-VL-4B / assembly-v2") && Generator != TEXT("Gemma-4-12B / assembly-v2")) ||
        !O->TryGetArrayField(TEXT("specifiedAxes"), Axes) || Axes->Num() > 3 || !O->TryGetObjectField(TEXT("recipe"), R) ||
        !Keys(*R, {TEXT("supported"),TEXT("name"),TEXT("note"),TEXT("sizeMm"),TEXT("parts")})) return false;
    FString Support;
    if (Version == 3)
    {
        if (!Keys(O, {TEXT("format"),TEXT("version"),TEXT("prompt"),TEXT("generator"),TEXT("specifiedAxes"),TEXT("recipe"),TEXT("support")}) ||
            !O->TryGetStringField(TEXT("support"), Support) || (Support != TEXT("wall") && Support != TEXT("ceiling")) ||
            Generator != TEXT("Gemma-4-12B / assembly-v2")) return false;
    }
    else if (!Keys(O, {TEXT("format"),TEXT("version"),TEXT("prompt"),TEXT("generator"),TEXT("specifiedAxes"),TEXT("recipe")})) return false;
    TSet<int32> Specified;
    for (auto V : *Axes)
    {
        double I;
        if (!V->TryGetNumber(I) || !FMath::IsFinite(I) || I < 0 || I > 2 || I != FMath::FloorToDouble(I) || Specified.Contains(int32(I))) return false;
        Specified.Add(int32(I));
    }
    FAsset A; FString Note; bool Supported;
    if (!(*R)->TryGetBoolField(TEXT("supported"), Supported) || !Supported ||
        !(*R)->TryGetStringField(TEXT("name"), A.Name) || A.Name.IsEmpty() || A.Name.Len() > 100 ||
        !(*R)->TryGetStringField(TEXT("note"), Note) || Note.IsEmpty() || Note.Len() > 1000 ||
        !Vector(*R, TEXT("sizeMm"), A.Size, 30, 10000) || !(*R)->TryGetArrayField(TEXT("parts"), Parts) || Parts->Num() < 1 || Parts->Num() > 48) return false;
    TArray<FBox> Bounds;
    TArray<int32> SupportedParts;
    for (auto V : *Parts)
    {
        if (!V || V->Type != EJson::Object) return false;
        Object P = V->AsObject(); FVector Center, Size; FTextPart Part;
        if (!(Version == 1 ? Keys(P, {TEXT("shape"),TEXT("material"),TEXT("center"),TEXT("size")}) :
              Keys(P, {TEXT("shape"),TEXT("material"),TEXT("center"),TEXT("size"),TEXT("role"),TEXT("rotation")})) ||
            !P->TryGetStringField(TEXT("shape"), Part.Shape) ||
            !TArray<FString>{TEXT("box"),TEXT("cylinder"),TEXT("roundedbox"),TEXT("ellipsoid")}.Contains(Part.Shape) ||
            (Version == 1 && Part.Shape != TEXT("box") && Part.Shape != TEXT("cylinder")) ||
            !P->TryGetStringField(TEXT("material"), Part.Material) ||
            !TArray<FString>{TEXT("white"),TEXT("black"),TEXT("gray"),TEXT("wood"),TEXT("fabric"),TEXT("glass"),TEXT("screen")}.Contains(Part.Material) ||
            !Vector(P, TEXT("center"), Center, 0, 1) || !Vector(P, TEXT("size"), Size, .001, 1)) return false;
        if (Version >= 2)
        {
            FVector Rotation;
            if (!P->TryGetStringField(TEXT("role"), Part.Role) || Part.Role.IsEmpty() || Part.Role.Len() > 64 ||
                !Vector(P, TEXT("rotation"), Rotation, -180, 180)) return false;
            Part.Rotation = FRotator(Rotation.Y, Rotation.Z, Rotation.X);
        }
        const FVector Half = Size * A.Size / 2;
        const auto Q = Part.Rotation.Quaternion();
        const FVector X = Q.RotateVector(FVector(Half.X,0,0));
        const FVector Y = Q.RotateVector(FVector(0,Half.Y,0));
        const FVector Z = Q.RotateVector(FVector(0,0,Half.Z));
        const FVector Extent((FMath::Abs(X.X)+FMath::Abs(Y.X)+FMath::Abs(Z.X))/A.Size.X,
                             (FMath::Abs(X.Y)+FMath::Abs(Y.Y)+FMath::Abs(Z.Y))/A.Size.Y,
                             (FMath::Abs(X.Z)+FMath::Abs(Y.Z)+FMath::Abs(Z.Z))/A.Size.Z);
        for (int32 I = 0; I < 3; ++I)
            if (Center[I] - Extent[I] < -.002 || Center[I] + Extent[I] > 1.002) return false;
        const FVector Min = Center - Extent, Max = Center + Extent;
        const double Gap = Support == TEXT("wall") ? 1 - Max.Y : Support == TEXT("ceiling") ? 1 - Max.Z : Min.Z;
        if (FMath::Abs(Gap) <= .002) SupportedParts.Add(Bounds.Num());
        Bounds.Emplace(Min, Max);
        for (int32 I = 0; I < 3; ++I) Center[I] = FMath::Clamp(Center[I], Extent[I], 1 - Extent[I]);
        Center.X -= .5; Center.Y -= .5;
        Part.LocalRenderSize = Size * A.Size;
        A.Parts.Add({Center * A.Size, Extent * A.Size * 2}); A.TextParts.Add(Part);
    }
    if (SupportedParts.IsEmpty()) return false;
    if (Version == 3)
    {
        for (int32 I = 0; I < SupportedParts.Num(); ++I)
            for (int32 J = 0; J < Bounds.Num(); ++J)
                if (!SupportedParts.Contains(J) && Bounds[SupportedParts[I]].ExpandBy(.01).Intersect(Bounds[J])) SupportedParts.Add(J);
        if (SupportedParts.Num() != Bounds.Num()) return false;
        Note += Support == TEXT("wall") ? TEXT(" 支持面は背面の壁です。") : TEXT(" 支持面は天井です。");
    }
    A.DimensionStatus = TEXT("text-ai-estimated"); A.MaterialStatus = TEXT("text-ai-concept");
    A.QualitySummary = FString::Printf(TEXT("文章から生成した概形 / 幅%.1f × 奥行%.1f × 高さ%.1fcm。寸法：幅%s・奥行%s・高さ%s。"),
        A.Size.X / 10, A.Size.Y / 10, A.Size.Z / 10, Specified.Contains(0) ? TEXT("指定値") : TEXT("推定"),
        Specified.Contains(1) ? TEXT("指定値") : TEXT("推定"), Specified.Contains(2) ? TEXT("指定値") : TEXT("推定")) + Note + TEXT(" 実在商品の再現・強度の検証はしていません。");
    A.Name += TEXT("（文章生成・概形）");
    if (OriginalPrompt) *OriginalPrompt = MoveTemp(Prompt);
    Out = MoveTemp(A); Error.Reset(); return true;
}
bool FTextModels::Resolve(const FString &Id, const FString &Hash, FAsset &Out, FString &Error, FString *OriginalPrompt)
{
    Error = TEXT("文章生成モデルが見つからないか、内容が変更されています");
    if (!Id.StartsWith(TEXT("text-v2-")) || Id.Len() != 72) return false;
    const auto Digest = Id.Mid(8);
    for (TCHAR C : Digest) if (!(C >= '0' && C <= '9') && !(C >= 'a' && C <= 'f')) return false;
    if (!Hash.IsEmpty() && Hash != Digest) return false;
    FString Json, Actual; FAsset A;
    if (!File(Root() / (Id + TEXT(".json")), Json, &Actual) || Actual != Digest || !DecodeRecipe(Json, A, Error, OriginalPrompt)) return false;
    A.Id = Id; A.ManifestHash = Digest; Out = MoveTemp(A); return true;
}
bool FTextModels::Publish(const FString &Path, FAsset &Out, FString &Error)
{
    FString Json, Digest; FAsset A;
    if (!File(Path, Json, &Digest) || !DecodeRecipe(Json, A, Error)) return false;
    const auto Id = TEXT("text-v2-") + Digest, Dest = Root() / (Id + TEXT(".json"));
    IFileManager::Get().MakeDirectory(*Root(), true);
    if (!IFileManager::Get().FileExists(*Dest))
    {
        const FString Temp = Root() / (TEXT("pending-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
        if (IFileManager::Get().Copy(*Temp, *Path, false, false) != COPY_OK || !IFileManager::Get().Move(*Dest, *Temp, false, false))
        { Error = TEXT("生成モデルを保存できません"); return false; }
    }
    return Resolve(Id, Digest, Out, Error);
}
TArray<FAsset> FTextModels::List()
{
    TArray<FString> Files; TArray<FAsset> Out;
    IFileManager::Get().FindFiles(Files, *(Root() / TEXT("text-v2-*.json")), true, false);
    // Newest first, so a model just generated is at the front of the list.
    TMap<FString, FDateTime> Stamp;
    for (const auto &F : Files) Stamp.Add(F, IFileManager::Get().GetTimeStamp(*(Root() / F)));
    Files.Sort([&Stamp](const FString &A, const FString &B) { return Stamp[A] == Stamp[B] ? A < B : Stamp[A] > Stamp[B]; });
    for (auto FileName : Files) { FAsset A; FString E; if (Resolve(FPaths::GetBaseFilename(FileName), TEXT(""), A, E)) Out.Add(A); }
    return Out;
}
bool FTextGeneration::Start(const FString &Prompt, FString &Error)
{
    if (Busy() || Prompt.TrimStartAndEnd().IsEmpty() || Prompt.Len() > 1000) { Error = TEXT("説明を1〜1000文字で入力してください。生成は1件ずつ実行できます。"); return false; }
    FString Json, Python; Object O;
    if (!FFileHelper::LoadFileToString(Json, *Profile()) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O) ||
        !O->TryGetStringField(TEXT("python"), Python) || !IFileManager::Get().FileExists(*Python))
    { Error = TEXT("ローカルAIの実行環境が見つかりません"); return false; }
    for (const auto *Key : {TEXT("photoAnalysisModel"),TEXT("photoAnalysisProjector"),TEXT("photoAnalysisServer")})
    { FString Path; if (!O->TryGetStringField(Key, Path) || !IFileManager::Get().FileExists(*Path)) { Error = TEXT("ローカル言語モデルの準備が必要です"); return false; } }
    Directory = FTextModels::Root() / (TEXT("jobs/") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    IFileManager::Get().MakeDirectory(*Directory, true);
    Object Job = MakeShared<FJsonObject>(); Job->SetStringField(TEXT("prompt"), Prompt); Json.Reset();
    FJsonSerializer::Serialize(Job.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
    if (!FFileHelper::SaveStringToFile(Json, *(Directory / TEXT("job.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        Error = TEXT("生成入力を保存できません");
        GenerationJobStorage::Finish(Directory, TEXT("failed"));
        return false;
    }
    const auto Worker = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/local-text-worker.py"));
    const FString GroupName = TEXT("Local\\YohakuTextGeneration-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    ProcessGroup = ::CreateJobObjectW(nullptr, *GroupName);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
    Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!ProcessGroup || !::SetInformationJobObject(ProcessGroup, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
    {
        CloseProcessGroup();
        Error = TEXT("文章生成プロセスの終了管理を準備できません");
        GenerationJobStorage::Finish(Directory, TEXT("failed"));
        return false;
    }
    const auto Args = FString::Printf(TEXT("\"%s\" \"%s\" \"%s\" \"--process-group=%s\""), *Worker,
                                     *(Directory / TEXT("job.json")), *Profile(), *GroupName);
    Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, nullptr, 0, nullptr, nullptr);
    if (!Handle.IsValid())
    {
        CloseProcessGroup();
        Error = TEXT("文章生成を起動できません");
        GenerationJobStorage::Finish(Directory, TEXT("failed"));
        return false;
    }
    Result.Reset(); Started = FPlatformTime::Seconds(); Status = TEXT("ローカルAIで家具を生成しています…"); return true;
}
void FTextGeneration::Poll()
{
    if (!Busy()) return;
    FString Json; Object O;
    if (FFileHelper::LoadFileToString(Json, *(Directory / TEXT("status.json"))) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O)) O->TryGetStringField(TEXT("message"), Status);
    if (FPlatformProcess::IsProcRunning(Handle))
    { // The worker waits while the AI keeps writing (45 s without a word, 3 min per answer); this is only the outer guard.
    if (FPlatformTime::Seconds() - Started > 360) { Cancel(); Status = TEXT("生成が6分を超えたため中止しました。部屋は変更していません。"); } return; }
    int32 Code = -1; FPlatformProcess::GetProcReturnCode(Handle, &Code); FPlatformProcess::CloseProc(Handle); Handle.Reset();
    CloseProcessGroup();
    FAsset A; FString Error;
    if (Code == 0 && FTextModels::Publish(Directory / TEXT("recipe.json"), A, Error))
    {
        Result = A;
        Status = A.QualitySummary;
        GenerationJobStorage::Finish(Directory, TEXT("published"));
        GenerationJobStorage::RemovePublishedTextCopy(Directory, FTextModels::Root() / (A.Id + TEXT(".json")));
    }
    else
    {
        if (!Error.IsEmpty()) Status = Error;
        GenerationJobStorage::Finish(Directory, TEXT("failed"));
    }
}
void FTextGeneration::CloseProcessGroup()
{
    if (!ProcessGroup) return;
    ::TerminateJobObject(ProcessGroup, 0);
    ::CloseHandle(ProcessGroup);
    ProcessGroup = nullptr;
}
void FTextGeneration::Cancel()
{
    if (Handle.IsValid())
    {
        FPlatformProcess::TerminateProc(Handle, false);
        FPlatformProcess::WaitForProc(Handle);
        CloseProcessGroup();
        FPlatformProcess::CloseProc(Handle);
        Handle.Reset();
        GenerationJobStorage::Finish(Directory, TEXT("cancelled"));
    }
    Result.Reset(); Status = TEXT("文章生成を中止しました。部屋は変更していません。");
}
}
