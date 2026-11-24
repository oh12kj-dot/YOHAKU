#include "TextFurniture.h"
#include "Internationalization/Regex.h"
namespace Yohaku
{
bool ResolveTextFurniture(const FString &Id, const FString &Hash, FAsset &Out, FString &Error)
{
    TArray<FString> P;
    Id.ParseIntoArray(P, TEXT("-"), false);
    const TArray<FString> Kinds{TEXT("tv"), TEXT("lowtable")};
    if (P.Num() != 7 || P[0] != TEXT("text") || P[1] != TEXT("v1") || !Kinds.Contains(P[2]) ||
        (!Hash.IsEmpty() && Hash != TEXT("text-recipe-v1")))
    {
        Error = TEXT("未対応または変更された文章家具です"); return false;
    }
    int32 V[4];
    for (int32 I = 0; I < 4; ++I)
    {
        if (!P[I + 3].IsNumeric() || P[I + 3].Len() > 4) return false;
        V[I] = FCString::Atoi(*P[I + 3]);
        if (FString::FromInt(V[I]) != P[I + 3]) return false;
    }
    if (V[0] < 100 || V[0] > 5000 || V[1] < 30 || V[1] > 5000 || V[2] < 100 || V[2] > 3000 || V[3] > 2)
        return false;
    if (P[2] == TEXT("tv") && V[2] <= 100) return false;
    FAsset A;
    A.Id = Id; A.ManifestHash = TEXT("text-recipe-v1"); A.Size = FVector(V[0], V[1], V[2]);
    A.DimensionStatus = TEXT("text-specified-concept"); A.MaterialStatus = TEXT("procedural-concept");
    A.QualitySummary = TEXT("文章から作成した概形。未指定の寸法・素材・細部は標準値です。実在商品の再現ではありません。");
    const auto &K = P[2];
    const double W = V[0], D = V[1], H = V[2];
    auto Box = [&](FVector C, FVector S) { A.Parts.Add({C, S}); };
    if (K == TEXT("tv"))
    {
        A.Name = TEXT("テレビ");
        Box({0, D * .2, (H + 80) / 2}, {W, D * .25, H - 80});
        Box({0, 0, 40}, {W * .08, D * .25, 80});
        Box({0, 0, H * .02}, {W * .55, D, H * .04});
    }
    else
    {
        A.Name = TEXT("ローテーブル");
        const double T = FMath::Min(40., H * .1), Leg = FMath::Min3(45., W * .12, D * .12);
        Box({0, 0, H - T / 2}, {W, D, T});
        for (double X : {-1., 1.}) for (double Y : {-1., 1.})
            Box({X * (W / 2 - Leg), Y * (D / 2 - Leg), (H - T) / 2}, {Leg, Leg, H - T});
    }
    if (K == TEXT("tv")) A.QualitySummary += TEXT(" 16:9画面・枠各1cm・台座高8cm・標準奥行25cm。");
    else A.QualitySummary += TEXT(" 高さ未指定時は35cm。天板と4本脚のモデルです。");
    A.Name += FString::Printf(TEXT(" / %.1f × %.1f × %.1f cm（概形）"), W / 10, D / 10, H / 10);
    Out = MoveTemp(A); return true;
}
bool ParseTextFurniture(const FString &Text, FAsset &Out, FString &Error)
{
    auto Fail = [&](const TCHAR *M) { Error = M; return false; };
    if (Text.Len() > 300 || Text.TrimStartAndEnd().IsEmpty()) return Fail(TEXT("家具の種類と寸法を入力してください"));
    FString S = Text.ToLower();
    for (int32 I = 0; I < S.Len(); ++I) if (S[I] >= 0xff01 && S[I] <= 0xff5e) S[I] -= 0xfee0;
    S.ReplaceInline(TEXT("センチメートル"), TEXT("cm")); S.ReplaceInline(TEXT("センチ"), TEXT("cm"));
    S.ReplaceInline(TEXT("ミリ"), TEXT("mm")); S.ReplaceInline(TEXT("メートル"), TEXT("m"));
    S.ReplaceInline(TEXT("㎝"), TEXT("cm")); S.ReplaceInline(TEXT("×"), TEXT("x")); S.ReplaceInline(TEXT("＊"), TEXT("x"));
    FString Kind; FVector Size;
    if (S.Contains(TEXT("テレビ")) || S.Contains(TEXT("tv"))) { Kind = TEXT("tv"); Size = {1127, 250, 723}; }
    else if (S.Contains(TEXT("ローテーブル")) || S.Contains(TEXT("コーヒーテーブル")) || S.Contains(TEXT("low table"))) { Kind = TEXT("lowtable"); Size = {800, 500, 350}; }
    else return Fail(TEXT("対応する家具はテレビとローテーブルです"));
    if ((Kind == TEXT("tv") && (S.Contains(TEXT("テーブル")) || S.Contains(TEXT("low table")))) ||
        S.Contains(TEXT("棚")) || S.Contains(TEXT("ソファ")) || S.Contains(TEXT("椅子")))
        return Fail(TEXT("家具を1つずつ指定してください"));
    if (S.Contains(TEXT("丸")) || S.Contains(TEXT("円形")) || S.Contains(TEXT("l字")))
        return Fail(TEXT("現在は直線的な家具の概形に対応しています。丸形・L字形は指定できません"));
    const FString Number = TEXT("([0-9]+(?:\\.[0-9]+)?)");
    FRegexMatcher Inches(FRegexPattern(Number + TEXT("\\s*(?:インチ|型|inch)")), S);
    TSet<int32> Consumed;
    auto Mark = [&](FRegexMatcher &M) { for (int32 I = M.GetMatchBeginning(); I < M.GetMatchEnding(); ++I) Consumed.Add(I); };
    bool Used = false;
    if (Inches.FindNext())
    {
        if (Kind != TEXT("tv")) return Fail(TEXT("インチ指定はテレビで使用してください"));
        const double Diagonal = FCString::Atod(*Inches.GetCaptureGroup(1));
        if (Diagonal < 10 || Diagonal > 120) return Fail(TEXT("テレビは10〜120インチで指定してください"));
        const double W = Diagonal * 25.4 * 16 / FMath::Sqrt(337.);
        Size = {W + 20, 250, W * 9 / 16 + 100}; Used = true; Mark(Inches);
        if (Inches.FindNext()) return Fail(TEXT("画面サイズは1つ指定してください"));
    }
    auto Scale = [](const FString &U) { return U == TEXT("m") ? 1000. : U == TEXT("mm") ? 1. : 10.; };
    FRegexMatcher Pair(FRegexPattern(Number + TEXT("\\s*(mm|cm|m)?\\s*x\\s*") + Number + TEXT("\\s*(mm|cm|m)?(?:\\s*x\\s*") + Number + TEXT("\\s*(mm|cm|m)?)?")), S);
    if (Pair.FindNext())
    {
        if (Used) return Fail(TEXT("インチと外寸の同時指定はできません"));
        FString Unit = Pair.GetCaptureGroup(6);
        if (Unit.IsEmpty()) Unit = Pair.GetCaptureGroup(4);
        if (Unit.IsEmpty()) Unit = Pair.GetCaptureGroup(2);
        if (Unit.IsEmpty()) return Fail(TEXT("cm、mm、mの単位を付けてください"));
        Size.X = FCString::Atod(*Pair.GetCaptureGroup(1)) * Scale(Pair.GetCaptureGroup(2).IsEmpty() ? Unit : Pair.GetCaptureGroup(2));
        Size.Y = FCString::Atod(*Pair.GetCaptureGroup(3)) * Scale(Pair.GetCaptureGroup(4).IsEmpty() ? Unit : Pair.GetCaptureGroup(4));
        if (!Pair.GetCaptureGroup(5).IsEmpty()) Size.Z = FCString::Atod(*Pair.GetCaptureGroup(5)) * Scale(Pair.GetCaptureGroup(6).IsEmpty() ? Unit : Pair.GetCaptureGroup(6));
        Used = true; Mark(Pair);
        if (Pair.FindNext()) return Fail(TEXT("外寸は1組だけ指定してください"));
    }
    const TCHAR *Labels[] = {TEXT("(?:幅|横|w)"), TEXT("(?:奥行き|奥行|奥|d)"), TEXT("(?:高さ|高さは|高|h)")};
    for (int32 I = 0; I < 3; ++I)
    {
        FRegexMatcher Named(FRegexPattern(FString(Labels[I]) + TEXT("\\s*(?:は|約|=|:)?\\s*") + Number + TEXT("\\s*(mm|cm|m)")), S);
        if (Named.FindNext())
        {
            if (Used && (Kind == TEXT("tv") || I < 2)) return Fail(TEXT("テレビはインチまたは幅・奥行・高さで指定してください"));
            Size[I] = FCString::Atod(*Named.GetCaptureGroup(1)) * Scale(Named.GetCaptureGroup(2)); Mark(Named);
            if (Named.FindNext()) return Fail(TEXT("同じ寸法が複数あります"));
        }
    }
    // Reject unexplained dimensions instead of silently ignoring a user's number.
    for (int32 I = 0; I < S.Len(); ++I)
        if (FChar::IsDigit(S[I]) && !Consumed.Contains(I)) return Fail(TEXT("寸法は「60cm×60cm」「幅60cm 奥行60cm 高さ35cm」の形式で指定してください"));
    if (S.Contains(TEXT("-"))) return Fail(TEXT("寸法に負の値は指定できません"));
    if (!FMath::IsFinite(Size.X) || !FMath::IsFinite(Size.Y) || !FMath::IsFinite(Size.Z) ||
        Size.X < 100 || Size.X > 5000 || Size.Y < 30 || Size.Y > 5000 || Size.Z < 100 || Size.Z > 3000)
        return Fail(TEXT("寸法の範囲は幅10〜500cm、奥行3〜500cm、高さ10〜300cmです"));
    const int32 Finish = S.Contains(TEXT("白")) ? 1 : S.Contains(TEXT("黒")) ? 2 : 0;
    const FString Id = FString::Printf(TEXT("text-v1-%s-%d-%d-%d-%d"), *Kind, FMath::RoundToInt(Size.X), FMath::RoundToInt(Size.Y), FMath::RoundToInt(Size.Z), Finish);
    if (!ResolveTextFurniture(Id, TEXT(""), Out, Error)) return Fail(TEXT("寸法の範囲は幅10〜500cm、奥行3〜500cm、高さ10〜300cmです"));
    return true;
}
}
