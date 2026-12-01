#include "LayoutStorage.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "DesktopIntegration.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutSavesContract, "Yohaku.Native.LayoutSaves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLayoutSavesContract::RunTest(const FString &)
{
    using namespace Yohaku;
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("LayoutSavesTest") / FGuid::NewGuid().ToString());
    IFileManager::Get().MakeDirectory(*Folder, true);
    FLayoutStorage::SetFolderForTest(Folder);
    ON_SCOPE_EXIT { FLayoutStorage::SetFolderForTest(FString()); IFileManager::Get().DeleteDirectory(*Folder, false, true); };
    FString Error, Json, Id, Id2;

    // A new PC: nothing listed, the first layout is "current", and the first save names it.
    TestEqual(TEXT("empty list"), FLayoutStorage::List().Num(), 0);
    TestEqual(TEXT("first id"), FLayoutStorage::ActiveId(), FString(TEXT("current")));
    TestFalse(TEXT("nothing to load"), FLayoutStorage::Load(Json, Error));
    TestTrue(TEXT("first save"), FLayoutStorage::Save(TEXT("{\"a\":1}"), Error));
    TestEqual(TEXT("one listed"), FLayoutStorage::List().Num(), 1);
    TestEqual(TEXT("first name"), FLayoutStorage::ActiveName(), FString(TEXT("レイアウト1")));
    TestTrue(TEXT("index written"), IFileManager::Get().FileExists(*(Folder / TEXT("saves.json"))));

    // Create does not switch; SetActive moves Save/Load to the other file.
    TestTrue(TEXT("create"), FLayoutStorage::Create(TEXT("寝室"), TEXT("{\"b\":2}"), Id, Error));
    TestFalse(TEXT("duplicate name"), FLayoutStorage::Create(TEXT("寝室"), TEXT("{}"), Id2, Error));
    TestFalse(TEXT("blank name"), FLayoutStorage::Create(TEXT("  "), TEXT("{}"), Id2, Error));
    TestFalse(TEXT("padded name"), FLayoutStorage::Create(TEXT(" a"), TEXT("{}"), Id2, Error));
    TestFalse(TEXT("long name"), FLayoutStorage::Create(FString::ChrN(41, TEXT('x')), TEXT("{}"), Id2, Error));
    TestEqual(TEXT("still first"), FLayoutStorage::ActiveId(), FString(TEXT("current")));
    TestTrue(TEXT("switch"), FLayoutStorage::SetActive(Id, Error));
    TestTrue(TEXT("load second"), FLayoutStorage::Load(Json, Error) && Json == TEXT("{\"b\":2}"));
    const TOptional<FString> FirstBaseline(FString(TEXT("{\"a\":1}")));
    const TOptional<FString> SecondBaseline(Json);
    const TOptional<FString> MissingBaseline;
    TestTrue(TEXT("a window can save its own layout while another layout is active"),
        FLayoutStorage::Save(TEXT("{\"a\":1}"), Error, TEXT("current"), &FirstBaseline));
    TestEqual(TEXT("another window remains active"), FLayoutStorage::ActiveId(), Id);
    TestFalse(TEXT("first save never replaces an existing file"), FLayoutStorage::Save(TEXT("{}"), Error, Id, &MissingBaseline));
    TestTrue(TEXT("save second"), FLayoutStorage::Save(TEXT("{\"b\":3}"), Error));
    TestFalse(TEXT("stale editor cannot overwrite a newer save"), FLayoutStorage::Save(TEXT("{}"), Error, Id, &SecondBaseline));
    TestTrue(TEXT("newer save retained"), FLayoutStorage::Load(Json, Error) && Json == TEXT("{\"b\":3}"));
    const TOptional<FString> LatestBaseline(Json);
    if (!FLayoutStorage::Save(TEXT("{\"b\":4}"), Error, Id, &LatestBaseline))
        AddError(TEXT("Matching baseline should save: ") + Error);
    TestTrue(TEXT("first untouched"), FLayoutStorage::LoadId(TEXT("current"), Json, Error) && Json == TEXT("{\"a\":1}"));
    TestFalse(TEXT("unknown id"), FLayoutStorage::SetActive(TEXT("..\\x"), Error));
    TestFalse(TEXT("path id refused"), FLayoutStorage::LoadId(TEXT("../current"), Json, Error));

    // Rename keeps names unique (case-insensitive) and allows keeping one's own name.
    TestTrue(TEXT("rename"), FLayoutStorage::Rename(Id, TEXT("Bedroom"), Error));
    TestFalse(TEXT("rename to taken"), FLayoutStorage::Rename(TEXT("current"), TEXT("bedroom"), Error));
    TestTrue(TEXT("rename same"), FLayoutStorage::Rename(Id, TEXT("Bedroom"), Error));

    // The open layout cannot be removed; another one goes away and drops from the list.
    TestFalse(TEXT("remove open"), FLayoutStorage::Remove(Id, Error));
    TestTrue(TEXT("back to first"), FLayoutStorage::SetActive(TEXT("current"), Error));
    TestTrue(TEXT("remove other"), FLayoutStorage::Remove(Id, Error));
    TestFalse(TEXT("file gone"), IFileManager::Get().FileExists(*(Folder / Id + TEXT(".yohaku.json"))));
    TestEqual(TEXT("one left"), FLayoutStorage::List().Num(), 1);

    // A broken index loses only names: every layout file is still listed and the first one opens.
    TestTrue(TEXT("create again"), FLayoutStorage::Create(TEXT("書斎"), TEXT("{}"), Id, Error) && FLayoutStorage::SetActive(Id, Error));
    FFileHelper::SaveStringToFile(TEXT("{broken"), *(Folder / TEXT("saves.json")));
    TestEqual(TEXT("both listed"), FLayoutStorage::List().Num(), 2);
    TestEqual(TEXT("falls back to first"), FLayoutStorage::ActiveId(), FString(TEXT("current")));
    // An index entry whose file was deleted outside the app is dropped, and the open layout falls back.
    TestTrue(TEXT("switch again"), FLayoutStorage::SetActive(Id, Error));
    IFileManager::Get().Delete(*(Folder / Id + TEXT(".yohaku.json")));
    TestEqual(TEXT("missing dropped"), FLayoutStorage::List().Num(), 1);
    TestEqual(TEXT("fallback after missing"), FLayoutStorage::ActiveId(), FString(TEXT("current")));
    TestEqual(TEXT("next name"), FLayoutStorage::NextName(), FString(TEXT("レイアウト2")));
    const auto RejectMissingModel = [](FString &Reason) { Reason = TEXT("missing model"); return false; };
    TestFalse(TEXT("save checks references before touching the document"),
        FLayoutStorage::Save(TEXT("{\"a\":2}"), Error, TEXT("current"), &FirstBaseline, RejectMissingModel));
    TestFalse(TEXT("failed save as does not publish a layout"),
        FLayoutStorage::Create(TEXT("Recovered"), TEXT("{\"a\":2}"), Id2, Error, true, RejectMissingModel));
    TestEqual(TEXT("only original remains after rejection"), FLayoutStorage::List().Num(), 1);
    TestTrue(TEXT("save as opens a new layout"), FLayoutStorage::Create(TEXT("Recovered"), TEXT("{\"a\":2}"), Id2, Error, true));
    TestNotEqual(TEXT("save as uses new ID"), Id2, FString(TEXT("current")));
    TestEqual(TEXT("copy is active"), FLayoutStorage::ActiveId(), Id2);
    TestTrue(TEXT("copy contents read back"), FLayoutStorage::Load(Json, Error) && Json == TEXT("{\"a\":2}"));
    TestTrue(TEXT("original survives save as"), FLayoutStorage::LoadId(TEXT("current"), Json, Error) && Json == TEXT("{\"a\":1}"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLayoutProcessRace, "Yohaku.Native.LayoutProcessRace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLayoutProcessRace::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Role, Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuCrossLayoutRole="), Role))
    { AddInfo(TEXT("Run via tools/test-layout-processes.ps1")); return true; }
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root) ||
        (Role != TEXT("first") && Role != TEXT("second"))) return false;
    FString Error, Other, Saved;
    const FString Model = Root / TEXT("race-model.bin");
    const TOptional<FString> Baseline(FString(TEXT("{}")));
    auto Signal = [&](const TCHAR *Name, const FString &Value = TEXT("ready")) {
        return FFileHelper::SaveStringToFile(Value, *(Root / Name), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };
    auto Await = [&](const TCHAR *Name) {
        const double Deadline = FPlatformTime::Seconds() + 45;
        while (!FPaths::FileExists(Root / Name) && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(.03f);
        return TestTrue(FString(TEXT("Process signalled ")) + Name, FPaths::FileExists(Root / Name));
    };
    if (Role == TEXT("first"))
    {
        if (!FLayoutStorage::Save(TEXT("{}"), Error) ||
            !FLayoutStorage::Create(TEXT("Second"), TEXT("{}"), Other, Error) ||
            !FFileHelper::SaveStringToFile(TEXT("fixture"), *Model) || !Signal(TEXT("first-ready"), Other) ||
            !Await(TEXT("second-saved"))) return false;
        TestTrue(TEXT("First process saves original with the second active"), FLayoutStorage::Save(TEXT("{\"a\":1}"), Error, TEXT("current"), &Baseline));
        TestEqual(TEXT("Last opened layout stays the second"), FLayoutStorage::ActiveId(), Other);
        if (!Signal(TEXT("first-saved")) || !Await(TEXT("second-stale"))) return false;
        return FLayoutStorage::WithWriteLock([&](FString &Reason) {
            FString Staged;
            if (!YohakuDesktop::StageForRecycle(Model, Staged) || !Signal(TEXT("model-staged")) ||
                !Await(TEXT("second-attempting"))) return false;
            FPlatformProcess::Sleep(.2f);
            return TestFalse(TEXT("Second process cannot enter before model deletion commits"),
                             FPaths::FileExists(Root / TEXT("validator-called")));
        }, Error);
    }
    if (!Await(TEXT("first-ready")) || !FFileHelper::LoadFileToString(Other, *(Root / TEXT("first-ready"))) ||
        !FLayoutStorage::SetActive(Other, Error) ||
        !FLayoutStorage::Save(TEXT("{\"b\":1}"), Error, Other, &Baseline) ||
        !Signal(TEXT("second-saved")) || !Await(TEXT("first-saved"))) return false;
    TestFalse(TEXT("Stale process cannot overwrite the original"), FLayoutStorage::Save(TEXT("{\"b\":2}"), Error, TEXT("current"), &Baseline));
    if (!Signal(TEXT("second-stale")) || !Await(TEXT("model-staged")) || !Signal(TEXT("second-attempting"))) return false;
    const TOptional<FString> Latest(FString(TEXT("{\"b\":1}")));
    TestFalse(TEXT("Saved references are rejected after model deletion"), FLayoutStorage::Save(TEXT("{\"model\":1}"),
        Error, Other, &Latest, [&](FString &Reason) {
            Signal(TEXT("validator-called"));
            Reason = TEXT("model absent");
            return FPaths::FileExists(Model);
        }));
    TestTrue(TEXT("Validator ran after the deletion released the write lock"), FPaths::FileExists(Root / TEXT("validator-called")));
    TestTrue(TEXT("Both layouts retain their correct content"), FLayoutStorage::LoadId(TEXT("current"), Saved, Error) &&
        Saved == TEXT("{\"a\":1}") && FLayoutStorage::LoadId(Other, Saved, Error) && Saved == Latest.GetValue());
    return true;
}
#endif
