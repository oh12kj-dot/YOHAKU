#include "GenerationQueue.h"

Yohaku::FProductSource FGenerationJob::GenerationSource() const
{
    auto Copy = Source;
    if (const auto *V = Source.Variants.FindByPredicate([this](const auto &Item) { return Item.Id == Variant; });
        V && V->WidthMm > 0 && V->DepthMm > 0 && V->HeightMm > 0)
    { Copy.WidthMm = V->WidthMm; Copy.DepthMm = V->DepthMm; Copy.HeightMm = V->HeightMm; }
    return Copy;
}

bool FGenerationQueue::Add(const Yohaku::FProductSource &Source, const FGuid &Candidate,
                           const FString &Variant, FString &Error)
{
    const auto *V = Source.Variants.FindByPredicate([&](const auto &X) { return X.Id == Variant; });
    Yohaku::FProductSource Validated;
    if (!Candidate.IsValid() || !V || V->ImageUrl.IsEmpty() || V->Images.IsEmpty() ||
        !Yohaku::DecodeProduct(Yohaku::ProductToJson(Source), Validated))
    { Error = TEXT("写真に対応する色・仕様を選択してください。"); return false; }
    for (const auto &Job : Jobs)
        if ((Job.State == EGenerationJobState::Pending || Job.State == EGenerationJobState::Running) &&
            Job.Source.SourceUrl == Source.SourceUrl && Job.Source.ContentHash == Source.ContentHash && Job.Variant == Variant)
        { Error = TEXT("この商品・仕様は生成中または予約済みです。"); return false; }
    if (Waiting() >= 32)
    { Error = TEXT("生成待ちは32件までです。完了後に追加してください。"); return false; }
    PruneHistory();
    FGenerationJob Job;
    Job.Source = Source; Job.Candidate = Candidate; Job.Variant = Variant; Job.VariantName = V->Name;
    Job.Status = TEXT("生成待ち"); Jobs.Add(MoveTemp(Job)); ++Revision;
    return true;
}
void FGenerationQueue::PruneHistory()
{
    int32 Terminal = 0;
    for (int32 I = Jobs.Num()-1; I >= 0; --I)
        if (Jobs[I].State != EGenerationJobState::Pending && Jobs[I].State != EGenerationJobState::Running && ++Terminal > 20)
            Jobs.RemoveAt(I);
}
bool FGenerationQueue::AddText(const FString &Prompt, FString &Error)
{
    if (Prompt.TrimStartAndEnd().IsEmpty() || Prompt.Len() > 1000)
    { Error = TEXT("説明を1〜1000文字で入力してください。"); return false; }
    for (const auto &Job : Jobs)
        if (Job.Kind == EGenerationJobKind::Text && Job.Prompt == Prompt &&
            (Job.State == EGenerationJobState::Pending || Job.State == EGenerationJobState::Running))
        { Error = TEXT("この説明は生成中または予約済みです。"); return false; }
    if (Waiting() >= 32)
    { Error = TEXT("生成待ちは32件までです。完了後に追加してください。"); return false; }
    PruneHistory();
    FGenerationJob Job; Job.Kind = EGenerationJobKind::Text; Job.Prompt = Prompt;
    Job.Status = TEXT("生成待ち"); Jobs.Add(MoveTemp(Job)); ++Revision;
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
    if (Active()) return nullptr;
    for (auto &Job : Jobs) if (Job.State == EGenerationJobState::Pending)
    { Job.State = EGenerationJobState::Running; Job.Status = TEXT("生成を開始しています"); ++Revision; return &Job; }
    return nullptr;
}
bool FGenerationQueue::Finish(const FGuid &Id, const TOptional<Yohaku::FAsset> &Result, const FString &Status)
{
    for (auto &Job : Jobs) if (Job.Id == Id && Job.State == EGenerationJobState::Running)
    {
        Job.Result = Result; Job.Status = Status;
        Job.State = Result.IsSet() ? EGenerationJobState::Succeeded : EGenerationJobState::Failed;
        ++Revision; if (Result.IsSet()) ++LibraryRevision;
        return true;
    }
    return false;
}
bool FGenerationQueue::Cancel(const FGuid &Id)
{
    for (auto &Job : Jobs) if (Job.Id == Id &&
        (Job.State == EGenerationJobState::Pending || Job.State == EGenerationJobState::Running))
    { Job.State = EGenerationJobState::Cancelled; Job.Status = TEXT("取り消しました"); ++Revision; return true; }
    return false;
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
    // Order matters: the photo-analysis timeout also mentions GPU memory as a possible reason.
    if (Has(TEXT("写真解析AIの応答")) || Has(TEXT("写真解析モデルの起動")) || Has(TEXT("AIの応答が")))
        return TEXT("写真を判定するAIの応答が時間内に返りませんでした。ほかのアプリがGPUを使っていると起きやすくなります。"
                    "重いアプリを閉じてから、もう一度試してください。");
    if (Has(TEXT("制限時間を超えました")))
        return TEXT("生成が制限時間（30分）を超えたため止めました。PCの負荷が高い可能性があります。少し時間をおいて、もう一度試してください。");
    if (Has(TEXT("out of memory")) || Has(TEXT("CUBLAS_STATUS_ALLOC_FAILED")) || Has(TEXT("メモリが不足")))
        return TEXT("GPUのメモリが足りませんでした。ほかのアプリを閉じてから、もう一度試してください。");
    // Photo download only (flymee over the network); the local analyzer's own errors are matched above.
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
