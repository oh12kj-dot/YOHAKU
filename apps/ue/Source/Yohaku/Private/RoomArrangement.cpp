#include "RoomController.h"
#include "Algo/Count.h"
#include "Async/Async.h"
#include "Camera/PlayerCameraManager.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ArrangementChoices.h"
#include "DesktopIntegration.h"
#include "ProductResearch.h"
#include "Misc/App.h"
#include "Misc/MessageDialog.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif
#include "LayoutStorage.h"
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

// ADR-044 section 14: one run of room_taste.py (the photos are read off the game thread; the result is taken over by TickArrangeTaste).
struct FTasteJob
{
    TFuture<void> Future;
    FThreadSafeBool bDone;
    FString OutPath, Json;
    bool bAi = false; // the AI was asked for (a profile was given)
};

namespace
{
using Yohaku::FLocalModels;
using Yohaku::FTextModels;
FString ProfilesFile() { return FLocalModels::Root() / TEXT("furniture-profiles.json"); }

// The Python of the local generation set-up (runtime.json), which furniture_profile.py needs (numpy).
FString RuntimeJsonPath() { return FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/LocalGeneration/runtime.json"); }
bool ProfilerPython(FString &Python)
{
    FString Text;
    TSharedPtr<FJsonObject> O;
    const FString Path = RuntimeJsonPath();
    if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) || !O.IsValid()) return false;
    return O->TryGetStringField(TEXT("python"), Python) && IFileManager::Get().FileExists(*Python);
}

// Models of the room that have no (current) furniture information and can have one: the profiler reads photo models from
// <Models>/<id>/manifest.json and text models from <TextModels>/<id>.json.
TArray<FString> ModelsWithoutProfile(const TArray<const Yohaku::FAsset *> &Assets, const Yohaku::FFurnitureProfiles &Profiles)
{
    TArray<FString> Out;
    for (const Yohaku::FAsset *Asset : Assets)
    {
        // a profile written by older name rules is rebuilt too (it is still used when the profiler cannot run)
        if (!Asset || Profiles.IsCurrent(Asset->Id, Asset->ManifestHash) || Out.Contains(Asset->Id)) continue;
        const bool bText = Asset->Id.StartsWith(TEXT("text-v2-"));
        const bool bPhoto = Asset->Id.StartsWith(TEXT("study-")) && !Asset->Id.StartsWith(TEXT("study-psf-"));
        if ((bText && IFileManager::Get().FileExists(*(FTextModels::Root() / (Asset->Id + TEXT(".json"))))) ||
            (bPhoto && IFileManager::Get().FileExists(*(FLocalModels::Root() / Asset->Id / TEXT("manifest.json")))))
            Out.Add(Asset->Id);
    }
    return Out;
}
TArray<FString> ModelsWithoutProfile(const Yohaku::FScene &Scene, const FGuid &Room, const Yohaku::FFurnitureProfiles &Profiles)
{
    TArray<const Yohaku::FAsset *> Assets;
    for (const Yohaku::FItem &Item : Scene.Items)
        if (Item.RoomId == Room) Assets.Add(Scene.Asset(Item.AssetId));
    return ModelsWithoutProfile(Assets, Profiles);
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

bool LoadProfiles(Yohaku::FFurnitureProfiles &Profiles, const Yohaku::FFurnitureProfiles *Override = nullptr)
{
    if (Override) // smoke tests: exactly the information they give
    {
        Profiles = *Override;
        return true;
    }
    FString Json, Error;
    const bool bRead = FFileHelper::LoadFileToString(Json, *ProfilesFile()) && Profiles.Parse(Json, Error);
    Yohaku::AddBuiltinFurnitureProfiles(Profiles); // ADR-046 section 6: the built-in sofa is known without the file
    return bRead || Profiles.Num() > 0;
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
// Preference-file resolution shared by the three arrange stores: an explicit
// -YohakuPreferencesRoot wins, then the per-run layout root's Preferences folder
// (automated runs must never touch the user's Preferences), then the store default.
FString ArrangePreferencePath(const TCHAR *FileName, const FString &DefaultPath)
{
    FString Root;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuPreferencesRoot="), Root)) return FPaths::ConvertRelativePathToFull(Root) / FileName;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root)) return FPaths::ConvertRelativePathToFull(Root) / TEXT("Preferences") / FileName;
    return DefaultPath;
}
} // namespace

FString ARoomController::ArrangeSettingsPath() const
{
    return ArrangePreferencePath(TEXT("arrangement-rules.json"), Yohaku::FArrangementSettings::DefaultPath());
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
    LoadArrangeTaste();
    LoadArrangeChoices();
    ArrangeRoomId = DefaultArrangeRoom();
    RefreshArrangeInference();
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
    RefreshArrangeInference();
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
    if (bArrangeSceneShown)
    {
        // a whole plan was shown (furniture added or taken out): the scene is rebuilt from the document
        Projection->Reconcile(Document.Get(), Selected);
        bArrangeSceneShown = false;
        bArrangeLightsShown = false;
    }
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

void ARoomController::RecomputeArrangement()
{
    // 2026-12-13 review, item 3: "もう一度計算" searches again from another starting point, so it can give other plans for the same layout.
    // RunArrangement itself keeps the seed (the smoke and the screenshots rely on the same layout giving the same plans).
    if (ArrangeStage == EArrangeStage::Closed || ArrangeStage == EArrangeStage::Working || ArrangeJob) return RunArrangement();
    ++ArrangeSeed;
    RunArrangement();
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
    // a new run: its plans have not been learned from yet (section 14), and the planner reads what has been learned so far
    ArrangeTasteRun = Yohaku::FTasteRun();
    ArrangeVerdicts.Reset();
    ArrangeTaste.ApplyTo(ArrangeSettings);
    TSharedPtr<FArrangeJob> Job = MakeShared<FArrangeJob>();
    ArrangeJob = Job;
    Yohaku::FSelectOptions SelectOptions; // section 13 ("家具も選ぶ"); unused in the other mode
    const bool bSelect = ArrangeMode == EArrangeMode::Select;
    if (bSelect)
    {
        SelectOptions.bUseGiven = bArrangeUseGiven;
        SelectOptions.Use = ArrangeUse;
        SelectOptions.Choices = ArrangeChoices;
        SelectOptions.Library = ArrangeLibraryModels();
    }
    Job->Future = Async(EAsyncExecution::ThreadPool, [Job, Scene = Document.Get(), Room = ArrangeRoomId, Settings = ArrangeSettings, Seed = ArrangeSeed, bLights = bArrangeLights, bSelect, SelectOptions, Choices = ArrangeChoices, ProfilesOverride = ArrangeProfilesOverride ? *ArrangeProfilesOverride : Yohaku::FFurnitureProfiles(), bOverride = ArrangeProfilesOverride.IsValid()]() mutable {
        // 1. Furniture information for models that have none yet (no AI, no GPU). A failure only means less information.
        Yohaku::FFurnitureProfiles Profiles;
        bool bHave = LoadProfiles(Profiles, bOverride ? &ProfilesOverride : nullptr);
        FString Python;
        TArray<FString> Missing = ModelsWithoutProfile(Scene, Room, Profiles);
        if (bSelect)
        {
            // the models that may be added need their furniture information too (section 13)
            TArray<const Yohaku::FAsset *> Library;
            for (const Yohaku::FAsset &Asset : SelectOptions.Library) Library.Add(&Asset);
            for (const FString &Id : ModelsWithoutProfile(Library, Profiles)) Missing.AddUnique(Id);
        }
        if (!Missing.IsEmpty() && ProfilerPython(Python))
        {
            for (const FString &Id : Missing)
            {
                if (RunProfiler(Python, Id)) ++Job->ProfilesMade;
                else Job->ProfilesFailed.Add(Id);
            }
            Profiles = Yohaku::FFurnitureProfiles();
            bHave = LoadProfiles(Profiles, bOverride ? &ProfilesOverride : nullptr);
        }
        // 2. The planner (not thread-safe by itself, so exactly one runs at a time, on this copy of the scene).
        Yohaku::FArrangeOptions Options;
        Options.Seed = Seed;
        Options.bLights = bLights;
        Options.bRemoveDuplicates = !bSelect; // ADR-044 section 16.3: "今ある家具" may take out a piece whose role another piece has
        Options.bRelaxSmallRooms = !bSelect;  // 2026-12-13 (decision of the user): a small room may get plans with some conditions relaxed, each one shown
        Options.Choices = Choices;
        Options.Engine = Yohaku::EArrangeEngine::Composed; // ADR-046: layout types ranked by their look; the search of ADR-044 fills in
        if (bSelect)
        {
            SelectOptions.Arrange = Options;
            Job->Result = Yohaku::SelectAndArrange(Scene, Room, bHave ? &Profiles : nullptr, Settings, SelectOptions);
        }
        else
            Job->Result = Yohaku::ArrangeRoom(Scene, Room, bHave ? &Profiles : nullptr, Settings, Options);
        for (const Yohaku::FItem &Item : Scene.Items)
            if (Item.RoomId == Room)
                if (const Yohaku::FAsset *Asset = Scene.Asset(Item.AssetId)) Job->Looks.Add(Item.Id, LookOf(*Asset, bHave ? &Profiles : nullptr));
        for (const Yohaku::FArrangePlan &Plan : Job->Result.Plans) // the pieces a plan adds
            for (const Yohaku::FItem &Added : Plan.AddedItems)
            {
                const Yohaku::FAsset *Asset = Plan.AddedAssets.FindByPredicate([&](const Yohaku::FAsset &A) { return A.Id == Added.AssetId; });
                if (!Asset) Asset = Scene.Asset(Added.AssetId);
                if (Asset) Job->Looks.Add(Added.Id, LookOf(*Asset, bHave ? &Profiles : nullptr));
            }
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
        for (const FString &Hint : ArrangeResult->Hints) ArrangeMessage += TEXT("\n") + Hint; // 2026-12-13 review, item 1: what kept the room from getting a plan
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
        const Yohaku::FArrangePlan &Plan = ArrangeResult->Plans[PlanIndex];
        if (Plan.bSelect) ShowArrangeScene(Plan);
        else
        {
            ShowArrangeLights(&Plan);
            for (const Yohaku::FItem &Pose : Plan.Poses) Projection->PreviewPose(Pose);
        }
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
    LearnArrangement(PlanIndex, Yohaku::ETasteVerdict::Applied); // before the panel (and its plans) is closed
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

// ---- ADR-044 section 13 ("家具も選ぶ")
FString ARoomController::ArrangeChoicesPath() const
{
    return ArrangePreferencePath(TEXT("arrangement-choices.json"), Yohaku::FArrangementChoiceStore::DefaultPath());
}
FString ARoomController::ArrangeLayoutKey() const { return EditedLayoutId().IsEmpty() ? FString(TEXT("current")) : EditedLayoutId(); }

void ARoomController::LoadArrangeChoices()
{
    Yohaku::FArrangementChoiceStore Store;
    FString Error;
    Store.Load(ArrangeChoicesPath(), Error); // a broken file is ignored (and left as it is until the next change)
    ArrangeChoices = Store.Get(ArrangeLayoutKey());
}
void ARoomController::SaveArrangeChoices()
{
    Yohaku::FArrangementChoiceStore Store;
    FString Error;
    Store.Load(ArrangeChoicesPath(), Error);
    TSet<FGuid> Known;
    for (const Yohaku::FItem &Item : Document.Get().Items) Known.Add(Item.Id);
    FString Name;
    for (const Yohaku::FLayoutSave &Save : Yohaku::FLayoutStorage::List())
        if (Save.Id == ArrangeLayoutKey()) Name = Save.Name;
    Store.Set(ArrangeLayoutKey(), Name, ArrangeChoices, &Known);
    if (!Store.Save(ArrangeChoicesPath(), Error)) Notice = TEXT("使う・使わないの指定を保存できませんでした");
}
void ARoomController::RefreshArrangeInference()
{
    Yohaku::FFurnitureProfiles Profiles;
    ArrangeInferredUse = Yohaku::InferRoomUse(Document.Get(), ArrangeRoomId, LoadProfiles(Profiles, ArrangeProfilesOverride.Get()) ? &Profiles : nullptr);
}
void ARoomController::SetArrangeMode(EArrangeMode Mode)
{
    if (ArrangeStage != EArrangeStage::Setup && ArrangeStage != EArrangeStage::Failed) return;
    ArrangeMode = Mode;
    if (Mode == EArrangeMode::Select) RefreshArrangeInference();
    ArrangeStage = EArrangeStage::Setup;
    ArrangeMessage.Reset();
}
void ARoomController::SetArrangeUse(bool bGiven, Yohaku::ERoomUse Use)
{
    bArrangeUseGiven = bGiven;
    ArrangeUse = Use;
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}
void ARoomController::CycleArrangeItemChoice(const FGuid &Item)
{
    const Yohaku::FItem *Found = Document.Get().Items.FindByPredicate([&](const Yohaku::FItem &I) { return I.Id == Item; });
    if (!Found || Found->bPositionLocked) return; // a locked piece stays whatever is chosen
    const Yohaku::EUseChoice Now = ArrangeChoices.OfItem(Item);
    ArrangeChoices.Items.Add(Item, Now == Yohaku::EUseChoice::Auto ? Yohaku::EUseChoice::Must : Now == Yohaku::EUseChoice::Must ? Yohaku::EUseChoice::Never : Yohaku::EUseChoice::Auto);
    SaveArrangeChoices();
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}
void ARoomController::CycleArrangeModelChoice(const FString &Model)
{
    const Yohaku::EUseChoice Now = ArrangeChoices.OfModel(Model);
    ArrangeChoices.Models.Add(Model, Now == Yohaku::EUseChoice::Auto ? Yohaku::EUseChoice::Must : Now == Yohaku::EUseChoice::Must ? Yohaku::EUseChoice::Never : Yohaku::EUseChoice::Auto);
    SaveArrangeChoices();
    bArrangeRulesChanged = ArrangeStage == EArrangeStage::Plans;
}
TArray<Yohaku::FAsset> ARoomController::ArrangeLibraryModels() const
{
    if (ArrangeLibraryOverride.IsSet()) return ArrangeLibraryOverride.GetValue();
    TArray<Yohaku::FAsset> Out = ModelLibrary;
    const auto Missing = [&](const FString &Id) { return !Out.ContainsByPredicate([&](const Yohaku::FAsset &A) { return A.Id == Id; }); };
    for (const Yohaku::FAsset &Text : FTextModels::List())
        if (Missing(Text.Id)) Out.Add(Text);
    // ADR-046 section 6: every model with a 3D model that can be placed: the built-in sofa of the catalog (revision 4, both colours, with the bounds
    // of its mesh as when it is placed by hand) and the models the layout already uses
    for (const FString &Id : {FString(TEXT("study-psf-v4-brown")), FString(TEXT("study-psf-v4-blue-gray"))})
    {
        Yohaku::FAsset Builtin;
        FString Error;
        if (Missing(Id) && (Projection ? Projection->ResolveBuiltin(Id, TEXT("builtin-v4"), Builtin, Error) : Yohaku::BuiltinAsset(Id, TEXT("builtin-v4"), Builtin, Error)))
            Out.Add(Builtin);
    }
    const Yohaku::FScene &Scene = Document.Get();
    for (const Yohaku::FAsset &Used : Scene.Assets)
        if (Scene.UsesAsset(Used.Id) && Missing(Used.Id)) Out.Add(Used);
    return Out;
}
void ARoomController::ShowArrangeScene(const Yohaku::FArrangePlan &Plan)
{
    if (!Projection) return;
    Yohaku::FScene Shown;
    FString Error;
    if (!Yohaku::Apply(Document.Get(), Yohaku::ArrangementEdit(Plan), Shown, Error))
    {
        Notice = TEXT("この案を仮に表示できません");
        return;
    }
    // the plan applied to a copy of the document: its added and removed furniture, poses and lights (the document itself is not touched)
    Projection->Reconcile(Shown, Selected);
    bArrangeSceneShown = true;
    bArrangeLightsShown = !Plan.ChangedLights.IsEmpty() || !Plan.AddedLights.IsEmpty();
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
        const Yohaku::FArrangePlan &Plan = ArrangeResult->Plans[ArrangePreview];
        bArrangeSceneShown = false; // Refresh() has just rebuilt the view from the document
        bArrangeLightsShown = false;
        if (Plan.bSelect) ShowArrangeScene(Plan);
        else
        {
            ShowArrangeLights(&Plan); // Refresh() has just put the document's lights back
            for (const Yohaku::FItem &Pose : Plan.Poses) Projection->PreviewPose(Pose);
        }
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

// -YohakuArrangeShot=<folder> -YohakuArrangeSelect: the "家具も選ぶ" mode on the layout it was started with (give isolated copies of the layouts, models and
// text models): a picture of the setup, the calculation (timed), a picture of the plans with one previewed, then the first plan is applied and undone once
// (the library models are verified and attached by Execute, as for a user), and a report with what each plan adds and takes out.
void ARoomController::RunArrangementSelectShot(const FString &Directory)
{
    FTimerHandle Run;
    GetWorldTimerManager().SetTimer(Run, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
        View(0);
        OpenArrangement();
        SetArrangeMode(EArrangeMode::Select);
        FString RoomSelect;
        if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRoom="), RoomSelect))
            for (const FGuid &Id : ArrangeRoomChoices())
                if (Id.ToString().StartsWith(RoomSelect)) ChooseArrangeRoom(Id), SetArrangeMode(EArrangeMode::Select);
        FTimerHandle Setup;
        GetWorldTimerManager().SetTimer(Setup, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
            FScreenshotRequest::RequestScreenshot(Directory / TEXT("arrange-select-setup.png"), true, false);
            FTimerHandle Go;
            GetWorldTimerManager().SetTimer(Go, FTimerDelegate::CreateWeakLambda(this, [this, Directory]() {
                const double Started = FPlatformTime::Seconds();
                RunArrangement();
                const bool bOk = WaitForArrangement(120);
                const double Seconds = FPlatformTime::Seconds() - Started;
                FString Report = FString::Printf(TEXT("ok=%d message=%s seconds=%.2f use=%s inferred=%d plans=%d current=%.1f\n"), bOk, *ArrangeMessage, Seconds,
                                                 ArrangeResult ? *Yohaku::RoomUseName(ArrangeResult->Use) : TEXT(""), ArrangeResult ? ArrangeResult->bUseInferred : 0,
                                                 ArrangeResult ? ArrangeResult->Plans.Num() : 0, ArrangeResult ? ArrangeResult->Current.Total : 0.0);
                if (ArrangeResult)
                {
                    Report += TEXT("diagnostics: ") + ArrangeResult->Diagnostics + TEXT("\n");
                    for (const FString &N : ArrangeResult->SlotNotes) Report += TEXT("slot note: ") + N + TEXT("\n");
                    for (const FString &N : ArrangeResult->UnfitMust) Report += TEXT("unfit: ") + N + TEXT("\n");
                    for (int32 I = 0; I < ArrangeResult->Plans.Num(); ++I)
                    {
                        const Yohaku::FArrangePlan &Plan = ArrangeResult->Plans[I];
                        Report += FString::Printf(TEXT("plan %d type=%s total=%.1f added=%d removed=%d moved=%d lights=%d+%d\n"), I + 1, *Plan.TypeName, Plan.Total, Plan.AddedItems.Num(), Plan.Removed.Num(), Plan.Poses.Num(),
                                                  Plan.ChangedLights.Num(), Plan.AddedLights.Num());
                        for (const FString &Name : Plan.AddedNames) Report += TEXT("  + ") + Name + TEXT("\n");
                        for (const Yohaku::FRemovedItem &R : Plan.Removed) Report += TEXT("  - ") + R.Name + TEXT(" : ") + R.Reason + TEXT("\n");
                        Report += TEXT("  reason: ") + Plan.Reason + TEXT("\n");
                    }
                }
                FFileHelper::SaveStringToFile(Report, *(Directory / TEXT("arrange-select.txt")));
                PreviewArrangement(0);
                FTimerHandle Shot;
                GetWorldTimerManager().SetTimer(Shot, FTimerDelegate::CreateWeakLambda(this, [this, Directory, Report]() {
                    FScreenshotRequest::RequestScreenshot(Directory / TEXT("arrange-select.png"), true, false);
                    FTimerHandle Apply;
                    GetWorldTimerManager().SetTimer(Apply, FTimerDelegate::CreateWeakLambda(this, [this, Directory, Report]() {
                        FString Tail;
                        const Yohaku::FScene Before = Document.Get();
                        const int32 History = Document.UndoCount();
                        const bool bApplied = ApplyArrangement(0);
                        Tail += FString::Printf(TEXT("apply: ok=%d notice=%s history %d -> %d items %d -> %d assets %d -> %d\n"), bApplied, *Notice, History, Document.UndoCount(),
                                                Before.Items.Num(), Document.Get().Items.Num(), Before.Assets.Num(), Document.Get().Assets.Num());
                        Undo();
                        Tail += FString::Printf(TEXT("undo: restored=%d history=%d\n"), Document.Get() == Before, Document.UndoCount());
                        FFileHelper::SaveStringToFile(Report + Tail, *(Directory / TEXT("arrange-select.txt")));
                        FTimerHandle Quit;
                        GetWorldTimerManager().SetTimer(Quit, FTimerDelegate::CreateWeakLambda(this, []() { FPlatformMisc::RequestExit(false); }), 1, false);
                    }), 2, false);
                }), 3, false);
            }), 1, false);
        }), 2, false);
    }), 6, false);
}

// ---- ADR-044 section 14: 好みの学習・写真からの学習・リセット
namespace
{
bool AskResetTaste()
{
    if (FApp::IsUnattended()) return false;
    const FString Message = TEXT("学んだ好みをすべて消して、初期状態に戻しますか？\n規則のオン・オフと重み、使う・使わないの指定は変わりません。\nファイルはごみ箱へ移動します。");
#if PLATFORM_WINDOWS
    return ::MessageBoxW(::GetActiveWindow(), *Message, TEXT("余白 — おすすめ配置"), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
#else
    return FMessageDialog::Open(EAppMsgType::YesNo, FText::FromString(Message)) == EAppReturnType::Yes;
#endif
}
bool IsPhotoFile(const FString &Path)
{
    const FString Ext = FPaths::GetExtension(Path).ToLower();
    return Ext == TEXT("jpg") || Ext == TEXT("jpeg") || Ext == TEXT("png");
}
} // namespace

FString ARoomController::ArrangeTastePath() const
{
    return ArrangePreferencePath(TEXT("arrangement-taste.json"), Yohaku::FArrangementTasteStore::DefaultPath());
}

void ARoomController::LoadArrangeTaste()
{
    const FString Path = ArrangeTastePath();
    FString Error;
    if (!ArrangeTaste.Load(Path, Error))
    {
        // A file that cannot be read is not used and not deleted: it is kept beside the new one as ".broken".
        FString Kept = Path + TEXT(".broken");
        if (IFileManager::Get().FileExists(*Kept)) Kept = Path + FDateTime::Now().ToString(TEXT(".%Y%m%d-%H%M%S.broken"));
        const bool bKept = IFileManager::Get().Move(*Kept, *Path, false, true, false, false);
        ArrangeTaste.Reset();
        ArrangeTasteMessage = bKept ? FString::Printf(TEXT("学んだ好みの記録を読めなかったので、初期状態から始めます（元のファイルは「%s」として残しました）"), *FPaths::GetCleanFilename(Kept))
                                    : FString(TEXT("学んだ好みの記録を読めなかったので、初期状態から始めます"));
    }
    ArrangeTaste.ApplyTo(ArrangeSettings);
}

bool ARoomController::LearnArrangement(int32 PlanIndex, Yohaku::ETasteVerdict Verdict)
{
    if (!ArrangeResult.IsValid() || !ArrangeResult->Plans.IsValidIndex(PlanIndex)) return false;
    if (!ArrangeTaste.Learn(ArrangeResult->Plans, PlanIndex, Verdict, ArrangeTasteRun)) return false;
    ArrangeVerdicts.Add(PlanIndex, Verdict == Yohaku::ETasteVerdict::Bad ? 2 : 1);
    FString Error;
    if (!ArrangeTaste.Save(ArrangeTastePath(), Error)) Notice = TEXT("学んだ好みを保存できませんでした");
    ArrangeTaste.ApplyTo(ArrangeSettings); // the next calculation reads it; the plans on the screen keep the points they have
    return true;
}
void ARoomController::MarkArrangementLiked(int32 PlanIndex)
{
    if (ArrangeStage != EArrangeStage::Plans) return;
    if (!LearnArrangement(PlanIndex, Yohaku::ETasteVerdict::Good)) Notice = TEXT("この案からは、もう学びました");
}
void ARoomController::MarkArrangementDisliked(int32 PlanIndex)
{
    if (ArrangeStage != EArrangeStage::Plans) return;
    if (!LearnArrangement(PlanIndex, Yohaku::ETasteVerdict::Bad)) Notice = TEXT("この案からは、もう学びました");
}

FString ARoomController::ArrangeTasteSummary() const
{
    const TArray<FString> Said = ArrangeTaste.Sentences(3);
    if (Said.IsEmpty()) return TEXT("まだ学んでいません");
    FString Out;
    for (const FString &S : Said) Out += (Out.IsEmpty() ? TEXT("・") : TEXT("\n・")) + S;
    return Out;
}
FString ARoomController::ArrangeTasteCounts() const
{
    return FString::Printf(TEXT("適用 %d回　良い %d回　違う %d回　写真 %d枚"), ArrangeTaste.Applied, ArrangeTaste.Good, ArrangeTaste.Bad, ArrangeTaste.PhotoCount);
}

bool ARoomController::GenerationBusy() const
{
    if (ArrangeGenerationBusyOverride.IsSet()) return ArrangeGenerationBusyOverride.GetValue();
    return Research.IsValid() && (Research->GenerationQueue().Active() || Research->GenerationQueue().Waiting() > 0);
}

void ARoomController::LearnTastePhotosFromDialog()
{
    if (ArrangeTasteBusy())
    {
        ArrangeTasteMessage = TEXT("いま写真を読んでいます。終わるまでお待ちください");
        return;
    }
    TArray<FString> Files;
    if (!YohakuDesktop::PickImageFiles(TEXT("好みを学ぶ写真を選ぶ（jpg・png、6枚まで）"), Files) || Files.IsEmpty()) return;
    StartTastePhotos(Files);
}

bool ARoomController::StartTastePhotos(const TArray<FString> &Files)
{
    if (ArrangeTasteBusy())
    {
        ArrangeTasteMessage = TEXT("いま写真を読んでいます。終わるまでお待ちください");
        return false;
    }
    TArray<FString> Usable;
    int32 Skipped = 0;
    for (const FString &File : Files)
    {
        if (IsPhotoFile(File) && IFileManager::Get().FileExists(*File) && Usable.Num() < Yohaku::TasteMaxPhotos) Usable.Add(FPaths::ConvertRelativePathToFull(File));
        else ++Skipped;
    }
    if (Usable.IsEmpty())
    {
        ArrangeTasteMessage = TEXT("jpg か png の写真を選んでください");
        return false;
    }
    TasteFiles = Usable;
    ArrangeTasteMessage = Skipped > 0 ? FString::Printf(TEXT("%d枚は使えません（jpg・png、6枚まで）。"), Skipped) : FString();
    if (GenerationBusy())
    {
        ArrangeTasteStage = EArrangeTasteStage::Waiting;
        return true;
    }
    LaunchTasteJob();
    return ArrangeTasteStage != EArrangeTasteStage::Idle;
}

void ARoomController::LaunchTasteJob()
{
    FString Python;
    const FString Script = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Tools/room_taste.py"));
    if (!ProfilerPython(Python) || !IFileManager::Get().FileExists(*Script))
    {
        ArrangeTasteStage = EArrangeTasteStage::Idle;
        ArrangeTasteMessage += TEXT("写真を読むためのPythonが見つかりません");
        TasteFiles.Reset();
        return;
    }
    TSharedPtr<FTasteJob> Job = MakeShared<FTasteJob>();
    Job->OutPath = FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserTempDir()) / (TEXT("yohaku-room-taste-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".json")));
    Job->bAi = !bArrangeTasteNoAi && IFileManager::Get().FileExists(*RuntimeJsonPath());
    FString Args = FString::Printf(TEXT("\"%s\" --photos"), *Script);
    for (const FString &File : TasteFiles) Args += FString::Printf(TEXT(" \"%s\""), *File);
    Args += FString::Printf(TEXT(" --out \"%s\""), *Job->OutPath);
    Args += Job->bAi ? FString::Printf(TEXT(" --profile \"%s\""), *RuntimeJsonPath()) : FString(TEXT(" --no-ai"));
    TasteJob = Job;
    ArrangeTasteStage = EArrangeTasteStage::Reading;
    Job->Future = Async(EAsyncExecution::ThreadPool, [Job, Python, Args, WorkDir = FPaths::GetPath(Script)]() {
        uint32 Pid = 0;
        FProcHandle Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, &Pid, 0, *WorkDir, nullptr);
        if (Handle.IsValid())
        {
            const double Start = FPlatformTime::Seconds();
            while (FPlatformProcess::IsProcRunning(Handle))
            {
                if (FPlatformTime::Seconds() - Start > 1200) // the model has to start first
                {
                    FPlatformProcess::TerminateProc(Handle, true);
                    break;
                }
                FPlatformProcess::Sleep(0.1f);
            }
            FPlatformProcess::CloseProc(Handle);
            FFileHelper::LoadFileToString(Job->Json, *Job->OutPath);
        }
        IFileManager::Get().Delete(*Job->OutPath, false, true, true);
        Job->bDone = true;
    });
}

void ARoomController::FinishTasteJob()
{
    TSharedPtr<FTasteJob> Job = TasteJob;
    TasteJob.Reset();
    Job->Future.Wait();
    ArrangeTasteStage = EArrangeTasteStage::Idle;
    TasteFiles.Reset();
    TArray<Yohaku::FTastePhoto> Photos;
    TArray<FString> Errors;
    FString AiState;
    if (Job->Json.IsEmpty() || !Yohaku::ParseTastePhotos(Job->Json, Photos, Errors, AiState))
    {
        ArrangeTasteMessage = TEXT("写真を読めませんでした");
        return;
    }
    int32 Added = 0, Known = 0;
    for (const Yohaku::FTastePhoto &Photo : Photos)
    {
        if (ArrangeTaste.AddPhoto(Photo)) ++Added;
        else ++Known;
    }
    if (Added > 0)
    {
        FString Error;
        if (!ArrangeTaste.Save(ArrangeTastePath(), Error)) Notice = TEXT("学んだ好みを保存できませんでした");
        ArrangeTaste.ApplyTo(ArrangeSettings);
    }
    FString Message = FString::Printf(TEXT("%d枚の写真から好みを学びました"), Added);
    if (Known > 0) Message += FString::Printf(TEXT("（%d枚は読み込み済み）"), Known);
    if (!Errors.IsEmpty()) Message += FString::Printf(TEXT("　%d枚は読めませんでした"), Errors.Num());
    if (Added > 0 && !AiState.StartsWith(TEXT("on"))) Message += TEXT("　AIが使えなかったため、色だけ学びました");
    ArrangeTasteMessage = Message;
}

void ARoomController::TickArrangeTaste()
{
    if (ArrangeTasteStage == EArrangeTasteStage::Waiting && !GenerationBusy()) LaunchTasteJob();
    if (ArrangeTasteStage == EArrangeTasteStage::Reading && TasteJob.IsValid() && TasteJob->bDone) FinishTasteJob();
}

bool ARoomController::WaitForTastePhotos(double TimeoutSeconds)
{
    const double Start = FPlatformTime::Seconds();
    while (ArrangeTasteStage == EArrangeTasteStage::Reading && FPlatformTime::Seconds() - Start < TimeoutSeconds)
    {
        FPlatformProcess::Sleep(0.05f);
        TickArrangeTaste();
    }
    return ArrangeTasteStage == EArrangeTasteStage::Idle;
}

bool ARoomController::ResetArrangeTaste(bool bConfirmed)
{
    if (ArrangeTasteBusy())
    {
        ArrangeTasteMessage = TEXT("写真を読んでいる間はリセットできません");
        return false;
    }
    if (!bConfirmed && !AskResetTaste()) return false;
    const FString Path = ArrangeTastePath();
    if (IFileManager::Get().FileExists(*Path) && !YohakuDesktop::MoveToRecycleBin(Path))
    {
        ArrangeTasteMessage = TEXT("学んだ好みのファイルをごみ箱へ移せませんでした");
        return false;
    }
    ArrangeTaste.Reset();
    ArrangeTaste.ApplyTo(ArrangeSettings);
    ArrangeTasteRun = Yohaku::FTasteRun();
    ArrangeVerdicts.Reset();
    ArrangeTasteMessage = TEXT("学んだ好みをリセットしました（ファイルはごみ箱へ移動）");
    return true;
}
