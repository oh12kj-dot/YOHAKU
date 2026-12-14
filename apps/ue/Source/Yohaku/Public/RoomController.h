#pragma once
#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SceneDocument.h"
#include "Arrangement.h"
#include "ArrangementTaste.h"
#include "TextModels.h"
#include "GenerationQueue.h"
#include "LayoutStorage.h"
#include "RoomController.generated.h"
// A failed generation shown in a card that stays until the user closes it or retries.
struct FGenerationFailureNotice
{
    FString Name, Reason, Status, Details;
    FGenerationJob Job;
    int32 Others = 0; // further failures since this card appeared
};
class AYSceneProjection;
class AYFurnitureActor;
class ACameraActor;
class SRoomEditor;
class FProductResearch;
struct FYohakuPerformanceRun;
struct FArrangeJob;
struct FTasteJob;
// ADR-044 section 11 (2-2): how one piece of furniture is drawn on a plan card.
struct FArrangeLook
{
    FLinearColor Colour = FLinearColor(.62f, .66f, .72f, 1.f);
    bool bFrontPositiveY = true;
    bool bHasProfile = false;
};
enum class EArrangeMode : uint8
{
    Existing, // 今ある家具
    Select    // 家具も選ぶ (ADR-044 section 13)
};
enum class EArrangeStage : uint8
{
    Closed,
    Setup,   // room and mode are chosen here
    Working, // profiles are made if missing, then the planner runs off the game thread
    Plans,   // three cards (or fewer)
    Failed   // nothing to show; ArrangeMessage says why
};
enum class EArrangeTasteStage : uint8
{
    Idle,
    Waiting, // photos are chosen but generation holds the GPU: waiting for it to finish (shown to the user)
    Reading  // room_taste.py is reading the photos
};
struct FSeatProfile
{
    FVector OffsetCm = FVector::ZeroVector;
    double FacingCorrection = 0;
};
enum class ERoomTool : uint8
{
    Select,
    Place,
    DrawWall,
    EraseWall,
    Eyedropper,
    MoveRoom,
    AddRoom,
    Polygon,
    PassageStart,
    PassageEnd,
    MoveWall,
    PlaceDoor,
    PlaceWindow,
    PlaceColumn,
    PlaceAreaLight,
    PlacePointLight,
    PaintSurface,
    CameraOrbit,
    CameraPan,
    WalkStart,
    PlaceCeilingLight,
    PlacePendantLight,
    PlaceSwitch,
    Measure,
    SelectFurnitureSet
};
UCLASS()
class YOHAKU_API ARoomController : public APlayerController
{
    GENERATED_BODY()
  public:
    ARoomController();
    virtual void BeginPlay() override;
    // Command-line smoke/shot harnesses formerly embedded in BeginPlay (lines after startup).
    void RunCommandLineHarnesses();
    virtual bool InputKey(const FInputKeyEventArgs &Params) override;
    virtual void FlushPressedKeys() override;
    virtual void PlayerTick(float DeltaTime) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    Yohaku::FDocument Document;
    FGuid Selected;
    ERoomTool Tool = ERoomTool::Select;
    bool bSnap = true;
    Yohaku::ESurface Surface = Yohaku::ESurface::Floor;
    FString Notice;
    // Notices are brief: shown for a few seconds after they change, then hidden.
    bool NoticeVisible() const;
    void ToggleDoorAtCursor();
    void ToggleSelectedDoor();
    bool IsSelectedDoorOpen() const;
    bool SetDoorClosed(const FGuid &Door, bool Closed);
    void PickWalkStart();
    bool EnterWalkAt(FVector2D Start, double YawDegrees);
    TSharedPtr<FProductResearch, ESPMode::ThreadSafe> Research;
    bool bShowResearch = false;
    // In-app browser for FLYMEe / unico product pages (over the editor, like the product panel).
    bool bShowBrowser = false;
    void OpenProductBrowser(const FString &Url);
    // bShowProduct: go on to the product panel (a page was added).
    void CloseProductBrowser(bool bShowProduct);
    bool bGenerationFrameLimit = false;
    float GenerationPreviousMaxFPS = 0.f;
    FGuid ActiveRoomId = FGuid(0, 0, 0, 1), SelectedWall, SelectedOpening;
    FGuid SelectedColumn, SelectedLight;
    bool bRoomSelected = false, bOrthogonalDrawing = true, bPaintFloor = true;
    int32 PaintFinish = 0;
    bool bWallPreviewValid = false;
    TOptional<Yohaku::FScene> WallPreview;
    void ClearSelection();
    bool IsSelectedPositionLocked() const;
    void ToggleSelectedPositionLock();
    TArray<FGuid> FurnitureSelection;
    TOptional<FVector> MeasureStart, MeasureEnd;
    bool MeasurePoint(FVector &Out) const;
    bool IsMovingWall() const { return bMovingWall; }
    const TArray<Yohaku::FItem> &GroupPreview() const { return FurnitureGroupPreview; }
    void AlignFurniture(bool bAlongX, int32 Anchor);
    void SetFurniturePrice(FGuid Id, const FString &Input);
    void StartPainting(int32 Finish, bool Floor);
    void EditColumn(const Yohaku::FColumn &);
    void EditLight(const Yohaku::FLight &);
    // Room-wide light of the active room; bOn = false leaves only the faint ambient.
    void SetRoomLighting(double Intensity, double Temperature, bool bOn = true);
    void SetLightOn(const FGuid &Light, bool bOn);
    // Wall switch: the pose on the wall nearest P (plate on the room side, facing the room). False when no wall is near.
    bool SwitchOnWall(FVector2D P, Yohaku::FLight &Switch) const;
    // Flips every light of the switch's room (all off if any is on, otherwise all on).
    bool ToggleSwitch(const FGuid &Switch);
    // Walk view: the switch looked at within reach, else the nearest switch just ahead. Returns false if none.
    bool ToggleSwitchAhead();
    const Yohaku::FColumn *SelectedColumnData() const;
    const Yohaku::FLight *SelectedLightData() const;
    bool NearestWall(FVector2D Point, Yohaku::FWallSegment &Out, double MaxDistance = 220) const;
    // The first visible wall under the cursor, from the layout itself (stable while a preview reshapes meshes).
    bool WallUnderCursor(const TArray<Yohaku::FWallSegment> &Walls, Yohaku::FWallSegment &Out, FVector2D &At) const;
    bool bKeepWallDistance = false, bReplacePolygon = false;
    void SetWindowType(Yohaku::EWindowType Type);
    Yohaku::EWindowType OpeningWindowType = Yohaku::EWindowType::Generic;
    double OpeningOffset = 500, OpeningWidth = 800, OpeningHeight = 2000, OpeningSill = 900, PassageWidth = 800;
    // Door style for the next door, and the remembered width (mm) of each style (DoorWidth = current style's).
    Yohaku::EDoorType DraftDoorType = Yohaku::EDoorType::Hinged;
    double DoorWidths[4] = {800, 800, 1200, 900};
    double DoorWidth = 800;
    double EntranceHeight = 2200; // 200–240 cm
    void SetDoorType(Yohaku::EDoorType Type);
    void SetDoorWidth(double Mm);
    void SetEntranceHeight(double Mm);
    static void DoorWidthRange(Yohaku::EDoorType Type, double &Min, double &Max);
    // Width for new windows (mm); 0 keeps each window type's standard width.
    double WindowWidth = 0;
    // Shape for the next pendant light; a placed pendant's shape is changed in its inspector.
    Yohaku::EPendantStyle DraftPendantStyle = Yohaku::EPendantStyle::Cone;
    // Daylight (sun and sky through the windows), remembered across launches. Hour is local solar time.
    bool bDaylight = true;
    int32 DaylightMonth = 6;
    double DaylightHour = 12, NorthDeg = 0;
    void SetDaylight(bool bOn, int32 Month, double Hour, double North);
    void SetPendantStyle(Yohaku::EPendantStyle Style);
    void SetWindowWidth(double Mm);
    bool bHingeAtEnd = false, bSwingInward = true;
    TArray<FVector2D> PolygonPoints;
    TOptional<FVector2D> PassageStart, PassageEnd;
    Yohaku::FPassageResult PassageResult;
    TArray<Yohaku::FWarning> CachedWarnings;
    TArray<Yohaku::FAsset> ModelLibrary;
    uint64 LastLibraryRevision = 0;
    void ReloadModelLibrary(bool RebuildCatalog = true);
    // The newest model the generation queue finished, offered for placement in a short toast.
    TOptional<Yohaku::FAsset> ReadyModel;
    double ReadyModelAt = -1000;
    bool ReadyModelVisible() const;
    void PlaceReadyModel();
    TOptional<FGenerationFailureNotice> FailedGeneration;
    bool bShowFailureDetails = false;
    bool FailureVisible() const;
    void RetryFailedGeneration();
    void OpenLogFolder() const;
    // "手持ちの家具": the user's own piece from measured size and photos (queued like product generation).
    bool bShowOwnFurniture = false;
    FString OwnName;
    double OwnWidthCm = 80, OwnDepthCm = 45, OwnHeightCm = 80;
    TArray<FString> OwnPhotos;
    int32 OwnReferencePhoto = 0;
    FString OwnStatus;
    void PickOwnPhotos();
    void RegisterOwnFurniture();
    void SetLibraryHidden(const TArray<FString> &Ids, bool Hidden);
    // Removes a generated 3D model (product, own or text) with its files: they go to the Recycle Bin after a
    // confirmation. Refused while this layout or any saved layout uses the model.
    void DeleteModelFiles(const Yohaku::FAsset &Model, bool bConfirmed = false);
    // Layout names (and "このレイアウト") that use the model; empty when none does.
    TArray<Yohaku::FLayoutSave> LayoutsUsingModel(const FString &Id, bool &bSaveOpenLayout, FString &Error) const;
    const FString &EditedLayoutId() const { return OpenLayoutId; }
    void PlaceStudyAsset(const Yohaku::FAsset &);
    void InspectStudy(const Yohaku::FAsset &);
    const Yohaku::FAsset *SelectedRegenerationAsset() const;
    void RegenerateSelectedModel(bool bSurfaceOnly);
    const Yohaku::FRoom &CurrentRoom() const;
    void ChooseRoom(FGuid);
    void StartPolygon(bool Replace);
    void FinishPolygon();
    void RemoveRoom();
    void AddOpening(Yohaku::EOpeningKind);
    void SelectOpening(FGuid);
    void RemoveOpening();
    void CheckPassage();
    void PlaceGenerated();
    void StartPlacementAsset(const FString &);
    void ReplaceAsset(const FString &);
    bool Execute(const Yohaku::FEdit &Edit);
    void StartReferencePlacement(Yohaku::EVariant Variant);
    void StartPlacement(Yohaku::EVariant Variant);
    // Shared tail of every "begin placement" entry point (Cancel, Place tool, preview item,
    // optional pending asset registration, notice, optional viewport focus).
    void BeginPlacement(const FString &AssetId, const Yohaku::FAsset *PendingAsset, double Yaw,
                        const FString &NoticeText, bool bFocusViewport = false);
    void SetTool(ERoomTool NewTool);
    void SetRoom(double W, double D, double H);
    void SetFinish(int32 Finish);
    void EditPose(double X, double Z, double YawDegrees);
    void ChangeVariant(Yohaku::EVariant Variant);
    void RotateFurniture(double Degrees);
    bool BeginFurnitureMove(FGuid Id);
    bool DropFurniture(bool Repeat = false);
    bool HoldingFurniture() const
    {
        return bDragging || Tool == ERoomTool::Place;
    }
    bool SnapFurniture() const;
    const Yohaku::FAsset *PreviewAsset() const;
    FString FurniturePlacementError() const;
    void OpenProduct();
    void Duplicate();
    void DeleteSelected();
    void Undo();
    void Redo();
    void Cancel();
    void Save(bool bQuiet = false, const FString &ExpectedActiveId = FString());
    bool SaveLayoutAs();
    bool ValidateLayoutModels(FString &Error) const;
    void Load();
    // Several layouts (LayoutStorage). Each action first saves the open layout and stops if that save fails.
    // bKeepRooms: the new layout starts with this one's rooms, walls, doors, windows, columns and lights, but no furniture.
    void NewLayout(bool bKeepRooms = false);
    void OpenLayout(const FString &Id);
    bool RenameLayout(const FString &Id, const FString &Name);
    void DeleteLayout(const FString &Id, bool bConfirmed = false);
    void View(int32 Preset);
    void SetDoorSwing(bool HingeEnd, bool Inward);
    bool bWalking = false, bShowSettings = false;
    double MouseSensitivity = .15;
    bool bInvertMouseX = false, bInvertMouseY = false;
    void SetMouseSettings(double Sensitivity, bool InvertX, bool InvertY);
    void ToggleSettings();
    void ConfigureWalkInput();
    double PersonHeightCm = 170;
    FVector2D WalkPosition;
    double WalkYaw = 90, WalkPitch = 0;
    struct FWalkSeat
    {
        FGuid ItemId;
        FVector Location;
        FVector EyeLocation(double PersonHeightCm) const { return Location + FVector(0, 0, PersonHeightCm * .43); }
    };
    TOptional<FWalkSeat> WalkSeat;
    struct FWalkSeatMotion
    {
        FVector From;
        double FromYawOffset, FromPitchOffset;
        double Elapsed = 0;
        bool bStandingUp = false;
        bool bLean = false;
        double Duration() const { return bStandingUp ? .68 : .55; }
        FVector Position(const FVector &To, double T) const
        {
            if (!bStandingUp || !bLean) return FMath::Lerp(From, To, FMath::SmoothStep(0., 1., T));
            const double Forward = .26 * FMath::SmoothStep(0., .32, T) + .74 * FMath::SmoothStep(.16, 1., T);
            const double Rise = FMath::SmoothStep(.22, 1., T);
            return FVector(FMath::Lerp(From.X, To.X, Forward), FMath::Lerp(From.Y, To.Y, Forward),
                           FMath::Lerp(From.Z, To.Z, Rise) - 2.0 * FMath::Square(FMath::Sin(UE_DOUBLE_PI * T)) * (1. - Rise));
        }
    };
    TOptional<FWalkSeatMotion> WalkSeatMotion;
    bool bWalkSeatInView = false;
    FString WalkSeatHint() const;
    FSeatProfile SelectedSeatProfile() const;
    void SetSelectedSeatEnabled(bool Enabled);
    void SetSelectedSeatProfile(const FSeatProfile &Profile);
    void ResetSelectedSeatProfile();
    FString FurniturePrompt;
    void SetPersonHeight(double Cm);
    void EnterWalk();
    void ExitWalk();
    void TickWalk(float Dt);
    void InteractWhileWalking();
    AYFurnitureActor *FindWalkSeat(FSeatProfile &Profile) const;
    bool HasSeatedEyeClearance(const FWalkSeat &Seat, double HeightCm) const;
    void ApplyWalkLook(double X, double Y);
    void CreateTextFurniture();
    void PrepareLegacyTextFurniture();
    void PlaceTextAsset(const Yohaku::FAsset &);
    const Yohaku::FItem *SelectedItem() const;
    bool IsInteracting() const
    {
        return OpeningDraft.IsSet() || bBuildingWall || bPaintingCells || bDragging || bMovingWall || bMovingColumn ||
               bMovingLight || Tool == ERoomTool::Place;
    }
    void Refresh();
    void MeasureSurfaceDistance();
    FString SurfaceMeasureStatus;
    FString SurfaceMeasureScene;
    FGuid SurfaceMeasureItem;
    bool bSurfaceMeasureBusy = false;
    UPROPERTY() TObjectPtr<AYSceneProjection> Projection;
    UPROPERTY() TObjectPtr<ACameraActor> ViewCamera;
    bool FloorPoint(FVector2D &Out) const;
    bool PointerAtHeight(double HeightMm, FVector2D &Out) const;
    bool bPlaceOnFurniture = true;
    FString PlacementSurfaceName;
    bool FurniturePointer(FVector2D &Out, double &Height, FString &Name) const;
    void SetFurnitureHeight(double Cm);
    double HeldBaseHeight = 0;
    // ---- ADR-044 section 11, part 2-2: おすすめ配置 (button, plan cards, score breakdown, rule settings)
    EArrangeStage ArrangeStage = EArrangeStage::Closed;
    FGuid ArrangeRoomId;
    FString ArrangeMessage;
    TSharedPtr<Yohaku::FArrangeResult> ArrangeResult;
    TOptional<Yohaku::FScene> ArrangeScene;  // the scene the plans were made from
    TMap<FGuid, FArrangeLook> ArrangeLooks;
    Yohaku::FArrangementSettings ArrangeSettings;
    FString ArrangeSettingsError;
    uint32 ArrangeSeed = 1;                  // the same layout gives the same plans (the smoke relies on it); "もう一度計算" moves it on
    int32 ArrangePreview = -1;               // the plan shown in 3D (-1: the present layout)
    int32 ArrangeBreakdown = -2;             // -2: cards are shown; -1: breakdown of the present layout; 0..: of that plan
    bool bShowArrangeRules = false;
    bool bArrangeRulesChanged = false;       // rules were changed after the plans were made
    bool bArrangeLights = true;              // ADR-044 section 12: "照明も提案する" (on at the start; the choice is kept while the app runs)
    bool bArrangeLightsShown = false;        // the 3D view shows the lights of a plan (so the document's lights must be put back)
    FString ArrangeRuleFocus;
    int32 ArrangeScrollPending = 0;
    // ---- ADR-044 section 14: 好みの学習 (the numbers live in ArrangeTaste; ArrangeSettings carries them into the planner)
    Yohaku::FArrangementTasteStore ArrangeTaste;
    Yohaku::FTasteRun ArrangeTasteRun;       // the plans of this run that were learned from
    TMap<int32, uint8> ArrangeVerdicts;      // plan index -> 1: liked (適用・良い), 2: disliked (違う), in this run
    FString ArrangeTasteMessage;             // progress / result of the photos, a broken file, the reset
    EArrangeTasteStage ArrangeTasteStage = EArrangeTasteStage::Idle;
    bool bArrangeTasteNoAi = false;          // smoke tests: read the colours only (no GPU)
    TOptional<bool> ArrangeGenerationBusyOverride; // smoke tests: pretend generation is (not) running
    FString ArrangeTastePath() const;
    bool LearnArrangement(int32 PlanIndex, Yohaku::ETasteVerdict Verdict); // false: learned from already in this run / no such plan
    void MarkArrangementLiked(int32 PlanIndex);    // 良い
    void MarkArrangementDisliked(int32 PlanIndex); // 違う
    void LearnTastePhotosFromDialog();             // 写真から好みを学ぶ
    bool StartTastePhotos(const TArray<FString> &Files); // jpg / png, at most 6; reads them in the background (waits while generation runs)
    bool WaitForTastePhotos(double TimeoutSeconds);      // smoke tests
    void TickArrangeTaste();
    bool ResetArrangeTaste(bool bConfirmed = false);     // 好みをリセット (asks first; the file goes to the Recycle Bin)
    FString ArrangeTasteSummary() const;                 // up to three sentences, or まだ学んでいません
    FString ArrangeTasteCounts() const;
    bool ArrangeTasteBusy() const { return ArrangeTasteStage != EArrangeTasteStage::Idle; }
    // ---- ADR-044 section 13: "家具も選ぶ"
    EArrangeMode ArrangeMode = EArrangeMode::Existing;
    bool bArrangeUseGiven = false;           // false: the use of the room is guessed from its furniture
    Yohaku::ERoomUse ArrangeUse = Yohaku::ERoomUse::Living;      // the use the user chose (when bArrangeUseGiven)
    Yohaku::ERoomUse ArrangeInferredUse = Yohaku::ERoomUse::Living;
    Yohaku::FUseChoices ArrangeChoices;      // 必ず使う / 使わない of the open layout
    TOptional<TArray<Yohaku::FAsset>> ArrangeLibraryOverride; // smoke tests: the models that may be added
    TSharedPtr<Yohaku::FFurnitureProfiles> ArrangeProfilesOverride; // smoke tests: the furniture information to use instead of furniture-profiles.json
    void SetArrangeMode(EArrangeMode Mode);
    void SetArrangeUse(bool bGiven, Yohaku::ERoomUse Use);
    Yohaku::ERoomUse EffectiveArrangeUse() const { return bArrangeUseGiven ? ArrangeUse : ArrangeInferredUse; }
    void CycleArrangeItemChoice(const FGuid &Item);
    void CycleArrangeModelChoice(const FString &Model);
    TArray<Yohaku::FAsset> ArrangeLibraryModels() const; // the models the plans may add from: photo and text models, the built-in sofa, the models the layout uses
    FString ArrangeChoicesPath() const;
    void OpenArrangement();
    void CloseArrangement(bool bRestoreView = true);
    // Esc: closes the innermost part (rules, breakdown, plans) first.
    bool EscapeArrangement();
    void ChooseArrangeRoom(const FGuid &Room);
    void RunArrangement();
    void RecomputeArrangement(); // "もう一度計算": the next seed, then RunArrangement
    // Smoke tests: waits for the run started by RunArrangement (profiles, planner on another thread, result on this one).
    bool WaitForArrangement(double TimeoutSeconds);
    void TickArrangement();
    void PreviewArrangement(int32 PlanIndex); // -1: the present layout
    bool ApplyArrangement(int32 PlanIndex);
    void ShowArrangeBreakdown(int32 PlanIndex);
    void OpenArrangeRules(const FString &Key);
    void CloseArrangeRules();
    void SetArrangeRule(const FString &Key, bool bOn);
    void SetArrangeHand(Yohaku::EHandedness Hand);
    void SetArrangeLights(bool bOn);
    void ResetArrangeRules();
    TArray<FGuid> ArrangeRoomChoices() const;
    FGuid DefaultArrangeRoom() const;
    bool ArrangePanelVisible() const { return ArrangeStage != EArrangeStage::Closed && !bWalking && !bHideInterface; }
    const Yohaku::FItem *DisplayPose() const
    {
        return Tool == ERoomTool::Place || bDragging ? &Preview : SelectedItem();
    }
    bool bShowGrid = true;
    bool bShowShortcuts = false;
    // Generation focus: the 3D view stops drawing and a full-screen panel shows the generation progress.
    // Ends with Esc / the button, or by itself when nothing is left to generate.
    bool bGenerationFocus = false;
    double GenerationFocusStarted = 0;
    // Renderer settings put back when focus ends (the 3D view hands its GPU memory to the generator meanwhile).
    TMap<FString, FString> FocusRenderSettings;
    void ReleaseViewMemory(bool bOn);
    void SetGenerationFocus(bool bOn);
    void StopGeneration();
    // Tab hides every panel and overlay so only the room is on screen; Tab or Esc brings them back.
    bool bHideInterface = false;
    void ToggleInterface();
    // Same path as the engine's F11 / Alt+Enter, so the button and the keys never disagree.
    void ToggleFullscreen();
    bool IsFullscreen() const;
    // One short line shown beside the pointer for the active tool (empty in plain selection).
    FString CursorHint() const;
    bool IsPlanView() const
    {
        return !bWalking && OrbitPitch > 80;
    }
    const Yohaku::FEdit *BuildPreviewEdit() const
    {
        return bBuildingWall ? &BuildGesture : nullptr;
    }
    // Digits typed while dragging a wall or room (cm); shown beside the dimension label.
    FString LengthEntry;
    bool TypedLengths(double &First, TOptional<double> &Second) const;
    bool TypeBuildLength(const FKey &Key);

  private:
    TSharedPtr<FArrangeJob> ArrangeJob;
    TSharedPtr<FTasteJob> TasteJob;
    TArray<FString> TasteFiles;
    void LoadArrangeTaste();
    bool GenerationBusy() const;
    void LaunchTasteJob();
    void FinishTasteJob();
    FString ArrangeBaseJson;
    bool bApplyingArrangement = false;
    void LoadArrangeSettings();
    void LoadArrangeChoices();
    void SaveArrangeChoices();
    void RefreshArrangeInference();
    FString ArrangeLayoutKey() const;
    bool bArrangeSceneShown = false; // the 3D view shows a whole plan's scene (furniture added and taken out), put back by RestoreArrangeView
    void ShowArrangeScene(const Yohaku::FArrangePlan &Plan);
    void RunArrangementSelectShot(const FString &Directory);
    FString ArrangeSettingsPath() const;
    void RestoreArrangeView();
    void ShowArrangeLights(const Yohaku::FArrangePlan *Plan); // nullptr: the document's own lights
    void OnArrangementRefresh(bool bDocumentChanged);
    void RunArrangementShot(const FString &Directory);
    TOptional<Yohaku::FOpening> OpeningDraft;
    bool UpdateOpeningPreview(FVector2D);
    bool bBuildingWall = false, bPaintingCells = false;
    bool bWallRectangle = false;
    FVector2D BuildStart;
    TOptional<FVector2D> LastBuildPointer;
    FGuid PaintRoom;
    FIntPoint PaintStart;
    Yohaku::FEdit BuildGesture;
    bool UpdateBuildGesture();
    bool UpdateBuildGesture(FVector2D P);
    void CommitBuildGesture();
    void LeftDown(bool bCtrlHeld);
    void LeftUp();
    bool HandleArchitectureDown(FVector2D);
    bool HandleArchitectureUp();
    bool UpdateArchitecturePointer();
    void RightDown();
    void RightUp();
    void ZoomIn();
    void ZoomOut();
    void UpdatePointerPose();
    void UpdateFurniturePose(FVector2D Point, double BaseHeight, const FString &SurfaceName);
    void UpdateOrbit();
    void CommitDrag();
    void UpdateCamera();
    bool ConfirmClose();
    void RunSmokeTest();
    void RunProductSmokeTest();
    void RunGenerationSmokeTest();
    void RunGenerationQueueSmokeTest();
    void RunExpansionSmokeTest();
    void RunPerformanceSmokeTest();
    void RunInteractionSmokeTest();
    void RunSurfaceTextSmokeTest();
    void RunBrowserSmokeTest();
    void TickPerformanceSmokeTest();
    TSharedPtr<FYohakuPerformanceRun> PerformanceRun;
    TSharedPtr<SRoomEditor> Widget;
    bool bDragging = false, bOrbit = false, bDragMoved = false;
    bool bCameraPanFromTool = false;
    bool bRightGesture = false, bRightMoved = false;
    TOptional<Yohaku::FAsset> PendingPlacementAsset;
    TSet<FKey> ModifierKeys;
    TSet<FKey> WalkKeys;
    TSet<FKey> CameraKeys;
    void TickCameraKeys(float Dt);
    bool bFurniturePress = false;
    FVector2D FurniturePressAt;
    TOptional<FVector2D> FurnitureGroupStart;
    TArray<Yohaku::FItem> FurnitureGroupPreview;
    bool FurnitureSetDown(bool bToggle);
    void ToggleFurnitureSelection(FGuid Id);
    void UpdateFurnitureGroup();
    void FinishFurnitureGroup();
    void AssignFurnitureRoom(Yohaku::FItem &Pose) const;
    TOptional<FVector2D> WalkPickPoint;
    FString ShownNotice;
    double NoticeChangedAt = -1000;
    FVector SavedCameraLocation;
    FRotator SavedCameraRotation;
    float SavedCameraFOV = 48;
    Yohaku::FItem Preview;
    FVector2D GrabOffset, DragPointerStart, LastMouse;
    bool bInitialCameraFitPending = true;
    double OrbitYaw = -90, OrbitPitch = 54, Distance = 1150;
    FVector CameraTarget = FVector(250, 200, 45);
    bool bSmoke = false;
    double LoadArmedUntil = 0;
    // Autosave: the normal layout is saved once committed changes have been stable for a few seconds.
    void TickAutosave();
    bool bAutosave = false;
    FString OpenLayoutId;
    TOptional<FString> OpenLayoutContents;
    FString AutosaveSeen;
    double AutosaveChangedAt = 0, AutosaveCheckAt = 0, AutosaveRetryAt = 0;
    bool bMovingWall = false, bMovingColumn = false, bMovingLight = false;
    bool bVertexWallDrag = false;
    FVector2D WallDragStart, WallDelta;
    Yohaku::FColumn PreviewColumn;
    Yohaku::FLight PreviewLight;
    FString AnalysisJson;
};
