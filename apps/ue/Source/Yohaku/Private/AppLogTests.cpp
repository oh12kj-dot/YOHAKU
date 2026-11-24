#include "AppLog.h"
#include "GenerationQueue.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAppLogContract, "Yohaku.Native.AppLog",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAppLogContract::RunTest(const FString &)
{
    const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("AppLogTest") /
                                                          FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const FDateTime Now(2026, 11, 21, 15, 30, 5);
    auto Day = [&](int32 DaysAgo) {
        const FDateTime D = Now - FTimespan::FromDays(DaysAgo);
        return Dir / FString::Printf(TEXT("yohaku-%04d%02d%02d.log"), D.GetYear(), D.GetMonth(), D.GetDay());
    };
    auto Exists = [](const FString &P) { return IFileManager::Get().FileExists(*P); };

    YohakuLog::WriteTo(Dir, Now, TEXT("generation"), TEXT("失敗: 棚\nTraceback line 1\r\nline 2\n"));
    YohakuLog::WriteTo(Dir, Now, TEXT("app"), TEXT("終了"));
    FString Text;
    TestTrue(TEXT("Today's file is written"), FFileHelper::LoadFileToString(Text, *Day(0)));
    TestTrue(TEXT("Entries are appended with time and category"),
             Text.Contains(TEXT("2026-11-21 15:30:05 [generation] 失敗: 棚")) && Text.Contains(TEXT("[app] 終了")));
    TestTrue(TEXT("Continuation lines are indented under their entry"),
             Text.Contains(TEXT("\r\n    Traceback line 1\r\n    line 2\r\n")));

    // Age: 20 days old goes, 13 days old stays; unrelated and malformed names are never touched.
    for (const FString &P : {Day(20), Day(14), Day(13)})
        FFileHelper::SaveStringToFile(TEXT("x"), *P);
    const FString Other = Dir / TEXT("notes.txt"), Bad = Dir / TEXT("yohaku-20261399.log");
    FFileHelper::SaveStringToFile(TEXT("keep"), *Other);
    FFileHelper::SaveStringToFile(TEXT("keep"), *Bad);
    YohakuLog::Prune(Dir, Now, 14, 1 << 30);
    TestFalse(TEXT("Older than the window is deleted"), Exists(Day(20)) || Exists(Day(14)));
    TestTrue(TEXT("Inside the window is kept"), Exists(Day(13)) && Exists(Day(0)));
    TestTrue(TEXT("Other files are left alone"), Exists(Other) && Exists(Bad));

    // Size: the oldest days go first until the total fits, but today's file always stays.
    const FString Kilobyte = FString::ChrN(1024, TEXT('a'));
    for (int32 Ago : {3, 2, 1})
        FFileHelper::SaveStringToFile(Kilobyte, *Day(Ago));
    FFileHelper::SaveStringToFile(Kilobyte, *Day(0));
    YohakuLog::Prune(Dir, Now, 14, 2048 + 512);
    TestFalse(TEXT("Oldest days removed first"), Exists(Day(13)) || Exists(Day(3)) || Exists(Day(2)));
    TestTrue(TEXT("Newest days kept within the cap"), Exists(Day(1)) && Exists(Day(0)));
    YohakuLog::Prune(Dir, Now, 14, 10);
    TestTrue(TEXT("Today's file survives even over the cap"), Exists(Day(0)) && !Exists(Day(1)));

    // A runaway day stops growing instead of filling the disk.
    FFileHelper::SaveStringToFile(FString::ChrN(int32(YohakuLog::MaxDayBytes) + 16, TEXT('b')), *Day(0));
    const int64 Before = IFileManager::Get().FileSize(*Day(0));
    YohakuLog::WriteTo(Dir, Now, TEXT("app"), TEXT("more"));
    TestEqual(TEXT("Day file cap stops further writes"), IFileManager::Get().FileSize(*Day(0)), Before);

    TestTrue(TEXT("Tail keeps the end"), YohakuLog::Tail(Day(0), 10).EndsWith(FString::ChrN(10, TEXT('b'))));
    TestTrue(TEXT("Tail of a missing file is empty"), YohakuLog::Tail(Dir / TEXT("missing.txt"), 10).IsEmpty());
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGenerationFailureWording, "Yohaku.Native.GenerationFailureWording",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGenerationFailureWording::RunTest(const FString &)
{
    // Real worker wordings (quantized_photo.py, LocalModels.cpp, multiview_photos.py).
    const FString Analyzer = DescribeGenerationFailure(TEXT("家具の生成に失敗しました。部屋と既存の家具は保持しています。 "
        "写真解析AIの応答が180秒以内に返りませんでした。GPUメモリ不足や他の処理による負荷の可能性があります。（経過 4:12）"));
    TestTrue(TEXT("Analyzer timeout reads as an AI timeout, not as GPU memory"),
             Analyzer.Contains(TEXT("AIの応答が時間内に返りませんでした")) && !Analyzer.Contains(TEXT("メモリが足りません")));
    TestTrue(TEXT("Analyzer startup timeout"),
             DescribeGenerationFailure(TEXT("写真解析モデルの起動が240秒を超えました。")).Contains(TEXT("AIの応答")));
    TestTrue(TEXT("Overall time limit"),
             DescribeGenerationFailure(TEXT("ローカル生成の制限時間を超えました。部屋は保持しました")).Contains(TEXT("30分")));
    TestTrue(TEXT("Photo download timeout"),
             DescribeGenerationFailure(TEXT("家具の生成に失敗しました。 <urlopen error timed out>")).Contains(TEXT("商品写真を取得できません")));
    TestTrue(TEXT("GPU memory"),
             DescribeGenerationFailure(TEXT("CUDA out of memory. Tried to allocate 20.00 MiB")).Contains(TEXT("GPUのメモリ")));
    TestTrue(TEXT("No usable front photo"),
             DescribeGenerationFailure(TEXT("同じ商品・色・仕様の正面全体写真を確定できませんでした。")).Contains(TEXT("写真が見つかりません")));
    const FString Unknown = DescribeGenerationFailure(TEXT("ZeroDivisionError: division by zero"));
    TestTrue(TEXT("Unknown failures are not guessed"), Unknown.Contains(TEXT("「詳細」とログ")));
    return true;
}
#endif
