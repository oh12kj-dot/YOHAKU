#include "RoomController.h"
#include "Algo/Count.h"
#include "Async/Async.h"
#include "Camera/PlayerCameraManager.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LocalModels.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "SceneProjection.h"
#include "Serialization/JsonSerializer.h"
#include "TextModels.h"
#include "TimerManager.h"
#include "UnrealClient.h"

// ADR-044 section 11, part 2-2: the screen side of the arrangement recommendation. The calculation itself
// (Yohaku::ArrangeRoom) lives in YohakuCore; here it runs on a worker thread on a copy of the scene and the result is taken
// over on the game thread, so the 3D view never stops and a result for a layout that has changed meanwhile is dropped.

struct FArrangeJob
{
    TFuture<void> Future;
    FThreadSafeBool bDone;
    bool bCancelled = false; // the panel was closed while this was running
    Yohaku::FArrangeResult Result;
    TMap<FGuid, FArrangeLook> Looks;
    int32 ProfilesMade = 0;
    TArray<FString> ProfilesFailed;
};

namespace
{
using Yohaku::FLocalModels;
using Yohaku::FTextModels;
FString ProfilesFile() { return FLocalModels::Root() / TEXT("furniture-profiles.json"); }

// The Python of the local generation set-up (runtime.json), which furniture_profile.py needs (numpy).
bool ProfilerPython(FString &Python)
{
    FString Text;
    TSharedPtr<FJsonObject> O;
    const FString Path = FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/LocalGeneration/runtime.json");
    if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) || !O.IsValid()) return false;
    return O->TryGetStringField(TEXT("python"), Python) && IFileManager::Get().FileExists(*Python);
}

// Models of the room that have no (current) furniture information and can have one: the profiler reads photo models from
// <Models>/<id>/manifest.json and text models from <TextModels>/<id>.json.
TArray<FString> ModelsWithoutProfile(const Yohaku::FScene &Scene, const FGuid &Room, const Yohaku::FFurnitureProfiles &Profiles)
{
    TArray<FString> Out;
    for (const Yohaku::FItem &Item : Scene.Items)
    {
        if (Item.RoomId != Room) continue;
        const Yohaku::FAsset *Asset = Scene.Asset(Item.AssetId);
        if (!Asset || Profiles.Find(Asset->Id, Asset->ManifestHash) || Out.Contains(Asset->Id)) continue;
        const bool bText = Asset->Id.StartsWith(TEXT("text-v2-"));
        const bool bPhoto = Asset->Id.StartsWith(TEXT("study-")) && !Asset->Id.StartsWith(TEXT("study-psf-"));
        if ((bText && IFileManager::Get().FileExists(*(FTextModels::Root() / (Asset->Id + TEXT(".json"))))) ||
            (bPhoto && IFileManager::Get().FileExists(*(FLocalModels::Root() / Asset->Id / TEXT("manifest.json")))))
            Out.Add(Asset->Id);
    }
    return Out;
}

// furniture_profile.py --no-ai --only <id>: no GPU, a few seconds. Returns false on any failure (the arrangement goes on without).
bool RunProfiler(const FString &Python, const FString &ModelId)
{
    const FString Script = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/furniture_profile.py"));
    if (!IFileManager::Get().FileExists(*Script)) return false;
    const FString Args = FString::Printf(TEXT("\"%s\" --models \"%s\" --text-models \"%s\" --no-ai --only \"%s\""), *Script, *FLocalModels::Root(),
                                         *FTextModels::Root(), *ModelId);
    uint32 Pid = 0;
    FProcHandle Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, &Pid, 0, *FPaths::GetPath(Script), nullptr);
    if (!Handle.IsValid()) return false;
    const double Start = FPlatformTime::Seconds();
    while (FPlatformProcess::IsProcRunning(Handle))
    {
        if (FPlatformTime::Seconds() - Start > 90)
        {
            FPlatformProcess::TerminateProc(Handle, true);
            FPlatformProcess::CloseProc(Handle);
            return false;
        }
        FPlatformProcess::Sleep(0.05f);
    }
    int32 Code = -1;
    FPlatformProcess::GetProcReturnCode(Handle, &Code);
    FPlatformProcess::CloseProc(Handle);
    return Code == 0;
}

bool LoadProfiles(Yohaku::FFurnitureProfiles &Profiles)
{
    FString Json, Error;
    return FFileHelper::LoadFileToString(Json, *ProfilesFile()) && Profiles.Parse(Json, Error);
}

FArrangeLook LookOf(const Yohaku::FAsset &Asset, const Yohaku::FFurnitureProfiles *Profiles)
{
    FArrangeLook Look;
    Look.bFrontPositiveY = !Asset.Id.StartsWith(TEXT("text-")); // the same rule as ADR-044 section 9: photo models +Y, text models -Y
    if (const Yohaku::FFurnitureProfile *Profile = Profiles ? Profiles->Find(Asset.Id, Asset.ManifestHash) : nullptr)
    {
        Look.bHasProfile = true;
        Look.bFrontPositiveY = Profile->bFrontPositiveY;
        if (!Profile->Colours.IsEmpty()) Look.Colour = FLinearColor::FromSRGBColor(FColor::FromHex(Profile->Colours[0].Hex));
    }
    return Look;
}
} // namespace

FString ARoomController::ArrangeSettingsPath() const
{
    FString Root;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuPreferencesRoot="), Root)) return FPaths::ConvertRelativePathToFull(Root) / TEXT("arrangement-rules.json");
    // Every automated run isolates its layouts; its rule settings stay beside them and never reach the user's Preferences folder.
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root)) return FPaths::ConvertRelativePathToFull(Root) / TEXT("Preferences/arrangement-rules.json");
    return Yohaku::FArrangementSettings::DefaultPath();
}

void ARoomController::LoadArrangeSettings()
{
    ArrangeSettings = Yohaku::FArrangementSettings();
    FString Error;
    ArrangeSettingsError.Reset();
    if (!ArrangeSettings.Load(ArrangeSettingsPath(), Error)) ArrangeSettingsError = Error;
}

TArray<FGuid> ARoomController::ArrangeRoomChoices() const
{
    TArray<FGuid> Out;
    const Yohaku::FScene &Scene = Document.Get();
    for (const Yohaku::FRoom &Room : Scene.Rooms)
        if (Scene.Items.ContainsByPredicate([&](const Yohaku::FItem &I) { return I.RoomId == Room.Id && I.BaseHeight == 0; })) Out.Add(Room.Id);
    return Out;
}

FGuid ARoomController::DefaultArrangeRoom() const
{
    const TArray<FGuid> Choices = ArrangeRoomChoices();
    if (Choices.IsEmpty()) return FGuid();
    const Yohaku::FScene &Scene = Document.Get();
    // The room of the selected furniture, else the room with the most furniture.
    const Yohaku::FItem *Chosen = SelectedItem();
    if (!Chosen && !FurnitureSelection.IsEmpty())
        Chosen = Scene.Items.FindByPredicate([&](const Yohaku::FItem &I) { return I.Id == FurnitureSelection[0]; });
    if (Chosen && Choices.Contains(Chosen->RoomId)) return Chosen->RoomId;
    FGuid Best = Choices[0];
    int32 BestCount = -1;
    for (const FGuid &Id : Choices)
    {
        const int32 Count = Algo::CountIf(Scene.Items, [&](const Yohaku::FItem &I) { return I.RoomId == Id; });
        if (Count > BestCount) Best = Id, BestCount = Count;
    }
    return Best;
}

void ARoomController::OpenArrangement()
{
    if (ArrangeStage != EArrangeStage::Closed)
    {
        CloseArrangement();
        return;
    }
    if (bWalking)
    {
        Notice = TEXT("歩いているときは使えません。Escで編集に戻ってください");
        return;
    }
    if (IsInteracting())
    {
        Notice = TEXT("いまの操作を終えてから使ってください");
        return;
    }
    if (ArrangeRoomChoices().IsEmpty())
    {
        Notice = TEXT("家具がありません。家具を置いてから使ってください");
        return;
    }
    LoadArrangeSettings();
    ArrangeRoomId = DefaultArrangeRoom();
    ArrangeMessage.Reset();
    ArrangeResult.Reset();
    ArrangeScene.Reset();
    ArrangePreview = -1;
    ArrangeBreakdown = -2;
    bShowArrangeRules = false;
    bArrangeRulesChanged = false;
    ArrangeStage = EArrangeStage::Setup;
}

void ARoomController::ChooseArrangeRoom(const FGuid &Room)
{
    if (ArrangeStage != EArrangeStage::Setup && ArrangeStage != EArrangeStage::Failed && ArrangeStage != EArrangeStage::Plans) return;
    if (ArrangeStage == EArrangeStage::Plans) RestoreArrangeView();
    ArrangeRoomId = Room;
    ArrangeStage = EArrangeStage::Setup;
    ArrangeResult.Reset();
    ArrangeScene.Reset();
    ArrangePreview = -1;
    ArrangeBreakdown = -2;
    ArrangeMessage.Reset();
}

void ARoomController::ShowArrangeLights(const Yohaku::FArrangePlan *Plan)
{
    if (!Projection) return;
    const bool bChanges = Plan && (!Plan->ChangedLights.IsEmpty() || !Plan->AddedLights.IsEmpty());
    if (!bChanges && !bArrangeLightsShown) return;
    // The lights are rebuilt from a copy of the scene with the plan's lights (a pendant's cord, a new lamp and a colour temperature
    // cannot be moved into place piece by piece); the document itself is not touched.
    Yohaku::FScene Shown = Document.Get();
    if (bChanges) Yohaku::ApplyArrangementLights(Shown, *Plan);
    Projection->Reconcile(Shown, Selected);
    bArrangeLightsShown = bChanges;
}

void ARoomController::RestoreArrangeView()
{
    if (!Projection) return;
    ShowArrangeLights(nullptr);
    for (const Yohaku::FItem &Item : Document.Get().Items)
        if (Item.RoomId == ArrangeRoomId) Projection->PreviewPose(Item);
}

void ARoomController::CloseArrangement(bool bRestoreView)
{
    if (ArrangeStage == EArrangeStage::Closed) return;
    if (bRestoreView && ArrangeStage == EArrangeStage::Plans) RestoreArrangeView();
    if (ArrangeJob) ArrangeJob->bCancelled = true; // the thread finishes by itself; its result is dropped
    ArrangeStage = EArrangeStage::Closed;
    ArrangeResult.Reset();
    ArrangeScene.Reset();
    ArrangeLooks.Reset();
    ArrangePreview = -1;
    ArrangeBreakdown = -2;
    bShowArrangeRules = false;
    ArrangeMessage.Reset();
}

bool ARoomController::EscapeArrangement()
{
    if (ArrangeStage == EArrangeStage::Closed) return false;
    if (bShowArrangeRules) CloseArrangeRules();
    else if (ArrangeBreakdown != -2) ArrangeBreakdown = -2;
    else CloseArrangement();
    return true;
}

void ARoomController::RunArrangement()
{
    if (ArrangeStage == EArrangeStage::Closed || ArrangeStage == EArrangeStage::Working) return;
    if (ArrangeJob)
    {
        Notice = TEXT("前の計算が終わるまでお待ちください");
        return;
    }
    if (!Document.Get().Room(ArrangeRoomId)) return;
    RestoreArrangeView();
    ArrangePreview = -1;
    ArrangeBreakdown = -2;
    ArrangeResult.Reset();
    ArrangeMessage.Reset();
    bArrangeRulesChanged = false;
    ArrangeScene = Document.Get();
    ArrangeBaseJson = Yohaku::Encode(Document.Get());
    ArrangeStage = EArrangeStage::Working;
    TSharedPtr<FArrangeJob> Job = MakeShared<FArrangeJob>();
    ArrangeJob = Job;
    Job->Future = Async(EAsyncExecution::ThreadPool, [Job, Scene = Document.Get(), Room = ArrangeRoomId, Settings = ArrangeSettings, Seed = ArrangeSeed, bLights = bArrangeLights]() {
        // 1. Furniture information for models that have none yet (no AI, no GPU). A failure only means less information.
        Yohaku::FFurnitureProfiles Profiles;
        bool bHave = LoadProfiles(Profiles);
        FString Python;
        const TArray<FString> Missing = ModelsWithoutProfile(Scene, Room, Profiles);
        if (!Missing.IsEmpty() && ProfilerPython(Python))
        {
            for (const FString &Id : Missing)
            {
                if (RunProfiler(Python, Id)) ++Job->ProfilesMade;
                else Job->ProfilesFailed.Add(Id);
            }
            Profiles = Yohaku::FFurnitureProfiles();
            bHave = LoadProfiles(Profiles);
        }
        // 2. The planner (not thread-safe by itself, so exactly one runs at a time, on this copy of the scene).
        Yohaku::FArrangeOptions Options;
        Options.Seed = Seed;
        Options.bLights = bLights;
        Job->Result = Yohaku::ArrangeRoom(Scene, Room, bHave ? &Profiles : nullptr, Settings, Options);
        for (const Yohaku::FItem &Item : Scene.Items)
            if (Item.RoomId == Room)
                if (const Yohaku::FAsset *Asset = Scene.Asset(Item.AssetId)) Job->Looks.Add(Item.Id, LookOf(*Asset, bHave ? &Profiles : nullptr));
        Job->bDone = true;
    });
}

void ARoomController::TickArrangement()
{
    if (!ArrangeJob || !ArrangeJob->bDone) return;
    TSharedPtr<FArrangeJob> Job = ArrangeJob;
    ArrangeJob.Reset();
    Job->Future.Wait();
    if (Job->bCancelled || ArrangeStage != EArrangeStage::Working) return;
    if (Yohaku::Encode(Document.Get()) != ArrangeBaseJson)
    {
        // The layout changed while the plans were being made: they no longer fit it.
        ArrangeStage = EArrangeStage::Failed;
        ArrangeMessage = TEXT("計算している間に配置が変わりました。もう一度計算してください");
        return;
    }
    ArrangeResult = MakeShared<Yohaku::FArrangeResult>(MoveTemp(Job->Result));
    ArrangeLooks = MoveTemp(Job->Looks);
    if (!ArrangeResult->bOk || ArrangeResult->Plans.IsEmpty())
    {
        ArrangeStage = EArrangeStage::Failed;
        ArrangeMessage = !ArrangeResult->Message.IsEmpty() ? ArrangeResult->Message : FString(TEXT("案を作れませんでした"));
        return;
    }
    ArrangeStage = EArrangeStage::Plans;
}

bool ARoomController::WaitForArrangement(double TimeoutSeconds)
{
    const double Start = FPlatformTime::Seconds();
    while (ArrangeStage == EArrangeStage::Working && FPlatformTime::Seconds() - Start < TimeoutSeconds)
    {
        FPlatformProcess::Sleep(0.02f);
        TickArrangement();
    }
    return ArrangeStage == EArrangeStage::Plans;
}

void ARoomController::PreviewArrangement(int32 PlanIndex)
{
    if (ArrangeStage != EArrangeStage::Plans || !ArrangeResult || !Projection) return;
    RestoreArrangeView();
    ArrangePreview = -1;
    if (ArrangeResult->Plans.IsValidIndex(PlanIndex))
    {
        ShowArrangeLights(&ArrangeResult->Plans[PlanIndex]);
        for (const Yohaku::FItem &Pose : ArrangeResult->Plans[PlanIndex].Poses) Projection->PreviewPose(Pose);
        ArrangePreview = PlanIndex;
    }
}

bool ARoomController::ApplyArrangement(int32 PlanIndex)
{
    if (ArrangeStage != EArrangeStage::Plans || !ArrangeResult || !ArrangeResult->Plans.IsValidIndex(PlanIndex)) return false;
    RestoreArrangeView();
    bApplyingArrangement = true;
    const bool bOk = Execute(Yohaku::ArrangementEdit(ArrangeResult->Plans[PlanIndex]));
    bApplyingArrangement = false;
    if (!bOk)
    {
        PreviewArrangement(PlanIndex);
        return false;
    }
    CloseArrangement(false);
    Notice = TEXT("この案にしました。元に戻す（Ctrl+Z）1回で戻せます");
    return true;
}

void ARoomController::ShowArrangeBreakdown(int32 PlanIndex)
{
    if (ArrangeStage != EArrangeStage::Plans || !ArrangeResult) return;
    ArrangeBreakdown = PlanIndex < 0 ? -1 : PlanIndex;
    if (PlanIndex < 0 || ArrangeResult->Plans.IsValidIndex(PlanIndex)) PreviewArrangement(PlanIndex);
}

void ARoomController::OpenArrangeRules(const FString &Key)
{
    if (ArrangeStage == EArrangeStage::Closed) return;
    ArrangeRuleFocus = Key;
    ArrangeScrollPending = Key.IsEmpty() ? 0 : 3;
    bShowArrangeRules = true;
}

void ARoomController::CloseArrangeRules()
{
    bShowArrangeRules = false;
    ArrangeRuleFocus.Reset();
    ArrangeScrollPending = 0;
}

void ARoomController::SetArrangeRule(const FString &Key, bool bOn)
{
    if (!Yohaku::FindArrangementRule(Key)) return;
    ArrangeSettings.On.Add(Key, bOn);
    FString Error;
    if (!ArrangeSettings.Save(ArrangeSettingsPath(), Error)) Notice = TEXT("規則の設定を保存できませんでした");
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}

void ARoomController::SetArrangeHand(Yohaku::EHandedness Hand)
{
    ArrangeSettings.Hand = Hand;
    FString Error;
    if (!ArrangeSettings.Save(ArrangeSettingsPath(), Error)) Notice = TEXT("規則の設定を保存できませんでした");
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}

void ARoomController::SetArrangeLights(bool bOn)
{
    bArrangeLights = bOn;
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}

void ARoomController::ResetArrangeRules()
{
    ArrangeSettings.ResetOnOff(); // only the switches; learned weights and the handedness stay
    FString Error;
    if (!ArrangeSettings.Save(ArrangeSettingsPath(), Error)) Notice = TEXT("規則の設定を保存できませんでした");
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}

// Called by Refresh(). A changed layout makes finished plans stale; an unchanged one only needs the 3D preview put back
// (reconciling the scene resets every piece to the document).
void ARoomController::OnArrangementRefresh(bool bDocumentChanged)
{
    if (ArrangeStage != EArrangeStage::Plans || bApplyingArrangement) return;
    if (bDocumentChanged)
    {
        RestoreArrangeView();
        ArrangeStage = EArrangeStage::Failed;
        ArrangeResult.Reset();
        ArrangePreview = -1;
        ArrangeBreakdown = -2;
        ArrangeMessage = TEXT("配置が変わったため、案を閉じました。もう一度計算してください");
        return;
    }
    if (ArrangeResult && ArrangeResult->Plans.IsValidIndex(ArrangePreview))
    {
        ShowArrangeLights(&ArrangeResult->Plans[ArrangePreview]); // Refresh() has just put the document's lights back
        for (const Yohaku::FItem &Pose : ArrangeResult->Plans[ArrangePreview].Poses) Projection->PreviewPose(Pose);
    }
}

// -YohakuArrangeShot=<folder>: opens the panel on the layout it was started with (give isolated copies of the layouts and
// models), takes the three pictures of ADR-044 11 (2-2) and quits.
void ARoomController::RunArrangementShot(const FString &Directory)
{
    FTimerHandle Run;
    GetWorldTimerManager().SetTimer(Run, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
        View(0);
        OpenArrangement();
        RunArrangement();
        const bool bOk = WaitForArrangement(60);
        // The card that is pressed: the first one that changes the lights (section 12), else the first.
        int32 Pressed = 0;
        bool bLightPlan = false;
        FString Report = FString::Printf(TEXT("ok=%d message=%s plans=%d current=%.1f lights=%d\n"), bOk, *ArrangeMessage, ArrangeResult ? ArrangeResult->Plans.Num() : 0,
                                         ArrangeResult ? ArrangeResult->Current.Total : 0.0, bArrangeLights);
        if (ArrangeResult)
            for (int32 I = 0; I < ArrangeResult->Plans.Num(); ++I)
            {
                const Yohaku::FArrangePlan &Plan = ArrangeResult->Plans[I];
                Report += FString::Printf(TEXT("plan %d total=%.1f changedLights=%d addedLights=%d summary=%s\n"), I + 1, Plan.Total, Plan.ChangedLights.Num(), Plan.AddedLights.Num(), *Plan.LightSummary);
                for (const Yohaku::FLight &L : Plan.RoomLights)
                    Report += FString::Printf(TEXT("  light x=%.0f z=%.0f %.0fK pendant=%d ceiling=%d drop=%.0f\n"), L.X, L.Z, L.Temperature, L.bPendant, L.bCeiling, L.PendantDropMm);
                if (!bLightPlan && (!Plan.ChangedLights.IsEmpty() || !Plan.AddedLights.IsEmpty())) Pressed = I, bLightPlan = true;
            }
        FFileHelper::SaveStringToFile(Report, *(Directory / TEXT("arrange-shot.txt")));
        PreviewArrangement(Pressed);
        FTimerHandle Shot1;
        GetWorldTimerManager().SetTimer(Shot1, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
            FScreenshotRequest::RequestScreenshot(Directory / TEXT("arrange-lights.png"), true, false);
            FTimerHandle Shot2;
            GetWorldTimerManager().SetTimer(Shot2, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
                ShowArrangeBreakdown(FMath::Max(ArrangePreview, 0));
                FTimerHandle Wait2;
                GetWorldTimerManager().SetTimer(Wait2, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
                    FScreenshotRequest::RequestScreenshot(Directory / TEXT("arrange-breakdown.png"), true, false);
                    FTimerHandle Shot3;
                    GetWorldTimerManager().SetTimer(Shot3, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
                        OpenArrangeRules(TEXT("tidiness"));
                        FTimerHandle Wait3;
                        GetWorldTimerManager().SetTimer(Wait3, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
                            FScreenshotRequest::RequestScreenshot(Directory / TEXT("arrange-rules.png"), true, false);
                            FTimerHandle Quit;
                            GetWorldTimerManager().SetTimer(Quit, FTimerDelegate::CreateWeakLambda(this, []() { FPlatformMisc::RequestExit(false); }), 3, false);
                        }), 2, false);
                    }), 3, false);
                }), 2, false);
            }), 3, false);
        }), 3, false);
    }), 6, false);
}
