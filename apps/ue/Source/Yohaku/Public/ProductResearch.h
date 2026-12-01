#pragma once
#include "CoreMinimal.h"
#include "ProductSource.h"
#include "ProductCandidateStorage.h"
#include "LocalModels.h"
#include "GenerationQueue.h"
#include "TextModels.h"

// Transient research is deliberately separate from the saved room document.
class FProductResearch : public TSharedFromThis<FProductResearch, ESPMode::ThreadSafe>
{
  public:
    FString Input = TEXT("https://flymee.jp/product/106294/?pi_id=326211");
    FString Status;
    TOptional<Yohaku::FProductSource> Result;
    TFunction<void()> OnFinished;
    FProductResearch();
    ~FProductResearch();
    void SetInput(const FString &Value);
    void Start();
    // A product page the in-app browser loaded (unico, which refuses the app's own request). Parsed with the same
    // checks as a fetched page; on success it becomes the shown product. False with a reason otherwise.
    bool ImportPage(const FString &Url, const FString &Html, FString &Error);
    void Cancel();
    bool IsBusy() const { return bBusy || LocalGeneration.Busy() || TextGeneration.Busy(); }
    bool IsFetching() const { return bBusy; }
    bool HasGenerationWork() const { return Queue.Active() || Queue.Waiting() > 0; }
    void PollGenerationQueue();
    void CancelGeneration(const FGuid &Id);
    void Shutdown();
    FString QueueProgress() const;
    // Remaining time for the whole queue, estimated from recent real runs (a range, not a promise).
    FString RemainingEstimate() const;
    struct FFinishedGeneration
    {
        FString Name, Status;
        bool bSucceeded = false;
        // Failure only: the worker's own error text (traceback, analyzer log tail) and the job as queued, for a retry.
        FString Details;
        FGenerationJob Job;
    };
    // Queues the same input again (same product/variant, or same text). False with Error when it cannot.
    bool Retry(const FGenerationJob &Job, FString &Error);
    void RetryInterrupted(const FGuid &Id);
    void RegenerateSurface(const FString &PhotoId);
    void RegenerateShape();
    bool RegenerateModel(const Yohaku::FAsset &Asset, bool bSurfaceOnly, FString &Error, const FString &PhotoId = {});
    // Jobs that ended since the last call (for OS notifications while YOHAKU is in the background).
    TArray<FFinishedGeneration> TakeFinished();
    // The user's own furniture: copies the photos into the model library and queues photo generation.
    bool RegisterOwnFurniture(const FString &Name, double WidthMm, double DepthMm, double HeightMm,
                              const TArray<FString> &Photos, int32 ReferencePhoto, FString &Error);
    const FGenerationQueue &GenerationQueue() const { return Queue; }
    TOptional<Yohaku::FAsset> DisplayedModel() const;
    FString DisplayedGenerationStatus() const;
    void SelectGenerated(const FGuid &Id);
    void InspectGenerated(const Yohaku::FAsset &Asset);
    void ForgetDeletedModel(const FString &Id);
    FString Summary() const;
    void SaveCandidate();
    void OpenCandidate(const FGuid &Id);
    void ReloadCandidates();
    bool CanSaveCandidate() const { return !bBusy && Result.IsSet() && Candidates.IsReadable(); }
    Yohaku::FLocalGeneration LocalGeneration;
    FString GenerationVariantId;
    void Generate(const FString &VariantId);
    bool GenerateText(const FString &Prompt, FString &Error);
    Yohaku::FTextGeneration TextGeneration;
    const TArray<Yohaku::FProductCandidate> &SavedCandidates() const { return Candidates.Entries(); }
    FString CandidateStatus;

  private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FProductResearchContract;
#endif
    void Complete(uint64 RequestId, const FString &Url, TOptional<Yohaku::FProductSource> Product,
                  const FString &Error);
    TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancelled;
    bool bBusy = false;
    uint64 Generation = 0;
    double LastStart = -100;
    Yohaku::FProductCandidateStorage Candidates;
    FGenerationQueue Queue;
    TOptional<Yohaku::FAsset> InspectedModel;
    bool bStopping = false;
    double ActiveStartedAt = 0;
    TArray<double> ProductSeconds, TextSeconds;
    TArray<FFinishedGeneration> Finished;
    void ReloadTimingSamples();
};
