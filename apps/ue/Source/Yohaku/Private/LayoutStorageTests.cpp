#include "LayoutStorage.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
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
    TestTrue(TEXT("save second"), FLayoutStorage::Save(TEXT("{\"b\":3}"), Error));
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
    return true;
}
#endif
