#include "RoomController.h"
#include "LocalModels.h"
#include "LayoutStorage.h"
#include "SceneProjection.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/World.h"
#include "UnrealClient.h"

struct FYohakuPerformanceRun
{
    FString Root, Error;
    double Started = 0, Previous = 0, LastCommit = 0, LastSnapshot = -30, Duration = 210, QualityMs = 0;
    uint64 BaselineMemory = 0;
    TArray<double> Frames[3];
    TArray<TSharedPtr<FJsonValue>> Memory;
    Yohaku::FItem Moving;
    int32 Triangles = 0;
    bool Valid = true;
};
namespace
{
double Percentile(TArray<double> Values, double P)
{
    if (Values.IsEmpty())
        return 0;
    Values.Sort();
    return Values[FMath::Clamp(FMath::CeilToInt(Values.Num() * P) - 1, 0, Values.Num() - 1)];
}
void WriteResult(const FYohakuPerformanceRun &R, double Elapsed, bool Complete)
{
    auto J = MakeShared<FJsonObject>();
    J->SetBoolField(TEXT("complete"), Complete);
    J->SetNumberField(TEXT("processId"),FPlatformProcess::GetCurrentProcessId());
    J->SetNumberField(TEXT("elapsedSeconds"), Elapsed);
    J->SetNumberField(TEXT("plannedSeconds"), R.Duration);
    J->SetStringField(TEXT("scenario"),
                      TEXT("20 instances of one real generated asset; orbit plus continuous pose preview, commit every "
                           "5s, save/readback every 60s; 3 x (10s warmup + 60s measured)"));
    J->SetStringField(
        TEXT("inputBoundary"),
        TEXT("scripted controller/projection workload; physical input-to-display latency is not measured"));
    J->SetNumberField(TEXT("furnitureTriangles"), 20 * R.Triangles);
    J->SetNumberField(TEXT("staticQualityMs"), R.QualityMs);
    J->SetNumberField(TEXT("baselineResidentBytes"), double(R.BaselineMemory));
    J->SetArrayField(TEXT("memory"), R.Memory);
    TArray<TSharedPtr<FJsonValue>> Runs;
    bool Passed = R.Valid && R.QualityMs <= 2000;
    for (int32 I = 0; I < 3; ++I)
    {
        auto Run = MakeShared<FJsonObject>();
        const double P95 = Percentile(R.Frames[I], .95);
        Run->SetNumberField(TEXT("run"), I + 1);
        Run->SetNumberField(TEXT("frames"), R.Frames[I].Num());
        Run->SetNumberField(TEXT("p95FrameMs"), P95);
        Run->SetNumberField(TEXT("p99FrameMs"), Percentile(R.Frames[I], .99));
        Run->SetBoolField(TEXT("passed"), R.Frames[I].Num() >= 100 && P95 <= 33.3);
        Passed &= R.Frames[I].Num() >= 100 && P95 <= 33.3;
        Runs.Add(MakeShared<FJsonValueObject>(Run));
    }
    J->SetArrayField(TEXT("runs"), Runs);
    J->SetStringField(TEXT("error"), R.Error);
    J->SetBoolField(TEXT("passed"), Complete && Passed);
    FString Text;
    auto Writer = TJsonWriterFactory<>::Create(&Text);
    FJsonSerializer::Serialize(J, Writer);
    FFileHelper::SaveStringToFile(Text, *(R.Root / TEXT("performance.json")),
                                  FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
} // namespace
void ARoomController::RunPerformanceSmokeTest()
{
    using namespace Yohaku;
    auto R = MakeShared<FYohakuPerformanceRun>();
    FString Models, Job, Error;
    R->Valid = FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), R->Root) &&
               FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Models) &&
               FParse::Value(FCommandLine::Get(), TEXT("YohakuStudyJob="), Job);
    if (!R->Valid)
    {
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
        return;
    }
    double Seconds = 210;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuSoakSeconds="), Seconds))
        R->Duration = FMath::Clamp(Seconds, 210., 7200.);
    auto Check = [&](bool Ok) {
        if (!Ok)
        {
            R->Valid = false;
            R->Error = Error;
        }
    };
    FEdit Room;
    Room.Type = EEditType::Room;
    Room.Width = 12000;
    Room.Depth = 9000;
    Check(Execute(Room));
    FAsset A;
    Check(FLocalModels::Publish(Job, A, Error));
    FGeneratedMesh Mesh;
    if (R->Valid)
        Check(FLocalModels::ReadMesh(A, Mesh, Error));
    R->Triangles = Mesh.Triangles.Num() / 3;
    FEdit Asset;
    Asset.Type = EEditType::AddAsset;
    Asset.Asset = A;
    if (R->Valid)
        Check(Execute(Asset));
    for (int32 I = 0; I < 20 && R->Valid; ++I)
    {
        FEdit Place;
        Place.Type = EEditType::Add;
        Place.Item.AssetId = A.Id;
        Place.Item.X = 1500 + (I % 5) * 2200;
        Place.Item.Z = 1400 + (I / 5) * 2100;
        Place.Item.Yaw = PI;
        Check(Execute(Place));
        if (I == 0)
            R->Moving = Place.Item;
    }
    if (!Projection->RenderError.IsEmpty())
    {
        R->Valid = false;
        R->Error = Projection->RenderError;
    }
    const double QualityStarted = FPlatformTime::Seconds();
    Warnings(Document.Get());
    R->QualityMs = (FPlatformTime::Seconds() - QualityStarted) * 1000;
    R->BaselineMemory = FPlatformMemory::GetStats().UsedPhysical;
    R->Started = R->Previous = FPlatformTime::Seconds();
    View(0);
    PerformanceRun = R;
    WriteResult(*R, 0, false);
    if (!R->Valid)
    {
        WriteResult(*R, 0, true);
        PerformanceRun.Reset();
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
    }
}
void ARoomController::TickPerformanceSmokeTest()
{
    if (!PerformanceRun)
        return;
    auto R = PerformanceRun;
    const double Now = FPlatformTime::Seconds(), Elapsed = Now - R->Started, FrameMs = (Now - R->Previous) * 1000;
    R->Previous = Now;
    const int32 Run = int32(Elapsed / 70);
    if (Run < 3 && FMath::Fmod(Elapsed, 70.) >= 10)
        R->Frames[Run].Add(FrameMs);
    OrbitYaw = -90 + Elapsed * 5;
    UpdateCamera();
    auto Moving = R->Moving;
    Moving.X += FMath::Sin(Elapsed * .8) * 180;
    Moving.Yaw += FMath::Sin(Elapsed * .6) * .1;
    Projection->PreviewPose(Moving);
    if (Elapsed - R->LastCommit >= 5)
    {
        Yohaku::FEdit E;
        E.Type = Yohaku::EEditType::Move;
        E.Target = Moving.Id;
        E.Item = Moving;
        if (!Execute(E))
        {
            R->Valid = false;
            R->Error = Notice;
        }
        R->LastCommit = Elapsed;
    }
    if (Elapsed - R->LastSnapshot >= 30)
    {
        auto M = MakeShared<FJsonObject>();
        M->SetNumberField(TEXT("seconds"), Elapsed);
        const auto Stats = FPlatformMemory::GetStats();
        M->SetNumberField(TEXT("residentBytes"), double(Stats.UsedPhysical));
        M->SetNumberField(TEXT("peakResidentBytes"), double(Stats.PeakUsedPhysical));
        R->Memory.Add(MakeShared<FJsonValueObject>(M));
        if (int32(Elapsed / 30) % 2 == 0)
        {
            Save();
            FString Loaded, Error;
            if (Document.Dirty() || !Yohaku::FLayoutStorage::Load(Loaded, Error) ||
                Loaded != Yohaku::Encode(Document.Get()))
            {
                R->Valid = false;
                R->Error = TEXT("Periodic save/readback mismatch: ") + Error;
            }
        }
        WriteResult(*R, Elapsed, false);
        R->LastSnapshot = Elapsed;
    }
    if (Elapsed >= R->Duration || !R->Valid)
    {
        WriteResult(*R, Elapsed, true);
        PerformanceRun.Reset();
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
    }
}
