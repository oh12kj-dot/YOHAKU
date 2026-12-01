#include "LocalModels.h"
#include "ProductSource.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialManifestContract, "Yohaku.Native.MaterialManifest",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialManifestContract::RunTest(const FString &)
{
    FString Fixture, Isolated;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuMaterialFixture="), Fixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Isolated)) return true;
    auto Load = [](const FString &Path) {
        FString Json; TSharedPtr<FJsonObject> O;
        FFileHelper::LoadFileToString(Json, *Path); FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), O); return O;
    };
    auto Save = [](const FString &Path, const TSharedPtr<FJsonObject> &O) {
        FString Json; FJsonSerializer::Serialize(O.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };
    auto FileHash = [](const FString &Path) { TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *Path); return Yohaku::Sha256(Bytes); };
    Yohaku::FAsset Asset; FString Error;
    if (!TestTrue(TEXT("Publish material synthesis fixture"), Yohaku::FLocalModels::Publish(Fixture, Asset, Error)))
    { AddError(Error); return false; }
    Yohaku::FAsset Resolved;
    TestTrue(TEXT("Resolve material synthesis fixture"), Yohaku::FLocalModels::Resolve(Asset.Id, Asset.ManifestHash, Resolved, Error));
    for (const FString Kind : {TEXT("source-id"),TEXT("source-hash"),TEXT("mode"),TEXT("projected"),TEXT("kind"),TEXT("crop"),TEXT("unknown"),TEXT("unknown-plan"),TEXT("seed")})
    {
        const FString Bad = Isolated / (TEXT("material-") + Kind);
        auto &Files=IFileManager::Get(); Files.MakeDirectory(*Bad,true);
        TArray<FString> Names; Files.FindFiles(Names, *(Fixture / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Bad / Name), *(Fixture / Name), true);
        auto Manifest=Load(Bad/TEXT("manifest.json")); auto Recipe=Load(Bad/TEXT("recipe.json")); auto Quality=Load(Bad/TEXT("quality.json"));
        auto Root=Manifest->GetObjectField(TEXT("materialSynthesis"));
        auto RS=Recipe->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis"));
        auto QS=Quality->GetObjectField(TEXT("appearance"))->GetObjectField(TEXT("synthesis"));
        auto RP=RS->GetObjectField(TEXT("plan")); auto QP=QS->GetObjectField(TEXT("plan"));
        if (Kind==TEXT("source-id") || Kind==TEXT("source-hash"))
        {
            const FString Key=Kind==TEXT("source-id") ? TEXT("sourceId") : TEXT("sourceSha256");
            const FString Value=FString::ChrN(Kind==TEXT("source-id") ? 32 : 64, TEXT('f'));
            Root->SetStringField(Key,Value); RP->SetStringField(Key,Value); QP->SetStringField(Key,Value);
        }
        else if (Kind==TEXT("mode")) { Root->SetStringField(TEXT("mode"),TEXT("invalid")); }
        else if (Kind==TEXT("projected")) { Root->SetBoolField(TEXT("photoRgbProjected"),true); }
        else if (Kind==TEXT("kind"))
        {
            RP->GetArrayField(TEXT("samples"))[0]->AsObject()->SetStringField(TEXT("kind"),TEXT("invalid"));
            QP->GetArrayField(TEXT("samples"))[0]->AsObject()->SetStringField(TEXT("kind"),TEXT("invalid"));
        }
        else if (Kind==TEXT("crop"))
        {
            TArray<TSharedPtr<FJsonValue>> Crop={MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(9000),MakeShared<FJsonValueNumber>(9000)};
            RP->GetArrayField(TEXT("samples"))[0]->AsObject()->SetArrayField(TEXT("samplePixels"),Crop);
            QP->GetArrayField(TEXT("samples"))[0]->AsObject()->SetArrayField(TEXT("samplePixels"),Crop);
        }
        else if (Kind==TEXT("unknown")) { Root->SetBoolField(TEXT("unknown"),true); }
        else if (Kind==TEXT("unknown-plan")) { RP->SetBoolField(TEXT("unknown"),true); QP->SetBoolField(TEXT("unknown"),true); }
        else Manifest->GetObjectField(TEXT("settings"))->SetNumberField(TEXT("seed"),12345);
        Manifest->SetStringField(TEXT("id"), TEXT("study-mv-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
        Save(Bad/TEXT("recipe.json"),Recipe); Save(Bad/TEXT("quality.json"),Quality);
        Manifest->SetStringField(TEXT("recipeHash"),FileHash(Bad/TEXT("recipe.json")));
        Manifest->SetStringField(TEXT("qualityHash"),FileHash(Bad/TEXT("quality.json")));
        Save(Bad/TEXT("manifest.json"),Manifest);
        Yohaku::FAsset Result;
        if (Kind==TEXT("seed")) TestTrue(TEXT("Valid non-default seed accepted"),Yohaku::FLocalModels::Publish(Bad,Result,Error));
        else TestFalse(TEXT("Reject rehashed invalid material evidence ")+Kind,Yohaku::FLocalModels::Publish(Bad,Result,Error));
    }
    FString V8;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuV8Fixture="), V8))
    {
        Yohaku::FAsset Old;
        TestTrue(TEXT("Version 8 remains readable"),Yohaku::FLocalModels::Publish(V8,Old,Error));
        const FString Copy = Isolated / TEXT("version8-seed");
        auto &Files=IFileManager::Get(); Files.MakeDirectory(*Copy,true);
        TArray<FString> Names; Files.FindFiles(Names, *(V8 / TEXT("*")), true, false);
        for (const auto &Name : Names) Files.Copy(*(Copy / Name), *(V8 / Name), true);
        auto Manifest=Load(Copy/TEXT("manifest.json"));
        Manifest->GetObjectField(TEXT("settings"))->SetNumberField(TEXT("seed"),12345);
        Manifest->SetStringField(TEXT("id"), TEXT("study-mv-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
        Save(Copy/TEXT("manifest.json"),Manifest);
        Yohaku::FAsset Changed;
        TestTrue(TEXT("Version 8 permits a non-default seed"),Yohaku::FLocalModels::Publish(Copy,Changed,Error));
    }
    return true;
}
#endif

#include "LocalModels.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEvidenceManifestContract,"Yohaku.Native.EvidenceManifest",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FEvidenceManifestContract::RunTest(const FString &)
{
    FString Fixture,Root;
    if (!FParse::Value(FCommandLine::Get(),TEXT("YohakuEvidenceFixture="),Fixture) || !FParse::Value(FCommandLine::Get(),TEXT("YohakuModelRoot="),Root))
    { AddError(TEXT("Explicit isolated evidence fixture and model root required")); return false; }
    auto Load=[](const FString &Path){FString Text;TSharedPtr<FJsonObject> O;FFileHelper::LoadFileToString(Text,*Path);FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);return O;};
    auto Save=[](const FString &Path,const TSharedPtr<FJsonObject> &O){FString Text;FJsonSerializer::Serialize(O.ToSharedRef(),TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);};
    auto Sha=[](const FString &Path){TArray<uint8> Bytes;FFileHelper::LoadFileToArray(Bytes,*Path);return Yohaku::Sha256(Bytes);};
    Yohaku::FAsset Asset;FString Error;
    if (!TestTrue(TEXT("Valid v10 evidence loads and supplementary photos publish"),Yohaku::FLocalModels::Publish(Fixture,Asset,Error))) {AddError(Error);return false;}
    Yohaku::FProductSource RegenerationSource;
    FGuid Candidate;
    TestTrue(TEXT("An older installed model retains its verified regeneration source"),
        Yohaku::FLocalModels::ReadGenerationSource(Asset, RegenerationSource, Candidate, Error, false) &&
        Candidate.IsValid() && RegenerationSource.Variants.ContainsByPredicate([&](const auto &V) { return V.Id == Asset.VariantId; }));
    TestFalse(TEXT("Older model does not support surface-only regeneration"),
        Yohaku::FLocalModels::ReadGenerationSource(Asset, RegenerationSource, Candidate, Error, true));
    auto WrongVariant = Asset;
    WrongVariant.VariantId += TEXT("-changed");
    TestFalse(TEXT("Regeneration source cannot be selected from a different variant"),
        Yohaku::FLocalModels::ReadGenerationSource(WrongVariant, RegenerationSource, Candidate, Error, false));
    Yohaku::FAsset Reloaded;TestTrue(TEXT("Published evidence resolves"),Yohaku::FLocalModels::Resolve(Asset.Id,Asset.ManifestHash,Reloaded,Error));
    const auto Version=Load(Fixture/TEXT("manifest.json"))->GetNumberField(TEXT("version"));
    const bool Parametric=Version>=11;
    if(Version==12){TestFalse(TEXT("Detail paths survive publication"),Reloaded.DetailNormalFile.IsEmpty()||Reloaded.DetailRoughnessFile.IsEmpty()||Reloaded.DetailMaskFile.IsEmpty());TestEqual(TEXT("Independent detailed maps"),Reloaded.TextureHashes.Num(),7);}
    for (const FString Kind : {TEXT("mode"),TEXT("missing"),TEXT("source-hash"),TEXT("source-id"),TEXT("crop"),TEXT("sample-index"),TEXT("closeup-source"),TEXT("closeup-crop"),TEXT("mesh-range"),TEXT("unresolved"),TEXT("legacy-mode"),TEXT("graph-hash"),TEXT("part-source"),TEXT("seam-source"),TEXT("fold-bound"),TEXT("ai-raw"),TEXT("ai-tile"),TEXT("ai-workflow"),TEXT("ai-model"),TEXT("ai-source"),TEXT("ai-prompt"),TEXT("ai-scale"),TEXT("ai-unknown"),TEXT("detail-map"),TEXT("detail-source"),TEXT("detail-scale"),TEXT("lattice-edge"),TEXT("profile-limit")})
    {
        if((Kind.StartsWith(TEXT("detail-"))||Kind==TEXT("lattice-edge")||Kind==TEXT("profile-limit"))&&Version!=12)continue;
        const bool GraphCase=Kind==TEXT("graph-hash")||Kind==TEXT("part-source")||Kind==TEXT("seam-source")||Kind==TEXT("fold-bound")||Kind==TEXT("lattice-edge")||Kind==TEXT("profile-limit");
        if(GraphCase&&!Parametric)continue;
        const bool AiCase=Kind.StartsWith(TEXT("ai-"));if(AiCase&&!IFileManager::Get().FileExists(*(Fixture/TEXT("generated-material.json"))))continue;
        const FString Bad=Root/(TEXT("fixture-")+Kind);auto &Files=IFileManager::Get();Files.MakeDirectory(*Bad,true);
        TArray<FString> Names;Files.FindFiles(Names,*(Fixture/TEXT("*")),true,false);for(const auto &Name:Names)Files.Copy(*(Bad/Name),*(Fixture/Name),true);
        auto M=Load(Bad/TEXT("manifest.json")),R=Load(Bad/TEXT("recipe.json")),Q=Load(Bad/TEXT("quality.json"));
        if(AiCase)
        {
            auto A=Load(Bad/TEXT("generated-material.json"));
            if(Kind==TEXT("ai-raw")){A->SetStringField(TEXT("rawSha256"),FString::ChrN(64,'f'));A->GetObjectField(TEXT("execution"))->SetStringField(TEXT("generatedSha256"),FString::ChrN(64,'f'));}
            else if(Kind==TEXT("ai-tile"))A->SetStringField(TEXT("tileSha256"),FString::ChrN(64,'f'));
            else if(Kind==TEXT("ai-workflow"))A->GetObjectField(TEXT("workflow"))->GetObjectField(TEXT("1"))->GetObjectField(TEXT("inputs"))->SetStringField(TEXT("unet_name"),TEXT("different.safetensors"));
            else if(Kind==TEXT("ai-model"))A->GetObjectField(TEXT("runtime"))->GetObjectField(TEXT("weights"))->GetObjectField(TEXT("diffusion"))->SetStringField(TEXT("file"),TEXT("different.safetensors"));
            else if(Kind==TEXT("ai-source"))A->SetStringField(TEXT("decodedRoiSha256"),FString::ChrN(64,'f'));
            else if(Kind==TEXT("ai-prompt"))A->GetObjectField(TEXT("execution"))->SetStringField(TEXT("promptId"),TEXT("different"));
            else if(Kind==TEXT("ai-scale"))A->SetNumberField(TEXT("tileScaleMm"),-1);
            Save(Bad/TEXT("generated-material.json"),A);
            for(const auto &S:{R->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis")),Q->GetObjectField(TEXT("appearance"))->GetObjectField(TEXT("synthesis"))})
            {auto E=S->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"))->GetObjectField(TEXT("surfaceEvidence"));if(Kind==TEXT("ai-unknown"))E->SetField(TEXT("materialGeneration"),MakeShared<FJsonValueNull>());else E->GetObjectField(TEXT("materialGeneration"))->SetStringField(TEXT("recordSha256"),Sha(Bad/TEXT("generated-material.json")));}
        }
        else if(GraphCase)
        {
            auto G=Load(Bad/TEXT("upholstery-recipe.json"));
            if(Kind==TEXT("part-source"))G->GetArrayField(TEXT("parts"))[0]->AsObject()->GetArrayField(TEXT("observations"))[0]->AsObject()->SetStringField(TEXT("sourceSha256"),FString::ChrN(64,'f'));
            if(Kind==TEXT("lattice-edge"))for(const auto &P:G->GetArrayField(TEXT("parts")))if(P->AsObject()->HasField(TEXT("deformationLattice"))){auto L=P->AsObject()->GetObjectField(TEXT("deformationLattice"));auto Rows=L->GetArrayField(TEXT("offsetsMm"));auto Row=Rows[0]->AsArray();Row[0]=MakeShared<FJsonValueNumber>(1);Rows[0]=MakeShared<FJsonValueArray>(Row);L->SetArrayField(TEXT("offsetsMm"),Rows);break;}
            if(Kind==TEXT("profile-limit"))for(const auto &P:G->GetArrayField(TEXT("parts")))if(!P->AsObject()->GetArrayField(TEXT("seams")).IsEmpty()){P->AsObject()->GetArrayField(TEXT("seams"))[0]->AsObject()->SetArrayField(TEXT("depthProfileMm"),{MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(99)}),MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(1),MakeShared<FJsonValueNumber>(99)})});break;}
            if(Kind==TEXT("seam-source")||Kind==TEXT("fold-bound"))
                for(const auto &P:G->GetArrayField(TEXT("parts")))if(!P->AsObject()->GetArrayField(TEXT("seams")).IsEmpty())
                {auto S=P->AsObject()->GetArrayField(TEXT("seams"))[0]->AsObject();if(Kind==TEXT("seam-source"))S->SetStringField(TEXT("sourceId"),FString::ChrN(32,'f'));else S->SetNumberField(TEXT("ridgeMm"),4);break;}
            Save(Bad/TEXT("upholstery-recipe.json"),G);
            const FString Digest=Kind==TEXT("graph-hash")?FString::ChrN(64,'f'):Sha(Bad/TEXT("upholstery-recipe.json"));
            M->SetStringField(TEXT("geometryRecipeHash"),Digest);R->SetStringField(TEXT("geometryRecipeHash"),Digest);
            for(const auto &S:{R->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis")),Q->GetObjectField(TEXT("appearance"))->GetObjectField(TEXT("synthesis"))})
            {auto Geometry=S->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"))->GetObjectField(TEXT("surfaceEvidence"))->GetObjectField(TEXT("geometry"));Geometry->SetStringField(TEXT("partRecipeHash"),Digest);Geometry->SetObjectField(TEXT("partRecipe"),G);}
        }
        else if (Kind==TEXT("mode")) M->GetObjectField(TEXT("materialSynthesis"))->SetStringField(TEXT("mode"),TEXT("unsupported"));
        else if (Kind==TEXT("legacy-mode")) M->SetNumberField(TEXT("version"),9);
        else for (const auto &S : {R->GetObjectField(TEXT("texture"))->GetObjectField(TEXT("synthesis")),Q->GetObjectField(TEXT("appearance"))->GetObjectField(TEXT("synthesis"))})
        {
            auto Analysis=S->GetObjectField(TEXT("plan"))->GetObjectField(TEXT("analysis"));
            auto E=Analysis->GetObjectField(TEXT("surfaceEvidence"));
            if(Kind==TEXT("detail-map"))E->GetObjectField(TEXT("detailMaterial"))->GetObjectField(TEXT("maps"))->GetObjectField(TEXT("detailNormal"))->SetStringField(TEXT("file"),TEXT("../outside.png"));
            else if(Kind==TEXT("detail-source"))E->GetObjectField(TEXT("detailMaterial"))->SetStringField(TEXT("sourceSha256"),FString::ChrN(64,'f'));
            else if(Kind==TEXT("detail-scale"))E->GetObjectField(TEXT("detailMaterial"))->SetNumberField(TEXT("tiling"),1000);
            else if (Kind==TEXT("missing")) Analysis->RemoveField(TEXT("surfaceEvidence"));
            else if (Kind==TEXT("source-hash")) E->GetArrayField(TEXT("sources"))[0]->AsObject()->SetStringField(TEXT("sha256"),FString::ChrN(64,'f'));
            else if (Kind==TEXT("source-id")) E->GetArrayField(TEXT("sources"))[0]->AsObject()->SetStringField(TEXT("id"),FString::ChrN(32,'f'));
            else if (Kind==TEXT("sample-index")) E->GetArrayField(TEXT("regions"))[0]->AsObject()->SetNumberField(TEXT("sampleIndex"),99);
            else if (Kind==TEXT("closeup-source")) E->GetObjectField(TEXT("closeupMaterial"))->SetStringField(TEXT("sourceId"),FString::ChrN(32,'f'));
            else if (Kind==TEXT("unresolved")) E->GetArrayField(TEXT("details"))[0]->AsObject()->SetStringField(TEXT("status"),TEXT("unresolved"));
            else
            {
                TArray<TSharedPtr<FJsonValue>> Invalid;
                if(Kind==TEXT("mesh-range")){Invalid={MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(999999)};E->GetArrayField(TEXT("details"))[0]->AsObject()->SetArrayField(TEXT("meshFaceRange"),Invalid);}
                else {Invalid={MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(0),MakeShared<FJsonValueNumber>(9000),MakeShared<FJsonValueNumber>(9000)};
                    if(Kind==TEXT("crop")) E->GetArrayField(TEXT("regions"))[0]->AsObject()->SetArrayField(TEXT("roiPixels"),Invalid);
                    else E->GetObjectField(TEXT("closeupMaterial"))->SetArrayField(TEXT("roiPixels"),Invalid);}
            }
        }
        M->SetStringField(TEXT("id"),TEXT("study-mv-")+FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
        Save(Bad/TEXT("recipe.json"),R);Save(Bad/TEXT("quality.json"),Q);M->SetStringField(TEXT("recipeHash"),Sha(Bad/TEXT("recipe.json")));M->SetStringField(TEXT("qualityHash"),Sha(Bad/TEXT("quality.json")));Save(Bad/TEXT("manifest.json"),M);
        Yohaku::FAsset Rejected;TestFalse(TEXT("Reject rehashed invalid evidence ")+Kind,Yohaku::FLocalModels::Publish(Bad,Rejected,Error));
    }
    return true;
}
#endif
