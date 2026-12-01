#include "GenerationQueue.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace
{
bool Recoverable(EGenerationJobState State)
{
    return State == EGenerationJobState::Pending || State == EGenerationJobState::Running ||
           State == EGenerationJobState::Interrupted;
}
constexpr int32 JournalLimit = 32 * 1024 * 1024;
}

FGenerationQueue::~FGenerationQueue()
{
    if (JournalLease) ::CloseHandle(JournalLease);
}

void FGenerationQueue::OpenJournal(const FString &Path)
{
    check(Journal.IsEmpty());
    Journal = FPaths::ConvertRelativePathToFull(Path);
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Journal), true);
    auto Lease = ::CreateFileW(*(Journal + TEXT(".lock")), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (Lease == INVALID_HANDLE_VALUE)
    {
        PersistenceError = TEXT("生成予約を別のウィンドウで管理中か、保存先を開けません。管理中のウィンドウを閉じてから、余白を開き直してください。");
        return;
    }
    JournalLease = Lease;
    bJournalReadable = ReadJournal();
    if (!bJournalReadable) PersistenceError = TEXT("生成予約を読み込めません。既存の予約ファイルを保持しています。");
}

bool FGenerationQueue::ReadJournal()
{
    const auto Size = IFileManager::Get().FileSize(*Journal);
    if (Size < 0) return !IFileManager::Get().FileExists(*Journal);
    FString Json;
    TSharedPtr<FJsonObject> Root;
    const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
    double Version = 0;
    if (Size > JournalLimit || !FFileHelper::LoadFileToString(Json, *Journal) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root ||
        !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1 ||
        !Root->TryGetArrayField(TEXT("jobs"), Rows) || Rows->Num() > 33) return false;
    TArray<FGenerationJob> Loaded;
    TSet<FGuid> Seen;
    for (const auto &Value : *Rows)
    {
        const TSharedPtr<FJsonObject> *Row = nullptr, *Source = nullptr;
        FString State, Kind, Id, Candidate;
        FGenerationJob Job;
        if (!Value || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("id"), Id) ||
            !FGuid::ParseExact(Id, EGuidFormats::Digits, Job.Id) || !Job.Id.IsValid() || Seen.Contains(Job.Id) ||
            !(*Row)->TryGetStringField(TEXT("state"), State) ||
            (State != TEXT("pending") && State != TEXT("running") && State != TEXT("interrupted")) ||
            !(*Row)->TryGetStringField(TEXT("kind"), Kind)) return false;
        Seen.Add(Job.Id);
        if (Kind == TEXT("text"))
        {
            if (!(*Row)->TryGetStringField(TEXT("prompt"), Job.Prompt) ||
                Job.Prompt.TrimStartAndEnd().IsEmpty() || Job.Prompt.Len() > 1000) return false;
            Job.Kind = EGenerationJobKind::Text;
        }
        else if (Kind == TEXT("photo"))
        {
            if (!(*Row)->TryGetObjectField(TEXT("source"), Source) || !Yohaku::DecodeProduct(*Source, Job.Source) ||
                !(*Row)->TryGetStringField(TEXT("candidate"), Candidate) ||
                !FGuid::ParseExact(Candidate, EGuidFormats::Digits, Job.Candidate) || !Job.Candidate.IsValid() ||
                !(*Row)->TryGetStringField(TEXT("variant"), Job.Variant)) return false;
            const auto *V = Job.Source.Variants.FindByPredicate([&](const auto &Item) { return Item.Id == Job.Variant && !Item.Images.IsEmpty(); });
            if (!V) return false;
            Job.VariantName = V->Name;
            (*Row)->TryGetStringField(TEXT("surfaceModel"), Job.SurfaceModel);
            (*Row)->TryGetStringField(TEXT("surfaceHash"), Job.SurfaceHash);
            (*Row)->TryGetStringField(TEXT("referencePhoto"), Job.ReferencePhoto);
            (*Row)->TryGetBoolField(TEXT("freshShape"), Job.bFreshShape);
        }
        else return false;
        Job.State = State == TEXT("pending") ? EGenerationJobState::Pending : EGenerationJobState::Interrupted;
        Job.Status = State == TEXT("pending") ? TEXT("復元した予約") : TEXT("前回の生成が中断しました。内容を確認して再試行できます。");
        Loaded.Add(MoveTemp(Job));
    }
    Jobs = MoveTemp(Loaded);
    ++Revision;
    return true;
}

bool FGenerationQueue::CanWrite(FString &Error) const
{
    if (Journal.IsEmpty() || (JournalLease && bJournalReadable)) return true;
    Error = PersistenceError;
    return false;
}

bool FGenerationQueue::Commit(FString &Error)
{
    if (Journal.IsEmpty()) return true;
    if (!CanWrite(Error)) return false;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const auto &Job : Jobs)
    {
        if (!Recoverable(Job.State)) continue;
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("id"), Job.Id.ToString(EGuidFormats::Digits));
        Row->SetStringField(TEXT("state"), Job.State == EGenerationJobState::Pending ? TEXT("pending") :
                            Job.State == EGenerationJobState::Running ? TEXT("running") : TEXT("interrupted"));
        const bool bText = Job.Kind == EGenerationJobKind::Text;
        Row->SetStringField(TEXT("kind"), bText ? TEXT("text") : TEXT("photo"));
        if (bText) Row->SetStringField(TEXT("prompt"), Job.Prompt);
        else
        {
            Row->SetObjectField(TEXT("source"), Yohaku::ProductToJson(Job.Source));
            Row->SetStringField(TEXT("candidate"), Job.Candidate.ToString(EGuidFormats::Digits));
            Row->SetStringField(TEXT("variant"), Job.Variant);
            Row->SetStringField(TEXT("surfaceModel"), Job.SurfaceModel);
            Row->SetStringField(TEXT("surfaceHash"), Job.SurfaceHash);
            Row->SetStringField(TEXT("referencePhoto"), Job.ReferencePhoto);
            if (Job.bFreshShape) Row->SetBoolField(TEXT("freshShape"), true);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    auto Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("version"), 1);
    Root->SetArrayField(TEXT("jobs"), MoveTemp(Rows));
    FString Json;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json));
    const FString Temp = Journal + TEXT(".pending");
    if (FTCHARToUTF8(*Json).Length() > JournalLimit ||
        !FFileHelper::SaveStringToFile(Json, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
        !::MoveFileExW(*Temp, *Journal, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        Error = PersistenceError = TEXT("生成予約を保存できませんでした。保存先の空き容量とアクセス権を確認してください。");
        NextJournalAttempt = FPlatformTime::Seconds() + 2.;
        return false;
    }
    PersistenceError.Reset();
    NextJournalAttempt = 0;
    return true;
}

int32 FGenerationQueue::RecoverableCount() const
{
    int32 Count = 0;
    for (const auto &Job : Jobs) if (Recoverable(Job.State)) ++Count;
    return Count;
}

Yohaku::FProductSource FGenerationJob::GenerationSource() const
{
    auto Copy = Source;
    if (const auto *V = Source.Variants.FindByPredicate([this](const auto &Item) { return Item.Id == Variant; });
        V && V->WidthMm > 0 && V->DepthMm > 0 && V->HeightMm > 0)
    { Copy.WidthMm = V->WidthMm; Copy.DepthMm = V->DepthMm; Copy.HeightMm = V->HeightMm; }
    return Copy;
}

bool FGenerationQueue::Add(const Yohaku::FProductSource &Source, const FGuid &Candidate,
                           const FString &Variant, FString &Error, const FString &SurfaceModel,
                           const FString &SurfaceHash, const FString &ReferencePhoto, bool bFreshShape)
{
    if (!CanWrite(Error)) return false;
    if (const FString Block = Yohaku::ProductGenerationBlock(Source); !Block.IsEmpty())
    { Error = Block; return false; }
    const auto *V = Source.Variants.FindByPredicate([&](const auto &X) { return X.Id == Variant; });
    Yohaku::FProductSource Validated;
    if (!Candidate.IsValid() || !V || V->ImageUrl.IsEmpty() || V->Images.IsEmpty() ||
        !Yohaku::DecodeProduct(Yohaku::ProductToJson(Source), Validated))
    { Error = TEXT("写真に対応する色・仕様を選択してください。"); return false; }
    for (const auto &Job : Jobs)
        if ((Job.State == EGenerationJobState::Pending || Job.State == EGenerationJobState::Running) &&
            Job.Source.SourceUrl == Source.SourceUrl && Job.Source.ContentHash == Source.ContentHash && Job.Variant == Variant &&
            Job.SurfaceModel == SurfaceModel && Job.ReferencePhoto == ReferencePhoto)
        { Error = TEXT("この商品・仕様は生成中または予約済みです。"); return false; }
    if (RecoverableCount() >= 33 || Waiting() >= 32)
    { Error = TEXT("生成待ちは32件までです。完了後に追加してください。"); return false; }
    PruneHistory();
    FGenerationJob Job;
    Job.Source = Source; Job.Candidate = Candidate; Job.Variant = Variant; Job.VariantName = V->Name;
    Job.SurfaceModel = SurfaceModel; Job.SurfaceHash = SurfaceHash; Job.ReferencePhoto = ReferencePhoto;
    Job.bFreshShape = bFreshShape;
    Job.Status = TEXT("生成待ち"); Jobs.Add(MoveTemp(Job));
    if (!Commit(Error)) { Jobs.Pop(); return false; }
    ++Revision;
    return true;
}
void FGenerationQueue::PruneHistory()
{
    int32 Terminal = 0;
    for (int32 I = Jobs.Num()-1; I >= 0; --I)
        if (!Recoverable(Jobs[I].State) && ++Terminal > 20)
            Jobs.RemoveAt(I);
}
bool FGenerationQueue::AddText(const FString &Prompt, FString &Error)
{
    if (!CanWrite(Error)) return false;
    if (Prompt.TrimStartAndEnd().IsEmpty() || Prompt.Len() > 1000)
    { Error = TEXT("説明を1〜1000文字で入力してください。"); return false; }
    for (const auto &Job : Jobs)
        if (Job.Kind == EGenerationJobKind::Text && Job.Prompt == Prompt &&
            (Job.State == EGenerationJobState::Pending || Job.State == EGenerationJobState::Running))
        { Error = TEXT("この説明は生成中または予約済みです。"); return false; }
    if (RecoverableCount() >= 33 || Waiting() >= 32)
    { Error = TEXT("生成待ちは32件までです。完了後に追加してください。"); return false; }
    PruneHistory();
    FGenerationJob Job; Job.Kind = EGenerationJobKind::Text; Job.Prompt = Prompt;
    Job.Status = TEXT("生成待ち"); Jobs.Add(MoveTemp(Job));
    if (!Commit(Error)) { Jobs.Pop(); return false; }
    ++Revision;
    return true;
}
int32 FGenerationQueue::Waiting() const
{
    int32 Count = 0;
    for (const auto &Job : Jobs) if (Job.State == EGenerationJobState::Pending) ++Count;
    return Count;
}
const FGenerationJob *FGenerationQueue::Active() const
{
    return Jobs.FindByPredicate([](const auto &J) { return J.State == EGenerationJobState::Running; });
}
FGenerationJob *FGenerationQueue::Next()
{
    if (Active() || FPlatformTime::Seconds() < NextJournalAttempt) return nullptr;
    for (auto &Job : Jobs) if (Job.State == EGenerationJobState::Pending)
    {
        Job.State = EGenerationJobState::Running;
        FString Error;
        if (!Commit(Error)) { Job.State = EGenerationJobState::Pending; return nullptr; }
        Job.Status = TEXT("生成を開始しています"); ++Revision; return &Job;
    }
    return nullptr;
}
bool FGenerationQueue::Finish(const FGuid &Id, const TOptional<Yohaku::FAsset> &Result, const FString &Status)
{
    for (auto &Job : Jobs) if (Job.Id == Id && Job.State == EGenerationJobState::Running)
    {
        Job.Result = Result; Job.Status = Status;
        Job.State = Result.IsSet() ? EGenerationJobState::Succeeded : EGenerationJobState::Failed;
        FString Error; Commit(Error);
        ++Revision; if (Result.IsSet()) ++LibraryRevision;
        return true;
    }
    return false;
}
void FGenerationQueue::ForgetDeletedModel(const FString &Id)
{
    for (auto &Job : Jobs)
    {
        if (!Job.Result.IsSet() || Job.Result->Id != Id)
            continue;
        Job.Result.Reset();
        Job.Status = TEXT("モデルを削除しました");
        ++Revision;
    }
}
bool FGenerationQueue::Cancel(const FGuid &Id)
{
    for (auto &Job : Jobs) if (Job.Id == Id &&
        Recoverable(Job.State))
    {
        const auto Before = Job.State;
        Job.State = EGenerationJobState::Cancelled;
        FString Error;
        if (!Commit(Error) && Before != EGenerationJobState::Running) { Job.State = Before; return false; }
        Job.Status = TEXT("取り消しました"); ++Revision; return true;
    }
    return false;
}

bool FGenerationQueue::RetryInterrupted(const FGuid &Id, FString &Error)
{
    auto *Job = Jobs.FindByPredicate([&](const auto &Entry) { return Entry.Id == Id && Entry.State == EGenerationJobState::Interrupted; });
    if (!Job || Waiting() >= 32) { Error = TEXT("中断した予約を再試行できません。"); return false; }
    Job->State = EGenerationJobState::Pending;
    if (!Commit(Error)) { Job->State = EGenerationJobState::Interrupted; return false; }
    Job->Status = TEXT("生成待ち");
    ++Revision;
    return true;
}

namespace
{
// At least three samples before promising anything; median and upper quartile otherwise.
bool Quartiles(TArray<double> Samples, double &Median, double &Upper)
{
    Samples.RemoveAll([](double S) { return !FMath::IsFinite(S) || S <= 0; });
    if (Samples.Num() < 3) return false;
    Samples.Sort();
    Median = Samples[Samples.Num() / 2];
    Upper = Samples[FMath::Min(Samples.Num() - 1, Samples.Num() * 3 / 4)];
    return true;
}
}
FGenerationEstimate EstimateGenerationQueue(const FGenerationQueue &Queue, const TArray<double> &ProductSeconds,
                                            const TArray<double> &TextSeconds, double ActiveElapsed)
{
    FGenerationEstimate Out;
    double PM = 0, PU = 0, TM = 0, TU = 0;
    const bool Product = Quartiles(ProductSeconds, PM, PU), Text = Quartiles(TextSeconds, TM, TU);
    bool Any = false;
    for (const auto &Job : Queue.Entries())
    {
        const bool Running = Job.State == EGenerationJobState::Running;
        if (!Running && Job.State != EGenerationJobState::Pending) continue;
        const bool IsText = Job.Kind == EGenerationJobKind::Text;
        if (IsText ? !Text : !Product) return FGenerationEstimate();
        const double M = IsText ? TM : PM, U = IsText ? TU : PU;
        Any = true;
        if (Running)
        {
            Out.bOverdue = ActiveElapsed > U;
            Out.Low += FMath::Max(0., M - ActiveElapsed);
            Out.High += FMath::Max(0., U - ActiveElapsed);
        }
        else
        {
            Out.Low += M;
            Out.High += U;
        }
    }
    Out.bKnown = Any;
    return Out;
}
FString FormatGenerationEstimate(const FGenerationEstimate &E, bool bAnyWaiting)
{
    if (!E.bKnown) return TEXT("残り時間は、何回か生成すると表示できるようになります");
    if (E.bOverdue && !bAnyWaiting) return TEXT("見積もり時間を超えています。処理は継続中です");
    const int32 Low = FMath::CeilToInt32(E.Low / 60), High = FMath::CeilToInt32(E.High / 60);
    if (High <= 1) return TEXT("残り約1分（過去の生成から推定）");
    if (Low >= High) return FString::Printf(TEXT("残り約%d分（過去の生成から推定）"), High);
    return FString::Printf(TEXT("残り約%d〜%d分（過去の生成から推定）"), FMath::Max(1, Low), High);
}
FString DescribeGenerationFailure(const FString &Status)
{
    auto Has = [&](const TCHAR *Text) { return Status.Contains(Text, ESearchCase::IgnoreCase); };
    if (Has(TEXT("Gitが見つからない")))
        return TEXT("Gitが見つからないため、写真を取得する前に生成を止めました。生成環境の設定を確認してください。");
    if (Has(TEXT("ComfyUIの版")))
        return TEXT("ComfyUIの版を確認できません。生成環境を設定し直してください。");
    // Order matters: the photo-analysis timeout also mentions GPU memory as a possible reason.
    if (Has(TEXT("写真解析AIの応答")) || Has(TEXT("写真解析モデルの起動")) || Has(TEXT("AIの応答が")))
        return TEXT("写真を判定するAIの応答が時間内に返りませんでした。ほかのアプリがGPUを使っていると起きやすくなります。"
                    "重いアプリを閉じてから、もう一度試してください。");
    if (Has(TEXT("制限時間を超えました")))
        return TEXT("生成が制限時間（30分）を超えたため止めました。PCの負荷が高い可能性があります。少し時間をおいて、もう一度試してください。");
    if (Has(TEXT("out of memory")) || Has(TEXT("CUBLAS_STATUS_ALLOC_FAILED")) || Has(TEXT("メモリが不足")))
        return TEXT("GPUのメモリが足りませんでした。ほかのアプリを閉じてから、もう一度試してください。");
    if (Has(TEXT("HTTP 429")) || Has(TEXT("HTTP Error 429")))
        return TEXT("商品サイトが写真の取得を一時制限しています。時間をおいて再試行してください。"
                    "写真をお持ちの場合は「手持ちの家具」からも生成できます。");
    // The local analyzer's own errors are matched above.
    if (Has(TEXT("timed out")) || Has(TEXT("urlopen error")) || Has(TEXT("HTTP Error")))
        return TEXT("商品写真を取得できませんでした（通信が時間内に終わりませんでした）。ネット接続を確認して、もう一度試してください。");
    if (Has(TEXT("正面全体写真を確定できません")) || Has(TEXT("主写真を使用できません")) || Has(TEXT("前景が不足")) ||
        Has(TEXT("同一の写真が選ばれました")))
        return TEXT("3Dの元にできる写真が見つかりませんでした。家具全体が正面から写り、背景がすっきりした写真があると作れます。");
    if (Has(TEXT("登録した写真が見つかりません")))
        return TEXT("登録した写真が見つかりませんでした。もう一度「手持ちの家具」から登録してください。");
    if (Has(TEXT("起動できません")) || Has(TEXT("起動できませんでした")))
        return TEXT("生成の処理を始められませんでした。アプリを再起動して、もう一度試してください。");
    return TEXT("3D家具を作れませんでした。もう一度試しても失敗する場合は、「詳細」とログの内容を確認してください。");
}
