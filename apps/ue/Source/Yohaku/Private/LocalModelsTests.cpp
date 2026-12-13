#include "LocalModels.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuEnclosureTest, "Yohaku.Rendering.CollisionEnclosure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuEnclosureTest::RunTest(const FString &)
{
    using namespace Yohaku;
    FGeneratedMesh Mesh;
    Mesh.Vertices = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}};
    Mesh.Triangles = {0, 1, 2};
    FAsset A;
    A.Parts = {{{5, 5, 0}, {10, 10, 1}}};
    TestTrue(TEXT("Complete triangle enclosed"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts = {{{0, 0, 0}, {1, 1, 1}}, {{10, 0, 0}, {1, 1, 1}}, {{0, 10, 0}, {1, 1, 1}}};
    TestFalse(TEXT("Vertex-only boxes leave a surface hole"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts.Reset();
    TestFalse(TEXT("Missing collision fails"), FLocalModels::CoarseContainsSurface(A, Mesh));
    A.Parts = {{{5, 5, 0}, {10, 10, 1}}};
    Mesh.Triangles[2] = 99;
    TestFalse(TEXT("Invalid index fails without partial result"), FLocalModels::CoarseContainsSurface(A, Mesh));
    Mesh.Triangles.Reset();
    TestFalse(TEXT("Empty surface is not verified"), FLocalModels::CoarseContainsSurface(A, Mesh));
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuAppearanceFallbackTest, "Yohaku.Rendering.AppearanceFallback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuAppearanceFallbackTest::RunTest(const FString &)
{
    FString IsolatedRoot;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/user-products/14486-material-fallback"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), IsolatedRoot) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Appearance fixture requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    TestTrue(TEXT("Publish disclosed foreground fallback"), Yohaku::FLocalModels::Publish(Fixture, Asset, Error));
    if (Asset.Id.IsEmpty()) AddError(Error);
    else TestTrue(TEXT("Published name discloses estimate"), Asset.GeneratorName.Contains(TEXT("表面色推定")));
    // Corrupt the manifest fields while keeping all referenced files present.
    for (const FString Field : {TEXT("mode"), TEXT("reason"), TEXT("measuredProjectedFraction"), TEXT("foregroundRgb")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-appearance-") + Field);
        auto &Files=IFileManager::Get();Files.MakeDirectory(*Bad,true);
        TArray<FString> Names;Files.FindFiles(Names,*(Fixture/TEXT("*")),true,false);
        for(const auto &Name:Names)Files.Copy(*(Bad/Name),*(Fixture/Name),true);
        FString Json; FFileHelper::LoadFileToString(Json, *(Bad / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        if (!Object.IsValid()) { AddError(TEXT("Fallback fixture manifest unreadable")); return false; }
        const auto Fallback = Object->GetObjectField(TEXT("appearanceFallback"));
        if (Field == TEXT("measuredProjectedFraction")) Fallback->SetNumberField(Field, .15001);
        else Fallback->SetStringField(Field, TEXT("invalid"));
        Json.Reset(); FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid fallback ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
// Diagnostic: -YohakuPublishJob=<generation job folder> -YohakuModelRoot=<isolated root> publishes one job's output.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuPublishJobTest, "Yohaku.Native.PublishJob",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuPublishJobTest::RunTest(const FString &)
{
    FString Job, Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuPublishJob="), Job) || !FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root))
    { AddInfo(TEXT("Publish diagnostic needs -YohakuPublishJob and an isolated -YohakuModelRoot")); return true; }
    Yohaku::FAsset Asset; FString Error;
    if (!Yohaku::FLocalModels::Publish(FPaths::ConvertRelativePathToFull(Job), Asset, Error)) AddError(Error);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuManifestV8Test, "Yohaku.Rendering.ManifestV8",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuManifestV8Test::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("V8 fixture requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    TestTrue(TEXT("Publish single-photo v8"), Yohaku::FLocalModels::Publish(Fixture, Asset, Error));
    if (Asset.Id.IsEmpty()) AddError(Error);
    for (const FString Field : {TEXT("version"), TEXT("generator"), TEXT("checkpointHash"), TEXT("dimensionStatus"), TEXT("unexpectedOptional")})
    {
        const FString Bad = Root / (TEXT("rejected-v8-") + Field);
        auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
        TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Fixture / Name), true);
        FString Json; FFileHelper::LoadFileToString(Json, *(Bad / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        if (!Object.IsValid()) { AddError(TEXT("V8 fixture manifest unreadable")); return false; }
        if (Field == TEXT("version")) Object->SetNumberField(Field, 9);
        else if (Field == TEXT("generator")) Object->GetObjectField(Field)->SetStringField(TEXT("name"), TEXT("invalid"));
        else Object->SetStringField(Field, TEXT("invalid"));
        Json.Reset(); FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid v8 ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    for (const FString Field : {TEXT("embeddingShape"), TEXT("latentPositions")})
    {
        const FString Bad = Root / (TEXT("rejected-v8-conditioning-") + Field);
        auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
        TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Fixture / Name), true);
        auto Read = [&](const TCHAR *Name) {
            FString Json; FFileHelper::LoadFileToString(Json, *(Bad / Name)); TSharedPtr<FJsonObject> Object;
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object); return Object;
        };
        auto Write = [&](const TCHAR *Name, const TSharedPtr<FJsonObject> &Object) {
            FString Json; FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json, *(Bad / Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *(Bad / Name)); return Yohaku::Sha256(Bytes);
        };
        auto Conditioning = Read(TEXT("conditioning.json")); auto Recipe = Read(TEXT("recipe.json")); auto ManifestObject = Read(TEXT("manifest.json"));
        if (!Conditioning.IsValid() || !Recipe.IsValid() || !ManifestObject.IsValid()) { AddError(TEXT("V8 fixture records unreadable")); return false; }
        if (Field == TEXT("embeddingShape")) Conditioning->SetStringField(Field, TEXT("invalid"));
        else Conditioning->SetNumberField(Field, 4095);
        Recipe->SetStringField(TEXT("conditioningHash"), Write(TEXT("conditioning.json"), Conditioning));
        ManifestObject->SetStringField(TEXT("recipeHash"), Write(TEXT("recipe.json"), Recipe));
        Write(TEXT("manifest.json"), ManifestObject);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject invalid v8 conditioning ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuVerificationCacheTest, "Yohaku.Rendering.VerificationCache",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuVerificationCacheTest::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Verification cache test requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Asset; FString Error;
    if (!Yohaku::FLocalModels::Publish(Fixture, Asset, Error)) { AddError(Error); return false; }
    Yohaku::FAsset Restored;
    TestTrue(TEXT("Resolve populates cache"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    Yohaku::FLocalModels::List(true);
    TestTrue(TEXT("Cache file written"), IFileManager::Get().FileExists(*(Yohaku::FLocalModels::Root() / TEXT("verification-cache.json"))));
    TestTrue(TEXT("Cached resolve still succeeds"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    // Same-size edits with the last-write time put back must still be detected, for the mesh and a texture map.
    for (const TCHAR *Name : {TEXT("mesh.json"), TEXT("base-color.png")})
    {
        const FString Path = Yohaku::FLocalModels::Root() / Asset.Id / Name;
        TArray<uint8> Original; FFileHelper::LoadFileToArray(Original, *Path);
        if (Original.Num() < 200) { AddError(FString(TEXT("Fixture file too small: ")) + Name); return false; }
        HANDLE Before = ::CreateFileW(*Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        FILETIME Created, Accessed, Written; ::GetFileTime(Before, &Created, &Accessed, &Written); ::CloseHandle(Before);
        TArray<uint8> Changed = Original;
        const int32 At = FString(Name) == TEXT("mesh.json") ? Changed.IndexOfByPredicate([](uint8 B) { return B >= '1' && B <= '8'; }) : Changed.Num() / 2;
        Changed[At] = FString(Name) == TEXT("mesh.json") ? Changed[At] + 1 : Changed[At] ^ 0x5A;
        auto WriteKeepingTime = [&](const TArray<uint8> &Bytes) {
            FFileHelper::SaveArrayToFile(Bytes, *Path);
            HANDLE After = ::CreateFileW(*Path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            ::SetFileTime(After, &Created, &Accessed, &Written); ::CloseHandle(After);
        };
        WriteKeepingTime(Changed);
        TestFalse(FString(TEXT("Detect same-size edit after cache: ")) + Name, Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        TestFalse(FString(TEXT("Library hides edited model: ")) + Name,
                  Yohaku::FLocalModels::List(true).ContainsByPredicate([&](const auto &A) { return A.Id == Asset.Id; }));
        WriteKeepingTime(Original);
        TestTrue(FString(TEXT("Restored file resolves again: ")) + Name, Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuFastMeshTest, "Yohaku.Rendering.FastMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuFastMeshTest::RunTest(const FString &)
{
    FString Root;
    const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/quality-improvement/fumi-quality-v8"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Root) || !IFileManager::Get().FileExists(*(Fixture / TEXT("manifest.json"))))
    { AddInfo(TEXT("Fast mesh test requires isolated root and generated fixture")); return true; }
    Yohaku::FAsset Published; FString Error;
    if (!Yohaku::FLocalModels::Publish(Fixture, Published, Error)) { AddError(Error); return false; }
    auto Same = [](const Yohaku::FGeneratedMesh &X, const Yohaku::FGeneratedMesh &Y) {
        return X.Vertices == Y.Vertices && X.Triangles == Y.Triangles && X.UVs == Y.UVs && X.Colors == Y.Colors && X.Glass == Y.Glass;
    };
    int32 Compared = 0;
    for (const auto &A : Yohaku::FLocalModels::List(true))
    {
        TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *A.MeshFile);
        Yohaku::FGeneratedMesh Fast, General;
        const bool FastOk = Yohaku::FastMesh(Bytes, A, Fast), GeneralOk = Yohaku::ReadMeshGeneral(A, General, Error);
        TestTrue(TEXT("General path accepts listed model ") + A.Id, GeneralOk);
        TestTrue(TEXT("Fast path accepts generator output ") + A.Id, FastOk);
        if (FastOk && GeneralOk) { TestTrue(TEXT("Fast mesh identical ") + A.Id, Same(Fast, General)); ++Compared; }
    }
    TestTrue(TEXT("At least one model compared"), Compared > 0);
    // Mutations: the fast path must never accept what the general path rejects, and must agree when both accept.
    TArray<uint8> Original; FFileHelper::LoadFileToArray(Original, *Published.MeshFile);
    const FString Text = FString(Original.Num(), reinterpret_cast<const ANSICHAR *>(Original.GetData()));
    const int32 Tri = Text.Find(TEXT("\"triangles\":[")) + 13;
    int32 TriEnd = Tri; while (TriEnd < Text.Len() && FChar::IsDigit(Text[TriEnd])) ++TriEnd;
    const TArray<TPair<FString, bool>> Cases{
        {Text.LeftChop(1) + TEXT(",\"version\":2}"), true /* general JSON keeps the last duplicate; fast path defers */}, {Text + TEXT("x"), false},
        {Text.Replace(TEXT("\"version\":2"), TEXT("\"version\":3")), false},
        {Text.Left(Tri) + TEXT("9999999") + Text.Mid(TriEnd), false}, {Text.Left(Tri) + TEXT("1.5") + Text.Mid(TriEnd), false},
        {Text.Replace(TEXT("{\"version\""), TEXT("{ \"version\"")), true},
        {Text.Replace(TEXT("mm-x-depth-height"), TEXT("mm-x-depth\\u002dheight")), true},
        // Glass: ascending triangle numbers of the mesh, never all of it.
        {Text.LeftChop(1) + TEXT(",\"glass\":[0,2,5]}"), true}, {Text.LeftChop(1) + TEXT(",\"glass\":[]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[2,2]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":[5,2]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[-1]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":[1.5]}"), false},
        {Text.LeftChop(1) + TEXT(",\"glass\":[9999999]}"), false}, {Text.LeftChop(1) + TEXT(",\"glass\":3}"), false}};
    const FString Temp = Root / TEXT("fast-mesh-case.json");
    for (int32 I = 0; I < Cases.Num(); ++I)
    {
        FTCHARToUTF8 Utf8(*Cases[I].Key);
        TArray<uint8> Bytes; Bytes.Append(reinterpret_cast<const uint8 *>(Utf8.Get()), Utf8.Length());
        FFileHelper::SaveArrayToFile(Bytes, *Temp);
        Yohaku::FAsset A = Published; A.MeshFile = Temp; A.MeshHash = Yohaku::Sha256(Bytes);
        Yohaku::FGeneratedMesh Fast, General, Whole;
        const bool FastOk = Yohaku::FastMesh(Bytes, A, Fast), GeneralOk = Yohaku::ReadMeshGeneral(A, General, Error);
        TestEqual(FString::Printf(TEXT("General verdict for case %d"), I), GeneralOk, Cases[I].Value);
        if (FastOk) TestTrue(FString::Printf(TEXT("Fast only accepts what general accepts, case %d"), I), GeneralOk && Same(Fast, General));
        if (I == 7) TestTrue(TEXT("Glass triangles read by both paths"), FastOk && GeneralOk && Fast.Glass == TArray<int32>{0, 2, 5} && General.Glass == Fast.Glass);
        TestEqual(FString::Printf(TEXT("ReadMesh verdict for case %d"), I), Yohaku::FLocalModels::ReadMesh(A, Whole, Error), Cases[I].Value);
    }
    IFileManager::Get().Delete(*Temp);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuAnalyticTest, "Yohaku.Rendering.AnalyticProduct",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuAnalyticTest::RunTest(const FString &)
{
    FString IsolatedRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), IsolatedRoot))
    {
        AddInfo(TEXT("Analytic import fixtures require explicit isolated YohakuModelRoot"));
        return true;
    }
    const FString Fixtures = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/table-quality/fixtures"));
    for (const FString Variant : {TEXT("23834"), TEXT("23835")})
    {
        Yohaku::FAsset Asset;
        FString Error;
        TestTrue(TEXT("Import analytic product"), Yohaku::FLocalModels::Publish(Fixtures / Variant, Asset, Error));
        if (Asset.Id.IsEmpty()) { AddError(Error); continue; }
        Yohaku::FAsset Restored;
        TestTrue(TEXT("Resolve immutable analytic version"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        Yohaku::FGeneratedMesh Mesh;
        TestTrue(TEXT("Read mesh v2 under manifest v3"), Yohaku::FLocalModels::ReadMesh(Restored, Mesh, Error));
        TestTrue(TEXT("Collision covers complete analytic triangles"), Yohaku::FLocalModels::CoarseContainsSurface(Restored, Mesh));
        TestTrue(TEXT("Photo-estimated component disclosure retained"), Restored.QualitySummary.Contains(TEXT("推定")));
    }
    const FString AvFixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/av-quality/fixture"));
    Yohaku::FAsset Av;
    FString AvError;
    TestTrue(TEXT("Import AV structural recipe"), Yohaku::FLocalModels::Publish(AvFixture, Av, AvError));
    if (Av.Id.IsEmpty()) AddError(AvError);
    else
    {
        Yohaku::FAsset Restored;
        TestTrue(TEXT("Resolve AV immutable version"), Yohaku::FLocalModels::Resolve(Av.Id, Av.ManifestHash, Restored, AvError));
        TestTrue(TEXT("AV disclosure remains"), Restored.QualitySummary.Contains(TEXT("推定")));
    }
    for (const FString Field : {TEXT("imageHash"), TEXT("variantId"), TEXT("generator"), TEXT("settings")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-av-") + Field);
        IFileManager::Get().MakeDirectory(*Bad, true);
        FString Json; FFileHelper::LoadFileToString(Json, *(AvFixture / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Object; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        Object->SetStringField(Field, TEXT("invalid")); Json.Reset();
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")));
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject AV mismatch ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, AvError));
    }
    Yohaku::FAsset Legacy;
    FString Error;
    TestTrue(TEXT("TripoSR v2 remains importable"), Yohaku::FLocalModels::Publish(
        FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/generation-status-fix/full-worker")), Legacy, Error));
    for (const FString Field : {TEXT("generator"), TEXT("settings"), TEXT("source"), TEXT("recipeHash")})
    {
        const FString Bad = IsolatedRoot / (TEXT("rejected-") + Field);
        IFileManager::Get().MakeDirectory(*Bad, true);
        FString Json;
        FFileHelper::LoadFileToString(Json, *(Fixtures / TEXT("23834/manifest.json")));
        TSharedPtr<FJsonObject> Object;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
        Object->SetStringField(Field, TEXT("invalid"));
        Json.Reset();
        FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        Yohaku::FAsset Rejected;
        TestFalse(TEXT("Reject malformed analytic contract ") + Field, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
    }
    return true;
}
#endif
