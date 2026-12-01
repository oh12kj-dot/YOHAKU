#include "ProductResearch.h"
#include "AppLog.h"
#include "GenerationJobStorage.h"
#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winhttp.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
#if PLATFORM_WINDOWS
struct FInternetHandle
{
    HINTERNET Value = nullptr;
    explicit FInternetHandle(HINTERNET In) : Value(In) {}
    ~FInternetHandle()
    {
        if (Value)
            WinHttpCloseHandle(Value);
    }
    FInternetHandle(const FInternetHandle &) = delete;
};
bool FetchHtml(const FString &Canonical, const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> &Cancelled,
               TArray<uint8> &Bytes, FString &Error)
{
    const int32 PathStart = Canonical.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 8);
    if (!Canonical.StartsWith(TEXT("https://")) || PathStart == INDEX_NONE) return false;
    const FString Host = Canonical.Mid(8, PathStart - 8);
    if (Host != TEXT("flymee.jp") && Host != TEXT("www.source-jp.com")) return false;
    const double Deadline = FPlatformTime::Seconds() + 12;
    auto Active = [&]() {
        if (Cancelled->Load())
        {
            Error = TEXT("取得を中止しました");
            return false;
        }
        if (FPlatformTime::Seconds() >= Deadline)
        {
            Error = TEXT("取得がタイムアウトしました。後でもう一度お試しください。");
            return false;
        }
        return true;
    };
    auto Failure = [&]() {
        if (Active())
            Error = TEXT("商品ページを取得できません。通信環境またはアクセス制限をご確認ください。");
        return false;
    };
    FInternetHandle Session(WinHttpOpen(L"YOHAKU product research/0.3", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!Session.Value || !WinHttpSetTimeouts(Session.Value, 2000, 2000, 2000, 2000))
        return Failure();
    FInternetHandle Connection(WinHttpConnect(Session.Value, *Host, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!Connection.Value || !Active())
        return Failure();
    const FString Path = Canonical.Mid(PathStart);
    const WCHAR *Accept[] = {L"text/html", nullptr};
    FInternetHandle Request(
        WinHttpOpenRequest(Connection.Value, L"GET", *Path, nullptr, WINHTTP_NO_REFERER, Accept, WINHTTP_FLAG_SECURE));
    if (!Request.Value)
        return Failure();
    DWORD Policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    DWORD Disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION | WINHTTP_DISABLE_COOKIES;
    DWORD Retries = 0;
    if (!WinHttpSetOption(Request.Value, WINHTTP_OPTION_REDIRECT_POLICY, &Policy, sizeof(Policy)) ||
        !WinHttpSetOption(Request.Value, WINHTTP_OPTION_DISABLE_FEATURE, &Disabled, sizeof(Disabled)) ||
        !WinHttpSetOption(Request.Value, WINHTTP_OPTION_CONNECT_RETRIES, &Retries, sizeof(Retries)))
        return Failure();
    // Certificate and hostname verification remain WinHTTP defaults. No credentials/cookies or redirects.
    if (!Active() ||
        !WinHttpSendRequest(Request.Value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !Active() || !WinHttpReceiveResponse(Request.Value, nullptr))
        return Failure();
    DWORD Code = 0, Size = sizeof(Code);
    if (!WinHttpQueryHeaders(Request.Value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &Code, &Size, WINHTTP_NO_HEADER_INDEX))
        return Failure();
    if (Code < 200 || Code >= 300)
    {
        Error = TEXT("商品ページが取得を受け付けませんでした。転送やアクセス制限は回避しません。");
        return false;
    }
    WCHAR Mime[256]{};
    Size = sizeof(Mime);
    if (!WinHttpQueryHeaders(Request.Value, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, Mime, &Size,
                             WINHTTP_NO_HEADER_INDEX))
        return Failure();
    FString MediaType = FString(Mime).ToLower();
    int32 Separator;
    if (MediaType.FindChar(';', Separator))
        MediaType.LeftInline(Separator);
    if (MediaType.TrimStartAndEnd() != TEXT("text/html"))
    {
        Error = TEXT("商品ページの形式がHTMLではありません。");
        return false;
    }
    uint8 Buffer[16384];
    for (;;)
    {
        if (!Active())
            return false;
        DWORD Remaining = FMath::Clamp(int32((Deadline - FPlatformTime::Seconds()) * 1000), 1, 2000);
        if (!WinHttpSetOption(Request.Value, WINHTTP_OPTION_RECEIVE_TIMEOUT, &Remaining, sizeof(Remaining)))
            return Failure();
        DWORD Read = 0;
        if (!WinHttpReadData(Request.Value, Buffer, sizeof(Buffer), &Read))
            return Failure();
        if (!Active())
            return false;
        if (Read == 0)
            break;
        if (Bytes.Num() + Read > Yohaku::ProductBodyLimit)
        {
            Error = TEXT("商品ページが取得上限の2MiBを超えました。");
            return false;
        }
        Bytes.Append(Buffer, Read);
    }
    return Active();
}
bool Fetch(const FString &Url, const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> &Cancelled,
           Yohaku::FProductSource &Product, FString &Error)
{
    FString Canonical;
    if (!Yohaku::ValidateProductUrl(Url, Canonical, Error)) return false;
    if (Yohaku::IsUnicoProductUrl(Canonical))
    {
        Error = TEXT("unicoの商品は「ブラウザで探す」で商品ページを開き、「この商品を追加」で追加してください。");
        return false;
    }
    TArray<uint8> Bytes;
    if (!FetchHtml(Canonical, Cancelled, Bytes, Error) || !Yohaku::ParseProduct(Bytes, Canonical, Product, Error))
        return false;
    const FString OfficialUrl = Yohaku::OfficialDimensionUrl(Product);
    if (!OfficialUrl.IsEmpty() && !Cancelled->Load())
    {
        FString OfficialError;
        Bytes.Reset();
        if (FetchHtml(OfficialUrl, Cancelled, Bytes, OfficialError))
        {
            if (!Yohaku::ParseOfficialDimensionEvidence(Bytes, Product))
                YohakuLog::Write(TEXT("product"), TEXT("メーカー仕様表の商品・外寸の記載を特定できませんでした"));
        }
        else if (!Cancelled->Load())
            YohakuLog::Write(TEXT("product"), TEXT("メーカー仕様表の取得: ") + OfficialError);
    }
    return !Cancelled->Load();
}
#else
bool Fetch(const FString &, const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> &, Yohaku::FProductSource &,
           FString &Error)
{
    Error = TEXT("この通信機能はWindows版に対応しています。");
    return false;
}
#endif
} // namespace
FProductResearch::FProductResearch()
{
    ReloadCandidates();
    ReloadTimingSamples();
    const auto PhotoRoot = Yohaku::FLocalModels::Root();
    const auto TextRoot = Yohaku::FTextModels::Root();
    FString TestRoot;
    if (!FApp::IsUnattended() || FParse::Value(FCommandLine::Get(), TEXT("YohakuModelRoot="), TestRoot))
        Queue.OpenJournal(PhotoRoot / TEXT("generation-queue.json"));
    Async(EAsyncExecution::ThreadPool, [PhotoRoot, TextRoot]() {
        Yohaku::GenerationJobStorage::Expire(PhotoRoot);
        Yohaku::GenerationJobStorage::Expire(TextRoot);
    });
}
void FProductResearch::ReloadCandidates()
{
    FString Error;
    CandidateStatus = Candidates.Reload(Error) ? FString::Printf(TEXT("保存済み掲載情報 %d件"),
                                                                 Candidates.Entries().Num())
                                               : Error;
}
void FProductResearch::SaveCandidate()
{
    if (!CanSaveCandidate())
        return;
    FGuid Id;
    bool Existing = false;
    FString Error;
    CandidateStatus = Candidates.Save(Result.GetValue(), Id, Existing, Error)
                          ? (Existing ? TEXT("同じ掲載内容は保存済みです。重複は作りませんでした。")
                                      : TEXT("出典付きの商品候補を保存しました。"))
                          : Error;
}
void FProductResearch::OpenCandidate(const FGuid &Id)
{
    if (bBusy)
        return;
    InspectedModel.Reset();
    GenerationVariantId.Reset();
    for (const auto &Item : Candidates.Entries())
        if (Item.Id == Id)
        {
            SetInput(Item.Source.SourceUrl);
            Result = Item.Source;
            Status = TEXT("保存済みの掲載情報・保存日時 UTC：") + Item.SavedAt;
            return;
        }
}
FProductResearch::~FProductResearch()
{
    Shutdown();
}
void FProductResearch::SetInput(const FString &Value)
{
    if (Input == Value)
        return;
    Cancel();
    if (!HasGenerationWork()) LocalGeneration.Status.Reset();
    InspectedModel.Reset();
    Input = Value;
    Status.Reset();
    Result.Reset();
}
void FProductResearch::Cancel()
{
    GenerationVariantId.Reset();
    InspectedModel.Reset();
    ++Generation;
    if (Cancelled)
        Cancelled->Store(true);
    if (bBusy)
        Status = TEXT("取得を中止しています…");
    Result.Reset();
}
void FProductResearch::Start()
{
    GenerationVariantId.Reset();
    if (bBusy)
        return;
    InspectedModel.Reset();
    if (!HasGenerationWork()) LocalGeneration.Status.Reset();
    Result.Reset();
    FString Url, Error;
    if (!Yohaku::ValidateProductUrl(Input.TrimStartAndEnd(), Url, Error))
    {
        Status = Error;
        return;
    }
    if (FPlatformTime::Seconds() - LastStart < 1)
    {
        Status = TEXT("少し待ってから取得してください。");
        return;
    }
    LastStart = FPlatformTime::Seconds();
    Input = Url;
    const uint64 Id = ++Generation;
    bBusy = true;
    Status = TEXT("商品ページを取得中… 部屋の編集は続けられます");
    Cancelled = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
    const auto Token = Cancelled.ToSharedRef();
    const TWeakPtr<FProductResearch, ESPMode::ThreadSafe> Weak = AsShared();
    Async(EAsyncExecution::ThreadPool, [Weak, Token, Id, Url]() {
        Yohaku::FProductSource P;
        FString Error;
        TOptional<Yohaku::FProductSource> Product;
        if (Fetch(Url, Token, P, Error))
            Product = MoveTemp(P);
        AsyncTask(ENamedThreads::GameThread, [Weak, Id, Url, Product = MoveTemp(Product), Error]() mutable {
            if (const auto Self = Weak.Pin())
                Self->Complete(Id, Url, MoveTemp(Product), Error);
        });
    });
}
bool FProductResearch::ImportPage(const FString &Url, const FString &Html, FString &Error)
{
    FString Canonical;
    if (!Yohaku::ValidateProductUrl(Url, Canonical, Error))
        return false;
    if (Html.IsEmpty())
    {
        Error = TEXT("ページを読み取れませんでした。表示し終わってからもう一度お試しください。");
        return false;
    }
    const FTCHARToUTF8 Utf8(*Html, Html.Len());
    TArray<uint8> Bytes;
    Bytes.Append(reinterpret_cast<const uint8 *>(Utf8.Get()), Utf8.Length());
    Yohaku::FProductSource Product;
    if (!Yohaku::ParseProduct(Bytes, Url, Product, Error))
        return false;
    Cancel();
    Input = Canonical;
    Result = MoveTemp(Product);
    Status = TEXT("ブラウザで開いたページから掲載情報を読み取りました");
    if (OnFinished)
        OnFinished();
    return true;
}
void FProductResearch::Complete(uint64 Id, const FString &Url, TOptional<Yohaku::FProductSource> Product,
                                const FString &Error)
{
    bBusy = false;
    Cancelled.Reset();
    if (Id != Generation || Url != Input)
    {
        Status = TEXT("取得を中止しました");
        return;
    }
    Result = MoveTemp(Product);
    Status = Result.IsSet() ? TEXT("掲載情報を取得しました") : Error;
    if (OnFinished)
        OnFinished();
}
FString FProductResearch::Summary() const
{
    if (!Result.IsSet())
    {
        const auto Displayed = DisplayedModel();
        if(!Displayed.IsSet()) return TEXT("");
        const auto& A=Displayed.GetValue();
        return A.Name + TEXT("\n\n出典 ") + A.SourceUrl +
            TEXT("\n\n") + A.DimensionEvidenceSummary + TEXT("\n\n") +
            (A.PhotoUseSummary.IsEmpty() ? TEXT("写真の利用内訳は記録されていません") : A.PhotoUseSummary);
    }
    const auto &P = Result.GetValue();
    const Yohaku::FProductVariant *SelectedVariant = P.Variants.FindByPredicate([this](const auto &V) { return V.Id == GenerationVariantId; });
    FString Text = P.Name + TEXT("\n\n");
    if (!P.bDimensionsUnresolved)
        Text += FString::Printf(TEXT("掲載外寸  幅 %.1f × 奥行 %.1f × 高さ %.1f mm\n\n"), P.WidthMm, P.DepthMm, P.HeightMm);
    Text += TEXT("色・仕様候補\n");
    for (const auto &V : P.Variants)
        Text += FString::Printf(TEXT("・%s（%s %s）\n%s\n"), *V.Name, V.SourceIdKind == TEXT("featured-rank") ? TEXT("掲載カラーID") : TEXT("仕様ID"), V.SourceIdKind == TEXT("featured-rank") ? *V.SourceId : *V.Id,
                                V.ImageUrl.IsEmpty() ? *V.ImageNote : *V.ImageUrl);
    if (SelectedVariant)
        Text += FString::Printf(TEXT("\n選択した仕様の掲載写真候補 %d枚\n"), SelectedVariant->Images.Num());
    if (!P.AlternateConfiguration.IsEmpty())
        Text += TEXT("\n別仕様の記載：") + P.AlternateConfiguration + TEXT("\n");
    Text += TEXT("\n") + Yohaku::DescribeDimensionEvidence(P, SelectedVariant);
    if (const auto Model = DisplayedModel(); Model.IsSet())
        Text += TEXT("\n\n") + (Model->PhotoUseSummary.IsEmpty() ? FString(TEXT("写真の利用内訳は記録されていません")) : Model->PhotoUseSummary);
    Text += TEXT("\n\n商品ページ ") + P.SourceUrl + TEXT("\n取得 UTC ") + P.RetrievedAt + TEXT("\nSHA-256 ") + P.ContentHash;
    return Text;
}

void FProductResearch::Generate(const FString &Variant)
{
    if (!CanSaveCandidate())
        return;
    if (const FString Block = Yohaku::ProductGenerationBlock(*Result); !Block.IsEmpty())
    {
        CandidateStatus = Block;
        return;
    }
    FGuid Id;
    bool Existing = false;
    FString Error;
    if (!Candidates.Save(Result.GetValue(), Id, Existing, Error) ||
        !Queue.Add(Result.GetValue(), Id, Variant, Error))
        CandidateStatus = Error;
    else
    {
        GenerationVariantId = Variant;
        InspectedModel.Reset();
        CandidateStatus = TEXT("生成を予約しました。商品画面を閉じても続行します。");
        PollGenerationQueue();
    }
}

bool FProductResearch::Retry(const FGenerationJob &Job, FString &Error)
{
    if (bStopping) { Error = TEXT("終了処理中のため予約できません"); return false; }
    const bool Added = Job.Kind == EGenerationJobKind::Text ? Queue.AddText(Job.Prompt, Error)
                                                            : Queue.Add(Job.Source, Job.Candidate, Job.Variant, Error,
                                                                        Job.SurfaceModel, Job.SurfaceHash, Job.ReferencePhoto, Job.bFreshShape);
    if (!Added) return false;
    YohakuLog::Write(TEXT("generation"), FString::Printf(TEXT("再試行を予約: %s"),
        *(Job.Kind == EGenerationJobKind::Text ? Job.Prompt.Left(40) : Job.Source.Name)));
    PollGenerationQueue();
    return true;
}

void FProductResearch::RetryInterrupted(const FGuid &Id)
{
    FString Error;
    if (!bStopping && Queue.RetryInterrupted(Id, Error))
    {
        CandidateStatus = TEXT("中断した生成を再試行します。");
        PollGenerationQueue();
    }
    else CandidateStatus = Error;
}

void FProductResearch::RegenerateSurface(const FString &PhotoId)
{
    const auto Asset = DisplayedModel();
    if (!Asset.IsSet()) return;
    FString Error;
    if (!RegenerateModel(*Asset, true, Error, PhotoId)) CandidateStatus = Error;
}

void FProductResearch::RegenerateShape()
{
    const auto Asset = DisplayedModel();
    if (!Asset.IsSet()) return;
    FString Error;
    if (!RegenerateModel(*Asset, false, Error)) CandidateStatus = Error;
}

bool FProductResearch::RegenerateModel(const Yohaku::FAsset &Asset, bool bSurfaceOnly, FString &Error, const FString &PhotoId)
{
    if (bStopping) { Error = TEXT("終了処理中のため予約できません。"); return false; }
    if (!bSurfaceOnly && Asset.Id.StartsWith(TEXT("text-v2-")))
    {
        Yohaku::FAsset Verified;
        FString Prompt;
        if (!Yohaku::FTextModels::Resolve(Asset.Id, Asset.ManifestHash, Verified, Error, &Prompt) || !GenerateText(Prompt, Error))
            return false;
        CandidateStatus = TEXT("元の説明でモデルの再生成を予約しました。");
        return true;
    }
    Yohaku::FProductSource Source;
    FGuid Candidate;
    if (!Yohaku::FLocalModels::ReadGenerationSource(Asset, Source, Candidate, Error, bSurfaceOnly)) return false;
    auto *Variant = Source.Variants.FindByPredicate([&](const auto &V) { return V.Id == Asset.VariantId; });
    if (!Variant) { Error = TEXT("元の色・仕様を確認できません。"); return false; }
    if (!PhotoId.IsEmpty())
    {
        const int32 Index = Variant->Images.IndexOfByPredicate([&](const auto &Image) { return Image.Id == PhotoId; });
        if (Index == INDEX_NONE) { Error = TEXT("この仕様の写真を選んでください。"); return false; }
        Variant->ImageUrl = Variant->Images[Index].Url;
        if (Index > 0) Variant->Images.Swap(0, Index);
    }
    if (!Queue.Add(Source, Candidate, Asset.VariantId, Error, bSurfaceOnly ? Asset.Id : FString(),
                   bSurfaceOnly ? Asset.ManifestHash : FString(), PhotoId, !bSurfaceOnly)) return false;
    CandidateStatus = bSurfaceOnly ? TEXT("表面の作り直しを予約しました。元の家具は保持します。")
                                   : TEXT("形と表面の作り直しを予約しました。");
    PollGenerationQueue();
    return true;
}
// The worker leaves error.txt (Python traceback) and, for photo analysis, the llama.cpp server log in the job folder.
// Copy their ends into the app log so a failure stays explainable after job folders are cleaned up.
static FString FailureDetails(const FString &JobDirectory)
{
    if (JobDirectory.IsEmpty()) return FString();
    FString Details;
    const FString Trace = YohakuLog::Tail(JobDirectory / TEXT("error.txt"), 6000);
    if (!Trace.IsEmpty()) Details += TEXT("error.txt:\n") + Trace;
    TArray<FString> ServerLogs;
    IFileManager::Get().FindFilesRecursive(ServerLogs, *JobDirectory, TEXT("photo-analysis-server.log"), true, false);
    ServerLogs.Sort([](const FString &A, const FString &B) { return IFileManager::Get().GetTimeStamp(*A) > IFileManager::Get().GetTimeStamp(*B); });
    if (!ServerLogs.IsEmpty())
    {
        const FString Server = YohakuLog::Tail(ServerLogs[0], 3000);
        if (!Server.IsEmpty()) Details += (Details.IsEmpty() ? TEXT("") : TEXT("\n")) + FString(TEXT("photo-analysis-server.log:\n")) + Server;
    }
    return Details;
}
bool FProductResearch::GenerateText(const FString &Prompt, FString &Error)
{
    if (bStopping || !Queue.AddText(Prompt, Error)) return false;
    PollGenerationQueue();
    return true;
}
void FProductResearch::PollGenerationQueue()
{
    if (bStopping) return;
    if (const auto *Job = Queue.Active())
    {
        const auto Id = Job->Id;
        const FGenerationJob Snapshot = *Job; // Finish may prune history; keep the input for a retry.
        const bool IsText = Job->Kind == EGenerationJobKind::Text;
        const FString Name = IsText ? Job->Prompt.Left(40) : Job->Source.Name;
        if (IsText)
        {
            TextGeneration.Poll();
            if (TextGeneration.Busy()) return;
            Queue.Finish(Id, TextGeneration.Result, TextGeneration.Status);
        }
        else
        {
            LocalGeneration.Poll();
            if (LocalGeneration.Busy()) return;
            Queue.Finish(Id, LocalGeneration.Result, LocalGeneration.Status);
        }
        const bool Succeeded = IsText ? TextGeneration.Result.IsSet() : LocalGeneration.Result.IsSet();
        if (Succeeded && IsText)
            TextSeconds.Add(FPlatformTime::Seconds() - ActiveStartedAt);
        if (Succeeded && !IsText)
            ReloadTimingSamples(); // the worker just wrote this run's total-timing.json
        const FString JobStatus = IsText ? TextGeneration.Status : LocalGeneration.Status;
        const FString Details = Succeeded || IsText ? FString() : FailureDetails(LocalGeneration.JobDirectoryForDiagnostics());
        const int32 Seconds = FMath::RoundToInt32(FPlatformTime::Seconds() - ActiveStartedAt);
        YohakuLog::Write(TEXT("generation"), FString::Printf(TEXT("%s: %s（%s・%d秒）\n%s%s%s"),
            Succeeded ? TEXT("完了") : TEXT("失敗"), *Name, IsText ? TEXT("言葉から") : TEXT("写真から"), Seconds, *JobStatus,
            Details.IsEmpty() ? TEXT("") : TEXT("\n"), *Details));
        Finished.Add({Name, JobStatus, Succeeded, Details, Snapshot});
    }
    while (auto *Job = Queue.Next())
    {
        FString Error;
        const bool Started = Job->Kind == EGenerationJobKind::Text
            ? TextGeneration.Start(Job->Prompt, Error)
            : LocalGeneration.Start(Job->GenerationSource(), Job->Candidate, Job->Variant, Error,
                                    Job->SurfaceModel, Job->SurfaceHash, Job->bFreshShape);
        const FString Name = Job->Kind == EGenerationJobKind::Text ? Job->Prompt.Left(40) : Job->Source.Name;
        if (Started)
        {
            ActiveStartedAt = FPlatformTime::Seconds();
            YohakuLog::Write(TEXT("generation"), FString::Printf(TEXT("開始: %s（%s）"), *Name,
                Job->Kind == EGenerationJobKind::Text ? TEXT("言葉から") : TEXT("写真から")));
            return;
        }
        const FGenerationJob Snapshot = *Job;
        const FString Failure = Error.IsEmpty() ? TEXT("生成処理を起動できませんでした") : Error;
        Queue.Finish(Job->Id, {}, Failure);
        YohakuLog::Write(TEXT("generation"), FString::Printf(TEXT("失敗（開始できず）: %s\n%s"), *Name, *Failure));
        Finished.Add({Name, Failure, false, FString(), Snapshot});
    }
}
TArray<FProductResearch::FFinishedGeneration> FProductResearch::TakeFinished()
{
    return MoveTemp(Finished);
}
void FProductResearch::ReloadTimingSamples()
{
    // Each photo generation leaves <model root>/jobs/<id>/total-timing.json; reused models are not runs.
    struct FSample
    {
        FDateTime At;
        double Seconds;
    };
    TArray<FSample> Samples;
    IFileManager::Get().IterateDirectory(*(Yohaku::FLocalModels::Root() / TEXT("jobs")), [&](const TCHAR *Path, bool Directory) {
        if (!Directory) return true;
        const FString File = FString(Path) / TEXT("total-timing.json");
        FString Text;
        TSharedPtr<FJsonObject> O;
        double Seconds = 0;
        bool Reused = true;
        if (IFileManager::Get().FileSize(*File) > 0 && IFileManager::Get().FileSize(*File) < 4096 &&
            FFileHelper::LoadFileToString(Text, *File) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), O) && O &&
            O->TryGetNumberField(TEXT("seconds"), Seconds) && O->TryGetBoolField(TEXT("reused"), Reused) && !Reused &&
            FMath::IsFinite(Seconds) && Seconds > 0 && Seconds < 3600)
            Samples.Add({IFileManager::Get().GetTimeStamp(*File), Seconds});
        return true;
    });
    Samples.Sort([](const FSample &A, const FSample &B) { return A.At > B.At; });
    ProductSeconds.Reset();
    for (int32 I = 0; I < FMath::Min(10, Samples.Num()); ++I)
        ProductSeconds.Add(Samples[I].Seconds);
}
FString FProductResearch::RemainingEstimate() const
{
    if (!HasGenerationWork()) return {};
    return FormatGenerationEstimate(EstimateGenerationQueue(Queue, ProductSeconds, TextSeconds, FPlatformTime::Seconds() - ActiveStartedAt),
                                    Queue.Waiting() > 0);
}
bool FProductResearch::RegisterOwnFurniture(const FString &Name, double WidthMm, double DepthMm, double HeightMm,
                                           const TArray<FString> &Photos, int32 ReferencePhoto, FString &Error)
{
    if (bStopping) return false;
    if (Photos.IsEmpty() || Photos.Num() > 8)
    {
        Error = TEXT("写真を1〜8枚選んでください。");
        return false;
    }
    if (!Photos.IsValidIndex(ReferencePhoto))
    {
        Error = TEXT("選んだ写真の中から基準写真を指定してください。");
        return false;
    }
    const FString Owned = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
    const FString Folder = Yohaku::FLocalModels::Root() / TEXT("own-photos") / Owned;
    auto Abort = [&](const FString &Message) {
        IFileManager::Get().DeleteDirectory(*Folder, false, true);
        if (!Message.IsEmpty()) Error = Message;
        return false;
    };
    TArray<uint8> All;
    TArray<FString> Files;
    for (const auto &Path : Photos)
    {
        TArray<uint8> Bytes;
        const int64 Size = IFileManager::Get().FileSize(*Path);
        if (Size <= 0 || Size > 16 * 1024 * 1024 || !FFileHelper::LoadFileToArray(Bytes, *Path))
            return Abort(TEXT("写真を読み込めません（1枚16MBまで）: ") + FPaths::GetCleanFilename(Path));
        // The content decides the type, not the file name.
        FString Ext;
        if (Bytes.Num() > 3 && Bytes[0] == 0xFF && Bytes[1] == 0xD8 && Bytes[2] == 0xFF) Ext = TEXT("jpg");
        else if (Bytes.Num() > 8 && Bytes[0] == 0x89 && Bytes[1] == 'P' && Bytes[2] == 'N' && Bytes[3] == 'G') Ext = TEXT("png");
        else if (Bytes.Num() > 12 && !FMemory::Memcmp(Bytes.GetData(), "RIFF", 4) && !FMemory::Memcmp(Bytes.GetData() + 8, "WEBP", 4)) Ext = TEXT("webp");
        else return Abort(TEXT("JPEG・PNG・WebPの写真を選んでください: ") + FPaths::GetCleanFilename(Path));
        const FString File = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower() + TEXT(".") + Ext;
        if (!FFileHelper::SaveArrayToFile(Bytes, *(Folder / File)))
            return Abort(TEXT("写真をライブラリへ保存できません"));
        All.Append(Bytes);
        Files.Add(File);
    }
    Yohaku::FProductSource Source;
    if (!Yohaku::MakeOwnedProduct(Owned, Name, WidthMm, DepthMm, HeightMm, Files, Yohaku::Sha256(All), Source, Error,
                                 ReferencePhoto))
        return Abort(FString());
    if (!Queue.Add(Source, FGuid::NewGuid(), Source.Variants[0].Id, Error))
        return Abort(FString());
    PollGenerationQueue();
    return true;
}
void FProductResearch::CancelGeneration(const FGuid &Id)
{
    if (const auto *Active = Queue.Active(); Active && Active->Id == Id)
    {
        if (Active->Kind == EGenerationJobKind::Text) TextGeneration.Cancel();
        else LocalGeneration.Cancel();
    }
    Queue.Cancel(Id);
    PollGenerationQueue();
}
void FProductResearch::Shutdown()
{
    bStopping = true;
    Cancel();
    LocalGeneration.Cancel();
    TextGeneration.Cancel();
}
FString FProductResearch::QueueProgress() const
{
    const auto *Active = Queue.Active();
    if (!Active) return {};
    return (Active->Kind == EGenerationJobKind::Text ? Active->Prompt : Active->Source.Name + TEXT(" / ") + Active->VariantName) +
        FString::Printf(TEXT("\n待機 %d件・%s\n"), Queue.Waiting(), *RemainingEstimate()) +
        (Active->Kind == EGenerationJobKind::Text ? TextGeneration.Status : LocalGeneration.Status);
}
TOptional<Yohaku::FAsset> FProductResearch::DisplayedModel() const
{
    if (InspectedModel.IsSet() && (!Result.IsSet() || InspectedModel->VariantId == GenerationVariantId)) return InspectedModel;
    if (!Result.IsSet()) return {};
    const auto &Jobs = Queue.Entries();
    for (int32 I = Jobs.Num()-1; I >= 0; --I)
        if (Jobs[I].Source.SourceUrl == Result->SourceUrl && Jobs[I].Source.ContentHash == Result->ContentHash &&
            Jobs[I].Variant == GenerationVariantId)
            return Jobs[I].Result;
    return {};
}
FString FProductResearch::DisplayedGenerationStatus() const
{
    if (const auto Model = DisplayedModel(); InspectedModel.IsSet() && Model.IsSet()) return Model->QualitySummary;
    if (!Result.IsSet()) return {};
    const auto &Jobs = Queue.Entries();
    for (int32 I = Jobs.Num()-1; I >= 0; --I)
        if (Jobs[I].Source.SourceUrl == Result->SourceUrl && Jobs[I].Source.ContentHash == Result->ContentHash &&
            Jobs[I].Variant == GenerationVariantId)
            return Jobs[I].State == EGenerationJobState::Running ? LocalGeneration.Status : Jobs[I].Status;
    return {};
}
void FProductResearch::SelectGenerated(const FGuid &Id)
{
    for (const auto &Job : Queue.Entries()) if (Job.Id == Id && Job.Result.IsSet())
    {
        // Explicit selection, never a background completion, changes the product being inspected.
        Cancel();
        if (Job.Kind == EGenerationJobKind::Text) { Result.Reset(); InspectedModel = Job.Result; return; }
        Input = Job.Source.SourceUrl; Result = Job.Source;
        GenerationVariantId = Job.Variant; InspectedModel = Job.Result;
        return;
    }
}
void FProductResearch::InspectGenerated(const Yohaku::FAsset &Asset)
{
    Cancel(); Input = Asset.SourceUrl; InspectedModel = Asset;
}
void FProductResearch::ForgetDeletedModel(const FString &Id)
{
    if (InspectedModel.IsSet() && InspectedModel->Id == Id)
        InspectedModel.Reset();
    Queue.ForgetDeletedModel(Id);
}
