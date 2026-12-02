#include "ArrangementTaste.h"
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
const TCHAR *LightnessName = TEXT("lightness"), *SaturationName = TEXT("saturation"), *WoodName = TEXT("wood_share"), *LegsName = TEXT("legs_share"), *AmountName = TEXT("amount");
constexpr double MultiplierSaid = 0.01; // a multiplier closer to 1 than this is not worth a sentence
constexpr double WeightSaid = 0.03;
double ClampMultiplier(double M) { return FMath::Clamp(M, TasteMultiplierMin, TasteMultiplierMax); }
double ClampWeight(double V) { return FMath::Clamp(V, -TasteWeightLimit, TasteWeightLimit); }
// "好み（学習）" learns through its look weights, not through a multiplier of its own.
bool IsLearnedRule(const FString &Key) { return Key != TEXT("taste_learned") && FindArrangementRule(Key) != nullptr; }
const TCHAR *TasteJa(const FString &Word)
{
    if (Word == TEXT("natural")) return TEXT("ナチュラル");
    if (Word == TEXT("scandinavian")) return TEXT("北欧");
    if (Word == TEXT("modern")) return TEXT("モダン");
    if (Word == TEXT("minimal")) return TEXT("ミニマル");
    if (Word == TEXT("industrial")) return TEXT("インダストリアル");
    if (Word == TEXT("vintage")) return TEXT("ヴィンテージ");
    if (Word == TEXT("japanese")) return TEXT("和");
    if (Word == TEXT("midcentury")) return TEXT("ミッドセンチュリー");
    if (Word == TEXT("classic")) return TEXT("クラシック");
    return nullptr;
}
void Nudge(TMap<FString, double> &Map, const FString &Key, double Delta, double Limit)
{
    const double Old = Map.Contains(Key) ? Map[Key] : 0.0;
    const double New = FMath::Clamp(Old + Delta, -Limit, Limit);
    if (New == 0) Map.Remove(Key);
    else Map.Add(Key, New);
}
void Scale(TMap<FString, double> &Map, const FString &Key, double Exponent)
{
    const double Old = Map.Contains(Key) ? Map[Key] : 1.0;
    const double New = ClampMultiplier(Old * FMath::Exp(Exponent));
    if (New == 1.0) Map.Remove(Key);
    else Map.Add(Key, New);
}
} // namespace

const TArray<FString> &TasteVocabulary()
{
    static const TArray<FString> Words = {TEXT("natural"), TEXT("scandinavian"), TEXT("modern"), TEXT("minimal"), TEXT("industrial"), TEXT("vintage"), TEXT("japanese"), TEXT("midcentury"), TEXT("classic")};
    return Words;
}
const TArray<FString> &TasteFeatureNames()
{
    static const TArray<FString> Names = [] {
        TArray<FString> N;
        for (const FString &W : TasteVocabulary()) N.Add(TEXT("taste:") + W);
        N.Add(LightnessName), N.Add(SaturationName), N.Add(WoodName), N.Add(LegsName), N.Add(AmountName);
        return N;
    }();
    return Names;
}
FString TasteFeatureSentence(const FString &Feature, double V)
{
    if (V == 0) return FString();
    const bool bPlus = V > 0;
    if (Feature.StartsWith(TEXT("taste:")))
    {
        const TCHAR *Ja = TasteJa(Feature.Mid(6));
        if (!Ja) return FString();
        return FString(Ja) + (bPlus ? TEXT("のテイストが好み") : TEXT("のテイストは好みでない"));
    }
    if (Feature == LightnessName) return bPlus ? TEXT("明るい色の案を選びがち") : TEXT("落ち着いた暗めの色の案を選びがち");
    if (Feature == SaturationName) return bPlus ? TEXT("鮮やかな色の案を選びがち") : TEXT("くすんだ色の案を選びがち");
    if (Feature == WoodName) return bPlus ? TEXT("木の家具が多めの案を選びがち") : TEXT("木の家具が少なめの案を選びがち");
    if (Feature == LegsName) return bPlus ? TEXT("脚のある家具が好み") : TEXT("脚のない家具が好み");
    if (Feature == AmountName) return bPlus ? TEXT("家具が多めの部屋が好み") : TEXT("家具が少なめの部屋が好み");
    return FString();
}

FString FArrangementTasteStore::DefaultPath()
{
    return FPaths::ConvertRelativePathToFull(FString(FPlatformProcess::UserSettingsDir()) / TEXT("Yohaku/Preferences/arrangement-taste.json"));
}

bool FArrangementTasteStore::IsEmpty() const
{
    return RuleMultipliers.IsEmpty() && TasteWeights.IsEmpty() && Photos.IsEmpty() && Applied == 0 && Good == 0 && Bad == 0 && PhotoCount == 0;
}

void FArrangementTasteStore::ApplyTo(FArrangementSettings &Settings) const
{
    Settings.Multiplier = RuleMultipliers;
    Settings.TasteWeight = TasteWeights;
}

bool FArrangementTasteStore::Learn(const TArray<FArrangePlan> &Plans, int32 Index, ETasteVerdict Verdict, FTasteRun &Run)
{
    if (!Plans.IsValidIndex(Index) || Run.Learned.Contains(Index)) return false;
    Run.Learned.Add(Index);
    const double Sign = Verdict == ETasteVerdict::Bad ? -1.0 : 1.0;
    const TArray<FString> &Names = TasteFeatureNames();
    const FArrangePlan &A = Plans[Index];
    for (int32 O = 0; O < Plans.Num(); ++O)
    {
        if (O == Index) continue;
        const FArrangePlan &B = Plans[O];
        // rules: the raw points (before the weight and the multiplier) of A minus those of B; a rule a plan did not score counts as 0 for it
        TSet<FString> Keys;
        for (const FRuleScore &S : A.Breakdown)
            if (S.State == ERuleState::Scored && IsLearnedRule(S.Key)) Keys.Add(S.Key);
        for (const FRuleScore &S : B.Breakdown)
            if (S.State == ERuleState::Scored && IsLearnedRule(S.Key)) Keys.Add(S.Key);
        for (const FString &Key : Keys)
        {
            const auto Raw = [&](const FArrangePlan &P) {
                const FRuleScore *S = P.Breakdown.FindByPredicate([&](const FRuleScore &R) { return R.Key == Key; });
                return S && S->State == ERuleState::Scored ? S->Raw : 0.0;
            };
            const double Diff = Raw(A) - Raw(B);
            if (Diff != 0) Scale(RuleMultipliers, Key, Sign * TasteLearnRateMultiplier * Diff / 10.0);
        }
        // the look features (only the plans of the "家具も選ぶ" mode carry them)
        if (A.Features.Num() == Names.Num() && B.Features.Num() == Names.Num())
            for (int32 F = 0; F < Names.Num(); ++F)
            {
                const double Diff = A.Features[F] - B.Features[F];
                if (Diff != 0) Nudge(TasteWeights, Names[F], Sign * TasteLearnRateWeight * Diff, TasteWeightLimit);
            }
    }
    if (Verdict == ETasteVerdict::Applied) ++Applied;
    else if (Verdict == ETasteVerdict::Good) ++Good;
    else ++Bad;
    return true;
}

bool FArrangementTasteStore::AddPhoto(const FTastePhoto &Photo)
{
    if (Photo.Hash.IsEmpty() || Photos.Contains(Photo.Hash)) return false;
    for (const FString &Word : Photo.Tastes)
        if (TasteVocabulary().Contains(Word)) Nudge(TasteWeights, TEXT("taste:") + Word, 0.5, TasteWeightLimit);
    Nudge(TasteWeights, LightnessName, (FMath::Clamp(Photo.Lightness, 0.0, 1.0) - 0.5) * 2.0, TasteWeightLimit);
    Nudge(TasteWeights, SaturationName, (FMath::Clamp(Photo.Saturation, 0.0, 1.0) - 0.5) * 2.0, TasteWeightLimit);
    if (Photo.Amount == TEXT("few")) Nudge(TasteWeights, AmountName, -0.5, TasteWeightLimit);
    else if (Photo.Amount == TEXT("many")) Nudge(TasteWeights, AmountName, 0.5, TasteWeightLimit);
    Photos.Add(Photo.Hash, Photo);
    ++PhotoCount;
    return true;
}

TArray<FString> FArrangementTasteStore::Sentences(int32 Max) const
{
    struct FSaid { double Magnitude; FString Key, Text; };
    TArray<FSaid> All;
    for (const auto &P : RuleMultipliers)
    {
        const FArrangementRuleInfo *Info = FindArrangementRule(P.Key);
        if (!Info || FMath::Abs(P.Value - 1.0) < MultiplierSaid) continue;
        All.Add({FMath::Abs(P.Value - 1.0), P.Key, FString(TEXT("「")) + Info->Name + (P.Value > 1.0 ? TEXT("」を重く見ている") : TEXT("」は軽く見ている"))});
    }
    for (const auto &P : TasteWeights)
    {
        if (FMath::Abs(P.Value) < WeightSaid) continue;
        const FString Text = TasteFeatureSentence(P.Key, P.Value);
        if (!Text.IsEmpty()) All.Add({FMath::Abs(P.Value), P.Key, Text});
    }
    All.Sort([](const FSaid &A, const FSaid &B) { return A.Magnitude == B.Magnitude ? A.Key < B.Key : A.Magnitude > B.Magnitude; });
    TArray<FString> Out;
    for (int32 I = 0; I < All.Num() && I < Max; ++I) Out.Add(All[I].Text);
    return Out;
}

FString FArrangementTasteStore::ToJson() const
{
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetNumberField(TEXT("schema"), 1);
    TSharedRef<FJsonObject> Rules = MakeShared<FJsonObject>(), Weights = MakeShared<FJsonObject>(), PhotoObjects = MakeShared<FJsonObject>(), History = MakeShared<FJsonObject>();
    TArray<FString> Keys;
    RuleMultipliers.GetKeys(Keys);
    Keys.Sort();
    for (const FString &K : Keys) Rules->SetNumberField(K, RuleMultipliers[K]);
    Keys.Reset();
    TasteWeights.GetKeys(Keys);
    Keys.Sort();
    for (const FString &K : Keys) Weights->SetNumberField(K, TasteWeights[K]);
    Keys.Reset();
    Photos.GetKeys(Keys);
    Keys.Sort();
    for (const FString &H : Keys)
    {
        const FTastePhoto &P = Photos[H];
        TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Tastes, Colours;
        for (const FString &T : P.Tastes) Tastes.Add(MakeShared<FJsonValueString>(T));
        for (const auto &C : P.Colours)
        {
            TSharedRef<FJsonObject> Col = MakeShared<FJsonObject>();
            Col->SetStringField(TEXT("hex"), C.Key);
            Col->SetNumberField(TEXT("share"), C.Value);
            Colours.Add(MakeShared<FJsonValueObject>(Col));
        }
        One->SetArrayField(TEXT("tastes"), Tastes);
        One->SetArrayField(TEXT("colours"), Colours);
        One->SetNumberField(TEXT("lightness"), P.Lightness);
        One->SetNumberField(TEXT("saturation"), P.Saturation);
        One->SetStringField(TEXT("amount"), P.Amount);
        PhotoObjects->SetObjectField(H, One);
    }
    History->SetNumberField(TEXT("applied"), Applied);
    History->SetNumberField(TEXT("good"), Good);
    History->SetNumberField(TEXT("bad"), Bad);
    History->SetNumberField(TEXT("photos"), PhotoCount);
    Root->SetObjectField(TEXT("ruleMultipliers"), Rules);
    Root->SetObjectField(TEXT("tasteWeights"), Weights);
    Root->SetObjectField(TEXT("photos"), PhotoObjects);
    Root->SetObjectField(TEXT("history"), History);
    FString Out;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out));
    return Out;
}

bool FArrangementTasteStore::FromJson(const FString &Json, FString &Error)
{
    Reset();
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) { Error = TEXT("not JSON"); return false; }
    double Schema = 0;
    const TSharedPtr<FJsonObject> *Rules = nullptr, *Weights = nullptr, *PhotoObjects = nullptr, *History = nullptr;
    if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1) { Error = TEXT("schema 1 expected"); return false; }
    if (!Root->TryGetObjectField(TEXT("ruleMultipliers"), Rules) || !Root->TryGetObjectField(TEXT("tasteWeights"), Weights) || !Root->TryGetObjectField(TEXT("photos"), PhotoObjects) ||
        !Root->TryGetObjectField(TEXT("history"), History))
    { Error = TEXT("missing section"); return false; }
    FArrangementTasteStore Read;
    for (const auto &P : (*Rules)->Values)
    {
        double M = 0;
        if (!P.Value.IsValid() || !P.Value->TryGetNumber(M) || !FMath::IsFinite(M) || M < TasteMultiplierMin || M > TasteMultiplierMax) { Error = FString(TEXT("multiplier ")) + FString(*P.Key); return false; }
        if (FindArrangementRule(FString(*P.Key)) && M != 1.0) Read.RuleMultipliers.Add(FString(*P.Key), M); // a rule of a newer version is ignored
    }
    for (const auto &P : (*Weights)->Values)
    {
        double V = 0;
        if (!P.Value.IsValid() || !P.Value->TryGetNumber(V) || !FMath::IsFinite(V) || FMath::Abs(V) > TasteWeightLimit) { Error = FString(TEXT("weight ")) + FString(*P.Key); return false; }
        if (TasteFeatureNames().Contains(FString(*P.Key)) && V != 0) Read.TasteWeights.Add(FString(*P.Key), V);
    }
    for (const auto &P : (*PhotoObjects)->Values)
    {
        const TSharedPtr<FJsonObject> One = P.Value.IsValid() && P.Value->Type == EJson::Object ? P.Value->AsObject() : nullptr;
        const TArray<TSharedPtr<FJsonValue>> *Tastes = nullptr, *Colours = nullptr;
        FTastePhoto Photo;
        Photo.Hash = FString(*P.Key);
        if (!One.IsValid() || !One->TryGetArrayField(TEXT("tastes"), Tastes) || !One->TryGetArrayField(TEXT("colours"), Colours) || !One->TryGetNumberField(TEXT("lightness"), Photo.Lightness) ||
            !One->TryGetNumberField(TEXT("saturation"), Photo.Saturation) || !One->TryGetStringField(TEXT("amount"), Photo.Amount))
        { Error = FString(TEXT("photo ")) + Photo.Hash; return false; }
        for (const TSharedPtr<FJsonValue> &T : *Tastes)
        {
            FString S;
            if (!T.IsValid() || !T->TryGetString(S)) { Error = TEXT("photo taste"); return false; }
            Photo.Tastes.Add(S);
        }
        for (const TSharedPtr<FJsonValue> &C : *Colours)
        {
            const TSharedPtr<FJsonObject> Col = C.IsValid() && C->Type == EJson::Object ? C->AsObject() : nullptr;
            FString Hex;
            double Share = 0;
            if (!Col.IsValid() || !Col->TryGetStringField(TEXT("hex"), Hex) || !Col->TryGetNumberField(TEXT("share"), Share)) { Error = TEXT("photo colour"); return false; }
            Photo.Colours.Add({Hex, Share});
        }
        Read.Photos.Add(Photo.Hash, Photo);
    }
    double N[4] = {0, 0, 0, 0};
    const TCHAR *Fields[4] = {TEXT("applied"), TEXT("good"), TEXT("bad"), TEXT("photos")};
    for (int32 I = 0; I < 4; ++I)
        if (!(*History)->TryGetNumberField(Fields[I], N[I]) || N[I] < 0 || N[I] > 1e9) { Error = TEXT("history"); return false; }
    Read.Applied = int32(N[0]), Read.Good = int32(N[1]), Read.Bad = int32(N[2]), Read.PhotoCount = int32(N[3]);
    *this = Read;
    return true;
}

bool FArrangementTasteStore::Load(const FString &Path, FString &Error)
{
    Reset();
    Error.Reset();
    if (!IFileManager::Get().FileExists(*Path)) return true;
    FString Json;
    if (!FFileHelper::LoadFileToString(Json, *Path)) { Error = TEXT("unreadable"); return false; }
    if (!FromJson(Json, Error)) { Reset(); return false; }
    return true;
}

bool FArrangementTasteStore::Save(const FString &Path, FString &Error) const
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

bool ParseTastePhotos(const FString &Json, TArray<FTastePhoto> &Out, TArray<FString> &Errors, FString &AiState)
{
    Out.Reset();
    Errors.Reset();
    AiState.Reset();
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root.IsValid()) return false;
    double Schema = 0;
    const TArray<TSharedPtr<FJsonValue>> *Photos = nullptr;
    if (!Root->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1 || !Root->TryGetArrayField(TEXT("photos"), Photos)) return false;
    Root->TryGetStringField(TEXT("ai"), AiState);
    for (const TSharedPtr<FJsonValue> &V : *Photos)
    {
        const TSharedPtr<FJsonObject> One = V.IsValid() && V->Type == EJson::Object ? V->AsObject() : nullptr;
        if (!One.IsValid()) { Errors.Add(TEXT("entry")); continue; }
        FTastePhoto P;
        bool bOk = false;
        const TArray<TSharedPtr<FJsonValue>> *Tastes = nullptr, *Colours = nullptr;
        if (!One->TryGetStringField(TEXT("hash"), P.Hash) || P.Hash.IsEmpty()) { Errors.Add(TEXT("hash")); continue; }
        if (!One->TryGetBoolField(TEXT("ok"), bOk) || !bOk)
        {
            FString E;
            One->TryGetStringField(TEXT("error"), E);
            Errors.Add(E.IsEmpty() ? FString(TEXT("failed")) : E);
            continue;
        }
        if (!One->TryGetNumberField(TEXT("lightness"), P.Lightness) || !One->TryGetNumberField(TEXT("saturation"), P.Saturation) || !FMath::IsFinite(P.Lightness) || !FMath::IsFinite(P.Saturation))
        {
            Errors.Add(TEXT("values"));
            continue;
        }
        One->TryGetStringField(TEXT("amount"), P.Amount);
        if (One->TryGetArrayField(TEXT("tastes"), Tastes))
            for (const TSharedPtr<FJsonValue> &T : *Tastes)
            {
                FString S;
                if (T.IsValid() && T->TryGetString(S) && TasteVocabulary().Contains(S)) P.Tastes.AddUnique(S);
            }
        if (One->TryGetArrayField(TEXT("colours"), Colours))
            for (const TSharedPtr<FJsonValue> &C : *Colours)
            {
                const TSharedPtr<FJsonObject> Col = C.IsValid() && C->Type == EJson::Object ? C->AsObject() : nullptr;
                FString Hex;
                double Share = 0;
                if (Col.IsValid() && Col->TryGetStringField(TEXT("hex"), Hex) && Col->TryGetNumberField(TEXT("share"), Share)) P.Colours.Add({Hex, Share});
            }
        Out.Add(P);
    }
    return true;
}
} // namespace Yohaku
