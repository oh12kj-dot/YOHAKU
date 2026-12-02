#include "ArrangementChoices.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Yohaku
{
namespace
{
const TCHAR *Word(EUseChoice C) { return C == EUseChoice::Must ? TEXT("must") : TEXT("never"); }
bool ReadWord(const FString &S, EUseChoice &Out)
{
    if (S == TEXT("must")) { Out = EUseChoice::Must; return true; }
    if (S == TEXT("never")) { Out = EUseChoice::Never; return true; }
    return false;
}
} // namespace

FString FArrangementChoiceStore::DefaultPath()
{
    return FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/Preferences/arrangement-choices.json"));
}

FUseChoices FArrangementChoiceStore::Get(const FString &LayoutKey) const
{
    const FEntry *E = Layouts.Find(LayoutKey);
    return E ? E->Choices : FUseChoices();
}

void FArrangementChoiceStore::Set(const FString &LayoutKey, const FString &LayoutName, const FUseChoices &Choices, const TSet<FGuid> *KnownItems)
{
    FEntry E;
    E.Name = LayoutName;
    for (const auto &P : Choices.Items)
        if (P.Value != EUseChoice::Auto && (!KnownItems || KnownItems->Contains(P.Key))) E.Choices.Items.Add(P.Key, P.Value);
    for (const auto &P : Choices.Models)
        if (P.Value != EUseChoice::Auto) E.Choices.Models.Add(P.Key, P.Value);
    if (E.Choices.Items.IsEmpty() && E.Choices.Models.IsEmpty()) Layouts.Remove(LayoutKey);
    else Layouts.Add(LayoutKey, E);
}

FString FArrangementChoiceStore::ToJson() const
{
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("schema"), 1);
    TSharedRef<FJsonObject> All = MakeShared<FJsonObject>();
    TArray<FString> Keys;
    Layouts.GetKeys(Keys);
    Keys.Sort();
    for (const FString &Key : Keys)
    {
        const FEntry &E = Layouts[Key];
        TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
        One->SetStringField(TEXT("name"), E.Name);
        TSharedRef<FJsonObject> Items = MakeShared<FJsonObject>(), Models = MakeShared<FJsonObject>();
        for (const auto &P : E.Choices.Items) Items->SetStringField(P.Key.ToString(EGuidFormats::DigitsWithHyphens), Word(P.Value));
        for (const auto &P : E.Choices.Models) Models->SetStringField(P.Key, Word(P.Value));
        One->SetObjectField(TEXT("items"), Items);
        One->SetObjectField(TEXT("models"), Models);
        All->SetObjectField(Key, One);
    }
    Root->SetObjectField(TEXT("layouts"), All);
    FString Out;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out));
    return Out;
}

bool FArrangementChoiceStore::FromJson(const FString &Json, FString &Error)
{
    Layouts.Reset();
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) { Error = TEXT("not JSON"); return false; }
    double Schema = 0;
    const TSharedPtr<FJsonObject> *All = nullptr;
    if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1 || !Root->TryGetObjectField(TEXT("layouts"), All) || !All) { Error = TEXT("schema 1 expected"); return false; }
    TMap<FString, FEntry> Parsed;
    for (const auto &Pair : (*All)->Values)
    {
        const TSharedPtr<FJsonObject> One = Pair.Value.IsValid() && Pair.Value->Type == EJson::Object ? Pair.Value->AsObject() : nullptr;
        const TSharedPtr<FJsonObject> *Items = nullptr, *Models = nullptr;
        FEntry E;
        if (!One.IsValid() || !One->TryGetStringField(TEXT("name"), E.Name) || !One->TryGetObjectField(TEXT("items"), Items) || !One->TryGetObjectField(TEXT("models"), Models))
        { Error = FString(TEXT("layout ")) + FString(*Pair.Key); return false; }
        for (const auto &I : (*Items)->Values)
        {
            FGuid Id;
            FString Text;
            EUseChoice C;
            if (!FGuid::Parse(FString(*I.Key), Id) || !I.Value.IsValid() || !I.Value->TryGetString(Text) || !ReadWord(Text, C)) { Error = TEXT("item choice"); return false; }
            E.Choices.Items.Add(Id, C);
        }
        for (const auto &M : (*Models)->Values)
        {
            FString Text;
            EUseChoice C;
            if (FString(*M.Key).IsEmpty() || !M.Value.IsValid() || !M.Value->TryGetString(Text) || !ReadWord(Text, C)) { Error = TEXT("model choice"); return false; }
            E.Choices.Models.Add(FString(*M.Key), C);
        }
        Parsed.Add(FString(*Pair.Key), E);
    }
    Layouts = Parsed;
    return true;
}

bool FArrangementChoiceStore::Load(const FString &Path, FString &Error)
{
    Layouts.Reset();
    Error.Reset();
    if (!IFileManager::Get().FileExists(*Path)) return true;
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)) { Error = TEXT("unreadable"); return false; }
    if (!FromJson(Json, Error)) { Layouts.Reset(); return false; }
    return true;
}

bool FArrangementChoiceStore::Save(const FString &Path, FString &Error) const
{
    IFileManager &Files = IFileManager::Get();
    Files.MakeDirectory(*FPaths::GetPath(Path), true);
    const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(ToJson(), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) { Error = TEXT("cannot write"); return false; }
    if (!Files.Move(*Path, *Temp, true, true, false, true))
    {
        Files.Delete(*Temp, false, true, true);
        Error = TEXT("cannot replace");
        return false;
    }
    Error.Reset();
    return true;
}
} // namespace Yohaku
