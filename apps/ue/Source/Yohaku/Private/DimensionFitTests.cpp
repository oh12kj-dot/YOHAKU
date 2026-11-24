#include "DimensionFitValidation.h"
#include "LocalModels.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDimensionFitContract,"Yohaku.Rendering.ComponentHeight",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDimensionFitContract::RunTest(const FString &)
{
    const FString Fixture=FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()/TEXT("../../artifacts/fumi-height-corrected"));
    FString Json; if(!FFileHelper::LoadFileToString(Json,*(Fixture/TEXT("manifest.json")))) { AddError(TEXT("Component-height regression fixture missing"));return false; }
    TSharedPtr<FJsonObject> O;FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),O);
    Yohaku::FProductSource Source;TestTrue(TEXT("Published source remains valid"),Yohaku::DecodeProduct(O->GetObjectField(TEXT("source")),Source));
    const auto Fit=O->GetObjectField(TEXT("dimensionFit"));
    FVector Size(1600,1000,746.9822879158178);
    TestTrue(TEXT("Component height retains whole-object ratio"),Yohaku::ValidateDimensionFit(Fit,Source,Size));
    TestEqual(TEXT("Published body height remains unchanged"),Source.HeightMm,340.);
    TestFalse(TEXT("Flattened total height rejected"),Yohaku::ValidateDimensionFit(Fit,Source,FVector(1600,1000,340)));
    Fit->SetArrayField(TEXT("estimatedAxes"),{MakeShared<FJsonValueNumber>(1)});
    TestFalse(TEXT("Malformed estimated axis safely rejected"),Yohaku::ValidateDimensionFit(Fit,Source,Size));
    Fit->SetArrayField(TEXT("estimatedAxes"),{MakeShared<FJsonValueString>(TEXT("height"))});
    Source.AlternateConfiguration=TEXT("Unrelated dimensions");
    TestFalse(TEXT("Source evidence mismatch rejected"),Yohaku::ValidateDimensionFit(Fit,Source,Size));
    FString Root; if(FParse::Value(FCommandLine::Get(),TEXT("YohakuModelRoot="),Root))
    {
        Yohaku::FAsset Asset;FString Error;
        TestTrue(TEXT("Corrected v6 model publishes with original evidence"),Yohaku::FLocalModels::Publish(Fixture,Asset,Error));
        if(Asset.Id.IsEmpty())AddError(Error);
    }
    return true;
}
#endif
