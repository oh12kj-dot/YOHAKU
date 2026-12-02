#include "RoomController.h"
#include "UnrealClient.h"
#include "UObject/UObjectIterator.h"
#include "Engine/Light.h"
#include "Components/LightComponent.h"
#include "FurnitureSupport.h"
#include "TextFurniture.h"
#include "WalkNavigation.h"
#include "Misc/ConfigCacheIni.h"
#include "RoomCameraFraming.h"
#include "Framework/Application/SlateApplication.h"
#include "Algo/Reverse.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "LayoutStorage.h"
#include "LocalModels.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/MessageDialog.h"
#include "Misc/Parse.h"
#include "ProductResearch.h"
#include "AppLog.h"
#include "DesktopIntegration.h"
#include "RoomEditorWidget.h"
#include "SceneProjection.h"
#include "TimerManager.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif
namespace
{
bool AskYesNo(const FString &Message);
}

ARoomController::ARoomController()
{
    bShowMouseCursor = true;
    PrimaryActorTick.bCanEverTick = true;
}
void ARoomController::BeginPlay()
{
    Super::BeginPlay();
    YohakuLog::Write(TEXT("app"), FString::Printf(TEXT("起動（%s）"), FApp::IsUnattended() ? TEXT("自動実行") : TEXT("通常")));
    for (const auto Type : {Yohaku::EDoorType::Hinged, Yohaku::EDoorType::Sliding, Yohaku::EDoorType::Closet, Yohaku::EDoorType::Entrance})
    {
        // Hinged doors keep the original key so a width chosen before door styles existed still applies.
        double Saved = 0, Min = 0, Max = 0;
        DoorWidthRange(Type, Min, Max);
        const FString Key = Type == Yohaku::EDoorType::Hinged ? FString(TEXT("WidthMm")) : TEXT("WidthMm_") + Yohaku::DoorTypeKey(Type);
        if (GConfig && GConfig->GetDouble(TEXT("Yohaku.Door"), *Key, Saved, GGameUserSettingsIni) && FMath::IsFinite(Saved) &&
            Saved >= Min && Saved <= Max) DoorWidths[uint8(Type)] = Saved;
    }
    DoorWidth = DoorWidths[0];
    double SavedEntrance = 0;
    if (GConfig && GConfig->GetDouble(TEXT("Yohaku.Door"), TEXT("EntranceHeightMm"), SavedEntrance, GGameUserSettingsIni) &&
        FMath::IsFinite(SavedEntrance) && SavedEntrance >= 2000 && SavedEntrance <= 2400) EntranceHeight = SavedEntrance;
    double SavedHeight = 170;
    if (GConfig && GConfig->GetDouble(TEXT("Yohaku.Walk"), TEXT("HeightCm"), SavedHeight, GGameUserSettingsIni) &&
        FMath::IsFinite(SavedHeight) && SavedHeight >= 80 && SavedHeight <= 220) PersonHeightCm = SavedHeight;
    double SavedSensitivity = .15;
    if (GConfig)
    {
        if (GConfig->GetDouble(TEXT("Yohaku.Walk"), TEXT("MouseSensitivity"), SavedSensitivity, GGameUserSettingsIni) &&
            FMath::IsFinite(SavedSensitivity) && SavedSensitivity >= .01 && SavedSensitivity <= 2) MouseSensitivity = SavedSensitivity;
        GConfig->GetBool(TEXT("Yohaku.Walk"), TEXT("InvertX"), bInvertMouseX, GGameUserSettingsIni);
        GConfig->GetBool(TEXT("Yohaku.Walk"), TEXT("InvertY"), bInvertMouseY, GGameUserSettingsIni);
    }
    Research = MakeShared<FProductResearch, ESPMode::ThreadSafe>();
    Projection = GetWorld()->SpawnActor<AYSceneProjection>();
    {
        // Daylight defaults to on, at noon in the current month, with north at the top of the plan.
        DaylightMonth = FDateTime::Now().GetMonth();
        bool On = true; int32 Month = DaylightMonth; double Hour = 12, North = 0;
        if (GConfig)
        {
            GConfig->GetBool(TEXT("Yohaku.Daylight"), TEXT("On"), On, GGameUserSettingsIni);
            GConfig->GetInt(TEXT("Yohaku.Daylight"), TEXT("Month"), Month, GGameUserSettingsIni);
            GConfig->GetDouble(TEXT("Yohaku.Daylight"), TEXT("Hour"), Hour, GGameUserSettingsIni);
            GConfig->GetDouble(TEXT("Yohaku.Daylight"), TEXT("NorthDeg"), North, GGameUserSettingsIni);
        }
        SetDaylight(On, Month, Hour, North);
    }
    const TWeakObjectPtr<AYSceneProjection> WeakProjection(Projection);
    Document.SetAssetResolver([WeakProjection](const FString &Id, const FString &Hash, Yohaku::FAsset &A, FString &E) {
        if (Id.StartsWith(TEXT("text-v2-"))) return Yohaku::FTextModels::Resolve(Id, Hash, A, E);
        if (Id.StartsWith(TEXT("text-"))) return Yohaku::ResolveTextFurniture(Id, Hash, A, E);
        if (Id.StartsWith(TEXT("study-psf-")))
            return WeakProjection.IsValid() && WeakProjection->ResolveBuiltin(Id, Hash, A, E);
        return Yohaku::FLocalModels::Resolve(Id, Hash, A, E);
    });
    ViewCamera = GetWorld()->SpawnActor<ACameraActor>();
    ViewCamera->GetCameraComponent()->SetFieldOfView(48);
    // Retain UE's existing MaintainYFOV policy and make framing use the same projection.
    ViewCamera->GetCameraComponent()->bOverrideAspectRatioAxisConstraint = true;
    ViewCamera->GetCameraComponent()->AspectRatioAxisConstraint = AspectRatio_MaintainYFOV;
    SetViewTarget(ViewCamera);
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    SetInputMode(Mode);
    if (GEngine && GEngine->GameViewport)
    {
        SAssignNew(Widget, SRoomEditor).Controller(this);
        GEngine->GameViewport->AddViewportWidgetContent(Widget.ToSharedRef(), 10);
        GEngine->GameViewport->OnWindowCloseRequested().BindUObject(this, &ARoomController::ConfirmClose);
    }
    const double TimingStart = FPlatformTime::Seconds();
    TArray<TPair<FString, double>> Timing;
    const FString ActiveLayoutId = Yohaku::FLayoutStorage::ActiveId();
    if (!Yohaku::FLayoutStorage::Exists(ActiveLayoutId))
        OpenLayoutId = ActiveLayoutId;
    else if (!FParse::Param(FCommandLine::Get(), TEXT("YohakuSmoke")))
    {
        FString Json, Error;
        if (Yohaku::FLayoutStorage::LoadId(ActiveLayoutId, Json, Error) && Document.ReplaceLoaded(Json, Error))
        {
            OpenLayoutId = ActiveLayoutId;
            OpenLayoutContents = MoveTemp(Json);
            Notice = TEXT("このPCに保存したレイアウトを復元しました");
        }
        else
            Notice = Error;
    }
    Timing.Add({TEXT("layoutLoad"), FPlatformTime::Seconds()});
    FString IsolatedModels;int32 BundledAdded=0;FString BundledError;
    if(!FParse::Value(FCommandLine::Get(),TEXT("YohakuModelRoot="),IsolatedModels)||FParse::Param(FCommandLine::Get(),TEXT("YohakuInstallBundled")))
        if(!Yohaku::FLocalModels::InstallBundled(BundledAdded,BundledError))Notice=BundledError;
    Timing.Add({TEXT("installBundled"), FPlatformTime::Seconds()});
    ReloadModelLibrary();
    Timing.Add({TEXT("modelLibrary"), FPlatformTime::Seconds()});
    if(BundledAdded>0 && !OpenLayoutId.IsEmpty())Notice=TEXT("改善版ソファを家具一覧に追加しました。配置済みの家具は選択メニューから版を交換できます。");
    Refresh();
    Timing.Add({TEXT("refresh"), FPlatformTime::Seconds()});
    View(0);
    FString TimingPath;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuStartupTiming="), TimingPath))
    {
        // Diagnostic only: phase durations of BeginPlay, then exit after the first rendered frame.
        auto Json = MakeShared<FJsonObject>();
        double Previous = TimingStart;
        for (const auto &Phase : Timing)
        {
            Json->SetNumberField(Phase.Key + TEXT("Ms"), (Phase.Value - Previous) * 1000);
            Previous = Phase.Value;
        }
        Json->SetNumberField(TEXT("processUptimeAtBeginPlayEndMs"), (FPlatformTime::Seconds() - GStartTime) * 1000);
        Json->SetNumberField(TEXT("libraryModels"), ModelLibrary.Num());
        Json->SetNumberField(TEXT("placedFurniture"), Document.Get().Items.Num());
        FString Out;
        FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Out));
        FFileHelper::SaveStringToFile(Out, *TimingPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([TimingPath]() {
            FString Existing; FFileHelper::LoadFileToString(Existing, *TimingPath);
            Existing.RemoveFromEnd(TEXT("}"));
            Existing += FString::Printf(TEXT(",\"processUptimeAtFirstFramesMs\":%.1f}"), (FPlatformTime::Seconds() - GStartTime) * 1000);
            FFileHelper::SaveStringToFile(Existing, *TimingPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExit(false);
        }), 0.5, false);
    }
    bSmoke = FParse::Param(FCommandLine::Get(), TEXT("YohakuSmoke")) ||
             FParse::Param(FCommandLine::Get(), TEXT("YohakuReloadSmoke"));
    // Automated runs keep explicit saving so their scene and evidence files are not rewritten in the background.
    bAutosave = !FApp::IsUnattended() && !bSmoke && !FParse::Param(FCommandLine::Get(), TEXT("YohakuNoAutosave")) &&
                !FString(FCommandLine::Get()).Contains(TEXT("YohakuStartupTiming="));
    FString AutosaveSmokeResult;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuAutosaveSmoke="), AutosaveSmokeResult) && !Document.Get().Rooms.IsEmpty())
    {
        // Check: one committed edit is written to the normal layout file by autosave alone, without Save().
        bAutosave = true;
        FTimerHandle Edit, Check;
        GetWorldTimerManager().SetTimer(Edit, FTimerDelegate::CreateWeakLambda(this, [this, AutosaveSmokeResult]() {
            Yohaku::FEdit Move; Move.Type = Yohaku::EEditType::RoomLighting; Move.RoomId = Document.Get().Rooms[0].Id; Move.Room = Document.Get().Rooms[0]; Move.Room.LightIntensity = Move.Room.LightIntensity * .9 + .01;
            FString Error; const bool Committed = Document.Commit(Move, Error);
            FFileHelper::SaveStringToFile(FString::Printf(TEXT("commit=%d dirty=%d autosave=%d error=%s"), Committed, Document.Dirty(), bAutosave, *Error),
                                          *(AutosaveSmokeResult + TEXT(".commit.txt")));
        }), 2, false);
        GetWorldTimerManager().SetTimer(Check, FTimerDelegate::CreateWeakLambda(this, [this, AutosaveSmokeResult]() {
            FString Saved, Error;
            const bool Ok = !Document.Dirty() && Yohaku::FLayoutStorage::Load(Saved, Error) && Saved == Yohaku::Encode(Document.Get()) &&
                            Document.UndoCount() > 0;
            FFileHelper::SaveStringToFile(FString::Printf(TEXT("%s dirty=%d undo=%d loaded=%d same=%d"), Ok ? TEXT("PASS") : TEXT("FAIL"), Document.Dirty(),
                                          Document.UndoCount(), !Saved.IsEmpty(), Saved == Yohaku::Encode(Document.Get())), *AutosaveSmokeResult);
            FPlatformMisc::RequestExit(false);
        }), 9, false);
    }
    FString SavesSmokeResult;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuSavesSmoke="), SavesSmokeResult) && !Document.Get().Rooms.IsEmpty())
    {
        // Check: an unsaved edit survives New, a new layout is empty, switching back restores it, the open one cannot be
        // deleted, names stay unique, and Delete removes the other file. Run only with -YohakuLayoutRoot on a copy.
        FTimerHandle Run;
        GetWorldTimerManager().SetTimer(Run, FTimerDelegate::CreateWeakLambda(this, [this, SavesSmokeResult]() {
            TArray<FString> Fail;
            auto Check = [&Fail](bool Ok, const TCHAR *What) { if (!Ok) Fail.Add(What); };
            const FString First = Yohaku::FLayoutStorage::ActiveId(), FirstName = Yohaku::FLayoutStorage::ActiveName();
            const int32 Items = Document.Get().Items.Num();
            Yohaku::FEdit Light; Light.Type = Yohaku::EEditType::RoomLighting; Light.RoomId = Document.Get().Rooms[0].Id;
            Light.Room = Document.Get().Rooms[0]; Light.Room.LightIntensity = Light.Room.LightIntensity * .9 + .01;
            FString Error;
            Check(Document.Commit(Light, Error) && Document.Dirty(), TEXT("edit"));
            const FString Edited = Yohaku::Encode(Document.Get());
            NewLayout();
            const FString Second = Yohaku::FLayoutStorage::ActiveId();
            FString FirstSaved;
            Check(Second != First && Document.Get().Items.IsEmpty() && !Document.Dirty() && Yohaku::FLayoutStorage::List().Num() == 2, TEXT("new"));
            Check(Yohaku::FLayoutStorage::LoadId(First, FirstSaved, Error) && FirstSaved == Edited, TEXT("edit kept on new"));
            Check(RenameLayout(Second, TEXT("テスト用")) && Yohaku::FLayoutStorage::ActiveName() == TEXT("テスト用"), TEXT("rename"));
            Check(!RenameLayout(Second, FirstName) && !RenameLayout(Second, TEXT(" 前後の空白 ")), TEXT("rename rejects"));
            DeleteLayout(Second, true);
            Check(Yohaku::FLayoutStorage::List().Num() == 2, TEXT("open one kept"));
            OpenLayout(First);
            Check(Yohaku::FLayoutStorage::ActiveId() == First && Document.Get().Items.Num() == Items && Yohaku::Encode(Document.Get()) == Edited,
                  TEXT("switch back"));
            DeleteLayout(Second, true);
            Check(Yohaku::FLayoutStorage::List().Num() == 1 &&
                  !IFileManager::Get().FileExists(*(Yohaku::FLayoutStorage::Folder() / Second + TEXT(".yohaku.json"))), TEXT("delete"));
            // New with the rooms kept: same architecture and lights, no furniture; the original keeps its furniture.
            const auto Original = Document.Get();
            NewLayout(true);
            const FString Third = Yohaku::FLayoutStorage::ActiveId();
            if (!(Third != First && Document.Get().Items.IsEmpty() && Document.Get().Assets == Yohaku::FScene().Assets))
                Fail.Add(FString::Printf(TEXT("new keeps rooms: no furniture (switched=%d items=%d assets=%d notice=%s)"), Third != First,
                                         Document.Get().Items.Num(), Document.Get().Assets.Num(), *Notice));
            Check(Document.Get().Rooms == Original.Rooms, TEXT("new keeps rooms: rooms"));
            Check(Document.Get().Openings == Original.Openings, TEXT("new keeps rooms: openings"));
            Check(Document.Get().Columns == Original.Columns && Document.Get().Lights == Original.Lights, TEXT("new keeps rooms: columns and lights"));
            OpenLayout(First);
            Check(Document.Get().Items.Num() == Items, TEXT("original furniture kept"));
            DeleteLayout(Third, true);
            Check(Yohaku::FLayoutStorage::List().Num() == 1, TEXT("delete kept-rooms layout"));
            FFileHelper::SaveStringToFile((Fail.IsEmpty() ? FString(TEXT("PASS")) : TEXT("FAIL ") + FString::Join(Fail, TEXT(", "))) +
                                          TEXT(" notice=") + Notice, *SavesSmokeResult, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            FPlatformMisc::RequestExit(false);
        }), 2, false);
    }
    FString ArrangeShotDir;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeShot="), ArrangeShotDir) && !Document.Get().Rooms.IsEmpty())
    {
        if (FParse::Param(FCommandLine::Get(), TEXT("YohakuArrangeSelect"))) RunArrangementSelectShot(ArrangeShotDir); // section 13: "家具も選ぶ"
        else RunArrangementShot(ArrangeShotDir);
    }
    FString FixtureShotDir;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuFixtureShot="), FixtureShotDir))
    {
        // Visual check of light fixtures: a ceiling light and the four pendant shapes in an empty default room,
        // photographed from walk view (lit) and from the edit view. Run with -YohakuLayoutRoot on a scratch folder.
        FString ResetError;
        Document.ReplaceLoaded(Yohaku::Encode(Yohaku::FScene()), ResetError);
        const auto Room = Document.Get().Rooms[0];
        const struct { double X, Z; bool Pendant; Yohaku::EPendantStyle Style; } Lamps[] = {
            {1100, 2000, false, Yohaku::EPendantStyle::Cone}, {2400, 1300, true, Yohaku::EPendantStyle::Cone},
            {2400, 2700, true, Yohaku::EPendantStyle::Dome}, {3700, 1300, true, Yohaku::EPendantStyle::Globe},
            {3700, 2700, true, Yohaku::EPendantStyle::Drum}};
        for (const auto &Lamp : Lamps)
        {
            Yohaku::FEdit E;
            E.Type = Yohaku::EEditType::Light;
            E.Light.RoomId = Room.Id;
            E.Light.X = Lamp.X;
            E.Light.Z = Lamp.Z;
            E.Light.Height = Room.Height;
            E.Light.Pitch = -90;
            E.Light.bCeiling = true;
            E.Light.bPendant = Lamp.Pendant;
            E.Light.PendantStyle = Lamp.Style;
            E.Light.Intensity = Lamp.Pendant ? 1500 : 4000;
            E.Light.Temperature = Lamp.Pendant ? 2700 : 5000;
            FString Error;
            Document.Commit(E, Error);
        }
        Refresh();
        EnterWalk();
        WalkPosition = {400, 2000};
        WalkYaw = 0;
        WalkPitch = 22;
        FTimerHandle Shot;
        GetWorldTimerManager().SetTimer(Shot, FTimerDelegate::CreateWeakLambda(this, [this, FixtureShotDir]() {
            FScreenshotRequest::RequestScreenshot(FixtureShotDir / TEXT("fixtures-walk.png"), false, false);
            FTimerHandle Edit;
            GetWorldTimerManager().SetTimer(Edit, FTimerDelegate::CreateWeakLambda(this, [this, FixtureShotDir]() {
                ExitWalk();
                View(0);
                FTimerHandle Shot2;
                GetWorldTimerManager().SetTimer(Shot2, FTimerDelegate::CreateWeakLambda(this, [this, FixtureShotDir]() {
                    FScreenshotRequest::RequestScreenshot(FixtureShotDir / TEXT("fixtures-edit.png"), false, false);
                    FTimerHandle Quit;
                    GetWorldTimerManager().SetTimer(Quit, FTimerDelegate::CreateWeakLambda(this, []() { FPlatformMisc::RequestExit(false); }), 3, false);
                }), 3, false);
            }), 3, false);
        }), 6, false);
    }
    FString DaylightShotDir;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuDaylightShot="), DaylightShotDir))
    {
        // Visual check of daylight: the default room with a sliding window on the south wall (plan bottom) and a
        // waist window on the west wall (x = 5000, plan left), no lamps, at 10:00 in June; walk view toward the south window, then the
        // edit view. Run with -YohakuLayoutRoot on a scratch folder.
        FString ResetError;
        Document.ReplaceLoaded(Yohaku::Encode(Yohaku::FScene()), ResetError);
        const auto Room = Document.Get().Rooms[0];
        const TPair<int32, Yohaku::EWindowType> Windows[] = {{0, Yohaku::EWindowType::SlidingFullHeight}, {1, Yohaku::EWindowType::SlidingWaist}};
        for (const auto &W : Windows)
        {
            Yohaku::FEdit E;
            E.Type = Yohaku::EEditType::Opening;
            E.Opening = Yohaku::WindowDefaults(W.Value);
            E.Opening.WallId = Room.Walls[W.Key].Id;
            E.Opening.Offset = 1500;
            FString Error;
            Document.Commit(E, Error);
        }
        Refresh();
        SetDaylight(!FParse::Param(FCommandLine::Get(), TEXT("YohakuShotNoDaylight")), 6, 10, 0); // test switch
        EnterWalk();
        WalkPosition = {2500, 3300};
        WalkYaw = -90;
        WalkPitch = -8;
        FTimerHandle Shot;
        GetWorldTimerManager().SetTimer(Shot, FTimerDelegate::CreateWeakLambda(this, [this, DaylightShotDir]() {
            FScreenshotRequest::RequestScreenshot(DaylightShotDir / TEXT("daylight-walk.png"), false, false);
            FTimerHandle Edit;
            GetWorldTimerManager().SetTimer(Edit, FTimerDelegate::CreateWeakLambda(this, [this, DaylightShotDir]() {
                ExitWalk();
                View(0);
                FTimerHandle Shot2;
                GetWorldTimerManager().SetTimer(Shot2, FTimerDelegate::CreateWeakLambda(this, [this, DaylightShotDir]() {
                    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuShotNoWorkLight"))) { Projection->bWorkLightEnabled = false; Projection->SetFirstPerson(false); } FScreenshotRequest::RequestScreenshot(DaylightShotDir / TEXT("daylight-edit.png"), false, false);
                    {
                        // Diagnostic for the visual check: is the working light really off while the sun is up?
                        int32 Shown = 0;
                        for (auto Light : Projection->WorkingLights()) Shown += Light && Light->GetLightComponent()->IsVisible();
                        FFileHelper::SaveStringToFile(FString::Printf(TEXT("sunUp=%d daylight=%d workLights=%d shown=%d walking=%d"),
                            Projection->bSunUp, Projection->bDaylight, Projection->WorkingLights().Num(), Shown, bWalking),
                            *(DaylightShotDir / TEXT("daylight-state.txt")));
                        FString Lights;
                        for (TObjectIterator<ULightComponentBase> It; It; ++It)
                            if (It->GetWorld() == GetWorld() && It->IsRegistered())
                                Lights += FString::Printf(TEXT("%s owner=%s visible=%d intensity=%.2f%s"), *It->GetClass()->GetName(),
                                    It->GetOwner() ? *It->GetOwner()->GetName() : TEXT("-"), It->IsVisible(), It->Intensity, LINE_TERMINATOR);
                        FFileHelper::SaveStringToFile(Lights, *(DaylightShotDir / TEXT("daylight-lights.txt")));
                    }
                    SetDaylight(true, 6, 21, 0); // night: only the (absent) lamps
                    FTimerHandle Shot3;
                    GetWorldTimerManager().SetTimer(Shot3, FTimerDelegate::CreateWeakLambda(this, [this, DaylightShotDir]() {
                        FScreenshotRequest::RequestScreenshot(DaylightShotDir / TEXT("daylight-night-edit.png"), false, false);
                        FTimerHandle Quit;
                        GetWorldTimerManager().SetTimer(Quit, FTimerDelegate::CreateWeakLambda(this, []() { FPlatformMisc::RequestExit(false); }), 3, false);
                    }), 4, false);
                }), 4, false);
            }), 3, false);
        }), 8, false);
    }
    FString TextSmokeResult;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuTextSmoke="), TextSmokeResult))
    {
        // Check: one text generation completes inside the running app (the real GPU sharing), within the
        // worker's own limits. Run with -YohakuTextModelRoot on a scratch folder so the library is untouched.
        FTimerHandle Begin, Before;
        GetWorldTimerManager().SetTimer(Before, FTimerDelegate::CreateWeakLambda(this, [TextSmokeResult]() {
            FScreenshotRequest::RequestScreenshot(TextSmokeResult + TEXT(".before.png"), false, false);
        }), 12, false);
        GetWorldTimerManager().SetTimer(Begin, FTimerDelegate::CreateWeakLambda(this, [this, TextSmokeResult]() {
        const double Started = FPlatformTime::Seconds();
        FString Error;
        FString Prompt = TEXT("木製の本棚");
        FParse::Value(FCommandLine::Get(), TEXT("YohakuTextSmokePrompt="), Prompt);
        const bool Queued = Research && Research->GenerateText(Prompt, Error);
        SetGenerationFocus(Queued);
        const bool FocusStarted = bGenerationFocus;
        FTimerHandle Poll;
        GetWorldTimerManager().SetTimer(Poll, FTimerDelegate::CreateWeakLambda(this, [this, TextSmokeResult, Started, Queued, Error, FocusStarted]() {
            if (Queued && Research && Research->HasGenerationWork() && FPlatformTime::Seconds() - Started < 400)
                return;
            const auto &Jobs = Research ? Research->GenerationQueue().Entries() : TArray<FGenerationJob>();
            // Focus mode was on during generation and ended by itself afterwards.
            const bool Ok = Queued && FocusStarted && !bGenerationFocus && Jobs.Num() == 1 && Jobs[0].State == EGenerationJobState::Succeeded && Jobs[0].Result.IsSet();
            FFileHelper::SaveStringToFile(FString::Printf(TEXT("%s seconds=%.0f status=%s error=%s"), Ok ? TEXT("PASS") : TEXT("FAIL"),
                                                          FPlatformTime::Seconds() - Started, Jobs.IsEmpty() ? TEXT("") : *Jobs[0].Status, *Error),
                                          *TextSmokeResult, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            // The view must look as before once focus gave its memory back.
            static bool bLeaving = false;
            if (bLeaving)
                return;
            bLeaving = true;
            FTimerHandle Shot, Quit;
            GetWorldTimerManager().SetTimer(Shot, FTimerDelegate::CreateWeakLambda(this, [TextSmokeResult]() {
                FScreenshotRequest::RequestScreenshot(TextSmokeResult + TEXT(".after.png"), false, false);
            }), 12, false);
            GetWorldTimerManager().SetTimer(Quit, FTimerDelegate::CreateWeakLambda(this, []() { FPlatformMisc::RequestExit(false); }), 16, false);
        }), 1, true);
        }), 15, false);
    }
    if (bSmoke)
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuProductSmoke")) ||
        FParse::Param(FCommandLine::Get(), TEXT("YohakuCandidateReloadSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunProductSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuBrowserSmoke")) || FCString::Strifind(FCommandLine::Get(), TEXT("-YohakuBrowserSmoke=")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunBrowserSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuGenerationSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunGenerationSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuQueueSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunGenerationQueueSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuExpansionSmoke")) ||
        FParse::Param(FCommandLine::Get(), TEXT("YohakuExpansionReloadSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunExpansionSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuInteractionSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunInteractionSmokeTest, 4, false);
    }
    if (FParse::Param(FCommandLine::Get(),TEXT("YohakuSurfaceTextSmoke")) || FParse::Param(FCommandLine::Get(),TEXT("YohakuSurfaceTextReload")))
    {
        FTimerHandle Handle; GetWorldTimerManager().SetTimer(Handle,this,&ARoomController::RunSurfaceTextSmokeTest,4,false);
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("YohakuPerformanceSmoke")))
    {
        FTimerHandle Handle;
        GetWorldTimerManager().SetTimer(Handle, this, &ARoomController::RunPerformanceSmokeTest, 4, false);
    }
}
void ARoomController::EndPlay(const EEndPlayReason::Type Reason)
{
    YohakuDesktop::ClearNotification();
    if (GEngine && bGenerationFrameLimit)
    {
        GEngine->SetMaxFPS(GenerationPreviousMaxFPS);
        bGenerationFrameLimit = false;
    }
    if (GEngine && GEngine->GameViewport)
        GEngine->GameViewport->bDisableWorldRendering = false;
    if (Research)
        Research->Shutdown();
    Research.Reset();
    if (GEngine && GEngine->GameViewport)
        GEngine->GameViewport->OnWindowCloseRequested().Unbind();
    if (Widget.IsValid() && GEngine && GEngine->GameViewport)
        GEngine->GameViewport->RemoveViewportWidgetContent(Widget.ToSharedRef());
    Widget.Reset();
    YohakuLog::Write(TEXT("app"), TEXT("終了"));
    Super::EndPlay(Reason);
}

bool ARoomController::ConfirmClose()
{
    if (!Document.Dirty())
        return true;
    if (bAutosave)
    {
        // Autosave policy: closing saves silently; the dialog appears only when that save fails.
        Save(true);
        if (!Document.Dirty())
            return true;
    }
    if (FApp::IsUnattended())
        return false;
    const FText Message = FText::FromString(bAutosave
        ? Notice + TEXT("\n\nはい：別名で保存して終了\nいいえ：変更を破棄\nキャンセル：編集に戻る")
        : FString(TEXT("未保存の変更があります。保存して終了しますか？\nはい：保存して終了\n"
                       "いいえ：変更を破棄\nキャンセル：編集に戻る")));
    const FText Title = FText::FromString(TEXT("余白 — レイアウトの保存"));
    EAppReturnType::Type Choice;
#if PLATFORM_WINDOWS
    // Packaged game EXEs do not contain UE's PCLaunch dialog templates.
    // Use the OS-owned dialog with the game as owner; keep the existing save/discard policy.
    const int32 Result = ::MessageBoxW(::GetActiveWindow(), *Message.ToString(), *Title.ToString(),
                                       MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    Choice = Result == IDYES ? EAppReturnType::Yes : Result == IDNO ? EAppReturnType::No : EAppReturnType::Cancel;
#else
    Choice = FMessageDialog::Open(EAppMsgType::YesNoCancel, Message, Title);
#endif
    if (Choice == EAppReturnType::Yes)
    {
        if (bAutosave) return SaveLayoutAs();
        Save();
        return !Document.Dirty() ||
            (AskYesNo(Notice + TEXT("\n\n別名で保存して終了しますか？")) && SaveLayoutAs());
    }
    return Choice == EAppReturnType::No;
}
bool ARoomController::InputKey(const FInputKeyEventArgs &Params)
{
    const bool Handled = Super::InputKey(Params);
    const FKey Key = Params.Key;
    if (Key == EKeys::LeftControl || Key == EKeys::RightControl || Key == EKeys::LeftShift ||
        Key == EKeys::RightShift || Key == EKeys::LeftAlt || Key == EKeys::RightAlt)
    {
        if (Params.Event == IE_Pressed)
            ModifierKeys.Add(Key);
        else if (Params.Event == IE_Released)
            ModifierKeys.Remove(Key);
        return Handled;
    }
    if (!Projection || !ViewCamera)
        return Handled;
    if (Key == EKeys::F1 && Params.Event == IE_Pressed) { if (!WalkSeatMotion.IsSet()) ToggleSettings(); return true; }
    if (bShowSettings)
    {
        WalkKeys.Reset();
        if (Key == EKeys::Escape && Params.Event == IE_Pressed) ToggleSettings();
        return true;
    }
    // Slate may bubble unhandled shortcuts from a field. Never route them into the scene.
    const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
    const FString FocusType = Focus.IsValid() ? Focus->GetTypeAsString() : FString();
    if (bShowResearch || bShowBrowser || FocusType.Contains(TEXT("EditableText")) || FocusType.Contains(TEXT("SpinBox")))
        return Handled;
    if (bGenerationFocus)
    {
        // The focus panel is modal while generating: nothing reaches the room behind it.
        return true;
    }
    // おすすめ配置: Esc closes the innermost part (rule settings, breakdown, then the plans) and puts the 3D view back.
    if (!bWalking && ArrangeStage != EArrangeStage::Closed && Key == EKeys::Escape && Params.Event == IE_Pressed && EscapeArrangement())
        return true;
    if (bShowOwnFurniture)
    {
        // The registration form is modal: Esc closes it, nothing reaches the room behind it.
        if (Key == EKeys::Escape && Params.Event == IE_Pressed)
            bShowOwnFurniture = false;
        return true;
    }
    // Works while walking too: a clean first-person view is the main reason to hide the panels.
    if (Key == EKeys::Tab && Params.Event == IE_Pressed)
    {
        ToggleInterface();
        return true;
    }
    if (bWalking)
    {
        if (Params.Event == IE_Released) WalkKeys.Remove(Key);
        if (Key == EKeys::Escape && Params.Event == IE_Pressed) { ExitWalk(); return true; }
        if (Key == EKeys::E && Params.Event == IE_Pressed) { InteractWhileWalking(); return true; }
        if (Key == EKeys::LeftMouseButton && Params.Event == IE_Pressed)
        {
            if (!WalkSeat.IsSet() && !WalkSeatMotion.IsSet()) ToggleDoorAtCursor();
            return true;
        }
        if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
            Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
        {
            if (Params.Event == IE_Pressed && !WalkSeat.IsSet() && !WalkSeatMotion.IsSet()) WalkKeys.Add(Key);
            return true;
        }
        if (Key == EKeys::RightMouseButton)
        {
            if (Params.Event == IE_Pressed) { float X = 0, Y = 0; GetMousePosition(X, Y); LastMouse = {X, Y}; bRightGesture = true; }
            if (Params.Event == IE_Released) bRightGesture = false;
            return true;
        }
        return true;
    }
    // "?" (Shift+/ on JIS and US layouts) lists every shortcut; Esc or "?" again closes it.
    if (Key == EKeys::Slash && Params.Event == IE_Pressed)
    {
        bShowShortcuts = !bShowShortcuts;
        return true;
    }
    if (bShowShortcuts && Key == EKeys::Escape && Params.Event == IE_Pressed)
    {
        bShowShortcuts = false;
        return true;
    }
    // Digits typed during a wall/room drag set its exact length (cm); Enter commits.
    if ((Params.Event == IE_Pressed || Params.Event == IE_Repeat) && TypeBuildLength(Key))
        return true;
    // Edit-view camera: WASD / arrows pan over the floor while held (not with Ctrl, which keeps Ctrl+S etc.).
    if (Key == EKeys::W || Key == EKeys::A || Key == EKeys::S || Key == EKeys::D ||
        Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Left || Key == EKeys::Right)
    {
        if (Params.Event == IE_Released)
        {
            CameraKeys.Remove(Key);
            return true;
        }
        const bool CtrlHeld = ModifierKeys.Contains(EKeys::LeftControl) || ModifierKeys.Contains(EKeys::RightControl);
        if (Params.Event == IE_Pressed && !CtrlHeld)
        {
            CameraKeys.Add(Key);
            return true;
        }
        if (Params.Event == IE_Repeat && CameraKeys.Contains(Key))
            return true;
    }
    // Dispatch while the viewport still holds this event's cursor and modifier state.
    // Tick-based bindings lose both when press/move/release arrive in one frame.
    if (Params.Event == IE_Released)
    {
        if (Key == EKeys::LeftMouseButton)
        {
            LeftUp();
            return true;
        }
        if (Key == EKeys::RightMouseButton)
        {
            RightUp();
            return true;
        }
        return Handled;
    }
    if (Params.Event != IE_Pressed && Params.Event != IE_DoubleClick)
        return Handled;
    const bool bCtrlHeld = ModifierKeys.Contains(EKeys::LeftControl) || ModifierKeys.Contains(EKeys::RightControl) ||
                           FSlateApplication::Get().GetModifierKeys().IsControlDown();
    // Double-click a door in the edit view to open or close it (the first click only selected it).
    if (Key == EKeys::LeftMouseButton && Params.Event == IE_DoubleClick && !bCtrlHeld &&
        Tool != ERoomTool::Measure && Tool != ERoomTool::SelectFurnitureSet)
    {
        FHitResult Hit;
        if (GetHitResultUnderCursor(ECC_Visibility, false, Hit) && Projection->IsDoor(Projection->PickOpening(Hit.GetComponent())))
        {
            const FGuid Door = Projection->PickOpening(Hit.GetComponent());
            Cancel();
            SelectOpening(Door);
            ToggleDoorAtCursor();
            return true;
        }
    }
    if (Key == EKeys::LeftMouseButton)
    {
        LeftDown(bCtrlHeld);
        return true;
    }
    if (Key == EKeys::RightMouseButton)
    {
        RightDown();
        return true;
    }
    if (Key == EKeys::MouseScrollUp)
    {
        ZoomIn();
        return true;
    }
    if (Key == EKeys::MouseScrollDown)
    {
        ZoomOut();
        return true;
    }
    if (Key == EKeys::Escape)
    {
        // Esc is the universal way back: it also restores hidden panels.
        if (bHideInterface) ToggleInterface();
        Cancel();
        return true;
    }
    const bool Ctrl = ModifierKeys.Contains(EKeys::LeftControl) || ModifierKeys.Contains(EKeys::RightControl);
    const bool Shift = ModifierKeys.Contains(EKeys::LeftShift) || ModifierKeys.Contains(EKeys::RightShift);
    if (Ctrl)
    {
        if (Key == EKeys::Z)
        {
            if (Shift)
                Redo();
            else
                Undo();
            return true;
        }
        if (Key == EKeys::Y)
        {
            Redo();
            return true;
        }
        if (Key == EKeys::S)
        {
            Save();
            return true;
        }
        if (Key == EKeys::O)
        {
            Load();
            return true;
        }
    }
    else
    {
        if (Key == EKeys::G)
        {
            bShowGrid = !bShowGrid;
            return true;
        }
        // R turns the held or selected furniture 15 degrees (Shift+R the other way); right click keeps 45.
        if (Key == EKeys::R && (HoldingFurniture() || SelectedItem()))
        {
            RotateFurniture(Shift ? -15 : 15);
            return true;
        }
        if (Key == EKeys::E)
        {
            SetTool(ERoomTool::Eyedropper);
            return true;
        }
        if (Key == EKeys::B)
        {
            SetTool(ERoomTool::DrawWall);
            return true;
        }
        if (Key == EKeys::K)
        {
            SetTool(ERoomTool::EraseWall);
            return true;
        }
        if (Key == EKeys::H)
        {
            SetTool(ERoomTool::Select);
            return true;
        }
        if (Key == EKeys::Delete)
        {
            DeleteSelected();
            return true;
        }
    }
    return Handled;
}
void ARoomController::FlushPressedKeys()
{
    Super::FlushPressedKeys();
    ModifierKeys.Reset();
    WalkKeys.Reset();
    CameraKeys.Reset();
    bOrbit = false;
    if (Tool == ERoomTool::Measure || Tool == ERoomTool::SelectFurnitureSet)
    {
        // Slate menus take viewport focus. Keep selected items and measurements available to those menus.
        bRightGesture = bRightMoved = false;
        FurnitureGroupStart.Reset();
        if (!FurnitureGroupPreview.IsEmpty())
        {
            FurnitureGroupPreview.Reset();
            Refresh();
        }
        return;
    }
    if (!bWalking) Cancel();
}
bool ARoomController::FloorPoint(FVector2D &Out) const
{
    return PointerAtHeight(0, Out);
}
bool ARoomController::PointerAtHeight(double HeightMm, FVector2D &Out) const
{
    FVector Origin, Direction;
    if (!DeprojectMousePositionToWorld(Origin, Direction) || FMath::Abs(Direction.Z) < .00001)
        return false;
    const double T = (HeightMm / 10 - Origin.Z) / Direction.Z;
    if (T < 0)
        return false;
    const FVector P = Origin + Direction * T;
    Out = FVector2D(P.X * 10, P.Y * 10);
    return true;
}
const Yohaku::FItem *ARoomController::SelectedItem() const
{
    return Document.Get().Items.FindByPredicate([&](const auto &I) { return I.Id == Selected; });
}
void ARoomController::Refresh()
{
    if (!Document.Get().Room(ActiveRoomId))
        ActiveRoomId = Document.Get().Rooms[0].Id;
    Projection->Reconcile(Document.Get(), Selected);
    if (!Projection->RenderError.IsEmpty())
        Notice = Projection->RenderError;
    const FString CurrentJson = Yohaku::Encode(Document.Get());
    const bool bLayoutChanged = CurrentJson != AnalysisJson;
    OnArrangementRefresh(bLayoutChanged);
    if (CurrentJson != AnalysisJson)
    {
        if (!SurfaceMeasureScene.IsEmpty() && CurrentJson != SurfaceMeasureScene)
            SurfaceMeasureStatus = TEXT("配置が変わったため、距離をもう一度計測してください。");
        CachedWarnings = Yohaku::Warnings(Document.Get());
        PassageResult = Yohaku::FPassageResult();
        AnalysisJson = CurrentJson;
    }
    if (!SelectedColumnData())
        SelectedColumn.Invalidate();
    if (!SelectedLightData())
        SelectedLight.Invalidate();
    if (!SelectedItem())
        Selected.Invalidate();
    if (SelectedWall.IsValid() &&
        !Yohaku::Walls(Document.Get()).ContainsByPredicate([&](const auto &W) { return W.Id == SelectedWall; }))
        SelectedWall.Invalidate();
    if (SelectedOpening.IsValid())
        SelectOpening(SelectedOpening); // History may change the saved type and dimensions together.
}
bool ARoomController::Execute(const Yohaku::FEdit &E)
{
    LoadArmedUntil = 0;
    FString Error;
    auto Effective = E;
    const bool Attaching = E.Type == Yohaku::EEditType::AddAsset ||
                           ((E.Type == Yohaku::EEditType::Replace || E.Type == Yohaku::EEditType::Add) &&
                            E.Asset.Id == E.Item.AssetId && !E.Asset.Id.IsEmpty());
    const Yohaku::FAsset *Needed = Attaching ? &E.Asset
                                   : (E.Type == Yohaku::EEditType::Add || E.Type == Yohaku::EEditType::Replace ||
                                      E.Type == Yohaku::EEditType::Variant)
                                       ? Document.Get().Asset(E.Item.AssetId)
                                       : nullptr;
    const auto VerifyAsset = [&](const Yohaku::FAsset &Wanted, Yohaku::FAsset &Verified) {
        return Wanted.Id.StartsWith(TEXT("text-v2-"))
                   ? Yohaku::FTextModels::Resolve(Wanted.Id, Wanted.ManifestHash, Verified, Error)
                   : Wanted.Id.StartsWith(TEXT("text-"))
                   ? Yohaku::ResolveTextFurniture(Wanted.Id, Wanted.ManifestHash, Verified, Error)
                   : Wanted.bGeneratedStudy
                   ? Yohaku::FLocalModels::Resolve(Wanted.Id, Wanted.ManifestHash, Verified, Error)
                   : Projection->ResolveBuiltin(Wanted.Id, Wanted.ManifestHash, Verified, Error);
    };
    if (Needed)
    {
        Yohaku::FAsset Verified;
        if (!VerifyAsset(*Needed, Verified))
        {
            Notice = Error;
            return false;
        }
        if (Attaching)
            Effective.Asset = MoveTemp(Verified);
    }
    // ADR-044 section 13: the library models that a recommended arrangement brings into the layout are checked the same way
    for (Yohaku::FAsset &Wanted : Effective.AddedAssets)
    {
        Yohaku::FAsset Verified;
        if (E.Type != Yohaku::EEditType::ArrangeFurniture || !VerifyAsset(Wanted, Verified))
        {
            Notice = Error.IsEmpty() ? FString(TEXT("加える家具を確認できません")) : Error;
            return false;
        }
        Wanted = MoveTemp(Verified);
    }
    if (!Document.Commit(Effective, Error))
    {
        Notice = Error.IsEmpty() ? TEXT("操作を適用できません") : Error;
        return false;
    }
    Notice.Reset();
    Refresh();
    return true;
}
void ARoomController::StartPlacement(Yohaku::EVariant V)
{
    Cancel();
    Tool = ERoomTool::Place;
    Preview = Yohaku::FItem();
    Preview.AssetId = Yohaku::VariantId(V);
    Preview.RoomId = ActiveRoomId;
    Preview.Yaw = PI;
    Notice = TEXT("左クリックで配置 / 右クリックで回転 / Escで中止");
}
void ARoomController::SetTool(ERoomTool T)
{
    if (bWalking) ExitWalk();
    ClearSelection();
    Tool = T;
    if (T == ERoomTool::PlaceDoor || T == ERoomTool::PlaceWindow)
    {
        OpeningDraft = Yohaku::FOpening();
        OpeningDraft->Kind = T == ERoomTool::PlaceDoor ? Yohaku::EOpeningKind::Door : Yohaku::EOpeningKind::Window;
        OpeningDraft->DoorType = T == ERoomTool::PlaceDoor ? DraftDoorType : Yohaku::EDoorType::Hinged;
        const auto DefaultWindow = Yohaku::WindowDefaults(Yohaku::EWindowType::SlidingWaist);
        OpeningWindowType = T == ERoomTool::PlaceDoor ? Yohaku::EWindowType::Generic : DefaultWindow.WindowType;
        OpeningDraft->WindowType = OpeningWindowType;
        DoorWidth = DoorWidths[uint8(DraftDoorType)];
        OpeningWidth = T == ERoomTool::PlaceDoor ? DoorWidth : WindowWidth > 0 ? WindowWidth : DefaultWindow.Width;
        OpeningHeight = T == ERoomTool::PlaceDoor ? (DraftDoorType == Yohaku::EDoorType::Entrance ? EntranceHeight : 2000)
                                                  : DefaultWindow.Height;
        OpeningSill = T == ERoomTool::PlaceDoor ? 0 : DefaultWindow.Sill;
    }
    if (T == ERoomTool::MoveRoom)
        Notice = TEXT("部屋の床をドラッグして移動 / Escで取消");
    if (T == ERoomTool::Eyedropper)
        Notice = TEXT("家具・壁・床をクリックして同じものを選ぶ");
    if (T == ERoomTool::DrawWall)
        Notice = TEXT("ドラッグして壁を引く / Shift+ドラッグで部屋 / Escで取消");
    if (T == ERoomTool::EraseWall)
        Notice = TEXT("家具・壁・開口をクリックして削除 / Ctrl+Zで戻す / Escで終了");
    if (T == ERoomTool::AddRoom || T == ERoomTool::Polygon)
    {
        View(1);
        Notice = TEXT("床面を対角にドラッグして部屋を作成。寸法は入力値です");
    }
}
void ARoomController::LeftDown(bool bCtrlHeld)
{
    if (bOrbit)
        return;
    if (Tool == ERoomTool::CameraOrbit || Tool == ERoomTool::CameraPan)
    {
        bCameraPanFromTool = Tool == ERoomTool::CameraPan;
        RightDown();
        return;
    }
    if (Tool == ERoomTool::Measure)
    {
        FVector Point;
        if (MeasurePoint(Point))
        {
            if (!MeasureStart.IsSet() || MeasureEnd.IsSet()) { MeasureStart = Point; MeasureEnd.Reset(); }
            else MeasureEnd = Point;
        }
        return;
    }
    if ((Tool == ERoomTool::SelectFurnitureSet || (Tool == ERoomTool::Select && bCtrlHeld)) &&
        FurnitureSetDown(bCtrlHeld))
        return;
    FVector2D P;
    if (!FloorPoint(P))
        return;
    if (HandleArchitectureDown(P))
        return;
    if (Tool == ERoomTool::WalkStart)
    {
        WalkPickPoint = P;
        return;
    }
    if (Tool == ERoomTool::PassageStart || Tool == ERoomTool::PassageEnd)
    {
        if (Tool == ERoomTool::PassageStart)
            PassageStart = P;
        else
            PassageEnd = P;
        Tool = ERoomTool::Select;
        Notice = TEXT("通路の端点を設定しました");
        return;
    }
    if (Tool == ERoomTool::Polygon)
    {
        if (bOrthogonalDrawing && !PolygonPoints.IsEmpty())
        {
            auto Last = PolygonPoints.Last();
            if (FMath::Abs(P.X - Last.X) > FMath::Abs(P.Y - Last.Y))
                P.Y = Last.Y;
            else
                P.X = Last.X;
        }
        P.X = FMath::GridSnap(P.X, bSnap ? 100. : 1.);
        P.Y = FMath::GridSnap(P.Y, bSnap ? 100. : 1.);
        if (PolygonPoints.IsEmpty() || !P.Equals(PolygonPoints.Last()))
            PolygonPoints.Add(P);
        return;
    }
    if (HoldingFurniture())
    {
        UpdatePointerPose();
        DropFurniture(ModifierKeys.Contains(EKeys::LeftShift) || ModifierKeys.Contains(EKeys::RightShift));
        return;
    }
    FHitResult Hit;
    GetHitResultUnderCursor(ECC_Visibility, false, Hit);
    SelectedColumn.Invalidate();
    SelectedLight.Invalidate();
    bRoomSelected = false;
    auto *Actor = Cast<AYFurnitureActor>(Hit.GetActor());
    Selected = Actor ? Actor->InstanceId : FGuid();
    if (Actor)
    {
        if (const auto *I = SelectedItem())
            ActiveRoomId = I->RoomId;
    }
    else
    {
        const FGuid Room = Projection->PickRoom(Hit.GetComponent());
        if (Room.IsValid())
            ActiveRoomId = Room;
        SelectedWall = Projection->PickWall(Hit.GetComponent());
        SelectedOpening.Invalidate();
        bRoomSelected = Room.IsValid();
    }
    Refresh();
    if (SelectedItem() && BeginFurnitureMove(Selected))
    {
        // Press-drag-release moves in one gesture; a plain click keeps the click-to-place hold.
        float MouseX = 0, MouseY = 0;
        GetMousePosition(MouseX, MouseY);
        FurniturePressAt = FVector2D(MouseX, MouseY);
        bFurniturePress = true;
    }
}
void ARoomController::LeftUp()
{
    if (Tool == ERoomTool::CameraOrbit || Tool == ERoomTool::CameraPan)
    {
        RightUp();
        return;
    }
    if (Tool == ERoomTool::SelectFurnitureSet)
    {
        FinishFurnitureGroup();
        return;
    }
    if (HandleArchitectureUp())
        return;
    if (Tool == ERoomTool::WalkStart && WalkPickPoint.IsSet())
    {
        FVector2D End;
        const FVector2D Start = *WalkPickPoint;
        WalkPickPoint.Reset();
        double Yaw = -90;
        if (FloorPoint(End) && (End - Start).Size() > 250)
            Yaw = FMath::RadiansToDegrees(FMath::Atan2(End.Y - Start.Y, End.X - Start.X));
        else
        {
            // Without a drag, face the middle of the room the point is in.
            for (const auto &R : Document.Get().Rooms)
                if (Yohaku::PointInRoom(R, Start))
                {
                    const auto To = (R.Min() + R.Max()) / 2 - Start;
                    if (To.SizeSquared() > 1)
                        Yaw = FMath::RadiansToDegrees(FMath::Atan2(To.Y, To.X));
                    ActiveRoomId = R.Id;
                    break;
                }
        }
        if (EnterWalkAt(Start, Yaw))
            Tool = ERoomTool::Select;
        return;
    }
    const bool Pressed = bFurniturePress;
    bFurniturePress = false;
    float MouseX = 0, MouseY = 0;
    if (Pressed && bDragging && GetMousePosition(MouseX, MouseY) &&
        FVector2D::DistSquared(FurniturePressAt, FVector2D(MouseX, MouseY)) >= 36)
    {
        UpdatePointerPose();
        DropFurniture();
    }
}

bool ARoomController::SnapFurniture() const
{
    return bSnap && !ModifierKeys.Contains(EKeys::LeftAlt) && !ModifierKeys.Contains(EKeys::RightAlt);
}
const Yohaku::FAsset *ARoomController::PreviewAsset() const
{
    const auto *Pose = DisplayPose();
    if (!Pose)
        return nullptr;
    if (PendingPlacementAsset.IsSet() && PendingPlacementAsset->Id == Pose->AssetId)
        return &PendingPlacementAsset.GetValue();
    return Document.Get().Asset(Pose->AssetId);
}
bool ARoomController::BeginFurnitureMove(FGuid Id)
{
    const auto *Item = Document.Get().Items.FindByPredicate([&](const auto &I) { return I.Id == Id; });
    if (!Item || Item->bPositionLocked)
        return false;
    Cancel();
    Selected = Id;
    Preview = *Item;
    bDragging = true;
    GrabOffset = FVector2D::ZeroVector;
    FVector2D P;
    HeldBaseHeight = Item->BaseHeight;
    double Height = 0; FString SurfaceName;
    if (FurniturePointer(P, Height, SurfaceName))
        GrabOffset = FVector2D(Item->X, Item->Z) - P;
    Notice = TEXT("左クリックで配置 / 右クリックで回転 / Escで戻す");
    return true;
}
FString ARoomController::FurniturePlacementError() const
{
    const auto *Asset = PreviewAsset();
    const auto *Room = Document.Get().Room(Preview.RoomId);
    if (!Asset || !Room)
        return TEXT("配置する家具と部屋を選んでください");
    if (!Yohaku::ContainsFootprint(*Room, Yohaku::Footprint(Preview, *Asset)))
        return TEXT("部屋の床に家具全体が収まる位置へ移動してください / Escで戻す");
    if (Preview.BaseHeight + Asset->Size.Z > Room->Height + .001) return TEXT("家具が天井を超えます");
    if (!PlacementSurfaceName.IsEmpty())
    {
        bool Fits = false;
        for (const auto &I : Document.Get().Items) Fits |= Yohaku::FurnitureSupports(Document.Get(), I, Preview, *Asset);
        if (!Fits) return TEXT("底面・脚が天板に収まる位置へ移動してください");
    }
    return FString();
}
bool ARoomController::DropFurniture(bool Repeat)
{
    if (!HoldingFurniture())
        return false;
    const bool Existing = bDragging;
    if (Existing)
    {
        const auto *Original = SelectedItem();
        if (Original && Original->X == Preview.X && Original->Z == Preview.Z && Original->Yaw == Preview.Yaw && Original->BaseHeight == Preview.BaseHeight &&
            Original->RoomId == Preview.RoomId)
        {
            Cancel();
            return true;
        }
    }
    const FString Invalid = FurniturePlacementError();
    if (!Invalid.IsEmpty())
    {
        Notice = Invalid;
        return false;
    }
    Yohaku::FEdit E;
    E.Type = Existing ? Yohaku::EEditType::Move : Yohaku::EEditType::Add;
    E.Target = Selected;
    E.Item = Preview;
    if (!Existing && PendingPlacementAsset.IsSet())
        E.Asset = PendingPlacementAsset.GetValue();
    if (!Execute(E))
        return false;
    Selected = Preview.Id;
    bDragging = false;
    PendingPlacementAsset.Reset();
    if (!Existing && Repeat)
    {
        Preview.Id = FGuid::NewGuid();
        Tool = ERoomTool::Place;
    }
    else
    {
        Tool = ERoomTool::Select;
        Projection->HideGhost();
    }
    Refresh();
    return true;
}
void ARoomController::CommitDrag()
{
    DropFurniture();
}
void ARoomController::RotateFurniture(double Degrees)
{
    if (HoldingFurniture())
    {
        Preview.Yaw -= FMath::DegreesToRadians(Degrees);
        if (bDragging)
            Projection->PreviewPose(Preview);
        else
            Projection->ShowGhost(Preview, PreviewAsset());
    }
    else if (const auto *I = SelectedItem())
        EditPose(I->X, I->Z, FMath::RadiansToDegrees(I->Yaw) - Degrees);
}
void ARoomController::RightDown()
{
    if (bBuildingWall || bPaintingCells || bMovingWall)
        return;
    bRightGesture = true;
    bRightMoved = false;
    bOrbit = false;
    float X = 0, Y = 0;
    GetMousePosition(X, Y);
    LastMouse = DragPointerStart = FVector2D(X, Y);
}
void ARoomController::RightUp()
{
    UpdateOrbit();
    if (bRightGesture && !bRightMoved && HoldingFurniture() && !bCameraPanFromTool &&
        !ModifierKeys.Contains(EKeys::LeftShift) && !ModifierKeys.Contains(EKeys::RightShift))
        RotateFurniture(45);
    if (bRightGesture && !bRightMoved && !bCameraPanFromTool)
    {
        if (bMovingColumn)
        {
            PreviewColumn.Yaw += UE_DOUBLE_PI / 4;
            Projection->PreviewColumn(PreviewColumn);
        }
        else if (bMovingLight && !PreviewLight.bSwitch)
        {
            PreviewLight.Yaw += UE_DOUBLE_PI / 4;
            Projection->PreviewLight(PreviewLight);
        }
    }
    bOrbit = bRightGesture = false;
    bCameraPanFromTool = false;
}
void ARoomController::UpdateOrbit()
{
    if (!bRightGesture)
        return;
    float X = 0, Y = 0;
    if (!GetMousePosition(X, Y))
        return;
    const FVector2D Mouse(X, Y);
    if (!bRightMoved && FVector2D::DistSquared(Mouse, DragPointerStart) < 16)
        return;
    bRightMoved = bOrbit = true;
    const FVector2D Delta = Mouse - LastMouse;
    LastMouse = Mouse;
    if (bCameraPanFromTool || ModifierKeys.Contains(EKeys::LeftShift) || ModifierKeys.Contains(EKeys::RightShift))
    {
        const FVector Right = ViewCamera->GetActorRightVector(),
                      Forward = FVector::CrossProduct(FVector::UpVector, Right);
        CameraTarget -= Right * Delta.X * Distance * .001;
        CameraTarget += Forward * Delta.Y * Distance * .001;
    }
    else
    {
        OrbitYaw -= Delta.X * .25;
        OrbitPitch = FMath::Clamp(OrbitPitch + Delta.Y * .2, 15.0, 89.0);
    }
    UpdateCamera();
}
void ARoomController::UpdatePointerPose()
{
    if (bShowResearch || bShowBrowser)
        return;
    Projection->SetBuildGrid(bShowGrid && (Tool == ERoomTool::DrawWall || Tool == ERoomTool::AddRoom ||
                                           Tool == ERoomTool::EraseWall || Tool == ERoomTool::PaintSurface ||
                                           Tool == ERoomTool::MoveRoom || Tool == ERoomTool::MoveWall ||
                                           Tool == ERoomTool::Polygon || Tool == ERoomTool::PlaceDoor ||
                                           Tool == ERoomTool::PlaceWindow || Tool == ERoomTool::PlaceColumn ||
                                           bMovingWall || bMovingColumn));
    if (FurnitureGroupStart.IsSet() && !bRightGesture)
        UpdateFurnitureGroup();
    if (UpdateArchitecturePointer())
        return;
    FVector2D P;
    double BaseHeight = HeldBaseHeight; FString SurfaceName;
    if (HoldingFurniture() && !bRightGesture && FurniturePointer(P, BaseHeight, SurfaceName))
        UpdateFurniturePose(P, BaseHeight, SurfaceName);
}

void ARoomController::UpdateFurniturePose(FVector2D P, double BaseHeight, const FString &SurfaceName)
{
    const bool OnSurface = !SurfaceName.IsEmpty();
    // A grab offset measured on another plane can push the feet off the target surface.
    if (bDragging && (!OnSurface || FMath::IsNearlyEqual(BaseHeight, HeldBaseHeight, .001)))
        P += GrabOffset;
    const bool SnapOnFloor = SnapFurniture() && !OnSurface;
    const double Step = SnapOnFloor ? 100 : .001;
    Preview.X = FMath::GridSnap(P.X, Step);
    Preview.Z = FMath::GridSnap(P.Y, Step);
    Preview.BaseHeight = BaseHeight;
    PlacementSurfaceName = SurfaceName;
    for (const auto &R : Document.Get().Rooms)
        if (Yohaku::PointInRoom(R, {Preview.X, Preview.Z}))
        {
            Preview.RoomId = R.Id;
            break;
        }
    // Within 8cm of a wall face the piece sits flush against it (Alt bypasses, like the grid).
    if (SnapOnFloor)
        if (const auto *Asset = PreviewAsset())
        {
            auto Probe = Preview;
            Probe.X = P.X;
            Probe.Z = P.Y;
            Preview = Yohaku::SnapToWalls(Document.Get(), Preview, Probe, *Asset);
        }
    if (bDragging)
        Projection->PreviewPose(Preview);
    else
        Projection->ShowGhost(Preview, PreviewAsset());
}
void ARoomController::PlayerTick(float Dt)
{
    Super::PlayerTick(Dt);
    if (bInitialCameraFitPending && Widget.IsValid() && Widget->GetCachedGeometry().GetLocalSize().X > 0)
    {
        bInitialCameraFitPending = false;
        View(0);
    }
    TickPerformanceSmokeTest();
    TickAutosave();
    TickArrangement();
    TickArrangeTaste();
    if (Research)
    {
        Research->PollGenerationQueue();
        for (const auto &Done : Research->TakeFinished())
        {
            // In the background the OS tells the user; in front, the ready toast / notice does.
            if (!FApp::IsUnattended() && !FSlateApplication::Get().IsActive())
                YohakuDesktop::Notify(Done.bSucceeded ? TEXT("3D家具ができました") : TEXT("3D家具を作れませんでした"),
                                      Done.bSucceeded ? FString::Printf(TEXT("「%s」をYOHAKUで配置できます"), *Done.Name)
                                                      : FString::Printf(TEXT("「%s」: %s"), *Done.Name, *Done.Status.Left(120)));
            if (!Done.bSucceeded)
            {
                // A card that stays until closed: a 4-second notice was easy to miss while generating in the background.
                const int32 Others = FailedGeneration.IsSet() ? FailedGeneration->Others + 1 : 0;
                FailedGeneration = FGenerationFailureNotice{Done.Name, DescribeGenerationFailure(Done.Status), Done.Status,
                                                            Done.Details, Done.Job, Others};
                bShowFailureDetails = false;
            }
        }
        if (LastLibraryRevision != Research->GenerationQueue().LibraryRevision)
        {
            LastLibraryRevision = Research->GenerationQueue().LibraryRevision;
            FSlateApplication::Get().DismissAllMenus();
            TSet<FString> Known;
            for (const auto &A : ModelLibrary)
                Known.Add(A.Id);
            const auto TextBefore = Yohaku::FTextModels::List();
            for (const auto &A : TextBefore)
                Known.Add(A.Id);
            ReloadModelLibrary();
            // Announce what just finished so it can be placed without opening the generation dialog.
            for (const auto &A : ModelLibrary)
                if (!Known.Contains(A.Id))
                    ReadyModel = A;
            for (const auto &A : Yohaku::FTextModels::List())
                if (!Known.Contains(A.Id))
                    ReadyModel = A;
            if (ReadyModel.IsSet() && !Known.Contains(ReadyModel->Id))
                ReadyModelAt = FPlatformTime::Seconds();
        }
    }
    // Local AI and the 3D view share one 8 GB GPU. The generation models (ADR-043) need almost all of it: with the
    // view drawing, a cut-out took 80 s instead of 2 s. Focus mode is therefore not optional while generating.
    // -YohakuRenderWhileGenerating keeps the view drawing for measurements.
    const bool Generating = Research && Research->HasGenerationWork();
    const bool Background = !FApp::IsUnattended() && !FSlateApplication::Get().IsActive() &&
                            !FParse::Param(FCommandLine::Get(), TEXT("YohakuRenderWhileGenerating"));
    if (Generating && !bGenerationFocus && !FApp::IsUnattended() && !FParse::Param(FCommandLine::Get(), TEXT("YohakuRenderWhileGenerating")))
        SetGenerationFocus(true);
    if (bGenerationFocus && !Generating)
        SetGenerationFocus(false); // done: back to the room, where the ready / failure card waits
    if (GEngine && GEngine->GameViewport)
        GEngine->GameViewport->bDisableWorldRendering =
            Generating && ((bGenerationFocus && FPlatformTime::Seconds() - GenerationFocusStarted > 2.) || (!bGenerationFocus && (bShowResearch && Research->LocalGeneration.Busy())) || (!bGenerationFocus && Background));
    if (GEngine && Generating)
    {
        if (!bGenerationFrameLimit)
        {
            GenerationPreviousMaxFPS = GEngine->GetMaxFPS();
            bGenerationFrameLimit = true;
        }
        const float Cap = 30.f;
        const float Target = GenerationPreviousMaxFPS > 0.f ? FMath::Min(GenerationPreviousMaxFPS, Cap) : Cap;
        if (GEngine->GetMaxFPS() != Target)
            GEngine->SetMaxFPS(Target);
    }
    else if (GEngine && !Generating && bGenerationFrameLimit)
    {
        GEngine->SetMaxFPS(GenerationPreviousMaxFPS);
        bGenerationFrameLimit = false;
    }
    if (bWalking) TickWalk(Dt);
    else { TickCameraKeys(Dt); UpdateOrbit(); UpdatePointerPose(); }
    if (!Projection->RenderError.IsEmpty())
        Notice = Projection->RenderError;
    if (Notice != ShownNotice)
    {
        ShownNotice = Notice;
        NoticeChangedAt = FPlatformTime::Seconds();
    }
    Projection->TickDoors(Dt);
    Projection->SetFirstPerson(bWalking);
    Projection->Cutaway(ViewCamera->GetActorLocation());
}
void ARoomController::ToggleInterface()
{
    bHideInterface = !bHideInterface;
    Notice = bHideInterface ? TEXT("画面表示を隠しました（Tab / Escで戻す）") : TEXT("画面表示を戻しました");
}
void ARoomController::ToggleFullscreen()
{
    if (GEngine && GEngine->GameViewport)
        GEngine->GameViewport->HandleToggleFullscreenCommand();
}
bool ARoomController::IsFullscreen() const
{
    return GEngine && GEngine->GameViewport && GEngine->GameViewport->IsFullScreenViewport();
}
bool ARoomController::NoticeVisible() const
{
    return !Notice.IsEmpty() && Notice == ShownNotice && FPlatformTime::Seconds() - NoticeChangedAt < 4.0;
}
void ARoomController::TickCameraKeys(float Dt)
{
    if (CameraKeys.IsEmpty())
        return;
    const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
    const FString Type = Focus.IsValid() ? Focus->GetTypeAsString() : FString();
    if (!FSlateApplication::Get().IsActive() || bShowResearch || bShowBrowser || bShowSettings || Type.Contains(TEXT("EditableText")) ||
        Type.Contains(TEXT("SpinBox")))
    {
        CameraKeys.Reset();
        return;
    }
    const auto Held = [this](FKey A, FKey B) { return CameraKeys.Contains(A) || CameraKeys.Contains(B) ? 1. : 0.; };
    const double Forward = Held(EKeys::W, EKeys::Up) - Held(EKeys::S, EKeys::Down);
    const double Side = Held(EKeys::D, EKeys::Right) - Held(EKeys::A, EKeys::Left);
    // Screen-relative ground plane: "forward" is where the camera looks, flattened to the floor.
    const double Yaw = FMath::DegreesToRadians(OrbitYaw + 180);
    const FVector Ahead(FMath::Cos(Yaw), FMath::Sin(Yaw), 0), Right(-Ahead.Y, Ahead.X, 0);
    const FVector Direction = (Ahead * Forward + Right * Side).GetClampedToMaxSize(1.);
    if (Direction.IsNearlyZero())
        return;
    const bool Fast = ModifierKeys.Contains(EKeys::LeftShift) || ModifierKeys.Contains(EKeys::RightShift);
    // Speed scales with zoom so a close view stays controllable and an overview still moves quickly.
    const double Speed = FMath::Clamp(Distance * .9, 120., 2400.) * (Fast ? 2.5 : 1.);
    CameraTarget += Direction * Speed * FMath::Clamp(double(Dt), 0., .1);
    UpdateCamera();
}
void ARoomController::UpdateCamera()
{
    if (bWalking)
    {
        FVector Location = WalkSeat.IsSet() ? WalkSeat->EyeLocation(PersonHeightCm) :
            FVector(WalkPosition.X / 10, WalkPosition.Y / 10, PersonHeightCm * .93);
        double Pitch = WalkPitch, Yaw = WalkYaw;
        if (const auto *Motion = WalkSeatMotion.GetPtrOrNull())
        {
            const double T = Motion->Elapsed / Motion->Duration();
            const double Blend = FMath::SmoothStep(0., 1., T);
            Location = Motion->Position(Location, T);
            Yaw += Motion->FromYawOffset * (1. - Blend);
            const double Nod = Motion->bStandingUp && Motion->bLean
                ? 9. * FMath::Sin(UE_DOUBLE_PI * FMath::Clamp(T * 1.4, 0., 1.))
                : Motion->bStandingUp ? 0. : 5. * FMath::Sin(UE_DOUBLE_PI * T);
            Pitch += Motion->FromPitchOffset * (1. - Blend) - Nod;
        }
        ViewCamera->SetActorLocation(Location);
        ViewCamera->SetActorRotation(FRotator(FMath::Clamp(Pitch, -85., 85.), Yaw, 0));
        return;
    }
    const double Y = FMath::DegreesToRadians(OrbitYaw), P = FMath::DegreesToRadians(OrbitPitch);
    const FVector At =
        CameraTarget + Distance * FVector(FMath::Cos(P) * FMath::Cos(Y), FMath::Cos(P) * FMath::Sin(Y), FMath::Sin(P));
    ViewCamera->SetActorLocation(At);
    ViewCamera->SetActorRotation((CameraTarget - At).Rotation());
}
void ARoomController::ZoomIn()
{
    Distance = FMath::Clamp(Distance * .9, 120.0, 4000.0);
    UpdateCamera();
}
void ARoomController::ZoomOut()
{
    Distance = FMath::Clamp(Distance / .9, 120.0, 4000.0);
    UpdateCamera();
}
void ARoomController::View(int32 P)
{
    if (P == 2) { EnterWalk(); return; }
    if (bWalking) ExitWalk();
    auto Minimum = CurrentRoom().Min(), Maximum = CurrentRoom().Max();
    if (P != 2)
        for (const auto &R : Document.Get().Rooms)
        {
            Minimum.X = FMath::Min(Minimum.X, R.Min().X);
            Minimum.Y = FMath::Min(Minimum.Y, R.Min().Y);
            Maximum.X = FMath::Max(Maximum.X, R.Max().X);
            Maximum.Y = FMath::Max(Maximum.Y, R.Max().Y);
        }
    OrbitPitch = P == 1 ? 89 : P == 2 ? 18 : 54;
    OrbitYaw = -90;
    if (P == 2)
    {
        const auto Center = (Minimum + Maximum) / 20;
        CameraTarget = FVector(Center.X, Center.Y, 45);
        Distance = 480;
    }
    else
    {
        double Height = 0;
        for (const auto &R : Document.Get().Rooms)
            Height = FMath::Max(Height, R.Height / 10);
        const FBox Bounds(FVector(Minimum.X / 10 - 8, Minimum.Y / 10 - 8, 0),
                          FVector(Maximum.X / 10 + 8, Maximum.Y / 10 + 8, Height));
        int32 Width = 0, HeightPixels = 0;
        GetViewportSize(Width, HeightPixels);
        const double Aspect = Width > 0 && HeightPixels > 0 ? double(Width) / HeightPixels : 1.6;
        const auto *Camera = ViewCamera->GetCameraComponent();
        const double TanVertical = FMath::Tan(FMath::DegreesToRadians(Camera->FieldOfView / 2.)) / Camera->AspectRatio;
        const auto Frame = YohakuUI::FrameRoom(
            Bounds, FRotator(-OrbitPitch, OrbitYaw + 180, 0), TanVertical * Aspect, TanVertical,
            Widget.IsValid() ? Widget->CameraCanvasRect() : FBox2D(FVector2D(.05, .10), FVector2D(.95, .76)));
        CameraTarget = Frame.Target;
        Distance = Frame.Distance;
    }
    UpdateCamera();
}
void ARoomController::SetRoom(double W, double D, double H)
{
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Room;
    E.RoomId = ActiveRoomId;
    E.Width = W;
    E.Depth = D;
    E.Height = H;
    if (CurrentRoom().Polygon.Num() != 4)
    {
        E.Type = Yohaku::EEditType::SetPolygon;
        E.Room = CurrentRoom();
        E.Room.Height = H;
    }
    if (Execute(E))
        View(0);
}
void ARoomController::SetFinish(int32 F)
{
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Surface;
    E.RoomId = ActiveRoomId;
    E.WallId = SelectedWall;
    E.Surface = Surface;
    E.Finish = F;
    Execute(E);
}
void ARoomController::EditPose(double X, double Z, double Yaw)
{
    if (!SelectedItem())
        return;
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Move;
    E.Target = Selected;
    E.Item = *SelectedItem();
    E.Item.X = X;
    E.Item.Z = Z;
    E.Item.Yaw = FMath::DegreesToRadians(Yaw);
    Execute(E);
}
void ARoomController::ChangeVariant(Yohaku::EVariant V)
{
    if (bKeepWallDistance && !SelectedWall.IsValid())
    {
        Notice = TEXT("基準壁を選択してください");
        return;
    }
    if (!SelectedItem())
        return;
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Replace;
    if (bKeepWallDistance)
        E.AnchorWallId = SelectedWall;
    E.Target = Selected;
    E.Item.AssetId = Yohaku::VariantId(V);
    Execute(E);
}
void ARoomController::Rotate()
{
    if (const auto *C = SelectedColumnData())
    {
        auto Next = *C;
        Next.Yaw += UE_DOUBLE_PI / 4;
        EditColumn(Next);
        return;
    }
    if (const auto *L = SelectedLightData())
    {
        auto Next = *L;
        Next.Yaw += UE_DOUBLE_PI / 4;
        EditLight(Next);
        return;
    }
    if (HoldingFurniture())
    {
        RotateFurniture(45);
        return;
    }
    if (const auto *I = SelectedItem())
        EditPose(I->X, I->Z, FMath::RadiansToDegrees(I->Yaw) + 45);
}
void ARoomController::Duplicate()
{
    if (const auto *C = SelectedColumnData())
    {
        auto Next = *C;
        Cancel();
        Next.Id = FGuid::NewGuid();
        PreviewColumn = Next;
        SelectedColumn = Next.Id;
        bMovingColumn = true;
        bDragMoved = true;
        GrabOffset = FVector2D::ZeroVector;
        Notice = TEXT("左クリックで複製を配置 / 右クリックで回転 / Escで取消");
        return;
    }
    if (const auto *L = SelectedLightData())
    {
        auto Next = *L;
        Cancel();
        Next.Id = FGuid::NewGuid();
        PreviewLight = Next;
        SelectedLight = Next.Id;
        bMovingLight = true;
        bDragMoved = true;
        GrabOffset = FVector2D::ZeroVector;
        Notice = TEXT("左クリックで複製を配置 / 右クリックで回転 / Escで取消");
        return;
    }
    const auto *I = SelectedItem();
    if (!I)
        return;
    auto Copy = *I;
    Cancel();
    Copy.Id = FGuid::NewGuid();
    Copy.bPositionLocked = false;
    Preview = Copy;
    Tool = ERoomTool::Place;
    Notice = TEXT("左クリックで複製を配置 / 右クリックで回転 / Escで取消");
}

void ARoomController::DeleteSelected()
{
    if (SelectedColumn.IsValid() || SelectedLight.IsValid())
    {
        Yohaku::FEdit E;
        E.Type = SelectedColumn.IsValid() ? Yohaku::EEditType::RemoveColumn : Yohaku::EEditType::RemoveLight;
        E.Target = SelectedColumn.IsValid() ? SelectedColumn : SelectedLight;
        Cancel();
        Execute(E);
        return;
    }
    if (SelectedOpening.IsValid())
    {
        RemoveOpening();
        return;
    }

    if (!SelectedItem())
        return;
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Remove;
    E.Target = Selected;
    Execute(E);
    Selected.Invalidate();
}
void ARoomController::Undo()
{
    Cancel();
    Document.Undo();
    Refresh();
}
void ARoomController::Redo()
{
    Cancel();
    Document.Redo();
    Refresh();
}
void ARoomController::Cancel()
{
    if (bWalking) ExitWalk();
    WalkKeys.Reset();
    bOrbit = bRightGesture = bRightMoved = false;
    PendingPlacementAsset.Reset();
    HeldBaseHeight = 0; PlacementSurfaceName.Reset();
    bCameraPanFromTool = false;
    bMovingWall = false;
    bVertexWallDrag = false;
    bMovingColumn = false;
    bMovingLight = false;
    WallPreview.Reset();
    OpeningDraft.Reset();
    bWallPreviewValid = false;
    bDragging = false;
    bBuildingWall = bPaintingCells = false;
    LengthEntry.Reset();
    bFurniturePress = false;
    FurnitureSelection.Reset();
    FurnitureGroupStart.Reset();
    FurnitureGroupPreview.Reset();
    MeasureStart.Reset();
    MeasureEnd.Reset();
    WalkPickPoint.Reset();
    PolygonPoints.Reset();
    Tool = ERoomTool::Select;
    if (Projection)
    {
        Projection->HideGhost();
        Refresh();
    }
    Notice.Reset();
}
void ARoomController::TickAutosave()
{
    if (!bAutosave || !GetWorld())
        return;
    const double Now = FPlatformTime::Seconds();
    if (Now < AutosaveCheckAt)
        return;
    AutosaveCheckAt = Now + 1;
    if (!Document.Dirty())
    {
        AutosaveSeen.Reset();
        return;
    }
    // Save only after the committed scene has stayed the same for 3 seconds, so a run of edits is one write.
    const FString Current = Yohaku::Encode(Document.Get());
    if (Current != AutosaveSeen)
    {
        AutosaveSeen = Current;
        AutosaveChangedAt = Now;
        return;
    }
    if (Now - AutosaveChangedAt < 3 || Now < AutosaveRetryAt)
        return;
    Save(true);
    if (Document.Dirty())
        AutosaveRetryAt = Now + 30; // the failure is already shown in Notice; do not repeat it every second
}
void ARoomController::Save(bool bQuiet, const FString &ExpectedActiveId)
{
    if (OpenLayoutId.IsEmpty() || (!ExpectedActiveId.IsEmpty() && ExpectedActiveId != OpenLayoutId))
    {
        Notice = TEXT("元のレイアウトに上書きできません。ファイル → 別名で保存から編集内容を保存できます");
        return;
    }
    // Cancel only resets tool state; an automatic save must not interrupt the operation in progress.
    if (!bQuiet)
        Cancel();
    FString Error;
    FString Json = Yohaku::Encode(Document.Get());
    if (Yohaku::FLayoutStorage::Save(Json, Error, OpenLayoutId, &OpenLayoutContents,
        [this](FString &Failure) { return ValidateLayoutModels(Failure); }))
    {
        OpenLayoutContents = MoveTemp(Json);
        Document.MarkSaved();
        if (!bQuiet)
            Notice = TEXT("このPCに保存しました");
    }
    else
        Notice = Error + TEXT("。ファイル → 別名で保存から編集内容を保存できます");
}
bool ARoomController::ValidateLayoutModels(FString &Error) const
{
    for (const auto &A : Document.Get().Assets)
        if ((A.bGeneratedStudy || A.Id.StartsWith(TEXT("text-v2-"))) &&
            (!Yohaku::IsGeneratedModelFileId(A.Id) || Document.Get().UsesAsset(A.Id)))
        {
            Yohaku::FAsset Verified;
            const bool Valid = A.Id.StartsWith(TEXT("text-v2-")) ? Yohaku::FTextModels::Resolve(A.Id,A.ManifestHash,Verified,Error)
                : Yohaku::FLocalModels::Resolve(A.Id,A.ManifestHash,Verified,Error);
            if (!Valid) return false;
        }
    return true;
}
bool ARoomController::SaveLayoutAs()
{
    FString Error, Id;
    const FString Name = Yohaku::FLayoutStorage::NextName();
    FString Json = Yohaku::Encode(Document.Get());
    if (!Yohaku::FLayoutStorage::Create(Name, Json, Id, Error, true, [this, &Json](FString &Failure) {
        Yohaku::FScene Verified;
        return Document.ReadLayout(Json, Verified, Failure);
    }))
    {
        Notice = TEXT("別名で保存できません: ") + Error;
        return false;
    }
    OpenLayoutId = MoveTemp(Id);
    OpenLayoutContents = MoveTemp(Json);
    Document.MarkSaved();
    AutosaveSeen.Reset();
    Notice = FString::Printf(TEXT("「%s」として保存しました"), *Name);
    return true;
}
void ARoomController::Load()
{
    if (Document.Dirty() && LoadArmedUntil < GetWorld()->GetTimeSeconds())
    {
        LoadArmedUntil = GetWorld()->GetTimeSeconds() + 6;
        Notice = TEXT("未保存の変更があります。6秒以内にもう一度「読込」で破棄して読み込みます");
        return;
    }
    LoadArmedUntil = 0;
    Cancel();
    FString Json, Error;
    const FString Id = OpenLayoutId;
    if (Yohaku::FLayoutStorage::LoadId(Id, Json, Error) && Document.ReplaceLoaded(Json, Error))
    {
        OpenLayoutId = Id;
        OpenLayoutContents = MoveTemp(Json);
        Selected.Invalidate();
        Refresh();
        View(0);
        Notice = TEXT("保存したレイアウトを読み込みました");
    }
    else
        Notice = Error;
}
namespace
{
// Keep the open layout's changes before another layout replaces the scene.
bool KeepOpenLayout(ARoomController &C)
{
    if (!C.Document.Dirty()) return true;
    C.Save(true);
    if (!C.Document.Dirty()) return true;
    C.Notice = TEXT("今のレイアウトを保存できないため、中止しました: ") + C.Notice;
    return false;
}
bool AskYesNo(const FString &Message)
{
    if (FApp::IsUnattended()) return false;
#if PLATFORM_WINDOWS
    return ::MessageBoxW(::GetActiveWindow(), *Message, TEXT("余白 — レイアウト"), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
#else
    return FMessageDialog::Open(EAppMsgType::YesNo, FText::FromString(Message)) == EAppReturnType::Yes;
#endif
}
} // namespace
void ARoomController::NewLayout(bool bKeepRooms)
{
    Cancel();
    if (!KeepOpenLayout(*this)) return;
    FString Id, Error;
    Yohaku::FScene Start;
    if (bKeepRooms)
    {
        Start = Document.Get();
        Start.Items.Reset();
        Start.Assets = Yohaku::FScene().Assets; // the built-in catalog every layout carries; the rest belonged to furniture
    }
    const FString Name = Yohaku::FLayoutStorage::NextName(), Json = Yohaku::Encode(Start);
    if (!Yohaku::FLayoutStorage::Create(Name, Json, Id, Error, true)) { Notice = Error; return; }
    Document.ApplyLoaded(MoveTemp(Start));
    OpenLayoutId = Id;
    OpenLayoutContents = Json;
    Selected.Invalidate();
    AutosaveSeen.Reset();
    Refresh();
    View(0);
    Notice = FString::Printf(TEXT("新しいレイアウト「%s」を作りました%s"), *Name, bKeepRooms ? TEXT("（部屋はそのまま・家具なし）") : TEXT(""));
}
void ARoomController::OpenLayout(const FString &Id)
{
    if (Id == OpenLayoutId) return;
    Cancel();
    if (!KeepOpenLayout(*this)) return;
    FString Json, Error;
    Yohaku::FScene Next;
    if (!Yohaku::FLayoutStorage::LoadId(Id, Json, Error) || !Document.ReadLayout(Json, Next, Error) ||
        !Yohaku::FLayoutStorage::SetActive(Id, Error))
    {
        Notice = TEXT("レイアウトを開けません: ") + Error;
        return;
    }
    Document.ApplyLoaded(MoveTemp(Next));
    OpenLayoutId = Id;
    OpenLayoutContents = MoveTemp(Json);
    Selected.Invalidate();
    AutosaveSeen.Reset();
    Refresh();
    View(0);
    const auto Layouts = Yohaku::FLayoutStorage::List();
    const auto *Opened = Layouts.FindByPredicate([&](const auto &Layout) { return Layout.Id == Id; });
    Notice = Opened ? FString::Printf(TEXT("「%s」を開きました"), *Opened->Name) : TEXT("レイアウトを開きました");
}
bool ARoomController::RenameLayout(const FString &Id, const FString &Name)
{
    FString Error;
    if (!Yohaku::FLayoutStorage::Rename(Id, Name, Error)) { Notice = Error; return false; }
    Notice = FString::Printf(TEXT("名前を「%s」にしました"), *Name);
    return true;
}
void ARoomController::DeleteLayout(const FString &Id, bool bConfirmed)
{
    if (Id == OpenLayoutId) { Notice = TEXT("このウィンドウで編集中のレイアウトは削除できません"); return; }
    FString Name;
    for (const auto &S : Yohaku::FLayoutStorage::List())
        if (S.Id == Id) Name = S.Name;
    if (Name.IsEmpty()) { Notice = TEXT("そのレイアウトは見つかりません"); return; }
    if (!bConfirmed && !AskYesNo(FString::Printf(TEXT("レイアウト「%s」を削除しますか？\nファイルはごみ箱へ移動します。"), *Name)))
        return;
    FString Error;
    Notice = Yohaku::FLayoutStorage::Remove(Id, Error) ? FString::Printf(TEXT("「%s」をごみ箱へ移動しました"), *Name) : Error;
}
FString ARoomController::Status() const
{
    if (HoldingFurniture() && Preview.BaseHeight > 0)
        return FString::Printf(TEXT("床から %.1f cm / %s / 左クリックで配置・Escで取消"), Preview.BaseHeight / 10,
            PlacementSurfaceName.IsEmpty() ? TEXT("高さを保持") : *PlacementSurfaceName);
    const auto &W = CachedWarnings;
    const FString Message = !Notice.IsEmpty() ? Notice
                            : W.IsEmpty()     ? TEXT("検証用レイアウト / 掲載値・形状・素材は正式採用前")
                                              : W[0].Message;
    return FString::Printf(TEXT("%s  |  %d点  |  %d件の形状警告（近似）\n%s"),
                           Document.Dirty() ? TEXT("未保存") : TEXT("このPCに保存済み"), Document.Get().Items.Num(),
                           W.Num(), *Message);
}

const Yohaku::FRoom &ARoomController::CurrentRoom() const
{
    const auto *R = Document.Get().Room(ActiveRoomId);
    return R ? *R : Document.Get().Rooms[0];
}
void ARoomController::ChooseRoom(FGuid Id)
{
    if (!Document.Get().Room(Id))
        return;
    Cancel();
    ActiveRoomId = Id;
    SelectedWall.Invalidate();
    SelectedOpening.Invalidate();
    Surface = Yohaku::ESurface::Floor;
    View(0);
}
void ARoomController::StartPolygon(bool Replace)
{
    Cancel();
    bReplacePolygon = Replace;
    Tool = ERoomTool::Polygon;
    View(1);
    Notice = TEXT("頂点をクリックして輪郭を描き、下の「輪郭を確定」で閉じます。Escで取消");
}
void ARoomController::FinishPolygon()
{
    if (Tool != ERoomTool::Polygon)
        return;
    Yohaku::FRoom Room = CurrentRoom();
    Room.Polygon = PolygonPoints;
    if (Room.Polygon.Num() > 1 && Room.Polygon.Last().Equals(Room.Polygon[0]))
        Room.Polygon.Pop();
    double Area = 0;
    for (int32 I = 0; I < Room.Polygon.Num(); ++I)
    {
        const auto A = Room.Polygon[I], B = Room.Polygon[(I + 1) % Room.Polygon.Num()];
        Area += A.X * B.Y - A.Y * B.X;
    }
    if (Area < 0)
        Algo::Reverse(Room.Polygon);
    Yohaku::FEdit E;
    E.RoomId = ActiveRoomId;
    E.Type = bReplacePolygon ? Yohaku::EEditType::SetPolygon : Yohaku::EEditType::AddRoom;
    if (!bReplacePolygon)
    {
        Room.Walls.Reset();
        Room.Walls.SetNum(Room.Polygon.Num());
        Room.Id = FGuid::NewGuid();
        Room.Name = FString::Printf(TEXT("部屋%d"), Document.Get().Rooms.Num() + 1);
    }
    E.Room = Room;
    if (Execute(E))
    {
        PolygonPoints.Reset();
        Tool = ERoomTool::Select;
        ChooseRoom(Room.Id);
    }
}
void ARoomController::RemoveRoom()
{
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::RemoveRoom;
    E.RoomId = ActiveRoomId;
    Cancel();
    if (Execute(E))
        ChooseRoom(Document.Get().Rooms[0].Id);
}
void ARoomController::SetWindowType(Yohaku::EWindowType Type)
{
    const auto Preset = Yohaku::WindowDefaults(Type);
    const auto *Existing = Document.Get().Openings.FindByPredicate([&](const auto &O) { return O.Id == SelectedOpening; });
    if (Existing && Existing->Kind == Yohaku::EOpeningKind::Window)
    {
        Yohaku::FEdit Edit;
        Edit.Type = Yohaku::EEditType::Opening;
        Edit.Opening = *Existing;
        Edit.Opening.WindowType = Type;
        Edit.Opening.Width = Preset.Width; Edit.Opening.Height = Preset.Height; Edit.Opening.Sill = Preset.Sill;
        const FGuid Id = Existing->Id;
        Execute(Edit);
        SelectOpening(Id);
        return;
    }
    SetTool(ERoomTool::PlaceWindow);
    OpeningWindowType = Type;
    OpeningWidth = WindowWidth > 0 ? WindowWidth : Preset.Width; OpeningHeight = Preset.Height; OpeningSill = Preset.Sill;
    OpeningDraft->WindowType = Type;
    Notice = Yohaku::WindowTypeName(Type) + TEXT(" / 壁に合わせてクリック / Escで取消");
}
void ARoomController::AddOpening(Yohaku::EOpeningKind Kind)
{
    if (!SelectedWall.IsValid())
    {
        Notice = TEXT("開口を作る壁を選択してください");
        return;
    }
    const auto *Current = Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == SelectedOpening; });
    Yohaku::FOpening O = Current ? *Current : Yohaku::FOpening();
    O.WallId = SelectedWall;
    O.OtherWallId.Invalidate();
    O.Kind = Kind;
    O.WindowType = Kind == Yohaku::EOpeningKind::Window ? OpeningWindowType : Yohaku::EWindowType::Generic;
    // Editing a placed door keeps its style; a new one uses the chosen style.
    O.DoorType = Kind == Yohaku::EOpeningKind::Window ? Yohaku::EDoorType::Hinged : Current ? Current->DoorType : DraftDoorType;
    O.Offset = OpeningOffset;
    O.Width = OpeningWidth;
    O.Height = OpeningHeight;
    O.Sill = Kind == Yohaku::EOpeningKind::Door ? 0 : OpeningSill;
    O.HingeAtEnd = bHingeAtEnd;
    O.SwingInward = bSwingInward;
    auto Ws = Yohaku::Walls(Document.Get());
    const auto *W = Ws.FindByPredicate([&](const auto &V) { return V.Id == SelectedWall; });
    if (!W)
        return;
    for (const auto &Other : Ws)
        if (Other.RoomId != W->RoomId && Other.A.Equals(W->B, .001) && Other.B.Equals(W->A, .001))
        {
            O.OtherWallId = Other.Id;
            break;
        }
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Opening;
    E.Opening = O;
    Cancel();
    if (Execute(E))
    {
        SelectedOpening = O.Id;
        SelectOpening(O.Id);
    }
    else if (SelectedOpening.IsValid())
        SelectOpening(SelectedOpening);
}
void ARoomController::SelectOpening(FGuid Id)
{
    const auto *O = Document.Get().Openings.FindByPredicate([&](const auto &V) { return V.Id == Id; });
    if (!O)
    {
        SelectedOpening.Invalidate();
        return;
    }
    SelectedOpening = Id;
    SelectedWall = O->WallId;
    OpeningOffset = O->Offset;
    OpeningWidth = O->Width;
    OpeningHeight = O->Height;
    OpeningSill = O->Sill;
    OpeningWindowType = O->WindowType;
    bHingeAtEnd = O->HingeAtEnd;
    bSwingInward = O->SwingInward;
    for (const auto &W : Yohaku::Walls(Document.Get()))
        if (W.Id == O->WallId)
            ActiveRoomId = W.RoomId;
}
void ARoomController::RemoveOpening()
{
    if (!SelectedOpening.IsValid())
        return;
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::RemoveOpening;
    E.Target = SelectedOpening;
    Cancel();
    if (Execute(E))
        SelectedOpening.Invalidate();
}
void ARoomController::CheckPassage()
{
    if (!PassageStart.IsSet() || !PassageEnd.IsSet())
    {
        Notice = TEXT("床をクリックして通路の始点と終点を指定してください");
        return;
    }
    Cancel();
    PassageResult = Yohaku::Passage(Document.Get(), PassageStart.GetValue(), PassageEnd.GetValue(), PassageWidth);
    Notice = PassageResult.Message;
}
void ARoomController::StartPlacementAsset(const FString &Id)
{
    if (!Document.Get().Asset(Id))
    {
        Notice = TEXT("配置する家具版がありません");
        return;
    }
    Cancel();
    Tool = ERoomTool::Place;
    Preview = Yohaku::FItem();
    Preview.AssetId = Id;
    Preview.RoomId = ActiveRoomId;
    Preview.Yaw = PI;
    Notice = TEXT("床をクリックして試作を配置 / 掲載寸法に合わせた形状・素材と背面は未検証");
}
void ARoomController::ReloadModelLibrary(bool RebuildCatalog)
{
    FString Error;
    auto Loaded = Yohaku::FLocalModels::List(false, &Error);
    if (!Error.IsEmpty()) { Notice = Error; return; }
    ModelLibrary = MoveTemp(Loaded);
    if (RebuildCatalog && Widget.IsValid()) Widget->RefreshModelCatalog();
}
void ARoomController::SetLibraryHidden(const TArray<FString> &Ids, bool Hidden)
{
    FString Error;
    if (!Yohaku::FLocalModels::SetLibraryHidden(Ids, Hidden, Error)) { Notice = Error; return; }
    ReloadModelLibrary();
    Notice = Hidden ? TEXT("家具を一覧から非表示にしました。管理メニューから一覧に戻せます。")
                    : TEXT("家具を一覧へ復元しました。");
}
TArray<Yohaku::FLayoutSave> ARoomController::LayoutsUsingModel(const FString &Id, bool &bSaveOpenLayout, FString &Error) const
{
    TArray<Yohaku::FLayoutSave> Users;
    bSaveOpenLayout = false;
    Error.Reset();
    const bool bPlacedHere = Document.Get().UsesAsset(Id);
    bool bFoundHere = false;
    for (const auto &L : Yohaku::FLayoutStorage::List())
    {
        if (L.Id == OpenLayoutId && bPlacedHere)
        {
            Users.Add(L);
            bFoundHere = true;
            continue;
        }
        FString Json, ReadError;
        Yohaku::FScene Saved;
        if (!Yohaku::FLayoutStorage::LoadId(L.Id, Json, ReadError) || !Document.ReadLayout(Json, Saved, ReadError))
        {
            Error = TEXT("レイアウト「") + L.Name + TEXT("」の配置を確認できないため、モデルを削除できません");
            continue;
        }
        if (!Saved.UsesAsset(Id))
            continue;
        if (L.Id == OpenLayoutId && Document.Dirty() && Document.MatchesSavedScene(Saved))
            bSaveOpenLayout = true;
        else
            Users.Add(L);
    }
    if (bPlacedHere && !bFoundHere)
        Users.Insert({OpenLayoutId, TEXT("このレイアウト"), {}}, 0);
    return Users;
}
void ARoomController::DeleteModelFiles(const Yohaku::FAsset &Model, bool bConfirmed)
{
    const bool Text = Model.Id.StartsWith(TEXT("text-v2-"));
    // Only ids the libraries themselves produce, so the path can never leave their folders.
    if (!Yohaku::IsGeneratedModelFileId(Model.Id))
    {
        Notice = TEXT("このモデルは削除できません");
        return;
    }
    const FString Path = Text ? Yohaku::FTextModels::Root() / (Model.Id + TEXT(".json")) : Yohaku::FLocalModels::Root() / Model.Id;
    if (!(Text ? IFileManager::Get().FileExists(*Path) : IFileManager::Get().DirectoryExists(*Path)))
    {
        Notice = TEXT("モデルのファイルが見つかりません");
        return;
    }
    const auto CanDelete = [&](bool &bSaveOpenLayout) {
        FString Error;
        const auto Users = LayoutsUsingModel(Model.Id, bSaveOpenLayout, Error);
        if (!Error.IsEmpty())
            Notice = Error;
        else if (!Users.IsEmpty())
            Notice = TEXT("配置しているレイアウトがあるため削除できません（") + FString::JoinBy(Users, TEXT("、"), [&](const auto &L) {
                         return L.Id == OpenLayoutId ? TEXT("このレイアウト「") + L.Name + TEXT("」") : L.Name;
                     }) +
                     TEXT("）。そのレイアウトから家具を削除して保存してから、もう一度お試しください");
        return Error.IsEmpty() && Users.IsEmpty();
    };
    bool bSaveOpenLayout;
    if (!CanDelete(bSaveOpenLayout))
        return;
    int64 Bytes = 0;
    if (Text)
        Bytes = IFileManager::Get().FileSize(*Path);
    else
        IFileManager::Get().IterateDirectoryStatRecursively(*Path, [&](const TCHAR *, const FFileStatData &S) {
            if (!S.bIsDirectory) Bytes += S.FileSize;
            return true;
        });
    const FString Size = Bytes >= 1024 * 1024 ? FString::Printf(TEXT("%.1f MB"), Bytes / 1048576.) : FString::Printf(TEXT("%.0f KB"), FMath::Max(1., Bytes / 1024.));
    const TCHAR *SaveNote = bSaveOpenLayout ? TEXT("このレイアウトの現在の変更を保存してから削除します。\n") : TEXT("");
    const FString Version = Model.GeneratedAt.IsEmpty() ? Model.GeneratorName : Model.GeneratedAt + TEXT(" / ") + Model.GeneratorName;
    const FString Variant = Model.VariantName.IsEmpty() ? FString() : TEXT("色・仕様  ") + Model.VariantName + TEXT("\n");
    if (!bConfirmed && !AskYesNo(FString::Printf(TEXT("「%s」の3Dモデルをファイルごと削除しますか？\n\n%s\n%s\n\n%sファイルはごみ箱へ移します。削除後は、このモデルの配置を編集履歴から復元できなくなります。"),
                                  *Model.Name, *(Variant + Version), *Size, SaveNote)))
        return;
    bool bStillNeedsSave;
    if (!CanDelete(bStillNeedsSave))
        return;
    if (bStillNeedsSave)
    {
        if (!bSaveOpenLayout)
        {
            Notice = TEXT("レイアウトの保存内容が変わりました。もう一度削除を選んでください");
            return;
        }
        Save(true, OpenLayoutId);
        if (Document.Dirty() || !CanDelete(bStillNeedsSave))
            return;
        if (bStillNeedsSave)
        {
            Notice = TEXT("レイアウトの保存内容を更新できないため、モデルを削除できません");
            return;
        }
    }
    FString RecycleError, Staged;
    if (!Yohaku::FLayoutStorage::WithWriteLock([&](FString &Failure) {
        bool bNeedsSave;
        if (!CanDelete(bNeedsSave))
        {
            Failure = Notice;
            return false;
        }
        if (bNeedsSave)
        {
            Failure = TEXT("レイアウトの保存内容が変わりました。もう一度削除を選んでください");
            return false;
        }
        return Text ? YohakuDesktop::StageForRecycle(Path, Staged)
                    : Yohaku::FLocalModels::StageDeletion(Model.Id, Staged, Failure);
    }, RecycleError))
    {
        Notice = RecycleError.IsEmpty() ? TEXT("モデルのファイルを削除できませんでした。開いているファイルがないか確認してください")
                                        : RecycleError;
        return;
    }
    const bool bRecycled = YohakuDesktop::MoveToRecycleBin(Staged);
    YohakuLog::Write(TEXT("library"), bRecycled ? TEXT("モデルをごみ箱へ: ") + Model.Id : TEXT("モデルを退避: ") + Staged);
    {
        FString Ignored;
        Yohaku::FLocalModels::SetLibraryHidden({Model.Id}, false, Ignored);
    }
    Document.ForgetDeletedAsset(Model.Id);
    if (Tool == ERoomTool::Place && Preview.AssetId == Model.Id)
        Cancel();
    if (ReadyModel.IsSet() && ReadyModel->Id == Model.Id)
        ReadyModel.Reset();
    if (Research)
        Research->ForgetDeletedModel(Model.Id);
    ReloadModelLibrary();
    Notice = bRecycled ? FString(TEXT("3Dモデルをファイルごと削除しました（ごみ箱へ移動）"))
                       : TEXT("ごみ箱へ移動できなかったモデルはここに退避しました: ") + Staged;
}
void ARoomController::OpenProductBrowser(const FString &Url)
{
    if (!Widget.IsValid())
        return;
    bShowResearch = false;
    bShowBrowser = true;
    Widget->ShowProductBrowser(Url);
}
void ARoomController::CloseProductBrowser(bool bShowProduct)
{
    bShowBrowser = false;
    if (Widget.IsValid())
        Widget->HideProductBrowser();
    bShowResearch = bShowProduct || bShowResearch;
    if (!bShowResearch)
        FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
void ARoomController::PickOwnPhotos()
{
    TArray<FString> Picked;
    if (YohakuDesktop::PickImageFiles(TEXT("手持ちの家具の写真を選ぶ（1〜8枚）"), Picked))
    {
        const FString Previous = OwnPhotos.IsValidIndex(OwnReferencePhoto) ? OwnPhotos[OwnReferencePhoto] : FString();
        OwnReferencePhoto = FMath::Max(0, Picked.Find(Previous));
        OwnPhotos = MoveTemp(Picked);
        OwnStatus = OwnPhotos.Num() > 8 ? TEXT("写真は8枚までです。選び直してください。") : FString();
    }
    FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
void ARoomController::RegisterOwnFurniture()
{
    FString Error;
    if (!Research)
        return;
    if (!Research->RegisterOwnFurniture(OwnName, OwnWidthCm * 10, OwnDepthCm * 10, OwnHeightCm * 10, OwnPhotos,
                                        OwnReferencePhoto, Error))
    {
        OwnStatus = Error.IsEmpty() ? TEXT("登録できませんでした") : Error;
        return;
    }
    Notice = FString::Printf(TEXT("「%s」の3D化を予約しました。完了するとお知らせします"), *OwnName.TrimStartAndEnd());
    OwnName.Reset();
    OwnPhotos.Reset();
    OwnReferencePhoto = 0;
    OwnStatus.Reset();
    bShowOwnFurniture = false;
    FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
void ARoomController::StopGeneration()
{
    if (!Research || !Research->HasGenerationWork() || !AskYesNo(TEXT("生成を中止しますか？\n途中までの結果は使えません。予約済みの生成もすべて中止します。")))
        return;
    TArray<FGuid> Ids;
    const auto *ActiveJob = Research->GenerationQueue().Active();
    for (const auto &Job : Research->GenerationQueue().Entries())
        if (!ActiveJob || Job.Id != ActiveJob->Id) Ids.Add(Job.Id);
    if (ActiveJob) Ids.Add(ActiveJob->Id);
    for (const auto &Id : Ids) Research->CancelGeneration(Id);
}
// The 3D view keeps about 2.5 GB of the 8 GB card even while it is not drawing, and the generator then runs several
// times slower. Turning the large features off and drawing a few small frames makes the renderer give them back.
void ARoomController::ReleaseViewMemory(bool bOn)
{
    if (!bOn)
    {
        for (const auto &Saved : FocusRenderSettings)
            if (auto *Var = IConsoleManager::Get().FindConsoleVariable(*Saved.Key))
                Var->SetWithCurrentPriority(*Saved.Value);
        FocusRenderSettings.Reset();
        return;
    }
    FString List = TEXT("r.DynamicGlobalIlluminationMethod=0,r.ReflectionMethod=0,r.Shadow.Virtual.Enable=0,r.ShadowQuality=0,r.ScreenPercentage=10,")
                   TEXT("r.RenderTargetPoolMin=0,r.Streaming.PoolSize=1,r.Nanite.Streaming.StreamingPoolSize=32,r.AntiAliasingMethod=0,r.VolumetricFog=0,r.DistanceFieldAO=0");
    FParse::Value(FCommandLine::Get(), TEXT("YohakuFocusSettings="), List, false); // measurements only
    TArray<FString> Rows;
    List.ParseIntoArray(Rows, TEXT(","));
    for (const auto &Row : Rows)
    {
        FString Name, Value;
        if (auto *Var = Row.Split(TEXT("="), &Name, &Value) ? IConsoleManager::Get().FindConsoleVariable(*Name) : nullptr)
        {
            FocusRenderSettings.Add(Name, Var->GetString());
            Var->SetWithCurrentPriority(*Value);
        }
    }
}
void ARoomController::SetGenerationFocus(bool bOn)
{
    if (bOn && !(Research && Research->HasGenerationWork()))
        return;
    if (bOn == bGenerationFocus)
        return;
    bGenerationFocus = bOn;
    ReleaseViewMemory(bOn);
    if (bOn)
    {
        Cancel();
        GenerationFocusStarted = FPlatformTime::Seconds();
        WalkKeys.Reset();
        CameraKeys.Reset();
    }
}
void ARoomController::SetDaylight(bool bOn, int32 Month, double Hour, double North)
{
    if (!FMath::IsFinite(Hour) || !FMath::IsFinite(North))
        return;
    bDaylight = bOn;
    DaylightMonth = FMath::Clamp(Month, 1, 12);
    DaylightHour = FMath::Clamp(Hour, 0., 24.);
    NorthDeg = FMath::Fmod(FMath::Fmod(North, 360.) + 360., 360.);
    if (Projection)
        Projection->SetDaylight(bDaylight, DaylightMonth, DaylightHour, NorthDeg);
    if (GConfig && !FApp::IsUnattended())
    {
        GConfig->SetBool(TEXT("Yohaku.Daylight"), TEXT("On"), bDaylight, GGameUserSettingsIni);
        GConfig->SetInt(TEXT("Yohaku.Daylight"), TEXT("Month"), DaylightMonth, GGameUserSettingsIni);
        GConfig->SetDouble(TEXT("Yohaku.Daylight"), TEXT("Hour"), DaylightHour, GGameUserSettingsIni);
        GConfig->SetDouble(TEXT("Yohaku.Daylight"), TEXT("NorthDeg"), NorthDeg, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}
void ARoomController::DoorWidthRange(Yohaku::EDoorType Type, double &Min, double &Max)
{
    Min = 600;
    Max = Type == Yohaku::EDoorType::Closet ? 2400 : Type == Yohaku::EDoorType::Sliding ? 1800 : 1200;
}
void ARoomController::SetDoorType(Yohaku::EDoorType Type)
{
    DraftDoorType = Type;
    SetTool(ERoomTool::PlaceDoor); // picks up this style's remembered width (and the entrance height)
}
void ARoomController::SetDoorWidth(double Mm)
{
    double Min = 0, Max = 0;
    DoorWidthRange(DraftDoorType, Min, Max);
    if (!FMath::IsFinite(Mm) || Mm < Min || Mm > Max)
        return;
    DoorWidth = DoorWidths[uint8(DraftDoorType)] = Mm;
    if (Tool == ERoomTool::PlaceDoor)
        OpeningWidth = Mm; // the held preview follows on the next pointer move
    if (GConfig && !FApp::IsUnattended())
    {
        const FString Key = DraftDoorType == Yohaku::EDoorType::Hinged ? FString(TEXT("WidthMm")) : TEXT("WidthMm_") + Yohaku::DoorTypeKey(DraftDoorType);
        GConfig->SetDouble(TEXT("Yohaku.Door"), *Key, Mm, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}
void ARoomController::SetEntranceHeight(double Mm)
{
    if (!FMath::IsFinite(Mm) || Mm < 2000 || Mm > 2400)
        return;
    EntranceHeight = Mm;
    if (Tool == ERoomTool::PlaceDoor && DraftDoorType == Yohaku::EDoorType::Entrance)
        OpeningHeight = Mm;
    if (GConfig && !FApp::IsUnattended())
    {
        GConfig->SetDouble(TEXT("Yohaku.Door"), TEXT("EntranceHeightMm"), Mm, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
}
void ARoomController::SetWindowWidth(double Mm)
{
    if (!FMath::IsFinite(Mm) || (Mm != 0 && (Mm < 300 || Mm > 3600)))
        return;
    WindowWidth = Mm;
    if (Tool == ERoomTool::PlaceWindow)
        OpeningWidth = Mm > 0 ? Mm : Yohaku::WindowDefaults(OpeningWindowType).Width;
}
bool ARoomController::FailureVisible() const
{
    return FailedGeneration.IsSet() && !bShowResearch && !bShowBrowser && !bHideInterface;
}
void ARoomController::RetryFailedGeneration()
{
    if (!FailedGeneration.IsSet() || !Research)
        return;
    FString Error;
    if (Research->Retry(FailedGeneration->Job, Error))
    {
        Notice = FString::Printf(TEXT("「%s」をもう一度生成します"), *FailedGeneration->Name);
        FailedGeneration.Reset();
        bShowFailureDetails = false;
    }
    else
        Notice = Error.IsEmpty() ? FString(TEXT("もう一度予約できませんでした")) : Error;
}
void ARoomController::OpenLogFolder() const
{
    const FString Dir = YohakuLog::Directory();
    IFileManager::Get().MakeDirectory(*Dir, true);
    FPlatformProcess::ExploreFolder(*Dir);
}
bool ARoomController::ReadyModelVisible() const
{
    return ReadyModel.IsSet() && !bShowResearch && !bShowBrowser && !bWalking && FPlatformTime::Seconds() - ReadyModelAt < 20.0;
}
void ARoomController::PlaceReadyModel()
{
    if (!ReadyModel.IsSet())
        return;
    const auto Model = ReadyModel.GetValue();
    ReadyModel.Reset();
    if (Model.Id.StartsWith(TEXT("text-v2-")))
        PlaceTextAsset(Model);
    else
        PlaceStudyAsset(Model);
}
void ARoomController::PlaceGenerated()
{
    if (Research)
        if (const auto Model = Research->DisplayedModel(); Model.IsSet())
        {
            if (Model->Id.StartsWith(TEXT("text-v2-"))) PlaceTextAsset(Model.GetValue());
            else PlaceStudyAsset(Model.GetValue());
        }
}
void ARoomController::InspectStudy(const Yohaku::FAsset &A)
{
    if (!Research || Research->IsFetching())
        return;
    Yohaku::FAsset Verified;
    FString Error;
    if (!Yohaku::FLocalModels::Resolve(A.Id, A.ManifestHash, Verified, Error))
    {
        Notice = Error;
        return;
    }
    Research->InspectGenerated(Verified);
    Research->Status = TEXT("保存済みの生成試作。寸法と素材は未照合です。");
    bShowResearch = true;
}
const Yohaku::FAsset *ARoomController::SelectedRegenerationAsset() const
{
    const auto *Item = SelectedItem();
    const auto *Asset = Item ? Document.Get().Asset(Item->AssetId) : nullptr;
    return Research && Asset && Asset->ManifestHash.Len() == 64 &&
           (Asset->bGeneratedStudy || Asset->Id.StartsWith(TEXT("text-v2-"))) ? Asset : nullptr;
}
void ARoomController::RegenerateSelectedModel(bool bSurfaceOnly)
{
    const auto *Asset = SelectedRegenerationAsset();
    if (!Asset) return;
    FString Error;
    if (Research->RegenerateModel(*Asset, bSurfaceOnly, Error))
        Notice = Research->CandidateStatus;
    else
        Notice = Error;
}
void ARoomController::ReplaceAsset(const FString &Id)
{
    if (!SelectedItem())
        return;
    if (bKeepWallDistance && !SelectedWall.IsValid())
    {
        Notice = TEXT("距離を保つ基準壁を選択してください");
        return;
    }
    Cancel();
    Yohaku::FEdit E;
    E.Type = Yohaku::EEditType::Replace;
    E.Target = Selected;
    E.Item.AssetId = Id;
    if (!Document.Get().Asset(Id))
    {
        const auto *LibraryAsset = ModelLibrary.FindByPredicate([&](const auto &A) { return A.Id == Id; });
        if (LibraryAsset)
            E.Asset = *LibraryAsset;
        else
        {
            FString Error;
            const bool bResolved = Id.StartsWith(TEXT("text-v2-"))
                ? Yohaku::FTextModels::Resolve(Id, FString(), E.Asset, Error)
                : Projection->ResolveBuiltin(Id, TEXT(""), E.Asset, Error);
            if (!bResolved)
            {
                Notice = Error;
                return;
            }
        }
    }
    if (bKeepWallDistance)
        E.AnchorWallId = SelectedWall;
    Execute(E);
}

void ARoomController::PlaceStudyAsset(const Yohaku::FAsset &A)
{
    Yohaku::FAsset Verified;
    FString Error;
    if (!Yohaku::FLocalModels::Resolve(A.Id, A.ManifestHash, Verified, Error))
    {
        Notice = Error;
        return;
    }
    Cancel();
    Tool = ERoomTool::Place;
    Preview = Yohaku::FItem();
    Preview.AssetId = Verified.Id;
    Preview.RoomId = ActiveRoomId;
    Preview.Yaw = PI;
    if (!Document.Get().Asset(Verified.Id))
        PendingPlacementAsset = Verified;
    bShowResearch = false;
    Notice = TEXT("左クリックで配置 / 右クリックで回転 / Escで中止");
}
void ARoomController::OpenProduct()
{
    Cancel();
    bShowResearch = true;
}

void ARoomController::StartReferencePlacement(Yohaku::EVariant V)
{
    Yohaku::FAsset A;
    FString Error;
    const FString Id = V == Yohaku::EVariant::Brown ? TEXT("study-psf-v4-brown") : TEXT("study-psf-v4-blue-gray");
    if (!Projection->ResolveBuiltin(Id, TEXT("builtin-v4"), A, Error))
    {
        Notice = Error;
        return;
    }
    Cancel();
    Tool = ERoomTool::Place;
    Preview = Yohaku::FItem();
    Preview.AssetId = A.Id;
    Preview.RoomId = ActiveRoomId;
    Preview.Yaw = PI;
    if (!Document.Get().Asset(A.Id))
        PendingPlacementAsset = A;
    Notice = TEXT("左クリックで配置 / 右クリックで回転 / Escで取消");
}
