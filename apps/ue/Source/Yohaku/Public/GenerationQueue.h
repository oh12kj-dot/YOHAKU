#pragma once
#include "CoreMinimal.h"
#include "ProductSource.h"
#include "SceneDocument.h"

enum class EGenerationJobKind { Product, Text };
enum class EGenerationJobState { Pending, Running, Succeeded, Failed, Cancelled, Interrupted };
struct FGenerationJob
{
    EGenerationJobKind Kind = EGenerationJobKind::Product;
    FString Prompt;
    FGuid Id = FGuid::NewGuid(), Candidate;
    Yohaku::FProductSource Source;
    FString Variant, VariantName, Status;
    FString SurfaceModel, SurfaceHash, ReferencePhoto;
    bool bFreshShape = false;
    EGenerationJobState State = EGenerationJobState::Pending;
    TOptional<Yohaku::FAsset> Result;
    Yohaku::FProductSource GenerationSource() const;
};
// Game-thread state machine. Only the controller-owned research object drives the worker.
class FGenerationQueue
{
  public:
    ~FGenerationQueue();
    FGenerationQueue() = default;
    FGenerationQueue(const FGenerationQueue &) = delete;
    FGenerationQueue &operator=(const FGenerationQueue &) = delete;
    bool Add(const Yohaku::FProductSource &, const FGuid &, const FString &, FString &Error,
             const FString &SurfaceModel = {}, const FString &SurfaceHash = {}, const FString &ReferencePhoto = {}, bool bFreshShape = false);
    bool AddText(const FString &, FString &Error);
    void OpenJournal(const FString &Path);
    bool RetryInterrupted(const FGuid &Id, FString &Error);
    const FString &JournalNotice() const { return PersistenceError; }
    FGenerationJob *Next();
    const FGenerationJob *Active() const;
    bool Finish(const FGuid &, const TOptional<Yohaku::FAsset> &, const FString &);
    bool Cancel(const FGuid &);
    void ForgetDeletedModel(const FString &Id);
    int32 Waiting() const;
    uint64 Revision = 0, LibraryRevision = 0;
    const TArray<FGenerationJob> &Entries() const { return Jobs; }
  private:
    void PruneHistory();
    bool Commit(FString &Error);
    bool CanWrite(FString &Error) const;
    bool ReadJournal();
    int32 RecoverableCount() const;
    double NextJournalAttempt = 0;
    FString Journal, PersistenceError;
    void *JournalLease = nullptr;
    bool bJournalReadable = true;
    TArray<FGenerationJob> Jobs;
};

// Remaining-time estimate for the queue from recent real durations (seconds) of each kind.
// Past runs vary widely (about 1-8 minutes), so it is a range: median to 75th percentile.
struct FGenerationEstimate
{
    bool bKnown = false, bOverdue = false;
    double Low = 0, High = 0;
};
FGenerationEstimate EstimateGenerationQueue(const FGenerationQueue &Queue, const TArray<double> &ProductSeconds,
                                            const TArray<double> &TextSeconds, double ActiveElapsed);
FString FormatGenerationEstimate(const FGenerationEstimate &Estimate, bool bAnyWaiting);
// A failed job's status, restated as what happened and what to try next. The raw status stays in the
// details and the log; unknown failures get a general sentence rather than a guess.
FString DescribeGenerationFailure(const FString &Status);
