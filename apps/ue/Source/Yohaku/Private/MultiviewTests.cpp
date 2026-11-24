#include "LocalModels.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultiviewContract, "Yohaku.Rendering.MultiviewProduct",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMultiviewContract::RunTest(const FString &)
{
    FString Isolated;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Isolated)) return true;
    const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../../artifacts/multiview"));
    for (const FString Product : {TEXT("av"), TEXT("psf")})
    {
        const FString Fixture = Root / Product;
        Yohaku::FAsset Asset; FString Error;
        TestTrue(TEXT("Publish two-photo product ") + Product, Yohaku::FLocalModels::Publish(Fixture, Asset, Error));
        if (Asset.Id.IsEmpty()) { AddError(Error); continue; }
        Yohaku::FAsset Restored; Yohaku::FGeneratedMesh Mesh;
        TestTrue(TEXT("Resolve immutable multiview asset"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        TestTrue(TEXT("Read multiview textured mesh"), Yohaku::FLocalModels::ReadMesh(Restored, Mesh, Error));
        TestTrue(TEXT("View count disclosed"), Restored.QualitySummary.Contains(TEXT("方向")));
        FString Original; FFileHelper::LoadFileToString(Original, *(Fixture / TEXT("manifest.json")));
        TSharedPtr<FJsonObject> Manifest; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Original), Manifest);
        const auto Photos = Manifest->GetObjectField(TEXT("inputs"))->GetArrayField(TEXT("photos"));
        for (const FString Kind : {TEXT("missing-original"), TEXT("tampered-prepared"), TEXT("duplicate-view"), TEXT("duplicate-photo"), TEXT("assessment-mismatch"), TEXT("one-view-conditioning"), TEXT("one-geometry-input"), TEXT("one-texture-input")})
        {
            const FString Bad = Isolated / (Product + TEXT("-") + Kind);
            auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
            const FString Installed = Yohaku::FLocalModels::Root() / Asset.Id;
            TArray<FString> Names; Files.FindFiles(Names, *(Installed / TEXT("*")), true, false);
            for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Installed / Name), true);
            TSharedPtr<FJsonObject> Changed; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Original), Changed);
            auto Inputs = Changed->GetObjectField(TEXT("inputs"));
            if (Kind == TEXT("missing-original")) Files.Delete(*(Bad / Photos[0]->AsObject()->GetStringField(TEXT("file"))));
            else if (Kind == TEXT("tampered-prepared")) FFileHelper::SaveStringToFile(TEXT("changed"), *(Bad / Photos[0]->AsObject()->GetStringField(TEXT("processedFile"))));
            else if (Kind == TEXT("duplicate-view")) Inputs->GetArrayField(TEXT("photos"))[1]->AsObject()->SetStringField(TEXT("view"), Photos[0]->AsObject()->GetStringField(TEXT("view")));
            else if (Kind == TEXT("duplicate-photo"))
            {
                Inputs->GetArrayField(TEXT("photos"))[1]->AsObject()->SetStringField(TEXT("sha256"), Photos[0]->AsObject()->GetStringField(TEXT("sha256")));
                Files.Copy(*(Bad / Photos[1]->AsObject()->GetStringField(TEXT("file"))), *(Installed / Photos[0]->AsObject()->GetStringField(TEXT("file"))), true);
            }
            else if (Kind == TEXT("assessment-mismatch")) Inputs->GetArrayField(TEXT("photos"))[1]->AsObject()->GetObjectField(TEXT("assessment"))->SetStringField(TEXT("view"), TEXT("unknown"));
            else if (Kind == TEXT("one-view-conditioning"))
            {
                FString Json; FFileHelper::LoadFileToString(Json, *(Bad / TEXT("conditioning.json")));
                TSharedPtr<FJsonObject> Record; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Record);
                Record->SetArrayField(TEXT("embeddingShape"), {MakeShared<FJsonValueNumber>(1), MakeShared<FJsonValueNumber>(1370), MakeShared<FJsonValueNumber>(1536)});
                Json.Reset(); FJsonSerializer::Serialize(Record.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
                FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("conditioning.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *(Bad / TEXT("conditioning.json")));
                FString Recipe; FFileHelper::LoadFileToString(Recipe, *(Bad / TEXT("recipe.json")));
                TSharedPtr<FJsonObject> RecipeRecord; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Recipe), RecipeRecord);
                RecipeRecord->SetStringField(TEXT("conditioningHash"), Yohaku::Sha256(Bytes));
                Recipe.Reset(); FJsonSerializer::Serialize(RecipeRecord.ToSharedRef(), TJsonWriterFactory<>::Create(&Recipe));
                FFileHelper::SaveStringToFile(Recipe, *(Bad / TEXT("recipe.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                FFileHelper::LoadFileToArray(Bytes, *(Bad / TEXT("recipe.json"))); Changed->SetStringField(TEXT("recipeHash"), Yohaku::Sha256(Bytes));
            }
            else if (Kind == TEXT("one-geometry-input")) Inputs->SetArrayField(TEXT("geometryInputIds"), {MakeShared<FJsonValueString>(Photos[0]->AsObject()->GetStringField(TEXT("id")))});
            else
            {
                const auto &Contributions = Inputs->GetArrayField(TEXT("textureContributions"));
                for (int32 I = 1; I < Contributions.Num(); ++I) Contributions[I]->AsObject()->SetNumberField(TEXT("texels"), 0);
            }
            FString Json; FJsonSerializer::Serialize(Changed.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")));
            Yohaku::FAsset Rejected;
            TestFalse(TEXT("Reject invalid evidence ") + Kind, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
        }
    }
    FString SingleFixture;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuSingleViewFixture="), SingleFixture))
    {
        Yohaku::FAsset Asset; FString Error;
        TestTrue(TEXT("Publish annotated single front"), Yohaku::FLocalModels::Publish(SingleFixture, Asset, Error));
        if (Asset.Id.IsEmpty()) { AddError(Error); return false; }
        Yohaku::FAsset Restored; Yohaku::FGeneratedMesh Mesh;
        TestTrue(TEXT("Resolve single front"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        TestTrue(TEXT("Read single front mesh"), Yohaku::FLocalModels::ReadMesh(Restored, Mesh, Error));
        TestTrue(TEXT("Persist estimated side warning"), Restored.QualitySummary.Contains(TEXT("背面・側面")) && Restored.Name.Contains(TEXT("1方向生成")));
        FString Original; FFileHelper::LoadFileToString(Original, *(SingleFixture / TEXT("manifest.json")));
        for (const FString Kind : {TEXT("missing-mode"), TEXT("missing-warning"), TEXT("wrong-view"), TEXT("failed-assessment"), TEXT("wrong-photo-hash"), TEXT("zero-texture"), TEXT("v4-masquerade")})
        {
            const FString Bad = Isolated / (TEXT("single-") + Kind);
            auto &Files = IFileManager::Get(); Files.MakeDirectory(*Bad, true);
            TArray<FString> Names; Files.FindFiles(Names, *(SingleFixture / TEXT("*")), true, false);
            for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(SingleFixture / Name), true);
            TSharedPtr<FJsonObject> Changed; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Original), Changed);
            auto Inputs = Changed->GetObjectField(TEXT("inputs"));
            auto Photo = Inputs->GetArrayField(TEXT("photos"))[0]->AsObject();
            if (Kind == TEXT("missing-mode")) Changed->RemoveField(TEXT("reconstructionMode"));
            else if (Kind == TEXT("missing-warning")) Changed->RemoveField(TEXT("warning"));
            else if (Kind == TEXT("wrong-view")) Photo->SetStringField(TEXT("view"), TEXT("back"));
            else if (Kind == TEXT("failed-assessment")) Photo->GetObjectField(TEXT("assessment"))->SetBoolField(TEXT("same_configuration"), false);
            else if (Kind == TEXT("wrong-photo-hash")) Photo->SetStringField(TEXT("sha256"), FString::ChrN(64, TEXT('f')));
            else if (Kind == TEXT("zero-texture")) Inputs->GetArrayField(TEXT("textureContributions"))[0]->AsObject()->SetNumberField(TEXT("texels"), 0);
            else { Changed->SetNumberField(TEXT("version"), 4); Changed->RemoveField(TEXT("reconstructionMode")); Changed->RemoveField(TEXT("warning")); }
            FString Json; FJsonSerializer::Serialize(Changed.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json, *(Bad / TEXT("manifest.json")));
            Yohaku::FAsset Rejected;
            TestFalse(TEXT("Reject invalid single view ") + Kind, Yohaku::FLocalModels::Publish(Bad, Rejected, Error));
        }
    }
    // ADR-035: a real 2048-atlas photo-detail model publishes; texel counts are accepted up to the
    // 2048 x 2048 atlas and rejected one texel beyond it.
    FString HiResFixture;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuHiResFixture="), HiResFixture))
    {
        Yohaku::FAsset Asset; FString Error;
        TestTrue(TEXT("Publish 2048 photo-detail product"), Yohaku::FLocalModels::Publish(HiResFixture, Asset, Error));
        if (Asset.Id.IsEmpty()) { AddError(Error); return false; }
        Yohaku::FAsset Restored; Yohaku::FGeneratedMesh Mesh;
        TestTrue(TEXT("Resolve 2048 product"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Restored, Error));
        TestTrue(TEXT("Read 2048 product mesh"), Yohaku::FLocalModels::ReadMesh(Restored, Mesh, Error));
        FString Original; FFileHelper::LoadFileToString(Original, *(HiResFixture / TEXT("manifest.json")));
        for (const int64 Texels : {int64(2048) * 2048, int64(2048) * 2048 + 1})
        {
            const FString Variant = Isolated / FString::Printf(TEXT("hires-texels-%lld"), Texels);
            auto &Files = IFileManager::Get(); Files.MakeDirectory(*Variant, true);
            TArray<FString> Names; Files.FindFiles(Names, *(HiResFixture / TEXT("*")), true, false);
            for (const auto &Name : Names) Files.Copy(*(Variant / Name), *(HiResFixture / Name), true);
            TSharedPtr<FJsonObject> Changed; FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Original), Changed);
            Changed->SetStringField(TEXT("id"), Changed->GetStringField(TEXT("id")).Left(9) + FString::Printf(TEXT("%032llx"), Texels));
            // Photo-sampled material manifests (v9+) record per-photo texels as materialObservations.
            const auto VariantInputs = Changed->GetObjectField(TEXT("inputs"));
            const FString Field = VariantInputs->HasField(TEXT("materialObservations")) ? TEXT("materialObservations") : TEXT("textureContributions");
            VariantInputs->GetArrayField(Field)[0]->AsObject()->SetNumberField(TEXT("texels"), double(Texels));
            FString Json; FJsonSerializer::Serialize(Changed.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
            FFileHelper::SaveStringToFile(Json, *(Variant / TEXT("manifest.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            Yohaku::FAsset Result;
            const bool Published = Yohaku::FLocalModels::Publish(Variant, Result, Error);
            if (Texels <= int64(2048) * 2048) TestTrue(TEXT("Accept texels at the 2048 atlas bound"), Published);
            else TestFalse(TEXT("Reject texels beyond the 2048 atlas bound"), Published);
        }
    }
    return true;
}
#endif
