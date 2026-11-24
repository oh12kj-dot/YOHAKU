#include "RoomController.h"
#include "ProductResearch.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "UnrealClient.h"

void ARoomController::RunProductSmokeTest()
{
    FString Root, CandidateRoot;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root) ||
        !FParse::Value(FCommandLine::Get(), TEXT("YohakuCandidateRoot="), CandidateRoot))
    {
        UE_LOG(LogTemp, Error, TEXT("PRODUCT_SMOKE_REQUIRES_ISOLATED_STORAGE"));
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
        return;
    }
    const FString Before = Yohaku::Encode(Document.Get());
    const bool DirtyBefore = Document.Dirty();
    const int32 HistoryBefore = Document.UndoCount();
    const TWeakObjectPtr<ARoomController> Weak(this);
    bShowResearch = true;
    const bool SingleSpec = FParse::Param(FCommandLine::Get(), TEXT("YohakuSingleSpecSmoke"));
    const bool BodyColors = FParse::Param(FCommandLine::Get(), TEXT("YohakuBodyColorsSmoke"));
    const bool FeaturedColors = FParse::Param(FCommandLine::Get(), TEXT("YohakuFeaturedColorsSmoke"));
    if (SingleSpec) Research->SetInput(TEXT("https://flymee.jp/product/116681/?pi_id=660178"));
    if (BodyColors) Research->SetInput(TEXT("https://flymee.jp/product/119617/?pi_id=896328"));
    if (FeaturedColors) Research->SetInput(TEXT("https://flymee.jp/product/106700/?pi_id=338316"));
    const bool Reload = FParse::Param(FCommandLine::Get(), TEXT("YohakuCandidateReloadSmoke"));
    Research->OnFinished = [Weak, Before, DirtyBefore, HistoryBefore, Root, Reload, SingleSpec, BodyColors, FeaturedColors]() {
        if (!Weak.IsValid())
            return;
        auto &C = *Weak.Get();
        const auto Evidence = MakeShared<FJsonObject>();
        bool CandidateOk = false;
        if (Reload)
            CandidateOk = C.Research->Result.IsSet() && !C.Research->IsBusy();
        else if (C.Research->Result.IsSet())
        {
            const FString Expected = Yohaku::EncodeProduct(C.Research->Result.GetValue());
            C.Research->SaveCandidate();
            const int32 Count = C.Research->SavedCandidates().Num();
            C.Research->SaveCandidate();
            C.Research->Cancel();
            if (Count > 0)
                C.Research->OpenCandidate(C.Research->SavedCandidates().Last().Id);
            CandidateOk = Count > 0 && Count == C.Research->SavedCandidates().Num() && C.Research->Result.IsSet() &&
                          Expected == Yohaku::EncodeProduct(C.Research->Result.GetValue());
        }
        const bool Unchanged = Before == Yohaku::Encode(C.Document.Get()) && DirtyBefore == C.Document.Dirty() &&
                               HistoryBefore == C.Document.UndoCount();
        const auto &P = C.Research->Result;
        const bool ExpectedProduct = P.IsSet() && (FeaturedColors
            ? P->ProductId == TEXT("106700") && P->WidthMm == 773 && P->DepthMm == 373 && P->HeightMm == 740 &&
                  P->Variants.Num() == 17 && P->Variants[0].Id == TEXT("featured-rank:653:7863") && !P->Variants[0].ImageUrl.IsEmpty()
            : BodyColors
            ? P->ProductId == TEXT("119617") && P->WidthMm == 599 && P->DepthMm == 450 && P->HeightMm == 1810 &&
                  P->Variants.Num() == 2 && !P->Variants[0].ImageUrl.IsEmpty() && !P->Variants[1].ImageUrl.IsEmpty()
            : SingleSpec
            ? P->ProductId == TEXT("116681") && P->WidthMm == 840 && P->DepthMm == 350 && P->HeightMm == 1820 &&
                  P->Variants.Num() == 1 && !P->Variants[0].ImageUrl.IsEmpty() && P->Variants[0].Images.Num() == 6
            : P->ProductId == TEXT("106294") && P->WidthMm == 1500 && P->DepthMm == 870 && P->HeightMm == 820 && P->Variants.Num() == 2);
        const bool Ok = CandidateOk && Unchanged && ExpectedProduct;
        Evidence->SetBoolField(TEXT("passed"), Ok);
        Evidence->SetBoolField(TEXT("sceneDirtyAndHistoryUnchanged"), Unchanged);
        Evidence->SetBoolField(TEXT("candidateSaveOrOfflineReloadPassed"), CandidateOk);
        Evidence->SetStringField(TEXT("status"), C.Research->Status);
        if (P.IsSet())
            Evidence->SetStringField(TEXT("product"), Yohaku::EncodeProduct(P.GetValue()));
        FString Json;
        FJsonSerializer::Serialize(Evidence, TJsonWriterFactory<>::Create(&Json));
        IFileManager::Get().MakeDirectory(*Root, true);
        FFileHelper::SaveStringToFile(
            Json, *(Root / (Reload ? TEXT("candidate-restart.json") : TEXT("product-evidence.json"))),
            FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        UE_LOG(LogTemp, Display, TEXT("YOHAKU_PRODUCT_SMOKE %s"), Ok ? TEXT("PASS") : TEXT("FAIL"));
        FTimerHandle Shot;
        C.GetWorldTimerManager().SetTimer(
            Shot,
            FTimerDelegate::CreateWeakLambda(
                &C,
                [&C, Root]() {
                    FScreenshotRequest::RequestScreenshot(Root / TEXT("product-research.png"), true, false);
                    FTimerHandle Quit;
                    C.GetWorldTimerManager().SetTimer(
                        Quit,
                        FTimerDelegate::CreateWeakLambda(
                            &C, [&C]() { UKismetSystemLibrary::QuitGame(&C, &C, EQuitPreference::Quit, false); }),
                        3, false);
                }),
            3, false);
    };
    if (Reload)
    {
        if (!Research->SavedCandidates().IsEmpty())
            Research->OpenCandidate(Research->SavedCandidates().Last().Id);
        Research->OnFinished();
    }
    else
        Research->Start();
}

void ARoomController::RunGenerationSmokeTest()
{
    FString Root, Models, Candidates;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root) ||
        !FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), Models) ||
        !FParse::Value(FCommandLine::Get(), TEXT("YohakuCandidateRoot="), Candidates))
        return;
    bShowResearch = true;
    const FString Before = Yohaku::Encode(Document.Get());
    const bool DirtyBefore = Document.Dirty();
    const int32 HistoryBefore = Document.UndoCount();
    const TWeakObjectPtr<ARoomController> Weak(this);
    Research->OnFinished = [Weak, Root, Before, DirtyBefore, HistoryBefore]() {
        if (!Weak.IsValid())
            return;
        auto &C = *Weak.Get();
        FString Variant = TEXT("27425");
        FParse::Value(FCommandLine::Get(), TEXT("YohakuGenerationVariant="), Variant);
        if (C.Research->Result.IsSet())
            C.Research->Generate(Variant);
        if (FParse::Param(FCommandLine::Get(), TEXT("YohakuGenerationBackgroundSmoke")))
        {
            C.bShowResearch = false;
            FTimerHandle ProgressShot;
            C.GetWorldTimerManager().SetTimer(ProgressShot, FTimerDelegate::CreateWeakLambda(&C, [Weak, Root]() {
                if (Weak.IsValid() && Weak->Research->LocalGeneration.Busy())
                    FScreenshotRequest::RequestScreenshot(Root / TEXT("generation-progress.png"), true, false);
            }), 12.f, false);
        }
        auto Timer = MakeShared<FTimerHandle>();
        C.GetWorldTimerManager().SetTimer(
            *Timer,
            FTimerDelegate::CreateWeakLambda(
                &C,
                [Weak, Root, Before, DirtyBefore, HistoryBefore, Timer]() {
                    if (!Weak.IsValid())
                        return;
                    auto &App = *Weak.Get();
                    if (App.Research->IsBusy())
                        return;
                    const FString EvidenceRoot = Root, OriginalScene = Before;
                    const auto SafeWeak = Weak;
                    const bool OriginalDirty = DirtyBefore;
                    const int32 OriginalHistory = HistoryBefore;
                    App.GetWorldTimerManager().ClearTimer(*Timer);
                    const bool Unchanged = OriginalScene == Yohaku::Encode(App.Document.Get()) &&
                                           App.Document.Dirty() == OriginalDirty &&
                                           App.Document.UndoCount() == OriginalHistory;
                    const bool FrameLimitRestored = !App.bGenerationFrameLimit && GEngine &&
                        FMath::IsNearlyEqual(GEngine->GetMaxFPS(), App.GenerationPreviousMaxFPS);
                    const bool ExpectFailure = FParse::Param(FCommandLine::Get(), TEXT("YohakuGenerationExpectedFailure"));
                    bool Ok = Unchanged && FrameLimitRestored && (ExpectFailure
                        ? !App.Research->LocalGeneration.Result.IsSet() && App.Research->LocalGeneration.Status.Contains(TEXT("全体写真が不足"))
                        : App.Research->LocalGeneration.Result.IsSet());
                    if (Ok && !ExpectFailure)
                    {
                        App.PlaceGenerated();
                        // Preview is deliberately separate from committing the placement.
                        App.Preview.X = 2500;
                        App.Preview.Z = 2000;
                        Ok &= App.DropFurniture();
                        App.Save();
                        Ok &= !App.Document.Dirty();
                        App.InspectStudy(App.Research->LocalGeneration.Result.GetValue());
                    }
                    auto O = MakeShared<FJsonObject>();
                    O->SetBoolField(TEXT("passed"), Ok);
                    O->SetBoolField(TEXT("generationPreservedScene"), Unchanged);
                    O->SetBoolField(TEXT("generationFrameLimitRestored"), FrameLimitRestored);
                    O->SetStringField(TEXT("status"), App.Research->LocalGeneration.Status);
                    O->SetStringField(TEXT("scene"), Yohaku::Encode(App.Document.Get()));
                    FString Json;
                    FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
                    FFileHelper::SaveStringToFile(Json, *(EvidenceRoot / TEXT("generation-runtime.json")),
                                                  FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                    FTimerHandle Shot;
                    App.GetWorldTimerManager().SetTimer(
                        Shot,
                        FTimerDelegate::CreateWeakLambda(
                            &App,
                            [SafeWeak, EvidenceRoot]() {
                                if (!SafeWeak.IsValid())
                                    return;
                                FScreenshotRequest::RequestScreenshot(EvidenceRoot / TEXT("generation.png"), true,
                                                                      false);
                                FTimerHandle Quit;
                                SafeWeak->GetWorldTimerManager().SetTimer(
                                    Quit,
                                    FTimerDelegate::CreateWeakLambda(SafeWeak.Get(),
                                                                     [SafeWeak]() {
                                                                         if (SafeWeak.IsValid())
                                                                             UKismetSystemLibrary::QuitGame(
                                                                                 SafeWeak.Get(), SafeWeak.Get(),
                                                                                 EQuitPreference::Quit, false);
                                                                     }),
                                    3, false);
                            }),
                        4, false);
                }),
            1, true);
    };
    FString SmokeProductUrl;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuGenerationProductUrl="), SmokeProductUrl))
        Research->SetInput(SmokeProductUrl);
    FString StoredCandidate;
    FGuid StoredCandidateId;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuGenerationCandidate="), StoredCandidate) &&
        FGuid::Parse(StoredCandidate, StoredCandidateId))
    {
        Research->OpenCandidate(StoredCandidateId);
        Research->OnFinished();
    }
    else
        Research->Start();
}
