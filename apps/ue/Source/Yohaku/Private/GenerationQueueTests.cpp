#include "GenerationQueue.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenerationJournalContract, "Yohaku.Native.GenerationJournal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGenerationJournalContract::RunTest(const FString &)
{
    const FString Path = FPaths::ProjectSavedDir() / TEXT("generation-journal-tests") /
        (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".json"));
    FString Error;
    FGuid First, Second;
    {
        FGenerationQueue Primary;
        Primary.OpenJournal(Path);
        if (!TestTrue(TEXT("First reservation persisted"), Primary.AddText(TEXT("chair"), Error)) ||
            !TestTrue(TEXT("Second reservation persisted"), Primary.AddText(TEXT("table"), Error))) return false;
        First = Primary.Entries()[0].Id;
        Second = Primary.Entries()[1].Id;
        TestTrue(TEXT("First launches after persistence"), Primary.Next() != nullptr);
        FGenerationQueue Concurrent;
        Concurrent.OpenJournal(Path);
        TestFalse(TEXT("Second window cannot overwrite the journal"), Concurrent.AddText(TEXT("cabinet"), Error));
    }
    {
        FGenerationQueue Restored;
        Restored.OpenJournal(Path);
        if (!TestEqual(TEXT("Both entries restored"), Restored.Entries().Num(), 2)) return false;
        TestTrue(TEXT("Interrupted active work does not run by itself"), Restored.Entries()[0].State == EGenerationJobState::Interrupted);
        const auto *Next = Restored.Next();
        TestTrue(TEXT("Waiting work is retained"), Next && Next->Id == Second);
        Restored.Finish(Second, {}, TEXT("test"));
        TestTrue(TEXT("Interrupted work is explicitly requeued"), Restored.RetryInterrupted(First, Error));
        Next = Restored.Next();
        TestTrue(TEXT("Retry keeps the original input"), Next && Next->Id == First && Next->Prompt == TEXT("chair"));
        TestTrue(TEXT("Cancellation removes the active reservation"), Restored.Cancel(First));
    }
    FGenerationQueue Empty;
    Empty.OpenJournal(Path);
    TestTrue(TEXT("Completed and cancelled entries never come back"), Empty.Entries().IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenerationQueueContract, "Yohaku.Native.GenerationQueue",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGenerationQueueContract::RunTest(const FString &)
{
    TArray<uint8> Fixture;
    // Use a validated real source fixture, not an implementation-shaped fake product.
    FFileHelper::LoadFileToArray(Fixture, *(FPaths::ProjectDir()/TEXT("../../tests/fixtures/flymee-product.html")));
    Yohaku::FProductSource A;
    FString Error;
    if (!TestTrue(TEXT("Source fixture decodes"), Yohaku::ParseProduct(Fixture,
        TEXT("https://flymee.jp/product/106294/?pi_id=326211"),A,Error))) return false;
    TArray<uint8> TableFixture;
    FFileHelper::LoadFileToArray(TableFixture, *(FPaths::ProjectDir()/TEXT("../../tests/fixtures/flymee-14486.html")));
    Yohaku::FProductSource Table;
    if (TestTrue(TEXT("Table fixture parses"), Yohaku::ParseProduct(TableFixture,
        TEXT("https://flymee.jp/product/14486/?pi_id=834181"), Table, Error)) && Table.Variants.Num() == 2)
    {
        FGenerationQueue SizeQueue;
        TestTrue(TEXT("150 cm table queued"), SizeQueue.Add(Table, FGuid::NewGuid(), Table.Variants[1].Id, Error));
        const auto &Job = SizeQueue.Entries()[0];
        TestEqual(TEXT("Stored candidate width stays original"), Job.Source.WidthMm, 1300.0);
        TestEqual(TEXT("Generation uses selected width"), Job.GenerationSource().WidthMm, 1500.0);
        TestEqual(TEXT("Input source unchanged"), Table.WidthMm, 1300.0);
    }
    {
        FGenerationQueue Mixed;
        FString Prompt = TEXT("幅80cmの本棚");
        TestTrue(TEXT("Text accepted"), Mixed.AddText(Prompt, Error));
        const auto TextId = Mixed.Entries().Last().Id;
        TestFalse(TEXT("Duplicate text rejected"), Mixed.AddText(Prompt, Error));
        TestTrue(TEXT("Product behind text accepted"), Mixed.Add(A, FGuid::NewGuid(), A.Variants[0].Id, Error));
        const auto ProductId = Mixed.Entries().Last().Id;
        Prompt = TEXT("変更後");
        TestEqual(TEXT("Prompt is an immutable snapshot"), Mixed.Entries()[0].Prompt, FString(TEXT("幅80cmの本棚")));
        TestTrue(TEXT("Text starts first"), Mixed.Next()->Id == TextId);
        TestNull(TEXT("Mixed jobs share one active slot"), Mixed.Next());
        TestTrue(TEXT("Text failure recorded"), Mixed.Finish(TextId, {}, TEXT("failed")));
        TestTrue(TEXT("Failure advances to product"), Mixed.Next()->Id == ProductId);
        TestTrue(TEXT("Active product cancellation"), Mixed.Cancel(ProductId));
        TestTrue(TEXT("Text accepted after cancellation"), Mixed.AddText(Prompt, Error));
        const auto CancelId = Mixed.Entries().Last().Id;
        TestTrue(TEXT("Pending text cancellation"), Mixed.Cancel(CancelId));
        TestNull(TEXT("Cancelled text does not start"), Mixed.Next());
        for (int32 I=0; I<32; ++I)
            TestTrue(TEXT("Text fills shared capacity"), Mixed.AddText(FString::Printf(TEXT("家具%d"), I), Error));
        TestFalse(TEXT("Shared capacity rejects product"), Mixed.Add(A, FGuid::NewGuid(), A.Variants[0].Id, Error));
        TestFalse(TEXT("Shared capacity rejects text"), Mixed.AddText(TEXT("追加"), Error));
        TestFalse(TEXT("Empty text rejected"), Mixed.AddText(TEXT("  "), Error));
    }
    const auto Candidate = FGuid::NewGuid();
    const FString Variant = A.Variants[0].Id;
    const FString OriginalName = A.Name;
    FGenerationQueue Queue;
    TestTrue(TEXT("First request accepted"), Queue.Add(A,Candidate,Variant,Error));
    const auto First = Queue.Entries()[0].Id;
    auto B = A; B.Name += TEXT(" B"); B.ContentHash = FString::ChrN(64,'b');
    TestTrue(TEXT("Second snapshot accepted"), Queue.Add(B,Candidate,Variant,Error));
    const auto Second = Queue.Entries()[1].Id;
    TestFalse(TEXT("Duplicate pending rejected"),Queue.Add(B,Candidate,Variant,Error));
    TestTrue(TEXT("FIFO starts first"), Queue.Next()->Id == First);
    TestNull(TEXT("Cannot dispatch another active worker"),Queue.Next());
    A.Name = TEXT("Changed editor selection");
    TestEqual(TEXT("Queued source is immutable snapshot"),Queue.Entries()[0].Source.Name,OriginalName);
    TestFalse(TEXT("Cannot finish a pending job"), Queue.Finish(Second,{},TEXT("bad")));
    TestTrue(TEXT("Failure is terminal"),Queue.Finish(First,{},TEXT("timeout")));
    TestTrue(TEXT("Failure advances FIFO"),Queue.Next()->Id == Second);
    Yohaku::FAsset Asset; Asset.Id=TEXT("test-asset");
    TestTrue(TEXT("Success is retained per job"), Queue.Finish(Second,Asset,TEXT("complete")));
    TestEqual(TEXT("One success publication"),Queue.LibraryRevision,uint64(1));
    TestFalse(TEXT("Terminal cannot finish twice"),Queue.Finish(Second,Asset,TEXT("again")));
    TestFalse(TEXT("Terminal cannot cancel"),Queue.Cancel(Second));
    TestEqual(TEXT("Failure keeps its error"),Queue.Entries()[0].Status,FString(TEXT("timeout")));
    TestTrue(TEXT("Completion survives worker moving on"),Queue.Entries()[1].Result.IsSet());
    TestTrue(TEXT("Re-generation after terminal is allowed"),Queue.Add(B,Candidate,Variant,Error));
    const auto Third=Queue.Entries().Last().Id;
    TestTrue(TEXT("Pending cancellation succeeds"),Queue.Cancel(Third));
    TestNull(TEXT("Cancelled pending never starts"),Queue.Next());
    TestTrue(TEXT("Active cancellation setup"),Queue.Add(B,Candidate,Variant,Error));
    const auto Fourth=Queue.Next()->Id;
    TestTrue(TEXT("Cancel active"),Queue.Cancel(Fourth));
    TestNull(TEXT("No running state remains"),Queue.Active());
    TestFalse(TEXT("Invalid variant refused"),Queue.Add(B,Candidate,TEXT("missing"),Error));
    TestFalse(TEXT("Invalid candidate refused"),Queue.Add(B,FGuid(),Variant,Error));
    for(int32 I=0;I<32;++I) { auto P=B; P.ContentHash=FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower()+FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower(); TestTrue(TEXT("Bounded pending setup"),Queue.Add(P,Candidate,Variant,Error)); }
    auto Extra=B;Extra.ContentHash=FString::ChrN(64,'e');
    TestFalse(TEXT("Pending capacity enforced"),Queue.Add(Extra,Candidate,Variant,Error));
    TestEqual(TEXT("No accepted work lost at limit"),Queue.Waiting(),32);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenerationEstimateContract, "Yohaku.Native.GenerationEstimate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGenerationEstimateContract::RunTest(const FString &)
{
    FString Error;
    FGenerationQueue Queue;
    TestFalse(TEXT("Empty queue has no estimate"), EstimateGenerationQueue(Queue, {60, 120, 180}, {}, 0).bKnown);
    TestTrue(TEXT("Two text jobs queued"), Queue.AddText(TEXT("棚"), Error) && Queue.AddText(TEXT("机"), Error));
    Queue.Next();
    TestFalse(TEXT("Fewer than three samples promises nothing"), EstimateGenerationQueue(Queue, {}, {60, 120}, 10).bKnown);
    TestEqual(TEXT("Unknown wording"), FormatGenerationEstimate(EstimateGenerationQueue(Queue, {}, {}, 10), true),
              FString(TEXT("残り時間は、何回か生成すると表示できるようになります")));
    // Samples 60..240: median 180, upper quartile 240. Running 60s in, one more waiting.
    const TArray<double> Text = {240, 60, 180, 120};
    const auto E = EstimateGenerationQueue(Queue, {}, Text, 60);
    TestTrue(TEXT("Range covers running remainder plus waiting job"), E.bKnown && E.Low == 120 + 180 && E.High == 180 + 240 && !E.bOverdue);
    TestEqual(TEXT("Range wording"), FormatGenerationEstimate(E, true), FString(TEXT("残り約5〜7分（過去の生成から推定）")));
    const auto Late = EstimateGenerationQueue(Queue, {}, Text, 300);
    TestTrue(TEXT("Past the upper quartile counts as overdue, never negative"), Late.bOverdue && Late.Low == 180 && Late.High == 240);
    TestEqual(TEXT("Overdue alone reads as nearly done"), FormatGenerationEstimate({true, true, 0, 0}, false),
              FString(TEXT("見積もり時間を超えています。処理は継続中です")));
    TestFalse(TEXT("A kind without samples makes the whole estimate unknown"),
              EstimateGenerationQueue(Queue, {100, 200, 300}, {}, 10).bKnown);
    // Owned furniture (local photos) goes through the same queue as product generation.
    Yohaku::FProductSource Own;
    TestTrue(TEXT("Owned furniture source"), Yohaku::MakeOwnedProduct(TEXT("0123456789abcdef0123456789abcdef"), TEXT("ローテーブル"), 900, 450, 380,
        {TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.jpg")}, FString::ChrN(64, TEXT('a')), Own, Error));
    FGenerationQueue Owned;
    TestTrue(TEXT("Owned furniture queues"), Owned.Add(Own, FGuid::NewGuid(), Own.Variants[0].Id, Error));
    TestTrue(TEXT("Queued owned job uses measured size"), Owned.Entries()[0].GenerationSource().WidthMm == 900);
    Owned.Next();
    TestTrue(TEXT("Product samples drive owned jobs"), EstimateGenerationQueue(Owned, {100, 200, 300}, {}, 0).bKnown);
    return true;
}
#endif
