#include "LocalModels.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Windows/WindowsHWrapper.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModelLibraryContract, "Yohaku.Native.ModelLibrary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FModelLibraryContract::RunTest(const FString &)
{
    using namespace Yohaku;
    FAsset A; A.Id = TEXT("a"); A.ProductId = TEXT("118522"); A.ProductName = TEXT("Same name");
    A.VariantId = TEXT("natural"); A.VariantName = TEXT("Natural"); A.GeneratedAt = TEXT("2026-11-13T00:00:00Z");
    auto B = A; B.Id = TEXT("b"); B.VariantId = TEXT("brown"); B.VariantName = TEXT("Brown");
    auto New = A; New.Id = TEXT("new"); New.GeneratedAt = TEXT("2026-11-14T00:00:00Z");
    auto Groups = GroupModelLibrary({A, B, New});
    TestEqual(TEXT("Colors form one product"), Groups.Num(), 1);
    TestEqual(TEXT("Two colors"), Groups[0].Colors.Num(), 2);
    auto *Natural = Groups[0].Colors.FindByPredicate([](const auto &C) { return C.Key == TEXT("natural"); });
    TestTrue(TEXT("Versions under color, newest default"), Natural && Natural->Versions.Num() == 2 && Natural->Versions[0].Id == TEXT("new"));
    auto Different = A; Different.Id = TEXT("other"); Different.ProductId = TEXT("different");
    auto Size = A; Size.Id = TEXT("size"); Size.Size.X += 1;
    TestEqual(TEXT("Name alone never groups different product or dimension"), GroupModelLibrary({A, Different, Size}).Num(), 3);
    FString Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root)) return true;
    const FString ArtifactRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts"));
    Root = FPaths::ConvertRelativePathToFull(Root);
    if (!Root.StartsWith(ArtifactRoot / TEXT(""))) { AddError(TEXT("Library tests require artifact storage")); return false; }
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/table-quality/fixtures/23834"));
    auto &Files = IFileManager::Get();
    TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
    for (int32 I = 0; I < 101; ++I)
    {
        const FString Id = TEXT("study-analytic-") + FString::Printf(TEXT("%032x"), I + 1000);
        const FString Dest = Root / Id; Files.MakeDirectory(*Dest, true);
        for (const auto &Name : Names) if (Name != TEXT("manifest.json")) Files.Copy(*(Dest / Name), *(Fixture / Name), true);
        FString Json; FFileHelper::LoadFileToString(Json, *(Fixture / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        Object->SetStringField(TEXT("id"), Id); Json.Reset();
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Dest / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    FString Error;
    const auto Visible = FLocalModels::List(false, &Error);
    TestTrue(TEXT("More than 100 published models remain visible without placement"), Visible.Num() >= 101 && Error.IsEmpty());
    if (Visible.IsEmpty()) return false;
    const auto First = Visible[0];
    TestTrue(TEXT("Hide persisted"), FLocalModels::SetLibraryHidden({First.Id}, true, Error));
    TestFalse(TEXT("Hidden item absent on reload"), FLocalModels::List().ContainsByPredicate([&](const auto &X) { return X.Id == First.Id; }));
    FAsset Restored;
    TestTrue(TEXT("Hidden assets still resolve for saved scenes and Undo"), FLocalModels::Resolve(First.Id, First.ManifestHash, Restored, Error));
    TestTrue(TEXT("Deleted list retains the asset"), FLocalModels::List(true).ContainsByPredicate([&](const auto &X) { return X.Id == First.Id; }));
    TestTrue(TEXT("Restore persisted"), FLocalModels::SetLibraryHidden({First.Id}, false, Error));
    TestTrue(TEXT("Restored visible"), FLocalModels::List().ContainsByPredicate([&](const auto &X) { return X.Id == First.Id; }));
    const FString State = Root / TEXT("library-state.json");
    FString Before; FFileHelper::LoadFileToString(Before, *State);
    ::SetFileAttributesW(*State, FILE_ATTRIBUTE_READONLY);
    TestFalse(TEXT("Write failure reported"), FLocalModels::SetLibraryHidden({First.Id}, true, Error));
    ::SetFileAttributesW(*State, FILE_ATTRIBUTE_NORMAL);
    FString After; FFileHelper::LoadFileToString(After, *State);
    TestEqual(TEXT("Write failure preserves list"), After, Before);
    FFileHelper::SaveStringToFile(TEXT("{malformed"), *State);
    TestFalse(TEXT("Malformed existing state not overwritten"), FLocalModels::SetLibraryHidden({First.Id}, true, Error));
    FFileHelper::LoadFileToString(After, *State);
    TestEqual(TEXT("Malformed evidence retained"), After, FString(TEXT("{malformed")));
    FFileHelper::SaveStringToFile(Before, *State, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    return true;
}
#endif
