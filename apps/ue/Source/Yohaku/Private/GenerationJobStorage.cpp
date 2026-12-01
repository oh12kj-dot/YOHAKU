#include "GenerationJobStorage.h"
#include "LocalModels.h"
#include "ProductSource.h"
#include "TextModels.h"
#include "DesktopIntegration.h"
#include "LayoutStorage.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace Yohaku::GenerationJobStorage
{
namespace
{
constexpr int32 RetentionDays = 30;
const TCHAR *Marker = TEXT("yohaku-terminal-v1.txt");

bool PlainPath(const FString &Path)
{
    const DWORD Attributes = ::GetFileAttributesW(*Path);
    return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

TArray<FString> Jobs(const FString &Root)
{
    const FString Folder = Root / TEXT("jobs");
    TArray<FString> Names, Result;
    if (!PlainPath(Root) || !PlainPath(Folder)) return Result;
    IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*")), false, true);
    for (const FString &Name : Names)
    {
        FGuid Id;
        if (FGuid::ParseExact(Name, EGuidFormats::Digits, Id) && PlainPath(Folder / Name))
            Result.Add(Folder / Name);
    }
    return Result;
}

int64 SizeOf(const FString &Folder)
{
    int64 Bytes = 0;
    IFileManager::Get().IterateDirectoryStat(*Folder, [&](const TCHAR *Path, const FFileStatData &Stat) {
        if (PlainPath(Path))
            Bytes += Stat.bIsDirectory ? SizeOf(Path) : FMath::Max<int64>(0, Stat.FileSize);
        return true;
    });
    return Bytes;
}

FString StateOf(const FString &Job)
{
    const FString Path = Job / Marker;
    FString State;
    if (PlainPath(Path) && IFileManager::Get().FileSize(*Path) <= 32)
        FFileHelper::LoadFileToString(State, *Path);
    return State;
}

bool Terminal(const FString &State)
{
    return State == TEXT("published") || State == TEXT("failed") || State == TEXT("cancelled");
}

bool SameBytes(const FString &A, const FString &B)
{
    if (!PlainPath(A) || !PlainPath(B)) return false;
    auto &Platform = FPlatformFileManager::Get().GetPlatformFile();
    TUniquePtr<IFileHandle> Left(Platform.OpenRead(*A)), Right(Platform.OpenRead(*B));
    if (!Left || !Right || Left->Size() <= 0 || Left->Size() != Right->Size()) return false;
    constexpr int64 Chunk = 64 * 1024;
    TArray<uint8> X, Y;
    X.SetNumUninitialized(Chunk);
    Y.SetNumUninitialized(Chunk);
    for (int64 Remaining = Left->Size(); Remaining > 0; Remaining -= Chunk)
    {
        const int64 Count = FMath::Min(Chunk, Remaining);
        if (!Left->Read(X.GetData(), Count) || !Right->Read(Y.GetData(), Count) ||
            FMemory::Memcmp(X.GetData(), Y.GetData(), Count) != 0) return false;
    }
    return true;
}

FString LegacyPublished(const FString &Job, const FString &Root, bool bText)
{
    FString Json, Id, Error;
    FAsset Asset;
    const auto Path = Job / (bText ? TEXT("recipe.json") : TEXT("manifest.json"));
    auto &Files = IFileManager::Get();
    const int64 Size = Files.FileSize(*Path);
    TSharedPtr<FJsonObject> Object;
    if (!PlainPath(Path) || Size <= 0 || Size > 1024 * 1024) return {};
    if (bText)
    {
        TArray<uint8> Bytes;
        if (!FFileHelper::LoadFileToArray(Bytes, *Path)) return {};
        Id = TEXT("text-v2-") + Sha256(Bytes);
        const FString Published = Root / (Id + TEXT(".json"));
        return FTextModels::Resolve(Id, FString(), Asset, Error) && SameBytes(Path, Published) ? Published : FString();
    }
    if (!FFileHelper::LoadFileToString(Json, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) ||
        !Object.IsValid() || !Object->TryGetStringField(TEXT("id"), Id)) return {};
    return FLocalModels::Resolve(Id, FString(), Asset, Error) &&
        PlainPath(Root / Id) && SameBytes(Path, Root / Id / TEXT("manifest.json")) ? Root / Id : FString();
}

bool CompletedLegacyJob(const FString &Job)
{
    const FString Status = Job / TEXT("status.json");
    auto &Files = IFileManager::Get();
    FString Json, State;
    TSharedPtr<FJsonObject> Record;
    return StateOf(Job).IsEmpty() && PlainPath(Status) && Files.FileSize(*Status) < 16384 &&
        Files.GetTimeStamp(*Status) < FDateTime::UtcNow() - FTimespan::FromDays(1) &&
        FFileHelper::LoadFileToString(Json, *Status) &&
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Record) && Record &&
        Record->TryGetStringField(TEXT("state"), State) && State == TEXT("completed");
}

int64 LegacyDuplicates(const FString &Job, const FString &Published, bool bText, bool bRemove)
{
    auto &Files = IFileManager::Get();
    if (bText)
    {
        const FString Copy = Job / TEXT("recipe.json");
        const int64 Size = Files.FileSize(*Copy);
        return Size > 0 && SameBytes(Copy, Published) && (!bRemove || Files.Delete(*Copy, false, false, true)) ? Size : 0;
    }
    TArray<FString> Names;
    Files.FindFiles(Names, *(Published / TEXT("*")), true, false);
    int64 Bytes = 0;
    for (const auto &Name : Names)
    {
        if (Name == TEXT("manifest.json") || Name == TEXT("recipe.json"))
        {
            // Keep the legacy identity so a partial cleanup can resume.
            continue;
        }
        const FString Copy = Job / Name;
        const FString Other = Published / Name;
        if (!SameBytes(Copy, Other)) continue;
        const int64 Size = Files.FileSize(*Copy);
        if (Size > 0 && (!bRemove || Files.Delete(*Copy, false, false, true))) Bytes += Size;
    }
    return Bytes;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenerationJobRetentionTest, "Yohaku.Generation.JobRetention",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGenerationJobRetentionTest::RunTest(const FString &)
{
    using namespace Yohaku::GenerationJobStorage;
    auto &Files = IFileManager::Get();
    const auto Root = FPaths::ProjectSavedDir() / TEXT("JobRetentionTest") / FGuid::NewGuid().ToString();
    const auto Job = [&] { return Root / TEXT("jobs") / FGuid::NewGuid().ToString(EGuidFormats::Digits); };
    const FString Published = Root / TEXT("model"), Success = Job(), Failure = Job(), Legacy = Job();
    ON_SCOPE_EXIT { Files.DeleteDirectory(*Root, false, true); };
    const auto Put = [&](const FString &Folder, const TCHAR *Name, const TCHAR *Contents) {
        Files.MakeDirectory(*Folder, true);
        return FFileHelper::SaveStringToFile(Contents, *(Folder / Name));
    };
    Put(Published, TEXT("mesh.json"), TEXT("published"));
    Put(Published, TEXT("source-image.bin"), TEXT("verified"));
    Put(Success, TEXT("mesh.json"), TEXT("published"));
    Put(Success, TEXT("source-image.bin"), TEXT("different"));
    Put(Success, TEXT("total-timing.json"), TEXT("{}"));
    Put(Failure, TEXT("error.txt"), TEXT("error"));
    Put(Failure, TEXT("status.json"), TEXT("{}"));
    Put(Legacy, TEXT("source-image.bin"), TEXT("legacy"));
    Finish(Success, TEXT("published"));
    Finish(Failure, TEXT("failed"));
    RemovePublishedCopies(Success, Published);
    TestFalse(TEXT("verified duplicate removed"), Files.FileExists(*(Success / TEXT("mesh.json"))));
    TestTrue(TEXT("different photo preserved"), Files.FileExists(*(Success / TEXT("source-image.bin"))));
    TestTrue(TEXT("stored model preserved"), Files.FileExists(*(Published / TEXT("mesh.json"))));
    Expire(Root);
    TestTrue(TEXT("recent error retained"), Files.FileExists(*(Failure / TEXT("error.txt"))));
    Files.SetTimeStamp(*(Failure / TEXT("yohaku-terminal-v1.txt")), FDateTime::UtcNow() - FTimespan::FromDays(31));
    Expire(Root);
    TestFalse(TEXT("expired error removed"), Files.FileExists(*(Failure / TEXT("error.txt"))));
    TestTrue(TEXT("terminal status preserved"), Files.FileExists(*(Failure / TEXT("status.json"))));
    TestTrue(TEXT("timing preserved"), Files.FileExists(*(Success / TEXT("total-timing.json"))));
    TestTrue(TEXT("legacy original preserved"), Files.FileExists(*(Legacy / TEXT("source-image.bin"))));
    Put(Legacy, TEXT("mesh.json"), TEXT("published"));
    const auto DuplicateSize = Files.FileSize(*(Legacy / TEXT("mesh.json")));
    TestEqual(TEXT("Only byte-identical older files are counted"), LegacyDuplicates(Legacy, Published, false, false), DuplicateSize);
    TestEqual(TEXT("Selected cleanup frees only the counted bytes"), LegacyDuplicates(Legacy, Published, false, true), DuplicateSize);
    TestTrue(TEXT("A unique legacy photo remains"), Files.FileExists(*(Legacy / TEXT("source-image.bin"))));
    return true;
}
#endif

void Finish(const FString &Job, const FString &State)
{
    if (!PlainPath(Job) || !Terminal(State)) return;
    const FString Temp = Job / TEXT("yohaku-terminal.pending");
    if (FFileHelper::SaveStringToFile(State, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        ::MoveFileExW(*Temp, *(Job / Marker), MOVEFILE_WRITE_THROUGH);
}

void RemovePublishedCopies(const FString &Job, const FString &PublishedDirectory)
{
    auto &Files = IFileManager::Get();
    if (StateOf(Job) != TEXT("published") || !PlainPath(PublishedDirectory)) return;
    TArray<FString> Names;
    Files.FindFiles(Names, *(PublishedDirectory / TEXT("*")), true, false);
    for (const auto &Name : Names)
    {
        const FString Copy = Job / Name;
        if (SameBytes(Copy, PublishedDirectory / Name)) Files.Delete(*Copy, false, false, true);
    }
}

void RemovePublishedTextCopy(const FString &Job, const FString &PublishedRecipe)
{
    const FString Copy = Job / TEXT("recipe.json");
    if (StateOf(Job) == TEXT("published") && SameBytes(Copy, PublishedRecipe))
        IFileManager::Get().Delete(*Copy, false, false, true);
}

void Expire(const FString &Root)
{
    auto &Files = IFileManager::Get();
    const auto Cutoff = FDateTime::UtcNow() - FTimespan::FromDays(RetentionDays);
    for (const auto &Job : Jobs(Root))
    {
        if (!Terminal(StateOf(Job)) || Files.GetTimeStamp(*(Job / Marker)) >= Cutoff) continue;
        TArray<FString> Entries;
        Files.FindFiles(Entries, *(Job / TEXT("*")), true, true);
        for (const auto &Name : Entries)
        {
            if (Name == Marker || Name == TEXT("total-timing.json") || Name == TEXT("status.json")) continue;
            const FString Entry = Job / Name;
            if (!PlainPath(Entry)) continue;
            if (Files.DirectoryExists(*Entry))
                YohakuDesktop::MoveToRecycleBin(Entry);
            else Files.Delete(*Entry);
        }
    }
}

TArray<FJobUsage> Inspect(const FString &PhotoRoot, const FString &TextRoot)
{
    TArray<FJobUsage> Entries;
    for (const auto &Root : {PhotoRoot, TextRoot})
        for (const auto &Job : Jobs(Root))
        {
            const auto State = StateOf(Job);
            FJobUsage Entry;
            Entry.Id = FPaths::GetCleanFilename(Job);
            Entry.State = State;
            Entry.bText = Root == TextRoot;
            Entry.Bytes = SizeOf(Job);
            const auto Input = Job / TEXT("job.json");
            FString Json;
            TSharedPtr<FJsonObject> Record;
            if (PlainPath(Input) && IFileManager::Get().FileSize(*Input) <= 1024 * 1024 &&
                FFileHelper::LoadFileToString(Json, *Input) &&
                FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Record) && Record)
            {
                const TSharedPtr<FJsonObject> *Source = nullptr;
                if (Entry.bText) Record->TryGetStringField(TEXT("prompt"), Entry.Label);
                else if (Record->TryGetObjectField(TEXT("source"), Source))
                    (*Source)->TryGetStringField(TEXT("name"), Entry.Label);
                Entry.Label = Entry.Label.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" ")).Left(55);
            }
            if (CompletedLegacyJob(Job))
            {
                const FString Published = LegacyPublished(Job, Root, Entry.bText);
                if (!Published.IsEmpty())
                {
                    Entry.State = TEXT("legacy-published");
                    Entry.DuplicateBytes = LegacyDuplicates(Job, Published, Entry.bText, false);
                }
            }
            Entries.Add(MoveTemp(Entry));
        }
    Entries.Sort([](const auto &A, const auto &B) { return A.Bytes > B.Bytes; });
    return Entries;
}

int64 CleanLegacy(const FString &Root, const FJobUsage &Entry)
{
    FGuid Id;
    if (!FGuid::ParseExact(Entry.Id, EGuidFormats::Digits, Id) || !PlainPath(Root) ||
        !PlainPath(Root / TEXT("jobs"))) return 0;
    const FString Job = Root / TEXT("jobs") / Entry.Id;
    if (!PlainPath(Job) || !CompletedLegacyJob(Job)) return 0;
    int64 Bytes = 0;
    FString Error;
    FLayoutStorage::WithWriteLock([&](FString &) {
        const FString Published = LegacyPublished(Job, Root, Entry.bText);
        if (Published.IsEmpty()) return false;
        Bytes = LegacyDuplicates(Job, Published, Entry.bText, true);
        return true;
    }, Error);
    return Bytes;
}
}
