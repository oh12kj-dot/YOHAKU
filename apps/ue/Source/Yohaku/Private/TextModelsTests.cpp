#include "TextModels.h"
#include "HAL/FileManager.h"
#include "TextPrimitiveMesh.h"
#include "GeneratedMeshFrames.h"
#include "SurfaceDistance.h"
#include "WalkNavigation.h"
#include "FurnitureSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextModelTest,"Yohaku.TextModels",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTextModelTest::RunTest(const FString &)
{
    using namespace Yohaku;
    const FString Json=TEXT(R"({"format":"yohaku-text-geometry","version":1,"prompt":"round shelf","generator":"Qwen3-VL-4B / primitives-v1","specifiedAxes":[0],"recipe":{"supported":true,"name":"shelf","note":"estimated","sizeMm":[800,400,1200],"parts":[{"shape":"box","material":"wood","center":[0.5,0.5,0.5],"size":[1,1,1]},{"shape":"cylinder","material":"black","center":[0.5,0.5,0.5],"size":[0.1,0.1,1]}]}})");
    FAsset A; FString Error;
    TestTrue(TEXT("Validated open-category recipe"),FTextModels::DecodeRecipe(Json,A,Error));
    TestTrue(TEXT("Primitive/material metadata retained"),A.TextParts.Num()==2 && A.TextParts[1].Shape==TEXT("cylinder"));
    TestTrue(TEXT("Explicit dimension label"),A.QualitySummary.Contains(TEXT("幅指定値")));
    FGeneratedMesh Mesh; TextAssetMesh(A,Mesh);
    TestTrue(TEXT("Finite tessellated mesh generated"),Mesh.Vertices.Num()>30 && Mesh.Triangles.Num()>36);
    FSurfaceMesh Surface; Surface.Vertices=Mesh.Vertices; Surface.Triangles=Mesh.Triangles;
    FItem Floor, Upper; Floor.X=Floor.Z=Upper.X=Upper.Z=0; Upper.BaseHeight=1200;
    auto Contact=MeasureSurfaces(Surface,Floor,Surface,Upper,FPlatformTime::Seconds()+2);
    TestTrue(TEXT("Vertical translated exact surfaces contact"),Contact.bValid && Contact.Millimeters<.001);
    Upper.BaseHeight=1300;
    auto Gap=MeasureSurfaces(Surface,Floor,Surface,Upper,FPlatformTime::Seconds()+2);
    TestTrue(TEXT("Vertical translated exact surfaces measure gap"),Gap.bValid && FMath::Abs(Gap.Millimeters-100)<.001);
    for (auto Bad : {Json.Replace(TEXT("\"cylinder\""),TEXT("\"execute\"")), Json.Replace(TEXT("\"wood\""),TEXT("\"../../file\"")),
                    Json.Replace(TEXT("[1,1,1]"),TEXT("[2,1,1]")),Json.Replace(TEXT("[800,400,1200]"),TEXT("[0,400,1200]")), Json.Left(50)})
        TestFalse(TEXT("Invalid model response rejected"),FTextModels::DecodeRecipe(Bad,A,Error));
    const FString V2=TEXT(R"({"format":"yohaku-text-geometry","version":2,"prompt":"chair","generator":"Qwen3-VL-4B / assembly-v2","specifiedAxes":[],"recipe":{"supported":true,"name":"chair","note":"estimated","sizeMm":[800,800,800],"parts":[{"shape":"roundedbox","material":"wood","role":"seat","rotation":[0,0,0],"center":[0.5,0.5,0.5],"size":[0.8,0.8,0.2]},{"shape":"ellipsoid","material":"wood","role":"leg","rotation":[0,0,90],"center":[0.5,0.5,0.2],"size":[0.1,0.1,0.4]}]}})");
    FAsset V2Asset;
    TestTrue(TEXT("Version 2 shape and rotation decode"), FTextModels::DecodeRecipe(V2,V2Asset,Error));
    TestTrue(TEXT("Semantic role retained"), V2Asset.TextParts.Num()==2 && V2Asset.TextParts[1].Role==TEXT("leg"));
    TestFalse(TEXT("Invalid v2 role rejected"), FTextModels::DecodeRecipe(V2.Replace(TEXT("\"leg\""),TEXT("\"\"")),A,Error));
    for (const auto &Shape : {TEXT("box"), TEXT("roundedbox"), TEXT("ellipsoid"), TEXT("cylinder")})
    {
        const FRotator Rotation(18, 27, 11);
        const FVector Center(0, 0, 400);
        FGeneratedMesh ShapeMesh;
        TArray<FVector> Normals;
        TextPrimitiveMesh({Center, FVector(800, 540, 320)}, Shape, ShapeMesh, Rotation, &Normals,
                          FCString::Strcmp(Shape, TEXT("roundedbox")) == 0);
        bool Valid = ShapeMesh.Vertices.Num() == Normals.Num() && ShapeMesh.UVs.Num() == Normals.Num();
        FBox LocalBounds(ForceInit);
        for (const auto &Point : ShapeMesh.Vertices)
        {
            Valid &= !Point.ContainsNaN();
            LocalBounds += Rotation.UnrotateVector(Point - Center);
        }
        TestTrue(TEXT("Local dimensions preserved by tessellation"), LocalBounds.GetSize().Equals(FVector(800, 540, 320), .01));
        for (int32 J=0; J<ShapeMesh.Triangles.Num(); J+=3)
        {
            const int32 A0 = ShapeMesh.Triangles[J], A1 = ShapeMesh.Triangles[J+1], A2 = ShapeMesh.Triangles[J+2];
            const auto Face = FVector::CrossProduct(ShapeMesh.Vertices[A1] - ShapeMesh.Vertices[A0],
                                                    ShapeMesh.Vertices[A2] - ShapeMesh.Vertices[A0]);
            const auto U1 = ShapeMesh.UVs[A1] - ShapeMesh.UVs[A0], U2 = ShapeMesh.UVs[A2] - ShapeMesh.UVs[A0];
            Valid &= Face.SizeSquared() > 1.e-12 && FVector::DotProduct(Face, Normals[A0] + Normals[A1] + Normals[A2]) > 0 &&
                     FMath::Abs(U1.X * U2.Y - U1.Y * U2.X) > 1.e-8;
            Swap(ShapeMesh.Triangles[J+1], ShapeMesh.Triangles[J+2]);
        }
        TestTrue(TEXT("Primitive triangles face outward and have texture area"), Valid);
        TArray<FProcMeshTangent> Tangents;
        GeneratedMeshFrames(ShapeMesh.Vertices, ShapeMesh.Triangles, ShapeMesh.UVs, Normals, Tangents, true);
        bool FramesValid = Normals.Num() == Tangents.Num();
        for (int32 I = 0; I < Normals.Num(); ++I)
            FramesValid &= Normals[I].IsNormalized() && Tangents[I].TangentX.IsNormalized() &&
                           FMath::Abs(FVector::DotProduct(Normals[I], Tangents[I].TangentX)) < 1.e-6;
        TestTrue(TEXT("Text-only surface frames are orthonormal"), FramesValid);
    }
    const FString RotatedJson=TEXT(R"({"format":"yohaku-text-geometry","version":2,"prompt":"horizontal bar","generator":"Qwen3-VL-4B / assembly-v2","specifiedAxes":[],"recipe":{"supported":true,"name":"bar","note":"estimated","sizeMm":[1000,1000,1000],"parts":[{"shape":"cylinder","material":"gray","role":"bar","rotation":[0,90,0],"center":[0.5,0.5,0.05],"size":[0.1,0.1,0.8]}]}})");
    FAsset Bar; TestTrue(TEXT("Decode horizontal rotated cylinder"),FTextModels::DecodeRecipe(RotatedJson,Bar,Error));
    if (Bar.Parts.Num()==1 && Bar.TextParts.Num()==1)
    {
        const auto Box=Bar.Parts[0];
        TestTrue(TEXT("Rotated collision spans long X and short height"),Box.Size.Equals(FVector(800,100,100),.001));
        TestTrue(TEXT("Render retains original local dimensions"),Bar.TextParts[0].LocalRenderSize.Equals(FVector(100,100,800),.001));
        FGeneratedMesh BarMesh; TextAssetMesh(Bar,BarMesh); FBox Bounds(ForceInit);
        for (const auto &Vertex : BarMesh.Vertices) Bounds += Vertex;
        TestTrue(TEXT("Render and collision bounds agree"),Bounds.GetSize().Equals(Box.Size,.001) && Bounds.GetCenter().Equals(Box.Center,.001));
        Bar.Id=TEXT("test-bar");
        Yohaku::FScene S; S.Assets.Add(Bar); FItem Item; Item.AssetId=Bar.Id; Item.X=2000; Item.Z=2000; S.Items.Add(Item);
        TestFalse(TEXT("Rotated long axis blocks walking"),CanWalk(S,{2550,2000},1700));
        TestTrue(TEXT("Short axis leaves walking clearance"),CanWalk(S,{2000,2550},1700));
        S.Items[0].BaseHeight=1700;
        TestTrue(TEXT("Rotated overhead bar clears short person"),CanWalk(S,{2000,2000},1600));
        TestFalse(TEXT("Rotated overhead bar blocks taller person"),CanWalk(S,{2000,2000},1800));
        FAsset Cabinet; Cabinet.Id=TEXT("test-support"); Cabinet.Size={500,1000,700};
        S.Assets.Add(Cabinet); FItem Support; Support.AssetId=Cabinet.Id; Support.X=2000; Support.Z=2000;
        FItem PlacedUpper=Item; PlacedUpper.BaseHeight=700;
        TestFalse(TEXT("Horizontal bar footprint overhangs narrow support"),FurnitureSupports(S,Support,PlacedUpper,Bar));
        PlacedUpper.Yaw=UE_DOUBLE_PI/2;
        TestTrue(TEXT("Rotating item fits support long axis"),FurnitureSupports(S,Support,PlacedUpper,Bar));
    }
    const FString Original=FCommandLine::Get();
    const auto Root=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("text-test-")+FGuid::NewGuid().ToString(EGuidFormats::Digits));
    FCommandLine::Set(*(Original+TEXT(" -YohakuTextModelRoot=\"")+Root+TEXT("\"")));
    IFileManager::Get().MakeDirectory(*Root,true);
    const auto Input=Root/TEXT("input.json");
    FFileHelper::SaveStringToFile(Json,*Input,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FAsset Published,Restored;
    TestTrue(TEXT("Publish immutable text model"),FTextModels::Publish(Input,Published,Error));
    FString Prompt;
    TestTrue(TEXT("Resolve published recipe and original prompt"),FTextModels::Resolve(Published.Id,Published.ManifestHash,Restored,Error,&Prompt) &&
        Restored.Parts==Published.Parts && Prompt==TEXT("round shelf"));
    TestFalse(TEXT("Bad hash rejected"),FTextModels::Resolve(Published.Id,TEXT("bad"),Restored,Error));
    FFileHelper::SaveStringToFile(Json+TEXT(" "),*(Root/(Published.Id+TEXT(".json"))),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    TestFalse(TEXT("Changed bytes rejected"),FTextModels::Resolve(Published.Id,Published.ManifestHash,Restored,Error));
    FFileHelper::SaveStringToFile(RotatedJson,*Input,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    FAsset RotatedPublished,RotatedRestored;
    TestTrue(TEXT("Publish rotated recipe"),FTextModels::Publish(Input,RotatedPublished,Error));
    TestTrue(TEXT("Resolve rotated AABB and local render size"),FTextModels::Resolve(RotatedPublished.Id,RotatedPublished.ManifestHash,RotatedRestored,Error) &&
        RotatedRestored.Parts.Num()==1 && RotatedRestored.Parts[0].Size.Equals(FVector(800,100,100),.001) &&
        RotatedRestored.TextParts[0].LocalRenderSize.Equals(FVector(100,100,800),.001));
    FDocument Scene; FEdit Add; Add.Type=EEditType::Add; Add.Asset=RotatedPublished; Add.Item.AssetId=RotatedPublished.Id; Add.Item.X=2000; Add.Item.Z=2000;
    TestTrue(TEXT("Place published rotated asset"),Scene.Commit(Add,Error));
    Yohaku::FScene Reloaded;
    auto Resolver=[](const FString &Id,const FString &Hash,FAsset &Out,FString &Err) { return Id.StartsWith(TEXT("text-v2-")) ? FTextModels::Resolve(Id,Hash,Out,Err) : BuiltinAsset(Id,Hash,Out,Err); };
    TestTrue(TEXT("Saved scene resolves rotated collision and render dimensions"),Decode(Encode(Scene.Get()),Reloaded,Error,Resolver) &&
        Reloaded.Asset(RotatedPublished.Id) && Reloaded.Asset(RotatedPublished.Id)->Parts[0].Size.Equals(FVector(800,100,100),.001) &&
        Reloaded.Asset(RotatedPublished.Id)->TextParts[0].LocalRenderSize.Equals(FVector(100,100,800),.001));
    FCommandLine::Set(*Original);
    return true;
}
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "TextModelThumbnail.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextModelThumbnailTest,"Yohaku.TextModelThumbnail",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FTextModelThumbnailTest::RunTest(const FString &)
{
    using namespace Yohaku;
    // A black body with a thin white door on its front (Y=0 is the front).
    const FString Json=TEXT(R"({"format":"yohaku-text-geometry","version":2,"prompt":"cabinet","generator":"Qwen3-VL-4B / assembly-v2","specifiedAxes":[],"recipe":{"supported":true,"name":"cabinet","note":"estimated","sizeMm":[600,400,900],"parts":[{"role":"body","shape":"box","material":"black","center":[0.5,0.55,0.5],"size":[1,0.9,1],"rotation":[0,0,0]},{"role":"door","shape":"box","material":"white","center":[0.5,0.05,0.5],"size":[0.9,0.1,0.9],"rotation":[0,0,0]}]}})");
    FAsset A; FString Error;
    if (!TestTrue(TEXT("Recipe decodes"),FTextModels::DecodeRecipe(Json,A,Error))) return false;
    const auto T=TextModelThumbnail(A);
    FGeneratedMesh All; TextAssetMesh(A,All);
    TestTrue(TEXT("Back faces are culled"),T.Num()>0 && T.Num()*3<All.Triangles.Num());
    FBox2f Bounds(ForceInit);
    for (const auto &X:T) for (const auto &P:X.Points) Bounds+=P;
    TestTrue(TEXT("Drawing fits the unit square"),Bounds.Min.X>=-1e-4f&&Bounds.Min.Y>=-1e-4f&&Bounds.Max.X<=1+1e-4f&&Bounds.Max.Y<=1+1e-4f);
    TestTrue(TEXT("Larger side spans the square"),FMath::IsNearlyEqual(FMath::Max(Bounds.GetSize().X,Bounds.GetSize().Y),1.f,1e-3f));
    TestTrue(TEXT("Front door is painted after (over) the body"),T.Last().Color.R>100);
    return true;
}
#endif
