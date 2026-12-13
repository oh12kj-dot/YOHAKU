#include "ProductSource.h"
#include "Internationalization/Regex.h"
#include "Dom/JsonObject.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include <openssl/sha.h>

namespace Yohaku
{
FString Sha256(const TArray<uint8>& Bytes)
{
    uint8 Hash[SHA256_DIGEST_LENGTH];
    if (!SHA256(Bytes.GetData(), Bytes.Num(), Hash)) return TEXT("");
    return BytesToHex(Hash, sizeof(Hash)).ToLower();
}
namespace
{
bool Match(const FString &Value, const TCHAR *Pattern)
{
    FRegexMatcher M(FRegexPattern(Pattern), Value);
    return M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == Value.Len();
}
FString Decode(FString Value)
{
    Value.ReplaceInline(TEXT("&nbsp;"), TEXT(" "));
    Value.ReplaceInline(TEXT("&quot;"), TEXT("\""));
    Value.ReplaceInline(TEXT("&#39;"), TEXT("'"));
    Value.ReplaceInline(TEXT("&apos;"), TEXT("'"));
    Value.ReplaceInline(TEXT("&lt;"), TEXT("<"));
    Value.ReplaceInline(TEXT("&gt;"), TEXT(">"));
    Value.ReplaceInline(TEXT("&amp;"), TEXT("&"));
    return Value.TrimStartAndEnd();
}
struct FNode
{
    FString Tag, Text;
    FString Marked; // Text with a "\n" where a <br> stood; only the material field reads it.
    TMap<FString, FString> Attr;
    TArray<int32> Children;
    bool Has(const TCHAR *Class) const
    {
        TArray<FString> Names;
        Attr.FindRef(TEXT("class")).ParseIntoArrayWS(Names);
        return Names.Contains(Class);
    }
};
// Bounded local tokenizer. No script execution, subresource loads, or HTML rendering.
bool Tokenize(const FString &Html, TArray<FNode> &Nodes)
{
    Nodes.AddDefaulted();
    TArray<int32> Stack{0};
    int32 P = 0;
    while (P < Html.Len())
    {
        if (Html[P] != '<')
        {
            const int32 Begin = P;
            while (P < Html.Len() && Html[P] != '<')
                ++P;
            Nodes[Stack.Last()].Text += Html.Mid(Begin, P - Begin);
            Nodes[Stack.Last()].Marked += Html.Mid(Begin, P - Begin);
            continue;
        }
        if (Html.Mid(P, 4) == TEXT("<!--"))
        {
            const int32 End = Html.Find(TEXT("-->"), ESearchCase::CaseSensitive, ESearchDir::FromStart, P + 4);
            if (End == INDEX_NONE)
                return false;
            P = End + 3;
            continue;
        }
        ++P;
        bool Closing = P < Html.Len() && Html[P] == '/';
        if (Closing)
            ++P;
        const int32 Begin = P;
        while (P < Html.Len() && (FChar::IsAlnum(Html[P]) || Html[P] == '-' || Html[P] == ':'))
            ++P;
        const FString Tag = Html.Mid(Begin, P - Begin).ToLower();
        if (Tag.IsEmpty())
        {
            const int32 End = Html.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, P);
            if (End == INDEX_NONE)
                return false;
            P = End + 1;
            continue;
        }
        FNode Node;
        Node.Tag = Tag;
        bool SelfClosing = false;
        while (P < Html.Len() && Html[P] != '>')
        {
            if (FChar::IsWhitespace(Html[P]))
            {
                ++P;
                continue;
            }
            if (Html[P] == '/')
            {
                SelfClosing = true;
                ++P;
                continue;
            }
            const int32 KeyStart = P;
            while (P < Html.Len() && !FChar::IsWhitespace(Html[P]) && Html[P] != '=' && Html[P] != '>' &&
                   Html[P] != '/')
                ++P;
            if (KeyStart == P)
                return false;
            const FString Key = Html.Mid(KeyStart, P - KeyStart).ToLower();
            while (P < Html.Len() && FChar::IsWhitespace(Html[P]))
                ++P;
            FString Value;
            if (P < Html.Len() && Html[P] == '=')
            {
                ++P;
                while (P < Html.Len() && FChar::IsWhitespace(Html[P]))
                    ++P;
                const TCHAR Quote = P < Html.Len() && (Html[P] == '\'' || Html[P] == '"') ? Html[P++] : 0;
                const int32 ValueStart = P;
                while (P < Html.Len() && (Quote ? Html[P] != Quote : !FChar::IsWhitespace(Html[P]) && Html[P] != '>'))
                    ++P;
                Value = Decode(Html.Mid(ValueStart, P - ValueStart));
                if (Quote)
                {
                    if (P == Html.Len())
                        return false;
                    ++P;
                }
            }
            Node.Attr.Add(Key, Value);
        }
        if (P == Html.Len())
            return false;
        ++P;
        if (Closing)
        {
            for (int32 I = Stack.Num() - 1; I > 0; --I)
                if (Nodes[Stack[I]].Tag == Tag)
                {
                    Stack.SetNum(I);
                    break;
                }
            continue;
        }
        if (Tag == TEXT("script") || Tag == TEXT("style"))
        {
            const int32 End = Html.Find(TEXT("</") + Tag, ESearchCase::IgnoreCase, ESearchDir::FromStart, P);
            if (End == INDEX_NONE)
                return false;
            if (Tag == TEXT("script") && Node.Attr.FindRef(TEXT("type")) == TEXT("application/ld+json"))
            {
                Node.Text = Html.Mid(P, End - P);
                const int32 Index = Nodes.Add(MoveTemp(Node));
                Nodes[Stack.Last()].Children.Add(Index);
            }
            P = End;
            continue;
        }
        if (Tag == TEXT("br"))
            Nodes[Stack.Last()].Marked += TEXT("\n");
        const int32 Index = Nodes.Add(MoveTemp(Node));
        Nodes[Stack.Last()].Children.Add(Index);
        if (Nodes.Num() > 25000 || Stack.Num() > 128)
            return false;
        if (!SelfClosing &&
            !Match(Tag, TEXT("^(area|base|br|col|embed|hr|img|input|link|meta|param|source|track|wbr)$")))
            Stack.Add(Index);
    }
    return true;
}
FString Text(const TArray<FNode> &Nodes, int32 Index)
{
    FString Result = Nodes[Index].Text;
    for (const int32 Child : Nodes[Index].Children)
        Result += TEXT(" ") + Text(Nodes, Child);
    return Decode(Result);
}
FString ChildText(const TArray<FNode> &Nodes, int32 Index, const TCHAR *Class)
{
    for (int32 Child : Nodes[Index].Children)
    {
        if (Nodes[Child].Has(Class))
            return Text(Nodes, Child);
        const FString Found = ChildText(Nodes, Child, Class);
        if (!Found.IsEmpty())
            return Found;
    }
    return TEXT("");
}
FString DecodeNumericEntities(const FString &In)
{
    if (!In.Contains(TEXT("&#")))
        return In;
    FRegexMatcher M(FRegexPattern(TEXT("&#([xX][0-9A-Fa-f]{1,6}|[0-9]{1,7});")), In);
    FString Out;
    int32 Last = 0;
    while (M.FindNext())
    {
        const FString Digits = M.GetCaptureGroup(1);
        const bool Hex = Digits[0] == 'x' || Digits[0] == 'X';
        const int32 Code = Hex ? FCString::Strtoi(*Digits.Mid(1), nullptr, 16) : FCString::Atoi(*Digits);
        Out += In.Mid(Last, M.GetMatchBeginning() - Last);
        if (Code >= 0x20 && Code <= 0xFFFF && !(Code >= 0xD800 && Code < 0xE000))
            Out.AppendChar(static_cast<TCHAR>(Code));
        Last = M.GetMatchEnding();
    }
    return Out + In.Mid(Last);
}
FString MarkedText(const TArray<FNode> &Nodes, int32 Index)
{
    FString Result = Nodes[Index].Marked;
    for (const int32 Child : Nodes[Index].Children)
    {
        const FString &Tag = Nodes[Child].Tag;
        const bool Block = Tag == TEXT("p") || Tag == TEXT("div") || Tag == TEXT("li") || Tag == TEXT("ul") || Tag == TEXT("ol");
        Result += (Block ? TEXT("\n") : TEXT(" ")) + MarkedText(Nodes, Child);
    }
    return Result;
}
// A page's material field as plain lines: tags gone, <br> a line break, entities restored, blanks collapsed, <= 1000 characters.
FString NormalizeMaterialText(FString Raw)
{
    Raw = DecodeNumericEntities(Raw);
    Raw.ReplaceInline(TEXT("&nbsp;"), TEXT(" "));
    Raw.ReplaceInline(TEXT("&quot;"), TEXT("\""));
    Raw.ReplaceInline(TEXT("&apos;"), TEXT("'"));
    Raw.ReplaceInline(TEXT("&lt;"), TEXT("<"));
    Raw.ReplaceInline(TEXT("&gt;"), TEXT(">"));
    Raw.ReplaceInline(TEXT("&amp;"), TEXT("&"));
    Raw.ReplaceInline(TEXT("\r"), TEXT("\n"));
    Raw.ReplaceInline(TEXT(" "), TEXT(" "));
    Raw.ReplaceInline(TEXT("　"), TEXT(" "));
    TArray<FString> Lines, Kept;
    Raw.ParseIntoArray(Lines, TEXT("\n"), false);
    for (const FString &Line : Lines)
    {
        TArray<FString> Words;
        Line.ParseIntoArrayWS(Words);
        const FString Joined = FString::Join(Words, TEXT(" "));
        if (!Joined.IsEmpty())
            Kept.Add(Joined);
    }
    return FString::Join(Kept, TEXT("\n")).Left(1000).TrimStartAndEnd();
}
// FLYMEe: <dl><dt>素材</dt><dd>張地：…<br />フレーム：…</dd></dl>.
FString FlymeeMaterialText(const TArray<FNode> &Nodes)
{
    for (const FNode &Parent : Nodes)
        for (int32 I = 0; I < Parent.Children.Num(); ++I)
        {
            if (Nodes[Parent.Children[I]].Tag != TEXT("dt") || Text(Nodes, Parent.Children[I]) != TEXT("素材"))
                continue;
            for (int32 J = I + 1; J < Parent.Children.Num() && Nodes[Parent.Children[J]].Tag != TEXT("dt"); ++J)
                if (Nodes[Parent.Children[J]].Tag == TEXT("dd"))
                    return NormalizeMaterialText(MarkedText(Nodes, Parent.Children[J]));
        }
    return FString();
}
TOptional<FProductDimensionEvidence> ParseWdh(const FString &TextValue, const FProductDimensionEvidence &Source)
{
    FRegexMatcher Values(FRegexPattern(TEXT("^\\s*W\\s*([0-9]+(?:\\.[0-9]+)?)\\s*[×xX]?\\s*D\\s*([0-9]+(?:\\.[0-9]+)?)\\s*[×xX]?\\s*H\\s*([0-9]+(?:\\.[0-9]+)?)(?:\\s*\\(SH\\s*[0-9]+(?:\\.[0-9]+)?\\))?\\s*\\(?(mm|cm)\\)?(?=\\s|【|$)")), TextValue);
    if (!Values.FindNext()) return {};
    FProductDimensionEvidence Evidence = Source;
    Evidence.Unit = Values.GetCaptureGroup(4);
    const double Scale = Evidence.Unit == TEXT("cm") ? 10 : 1;
    Evidence.Mm = FVector(FCString::Atod(*Values.GetCaptureGroup(1)),
                         FCString::Atod(*Values.GetCaptureGroup(2)),
                         FCString::Atod(*Values.GetCaptureGroup(3))) * Scale;
    for (const double Value : {Evidence.Mm.X, Evidence.Mm.Y, Evidence.Mm.Z})
        if (!FMath::IsFinite(Value) || Value <= 0 || Value > 30000) return {};
    FRegexMatcher More(FRegexPattern(TEXT("W\\s*[0-9]+(?:\\.[0-9]+)?\\s*[×xX]?\\s*D\\s*[0-9]")), TextValue.Mid(Values.GetMatchEnding()));
    if (More.FindNext()) return {};
    return Evidence;
}
#include "ProductOptions.inl"
} // namespace
const TCHAR *const UnicoBase = TEXT("https://www.unico-fan.co.jp/products/");
const TCHAR *const UnicoPhotoPattern = TEXT("^https://www[.]unico-fan[.]co[.]jp/cdn/shop/files/[A-Za-z0-9_.%-]+([?]v=[0-9]+)?$");
bool ParseUnicoPage(const TArray<uint8> &Bytes, const FString &Canonical, const FString &RequestedVariant,
                    FProductSource &Out, FString &Error);
bool ValidateProductUrl(const FString &Input, FString &Canonical, FString &Error)
{
    Canonical.Reset();
    if (Input.Len() <= 2048 && Match(Input, TEXT("^https://flymee\\.jp/product/[0-9]+/(\\?pi_id=[0-9]+)?$")))
    {
        Canonical = Input;
        return true;
    }
    if (Input.Len() <= 2048)
    {
        FRegexMatcher M(FRegexPattern(TEXT("^https://(?:www[.])?unico-fan[.]co[.]jp/(?:collections/[A-Za-z0-9_-]+/)?products/([A-Za-z0-9-]{1,100})/?(?:[?#].*)?$")), Input);
        if (M.FindNext() && M.GetMatchBeginning() == 0 && M.GetMatchEnding() == Input.Len())
        {
            Canonical = UnicoBase + M.GetCaptureGroup(1).ToLower();
            return true;
        }
    }
    Error = TEXT("FLYMEeかunicoの商品ページのURLを入力してください。https://flymee.jp/product/番号/ または https://www.unico-fan.co.jp/products/…");
    return false;
}
bool IsUnicoProductUrl(const FString &CanonicalUrl)
{
    return CanonicalUrl.StartsWith(UnicoBase) && Match(CanonicalUrl.Mid(FCString::Strlen(UnicoBase)), TEXT("^[a-z0-9-]{1,100}$"));
}
bool IsUnicoProductId(const FString &ProductId)
{
    return Match(ProductId, TEXT("^unico-[a-z0-9-]{1,100}$"));
}
FString ProductGenerationBlock(const FProductSource &Product)
{
    if (!IsUnicoProductId(Product.ProductId)) return {};
    if (Product.bDimensionsUnresolved)
        return Product.AlternateConfiguration.IsEmpty() ? TEXT("外寸の単位を確認できるまで生成できません。")
                                                        : Product.AlternateConfiguration;
    if (!Product.DimensionEvidence.IsSet() || !Product.AlternateConfiguration.IsEmpty())
        return TEXT("この仕様の寸法と写真の対応を確認するため、商品ページを読み込み直してください。");
    if (!Product.DimensionEvidence->Mm.Equals(FVector(Product.WidthMm, Product.DepthMm, Product.HeightMm), .001))
        return TEXT("同じ商品ページ内で寸法が一致しないため、生成を保留しています。");
    return {};
}
FString OfficialDimensionUrl(const FProductSource &Product)
{
    // Retailer-to-manufacturer model binding. Never take a fetch URL from untrusted HTML.
    if (Product.ProductId == TEXT("119808") && Product.Name.Contains(TEXT("Side Board 117")) &&
        Product.SourceUrl.StartsWith(TEXT("https://flymee.jp/product/119808/")))
        return TEXT("https://www.source-jp.com/view/item/000000000017");
    return {};
}
bool ParseOfficialDimensionEvidence(const TArray<uint8> &Bytes, FProductSource &Product)
{
    const FString Url = OfficialDimensionUrl(Product);
    if (Url.IsEmpty() || Bytes.IsEmpty() || Bytes.Num() > ProductBodyLimit || Bytes.Contains(0)) return false;
    const FUTF8ToTCHAR Utf8(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    const FString Html(Utf8.Length(), Utf8.Get());
    FRegexMatcher Title(FRegexPattern(TEXT("<h1\\b[^>]{0,300}>\\s*サイドボード 117 SALA/サラ\\s*</h1>")), Html);
    FRegexMatcher Code(FRegexPattern(TEXT("<p\\b[^>]{0,300}>\\s*商品コード：H3031C\\s*</p>")), Html);
    if (!Title.FindNext() || !Code.FindNext()) return false;
    FRegexMatcher Spec(FRegexPattern(TEXT("<strong>\\s*サイズ\\s*</strong>\\s*<br\\s*/?>\\s*([^<]{1,120})")), Html);
    TOptional<FProductDimensionEvidence> Found;
    const FProductDimensionEvidence Source{Url, Sha256(Bytes), FDateTime::UtcNow().ToIso8601()};
    while (Spec.FindNext())
    {
        const auto Evidence = ParseWdh(Spec.GetCaptureGroup(1), Source);
        if (!Evidence.IsSet()) continue;
        if (Found.IsSet() && !Found->Mm.Equals(Evidence->Mm, .001)) return false;
        Found = Evidence;
    }
    if (!Found.IsSet()) return false;
    Product.DimensionEvidence = MoveTemp(Found);
    return true;
}
FString DescribeDimensionEvidence(const FProductSource &Product, const FProductVariant *Variant)
{
    if (IsOwnedProductId(Product.ProductId)) return TEXT("登録時の実測寸法");
    if (Product.bDimensionsUnresolved) return ProductGenerationBlock(Product);
    if (!Product.DimensionEvidence.IsSet())
        return OfficialDimensionUrl(Product).IsEmpty() ? TEXT("寸法の出典は商品ページ1件です。追加資料は未確認です。")
            : TEXT("メーカーの仕様表を取得できないか、商品・寸法の記載を確認できませんでした。\n") + OfficialDimensionUrl(Product);
    const auto &E = *Product.DimensionEvidence;
    const bool bSamePage = E.Url == Product.SourceUrl;
    const double Width = Variant && Variant->WidthMm > 0 ? Variant->WidthMm : Product.WidthMm;
    const double Depth = Variant && Variant->DepthMm > 0 ? Variant->DepthMm : Product.DepthMm;
    const double Height = Variant && Variant->HeightMm > 0 ? Variant->HeightMm : Product.HeightMm;
    FString Result = bSamePage ? TEXT("公式商品ページのサイズ欄（同一資料）") : TEXT("メーカー仕様表との比較");
    const double UnitScale = E.Unit == TEXT("cm") ? .1 : 1;
    auto AddAxis = [&](const TCHAR *Name, double Listed, double Official) {
        Result += FString::Printf(TEXT("\n%s　掲載 %g mm / 仕様表 %g %s　%s"), Name, Listed, Official * UnitScale,
            *E.Unit, FMath::IsNearlyEqual(Listed, Official, .001) ? TEXT("一致") : TEXT("差あり"));
    };
    AddAxis(TEXT("幅"), Width, E.Mm.X);
    AddAxis(TEXT("奥行"), Depth, E.Mm.Y);
    AddAxis(TEXT("高さ"), Height, E.Mm.Z);
    if (Product.Variants.Num() > 1 || Product.AlternateConfiguration.Contains(TEXT("仕様違い")) ||
        Product.AlternateConfiguration.Contains(TEXT("未選択の追加仕様")))
        Result += TEXT("\n仕様ごとの対応は未確認です。");
    Result += TEXT("\n出典 ") + E.Url + TEXT("\n取得 UTC ") + E.RetrievedAt + TEXT("\nSHA-256 ") + E.Hash;
    if (!bSamePage && Product.ProductId == TEXT("119808"))
        Result += TEXT("\n関連資料（寸法図の値は未照合）\nhttps://gigaplus.makeshop.jp/sourcestore/TOPICS/%E5%86%85%E5%AF%B8%E5%9B%B3/SALA/SALA%20%20Side%20Board%20117%20%20detail%20drawing%20.pdf");
    return Result;
}
bool ParseProduct(const TArray<uint8> &Bytes, const FString &Url, FProductSource &Out, FString &Error)
{
    FProductSource Result;
    if (!ValidateProductUrl(Url, Result.SourceUrl, Error))
        return false;
    if (IsUnicoProductUrl(Result.SourceUrl))
    {
        FString Variant, Query, Page = Url;
        int32 Fragment;
        if (Page.FindChar(TEXT('#'), Fragment)) Page.LeftInline(Fragment);
        if (Page.Split(TEXT("?"), nullptr, &Query))
        {
            TArray<FString> Parameters;
            Query.ParseIntoArray(Parameters, TEXT("&"));
            for (const auto &Parameter : Parameters)
                if (Parameter.StartsWith(TEXT("variant="), ESearchCase::CaseSensitive) || Parameter == TEXT("variant"))
                {
                    if (!Variant.IsEmpty() || Parameter.Len() <= 8)
                    {
                        Variant = TEXT("?");
                        break;
                    }
                    Variant = Parameter.Mid(8);
                }
        }
        return ParseUnicoPage(Bytes, Result.SourceUrl, Variant, Out, Error);
    }
    auto Fail = [&Error]() {
        Error = TEXT("掲載情報を特定できません。仕様別の追加調査が必要です。");
        return false;
    };
    if (Bytes.IsEmpty() || Bytes.Num() > ProductBodyLimit || Bytes.Contains(0))
        return Fail();
    uint8 Hash[SHA256_DIGEST_LENGTH];
    if (!SHA256(Bytes.GetData(), Bytes.Num(), Hash))
        return Fail();
    Result.ContentHash = BytesToHex(Hash, sizeof(Hash)).ToLower();
    const FUTF8ToTCHAR Utf8(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    const FString Html(Utf8.Length(), Utf8.Get());
    const FTCHARToUTF8 RoundTrip(*Html, Html.Len());
    if (RoundTrip.Length() != Bytes.Num() || FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) != 0)
        return Fail();
    TArray<FNode> Nodes;
    if (!Tokenize(Html, Nodes))
        return Fail();
    TMap<FString, double> Dimensions;
    TMap<FString, FString> Groups;
    TSet<FString> AppearanceIds;
    TSet<FString> CaptionFields;
    FString PrimaryGroup, Supplemental;
    for (int32 I = 1; I < Nodes.Num(); ++I)
    {
        if (!Nodes[I].Has(TEXT("option_area_table")) || !Nodes[I].Has(TEXT("js-spec"))) continue;
        FString Label;
        for (int32 Child : Nodes[I].Children)
            if (Nodes[Child].Tag == TEXT("dt")) Label = Text(Nodes, Child);
        if (Label.Len() > 200) return Fail();
        const bool Primary = PrimaryGroup.IsEmpty() && (Label == TEXT("張地") || Label == TEXT("カラー") || Label == TEXT("ウッド") || Label == TEXT("本体カラー"));
        if (Primary) PrimaryGroup = Label;
        TArray<int32> Pending = Nodes[I].Children;
        TArray<FString> Names;
        while (!Pending.IsEmpty())
        {
            const int32 J = Pending.Pop();
            Pending.Append(Nodes[J].Children);
            if (!Nodes[J].Has(TEXT("js-specHandler"))) continue;
            Groups.Add(Nodes[J].Attr.FindRef(TEXT("data-spec-item-id")), Label);
            CaptionFields.Add(Label + TEXT("：") + ChildText(Nodes, J, TEXT("js-specItemName")));
            if (Primary) AppearanceIds.Add(Nodes[J].Attr.FindRef(TEXT("data-spec-item-id")));
            Names.Insert(ChildText(Nodes, J, TEXT("js-specItemName")), 0);
        }
        if (!Primary && !Names.IsEmpty())
            Supplemental += TEXT("\n未選択の追加仕様：") + Label + TEXT("（") + FString::Join(Names, TEXT("／")) +
                            TEXT("）。この仕様は3D生成に反映されません。");
    }
    TSet<FString> VariantIds;
    for (int32 I = 1; I < Nodes.Num(); ++I)
    {
        const FNode &N = Nodes[I];
        if (N.Tag == TEXT("title") && Result.Name.IsEmpty())
        {
            FString Title = Text(Nodes, I), Rest;
            Title.Split(TEXT(" - インテリア"), &Title, &Rest);
            Title.Split(TEXT(" / "), &Title, &Rest);
            Result.Name = Title.TrimStartAndEnd();
            Result.Brand = Result.Name;
            Result.Name.Split(TEXT(" PSF"), &Result.Brand, &Rest);
        }
        if (N.Has(TEXT("spec_area_list")) && N.Has(TEXT("_size")))
        {
            const FString Label = ChildText(Nodes, I, TEXT("title"));
            if (Label != TEXT("幅") && Label != TEXT("奥行") && Label != TEXT("高さ"))
                continue;
            const FString Value = ChildText(Nodes, I, TEXT("text"));
            FRegexMatcher M(FRegexPattern(TEXT("^([0-9]+(?:\\.[0-9]+)?)\\s*(cm|mm)$")), Value);
            if (!M.FindNext())
            {
                if (Match(Value,TEXT("^[0-9]+(?:\\.[0-9]+)?[〜～][0-9]+(?:\\.[0-9]+)?cm$"))) { Dimensions.Add(Label,0); continue; }
                return Fail();
            }
            const double Mm = FCString::Atod(*M.GetCaptureGroup(1)) * (M.GetCaptureGroup(2) == TEXT("cm") ? 10 : 1);
            if (!FMath::IsFinite(Mm) || Mm <= 0 || Mm > 30000 ||
                (Dimensions.Contains(Label) && Dimensions[Label] != Mm))
                return Fail();
            Dimensions.Add(Label, Mm);
        }
        if (N.Tag == TEXT("dd") && N.Has(TEXT("separate")) && Result.AlternateConfiguration.IsEmpty())
            Result.AlternateConfiguration = Text(Nodes, I);
        if (N.Has(TEXT("js-specHandler")))
        {
            FProductVariant V;
            V.Id = N.Attr.FindRef(TEXT("data-spec-item-id"));
            V.Name = ChildText(Nodes, I, TEXT("js-specItemName"));
            V.GroupName = Groups.FindRef(V.Id);
            if (!PrimaryGroup.IsEmpty() && !AppearanceIds.Contains(V.Id)) continue;
            if (!Match(V.Id, TEXT("^[0-9]+$")) || V.Name.IsEmpty() || V.Name.Len() > 200 || VariantIds.Contains(V.Id))
                return Fail();
            VariantIds.Add(V.Id);
            Result.Variants.Add(V);
        }
    }
    Result.ProductId = Url.Mid(26);
    Result.ProductId = Result.ProductId.Left(Result.ProductId.Find(TEXT("/")));
    bool Advanced=false;
    if(!AdvancedProductOptions(Nodes,Result,Dimensions,Advanced))return Fail();
    // Featured color ranks are product-local listing choices, not spec-item/SKU IDs.
    TArray<int32> Featured;
    for (int32 I = 1; I < Nodes.Num(); ++I)
        if (Nodes[I].Attr.FindRef(TEXT("data-spec-type")) == TEXT("featured") && Nodes[I].Attr.Contains(TEXT("data-rank-ids"))) Featured.Add(I);
    if (!Advanced && !Featured.IsEmpty())
    {
        int32 OptionGroups = 0;
        for (const auto &N : Nodes) if (N.Has(TEXT("option_area_table")) && N.Has(TEXT("js-spec"))) ++OptionGroups;
        if (Featured.Num() != 1 || !Result.Variants.IsEmpty() || OptionGroups != 1 || PrimaryGroup != TEXT("カラー")) return Fail();
        const auto &Control = Nodes[Featured[0]];
        const FString Group = Control.Attr.FindRef(TEXT("data-featured-spec-rank-group-id"));
        if (Control.Attr.FindRef(TEXT("data-featured-spec-type-id")) != TEXT("2") || !Match(Group, TEXT("^[1-9][0-9]*$"))) return Fail();
        const FString Target = TEXT("featured-spec-rank-group-") + Group;
        int32 Selectors = 0, Modals = 0, Modal = 0;
        for (int32 I = 1; I < Nodes.Num(); ++I)
        {
            if (Nodes[I].Has(TEXT("js-specSelector")) && Nodes[I].Attr.FindRef(TEXT("data-target")) == Target && Nodes[I].Children.Contains(Featured[0])) ++Selectors;
            if (Nodes[I].Attr.FindRef(TEXT("id")) == Target) { ++Modals; Modal = I; }
        }
        if (Selectors != 1 || Modals != 1) return Fail();
        TArray<FString> RankIds; Control.Attr.FindRef(TEXT("data-rank-ids")).ParseIntoArray(RankIds, TEXT(","), false);
        TSet<FString> Allowed, Names;
        if (RankIds.IsEmpty() || RankIds.Num() > 100) return Fail();
        for (const auto &Id : RankIds) { if (!Match(Id, TEXT("^[1-9][0-9]*$")) || Allowed.Contains(Id)) return Fail(); Allowed.Add(Id); }
        TArray<int32> Pending{Modal}, Lists;
        while (!Pending.IsEmpty()) { const int32 J = Pending.Pop(); Pending.Append(Nodes[J].Children); if (Nodes[J].Has(TEXT("js-featuredSpecRankList"))) Lists.Add(J); }
        if (Lists.Num() != 1) return Fail();
        TMap<FString, FString> Labels; Pending = Nodes[Lists[0]].Children;
        while (!Pending.IsEmpty())
        {
            const int32 J = Pending.Pop(); Pending.Append(Nodes[J].Children);
            if (!Nodes[J].Has(TEXT("select_name"))) continue;
            const FString Id = Nodes[J].Attr.FindRef(TEXT("data-id")), Name = Text(Nodes, J);
            if (Id == TEXT("0")) continue;
            if (!Allowed.Contains(Id) || Labels.Contains(Id) || Name.IsEmpty() || Name.Len() > 200 || Names.Contains(Name)) return Fail();
            Labels.Add(Id, Name); Names.Add(Name);
        }
        if (Labels.Num() != RankIds.Num()) return Fail();
        for (const auto &Id : RankIds)
        {
            FProductVariant V; V.Id = TEXT("featured-rank:") + Group + TEXT(":") + Id; V.Name = Labels[Id]; V.GroupName = PrimaryGroup;
            V.SourceIdKind = TEXT("featured-rank"); V.SourceGroupId = Group; V.SourceId = Id;
            Result.Variants.Add(V);
        }
    }
    FString SingleImage;
    // No option controls is a valid single-specification page, provided its
    // structured Product identity and primary gallery image agree with this URL.
    const bool HasOptions = Nodes.ContainsByPredicate([](const FNode &N) {
        return N.Has(TEXT("js-specHandler")) || (N.Has(TEXT("option_area_table")) && N.Has(TEXT("js-spec")));
    });
    if (Result.Variants.IsEmpty() && !HasOptions)
    {
        TArray<TSharedPtr<FJsonObject>> Products;
        for (const auto &N : Nodes)
        {
            if (N.Tag != TEXT("script") || N.Attr.FindRef(TEXT("type")) != TEXT("application/ld+json")) continue;
            TSharedPtr<FJsonValue> Value;
            if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(N.Text), Value) || !Value.IsValid()) continue;
            TArray<TSharedPtr<FJsonValue>> Items;
            if (Value->Type == EJson::Array) Items = Value->AsArray(); else Items.Add(Value);
            for (const auto &Item : Items)
            {
                if (!Item.IsValid() || Item->Type != EJson::Object) continue;
                FString Type;
                if (Item->AsObject()->TryGetStringField(TEXT("@type"), Type) && Type == TEXT("Product"))
                    Products.Add(Item->AsObject());
            }
        }
        FString Identity;
        if (Products.Num() == 1 && Products[0]->TryGetStringField(TEXT("mpn"), Identity) && Identity == Result.ProductId &&
            Products[0]->TryGetStringField(TEXT("image"), SingleImage))
        {
            FProductVariant V;
            V.Id = Result.ProductId; V.Name = TEXT("掲載仕様"); V.GroupName = TEXT("仕様");
            Result.Variants.Add(V);
        }
    }
    if (Dimensions.Num() != 3 || Dimensions.FindRef(TEXT("幅"))<=0 || Dimensions.FindRef(TEXT("奥行"))<=0 || Dimensions.FindRef(TEXT("高さ"))<=0 || Result.Name.IsEmpty() || Result.Name.Len() > 500 || Result.Variants.IsEmpty() ||
        Result.Variants.Num() > 100)
        return Fail();
    Result.WidthMm = Dimensions[TEXT("幅")];
    Result.DepthMm = Dimensions[TEXT("奥行")];
    Result.HeightMm = Dimensions[TEXT("高さ")];
    if (!Advanced && !PrimaryGroup.IsEmpty()) Result.AlternateConfiguration += Supplemental;
    if (Result.AlternateConfiguration.Len() > 4000) return Fail();
    for (auto &V : Result.Variants)
    {
        V.ImageNote = TEXT("対応する仕様の写真を特定できません");
        const TArray<FString> Prefixes = V.GroupName.IsEmpty()
            ? TArray<FString>{TEXT("張地"), TEXT("カラー"), TEXT("ウッド")}
            : (V.GroupName == TEXT("張地") || V.GroupName == TEXT("カラー"))
                ? TArray<FString>{TEXT("張地"), TEXT("カラー")} : TArray<FString>{V.GroupName};
        for (const auto &N : Nodes)
        {
            if (N.Tag != TEXT("img") || !V.ImageUrl.IsEmpty()) continue;
            const FString Caption = N.Attr.FindRef(TEXT("data-caption")), Src = N.Attr.FindRef(TEXT("src"));
            for (const auto &Prefix : Prefixes)
            {
                const FString Expected = Prefix + TEXT("：") + V.Name;
                if (Caption.StartsWith(Expected + TEXT("　")))
                {
                    if (Caption.Contains(TEXT("旧仕様"))) V.ImageNote = TEXT("掲載写真は旧仕様（現行仕様と異なる）のため使用できません");
                    if (Caption.Contains(TEXT("取扱いを終了"))) V.ImageNote = TEXT("掲載写真の仕様は取扱い終了です");
                }
                TArray<FString> Fields;
                Caption.ParseIntoArray(Fields, TEXT("、"), false);
                bool Compound = Fields.Num() > 1;
                bool ContainsExpected = false;
                for (auto &Field : Fields)
                {
                    Field.TrimStartAndEndInline();
                    Compound &= CaptionFields.Contains(Field);
                    ContainsExpected |= Field == Expected;
                }
                if ((Caption == Expected || (Compound && ContainsExpected)) && !Src.Contains(TEXT("..")) &&
                    Match(Src, TEXT("^https://static2\\.flymee\\.jp/product_images/[A-Za-z0-9_./-]+$")))
                { V.ImageUrl = Src; V.ImageNote.Reset(); }
            }
        }
    }
    TSet<FString> GalleryUrls;
    TArray<FProductImage> Gallery;
    for (const auto &N : Nodes)
    {
        const FString Src = N.Attr.FindRef(TEXT("src"));
        if (N.Tag != TEXT("img") || !N.Attr.Contains(TEXT("data-caption")) || GalleryUrls.Contains(Src) ||
            !Src.Contains(TEXT("-") + Result.ProductId + TEXT("/")) || Src.Contains(TEXT("..")) ||
            !Match(Src, TEXT("^https://static2\\.flymee\\.jp/product_images/[A-Za-z0-9_./-]+$"))) continue;
        FProductImage Photo;
        FTCHARToUTF8 PhotoUtf8(*Src); TArray<uint8> Bytes; Bytes.Append(reinterpret_cast<const uint8*>(PhotoUtf8.Get()), PhotoUtf8.Length());
        Photo.Id = Sha256(Bytes).Left(32); Photo.Url = Src; Photo.Caption = N.Attr.FindRef(TEXT("data-caption"));
        if (Photo.Caption.Len() > 2000 || Gallery.Num() >= 128) return Fail();
        Gallery.Add(Photo); GalleryUrls.Add(Src);
    }
    if (!SingleImage.IsEmpty())
    {
        if (!Gallery.ContainsByPredicate([&](const FProductImage &P) { return P.Url == SingleImage; })) return Fail();
        Result.Variants[0].ImageUrl = SingleImage;
        Result.Variants[0].ImageNote.Reset();
    }
    for (auto &V : Result.Variants) V.Images = Gallery;
    for (auto &V : Result.Variants)
    {
        if (V.SourceIdKind != TEXT("featured-rank")) continue;
        TSet<FString> Exact, Alias;
        const FString Expected = TEXT("カラー：") + V.Name;
        const FString Alternate = Expected.Replace(TEXT("（海外取り寄せ品）"), TEXT("（海外取り寄せ）"));
        for (const auto &Photo : Gallery)
        {
            if (Photo.Caption == Expected) Exact.Add(Photo.Url);
            else if (Alternate != Expected && Photo.Caption == Alternate) Alias.Add(Photo.Url);
        }
        const auto &Matches = Exact.IsEmpty() ? Alias : Exact;
        V.ImageUrl.Reset();
        if (Matches.Num() == 1) { V.ImageUrl = Matches.Array()[0]; V.ImageNote.Reset(); }
        else if (Matches.Num() > 1) V.ImageNote = TEXT("対応する仕様の写真が複数あり特定できません");
    }
    Result.MaterialText = FlymeeMaterialText(Nodes);
    Result.RetrievedAt = FDateTime::UtcNow().ToIso8601();
    Out = MoveTemp(Result);
    Error.Reset();
    return true;
}
namespace
{
// The {widthMm, depthMm, heightMm} sub-object shared by the product, its dimension
// evidence and advanced variants: one writer and one reader instead of three
// hand-mirrored copies in ProductToJson/DecodeProduct.
void SetDimensionsFields(const TSharedRef<FJsonObject> &O, double WidthMm, double DepthMm, double HeightMm)
{
    O->SetNumberField(TEXT("widthMm"), WidthMm);
    O->SetNumberField(TEXT("depthMm"), DepthMm);
    O->SetNumberField(TEXT("heightMm"), HeightMm);
}
TSharedRef<FJsonObject> DimensionsToJson(double WidthMm, double DepthMm, double HeightMm)
{
    const auto D = MakeShared<FJsonObject>();
    SetDimensionsFields(D, WidthMm, DepthMm, HeightMm);
    return D;
}
// Reads the three dimension fields from O (the product/variant sub-objects hold
// exactly these; the evidence row carries them among its seven fields, whose
// count the caller checks separately).
bool DimensionsFromJson(const TSharedPtr<FJsonObject> &O, double &WidthMm, double &DepthMm, double &HeightMm)
{
    return O->TryGetNumberField(TEXT("widthMm"), WidthMm) && O->TryGetNumberField(TEXT("depthMm"), DepthMm) &&
           O->TryGetNumberField(TEXT("heightMm"), HeightMm);
}
} // namespace
TSharedRef<FJsonObject> ProductToJson(const FProductSource &P)
{
    const auto O = MakeShared<FJsonObject>();
    const bool Advanced = P.Variants.ContainsByPredicate([](const FProductVariant &V) { return V.WidthMm>0; });
    const bool Featured = P.Variants.ContainsByPredicate([](const FProductVariant &V) { return V.SourceIdKind == TEXT("featured-rank"); });
    // Schema 5 = the variant layout of 2 (plain), 3 (featured colours) or 4 (per-variant sizes), as before, plus materialText.
    O->SetNumberField(TEXT("schemaVersion"), 5);
    O->SetStringField(TEXT("materialText"), P.MaterialText);
    O->SetStringField(TEXT("productId"), P.ProductId);
    O->SetStringField(TEXT("name"), P.Name);
    O->SetStringField(TEXT("brand"), P.Brand);
    O->SetStringField(TEXT("sourceUrl"), P.SourceUrl);
    O->SetStringField(TEXT("retrievedAt"), P.RetrievedAt);
    O->SetStringField(TEXT("contentHash"), P.ContentHash);
    O->SetStringField(TEXT("dimensionStatus"), P.bDimensionsUnresolved ? TEXT("unit-or-specification-unresolved") : TEXT("single-source-unverified"));
    O->SetStringField(TEXT("modelStatus"), TEXT("not-generated"));
    O->SetStringField(TEXT("alternateConfiguration"), P.AlternateConfiguration);
    O->SetObjectField(TEXT("dimensions"), DimensionsToJson(P.WidthMm, P.DepthMm, P.HeightMm));
    if (P.DimensionEvidence.IsSet())
    {
        const auto &Evidence = *P.DimensionEvidence;
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("url"), Evidence.Url);
        Row->SetStringField(TEXT("sha256"), Evidence.Hash);
        Row->SetStringField(TEXT("retrievedAt"), Evidence.RetrievedAt);
        Row->SetStringField(TEXT("unit"), Evidence.Unit);
        SetDimensionsFields(Row, Evidence.Mm.X, Evidence.Mm.Y, Evidence.Mm.Z);
        O->SetObjectField(TEXT("dimensionEvidence"), Row);
    }
    TArray<TSharedPtr<FJsonValue>> Variants;
    for (const auto &V : P.Variants)
    {
        const auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("id"), V.Id);
        Row->SetStringField(TEXT("name"), V.Name);
        Row->SetStringField(TEXT("groupName"), V.GroupName);
        Row->SetStringField(TEXT("imageNote"), V.ImageNote);
        if (Featured || Advanced)
        {
            Row->SetStringField(TEXT("sourceIdKind"), V.SourceIdKind);
            Row->SetStringField(TEXT("sourceGroupId"), V.SourceGroupId);
            Row->SetStringField(TEXT("sourceId"), V.SourceId);
        }
        TArray<TSharedPtr<FJsonValue>> Photos;
        for (const auto &P : V.Images)
        {
            auto Photo = MakeShared<FJsonObject>();
            Photo->SetStringField(TEXT("id"), P.Id); Photo->SetStringField(TEXT("url"), P.Url);
            Photo->SetStringField(TEXT("caption"), P.Caption);
            Photos.Add(MakeShared<FJsonValueObject>(Photo));
        }
        Row->SetArrayField(TEXT("images"), Photos);
        if (V.ImageUrl.IsEmpty())
            Row->SetField(TEXT("imageUrl"), MakeShared<FJsonValueNull>());
        else
            Row->SetStringField(TEXT("imageUrl"), V.ImageUrl);
        if (Advanced)
        {
            Row->SetObjectField(TEXT("dimensions"), DimensionsToJson(V.WidthMm, V.DepthMm, V.HeightMm));
        }
        Variants.Add(MakeShared<FJsonValueObject>(Row));
    }
    O->SetArrayField(TEXT("variants"), Variants);
    return O;
}
FString EncodeProduct(const FProductSource &P)
{
    FString Json;
    FJsonSerializer::Serialize(ProductToJson(P), TJsonWriterFactory<>::Create(&Json));
    return Json;
}
bool IsOwnedProductId(const FString &ProductId)
{
    return Match(ProductId, TEXT("^own-[0-9a-f]{32}$"));
}
FString OwnedSourceUrl(const FString &ProductId)
{
    return TEXT("yohaku-own://") + ProductId.Mid(4) + TEXT("/");
}
bool MakeOwnedProduct(const FString &OwnedId, const FString &Name, double WidthMm, double DepthMm, double HeightMm,
                      const TArray<FString> &PhotoFiles, const FString &ContentHash, FProductSource &Out, FString &Error,
                      int32 ReferencePhoto)
{
    Error.Reset();
    const FString Trimmed = Name.TrimStartAndEnd();
    if (Trimmed.IsEmpty() || Trimmed.Len() > 100)
        Error = TEXT("家具の名前を1〜100文字で入力してください。");
    for (double V : {WidthMm, DepthMm, HeightMm})
        if (Error.IsEmpty() && (!FMath::IsFinite(V) || V < 50 || V > 10000))
            Error = TEXT("幅・奥行・高さを5〜1000cmで入力してください。");
    if (Error.IsEmpty() && (PhotoFiles.IsEmpty() || PhotoFiles.Num() > 8))
        Error = TEXT("写真を1〜8枚選んでください。");
    if (Error.IsEmpty() && !PhotoFiles.IsValidIndex(ReferencePhoto))
        Error = TEXT("選んだ写真の中から基準写真を指定してください。");
    if (!Error.IsEmpty())
        return false;
    FProductSource P;
    P.ProductId = TEXT("own-") + OwnedId;
    P.Name = Trimmed;
    P.Brand = TEXT("手持ちの家具");
    P.SourceUrl = OwnedSourceUrl(P.ProductId);
    P.RetrievedAt = FDateTime::UtcNow().ToIso8601();
    P.ContentHash = ContentHash;
    P.WidthMm = WidthMm;
    P.DepthMm = DepthMm;
    P.HeightMm = HeightMm;
    FProductVariant V;
    V.Id = TEXT("1");
    V.Name = TEXT("手持ち");
    for (const auto &File : PhotoFiles)
    {
        FProductImage Image;
        Image.Id = FPaths::GetBaseFilename(File);
        Image.Url = P.SourceUrl + File;
        V.Images.Add(Image);
    }
    V.ImageUrl = V.Images[ReferencePhoto].Url;
    P.Variants.Add(V);
    // The same validator the generator, library and saved scenes use.
    if (!DecodeProduct(ProductToJson(P), Out))
    {
        Error = TEXT("手持ちの家具の情報を作成できませんでした。");
        return false;
    }
    return true;
}
// unico (Shopify) product page as loaded by a browser: the name and photos from its JSON-LD Product, the outer size
// from the product's size field ("W680×D805×H970(SH420)(mm)"). One configuration: the page's default.
bool ParseUnicoPage(const TArray<uint8> &Bytes, const FString &Canonical, const FString &RequestedVariant,
                    FProductSource &Out, FString &Error)
{
    auto Fail = [&Error](const TCHAR *Message) {
        Error = Message;
        return false;
    };
    if (Bytes.IsEmpty() || Bytes.Num() > UnicoPageLimit || Bytes.Contains(0))
        return Fail(TEXT("商品ページを読み取れません。ページを再読み込みしてからもう一度お試しください。"));
    const FUTF8ToTCHAR Utf8(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    const FString Html(Utf8.Length(), Utf8.Get());
    FProductSource P;
    P.SourceUrl = Canonical;
    P.ProductId = TEXT("unico-") + Canonical.Mid(FCString::Strlen(UnicoBase));
    P.Brand = TEXT("unico");
    P.RetrievedAt = FDateTime::UtcNow().ToIso8601();
    P.ContentHash = Sha256(Bytes);
    FString Color;
    TArray<FString> Photos;
    int32 Offers = 0;
    FString OfferUrl;
    FString SelectedSku;
    TOptional<FProductDimensionEvidence> OfferDimensions;
    FString OfferName;
    auto AddPhoto = [](FString Url, TArray<FString> &To) {
        int32 Amp;
        if (Url.FindChar('&', Amp)) Url.LeftInline(Amp);
        if (!Url.Contains(TEXT("..")) && Match(Url, UnicoPhotoPattern) && To.Num() < 40) To.AddUnique(Url);
    };
    for (int32 From = 0;;)
    {
        const int32 Tag = Html.Find(TEXT("application/ld+json"), ESearchCase::IgnoreCase, ESearchDir::FromStart, From);
        if (Tag == INDEX_NONE)
            break;
        const int32 Open = Html.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Tag);
        const int32 Close = Open == INDEX_NONE ? INDEX_NONE : Html.Find(TEXT("</script>"), ESearchCase::IgnoreCase, ESearchDir::FromStart, Open);
        if (Close == INDEX_NONE)
            break;
        From = Close;
        TSharedPtr<FJsonObject> O;
        FString Type, PageUrl, Name;
        if (Close - Open > 1024 * 1024 ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Html.Mid(Open + 1, Close - Open - 1)), O) || !O ||
            !O->TryGetStringField(TEXT("@type"), Type) || Type != TEXT("Product") ||
            !O->TryGetStringField(TEXT("url"), PageUrl) || PageUrl != Canonical || !O->TryGetStringField(TEXT("name"), Name))
            continue;
        P.Name = Name.Replace(TEXT("　"), TEXT(" ")).TrimStartAndEnd();
        O->TryGetStringField(TEXT("color"), Color);
        FString ProductSku;
        O->TryGetStringField(TEXT("sku"), ProductSku);
        const TArray<TSharedPtr<FJsonValue>> *Images = nullptr, *OfferRows = nullptr;
        if (O->TryGetArrayField(TEXT("image"), Images))
            for (const auto &V : *Images)
            {
                FString Url;
                if (!V || !V->TryGetString(Url))
                    continue;
                // Keep the file and its version; drop the resize parameter (the original is the largest).
                AddPhoto(Url, Photos);
            }
        if (O->TryGetArrayField(TEXT("offers"), OfferRows))
        {
            Offers = OfferRows->Num();
            const TSharedPtr<FJsonObject> *Offer;
            if (Offers == 1 && (*OfferRows)[0] && (*OfferRows)[0]->TryGetObject(Offer))
                (*Offer)->TryGetStringField(TEXT("url"), OfferUrl);
            if (Offers > 1 && Offers <= 128 && Match(RequestedVariant, TEXT("^[1-9][0-9]{0,19}$")))
            {
                const FString RequestedUrl = Canonical + TEXT("?variant=") + RequestedVariant;
                TSharedPtr<FJsonObject> MatchedOffer;
                const TSharedPtr<FJsonObject> *Selected = nullptr;
                int32 Matches = 0;
                for (const auto &Row : *OfferRows)
                {
                    FString Url, Kind;
                    if (Row && Row->TryGetObject(Offer) && (*Offer)->TryGetStringField(TEXT("url"), Url) && Url == RequestedUrl)
                    {
                        ++Matches;
                        if ((*Offer)->TryGetStringField(TEXT("@type"), Kind) && Kind == TEXT("Offer"))
                            MatchedOffer = *Offer;
                    }
                }
                if (Matches == 1 && MatchedOffer)
                {
                    MatchedOffer->TryGetObjectField(TEXT("itemOffered"), Selected);
                    FString Sku;
                    if (!MatchedOffer->HasField(TEXT("itemOffered")) && !Color.TrimStartAndEnd().IsEmpty() &&
                        Match(ProductSku, TEXT("^[A-Za-z0-9_-]{1,100}$")) &&
                        MatchedOffer->TryGetStringField(TEXT("sku"), Sku) && Sku == ProductSku)
                        SelectedSku = Sku;
                }
                FString Size, Kind, Url, Label;
                TArray<FString> SelectedPhotos;
                if (Matches == 1 && Selected && (*Selected)->TryGetStringField(TEXT("@type"), Kind) && Kind == TEXT("Product") &&
                    (*Selected)->TryGetStringField(TEXT("url"), Url) && Url == RequestedUrl &&
                    (*Selected)->TryGetStringField(TEXT("name"), Label) && !Label.TrimStartAndEnd().IsEmpty() &&
                    (*Selected)->TryGetStringField(TEXT("size"), Size))
                {
                    FRegexMatcher Sizes(FRegexPattern(TEXT("W\\s*[0-9]+(?:\\.[0-9]+)?\\s*[×xX]?\\s*D\\s*[0-9]")), Size);
                    if (Sizes.FindNext() && !Sizes.FindNext())
                        OfferDimensions = ParseWdh(Size, {P.SourceUrl, P.ContentHash, P.RetrievedAt});
                    if ((*Selected)->TryGetStringField(TEXT("image"), Url)) AddPhoto(Url, SelectedPhotos);
                    const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
                    if ((*Selected)->TryGetArrayField(TEXT("image"), Rows))
                        for (const auto &Image : *Rows)
                            if (Image && Image->TryGetString(Url)) AddPhoto(Url, SelectedPhotos);
                    if (OfferDimensions.IsSet() && OfferDimensions->Mm.GetMin() >= 50 && !SelectedPhotos.IsEmpty())
                    {
                        Photos = MoveTemp(SelectedPhotos);
                        OfferName = Label.TrimStartAndEnd().Left(200);
                    }
                    else OfferDimensions.Reset();
                }
            }
        }
        break;
    }
    if (P.Name.IsEmpty() || P.Name.Len() > 500)
        return Fail(TEXT("商品ページの商品情報が見つかりません。商品ページが表示し終わってから取り込んでください。"));
    if (Photos.IsEmpty())
        return Fail(TEXT("商品ページに写真が見つかりません。"));
    // The product's size field, a JSON string in the page; else the size row of the spec table.
    FString SizeText;
    const int32 Field = Html.Find(TEXT("\"_size_title\":\""));
    if (Field != INDEX_NONE)
    {
        const int32 Start = Field + 15;
        int32 End = Start;
        while (End < Html.Len() && End - Start < 4000 && !(Html[End] == '"' && Html[End - 1] != '\\'))
            ++End;
        TArray<TSharedPtr<FJsonValue>> Value;
        if (End < Html.Len() &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("[\"") + Html.Mid(Start, End - Start) + TEXT("\"]")), Value) &&
            Value.Num() == 1)
            Value[0]->TryGetString(SizeText);
    }
    auto IsSetOfFurniture = [](const FString &TextValue) {
        FRegexMatcher More(FRegexPattern(TEXT("W\\s*[0-9]+(?:\\.[0-9]+)?\\s*[×xX]?\\s*D\\s*[0-9]")), TextValue);
        return More.FindNext() && More.FindNext();
    };
    const TCHAR *SetError = TEXT("このページには複数の家具の寸法が載っています（セット商品など）。1点ずつの商品ページから追加してください。");
    if (!OfferDimensions.IsSet() && IsSetOfFurniture(SizeText)) return Fail(SetError);
    const bool bVariantBound = Offers == 1 && (RequestedVariant.IsEmpty() ||
        (Match(RequestedVariant, TEXT("^[0-9]+$")) && OfferUrl == Canonical + TEXT("?variant=") + RequestedVariant));
    const FProductDimensionEvidence Source{P.SourceUrl, P.ContentHash, P.RetrievedAt};
    const auto Listed = ParseWdh(SizeText.Replace(TEXT("<br>"), TEXT(" ")), Source);
    TOptional<FProductDimensionEvidence> Visible;
    bool bConflictingRows = false;
    FRegexMatcher Rows(FRegexPattern(TEXT("<tr\\b[^>]{0,200}>\\s*<th\\b[^>]{0,200}>\\s*サイズ\\s*</th>\\s*<td\\b[^>]{0,200}>([\\s\\S]{1,2000}?)</td>\\s*</tr>")), Html);
    while (!OfferDimensions.IsSet() && Rows.FindNext())
    {
        TArray<FNode> Nodes;
        if (!Tokenize(Rows.GetCaptureGroup(1), Nodes)) continue;
        const FString Value = Text(Nodes, 0);
        if (IsSetOfFurniture(Value)) return Fail(SetError);
        const auto Evidence = ParseWdh(Value, Source);
        if (!Evidence.IsSet()) continue;
        if (Visible.IsSet() && !Visible->Mm.Equals(Evidence->Mm, .001))
            bConflictingRows = true;
        Visible = Evidence;
    }
    if (!SelectedSku.IsEmpty() && Visible.IsSet() && !bConflictingRows)
    {
        FRegexMatcher SkuRow(FRegexPattern(TEXT("<tr\\b[^>]{0,200}>\\s*<th\\b[^>]{0,200}>\\s*商品コード\\s*</th>\\s*<td\\b[^>]{0,200}>\\s*([A-Za-z0-9_-]{1,100})\\s*</td>\\s*</tr>")), Html);
        if (SkuRow.FindNext() && SkuRow.GetCaptureGroup(1) == SelectedSku && !SkuRow.FindNext() &&
            (!Listed.IsSet() || Listed->Mm.Equals(Visible->Mm, .001)) && Visible->Mm.GetMin() >= 50)
        {
            OfferDimensions = Visible;
            OfferName = Color.TrimStartAndEnd().Left(200);
        }
    }
    if (OfferDimensions.IsSet())
    {
        P.WidthMm = OfferDimensions->Mm.X;
        P.DepthMm = OfferDimensions->Mm.Y;
        P.HeightMm = OfferDimensions->Mm.Z;
        P.DimensionEvidence = MoveTemp(OfferDimensions);
    }
    else if (!bVariantBound || bConflictingRows || (!Listed.IsSet() && !Visible.IsSet()))
    {
        P.bDimensionsUnresolved = true;
        if (!bVariantBound)
            P.AlternateConfiguration = TEXT("選択中の色の寸法と写真を確認できません。unicoの商品ページで色を選び直し、「この商品を追加」を押してください。");
        else if (bConflictingRows)
            P.AlternateConfiguration = TEXT("サイズ欄に異なる外寸が複数あるため、生成を保留しています。");
    }
    else
    {
        const FVector Size = Listed.IsSet() ? Listed->Mm : Visible->Mm;
        if (Size.GetMin() < 50) return Fail(TEXT("商品ページの外寸を読み取れません。"));
        P.WidthMm = Size.X;
        P.DepthMm = Size.Y;
        P.HeightMm = Size.Z;
        P.DimensionEvidence = Visible.IsSet() ? Visible : Listed;
    }
    // unico's spec table: <tr><th>材質</th><td><p>前面：アッシュ<br>天板：アッシュ突板</p></td></tr>.
    {
        FRegexMatcher Material(FRegexPattern(TEXT("<tr\\b[^>]{0,200}>\\s*<th\\b[^>]{0,200}>\\s*材質\\s*</th>\\s*<td\\b[^>]{0,200}>([\\s\\S]{1,4000}?)</td>\\s*</tr>")), Html);
        TArray<FNode> Nodes;
        if (Material.FindNext() && Tokenize(Material.GetCaptureGroup(1), Nodes))
            P.MaterialText = NormalizeMaterialText(MarkedText(Nodes, 0));
    }
    FProductVariant V;
    V.Id = OfferName.IsEmpty() ? FString(TEXT("1")) : RequestedVariant;
    V.Name = !OfferName.IsEmpty() ? OfferName : Color.IsEmpty() ? FString(TEXT("掲載品")) : Color.Left(200);
    for (const auto &Url : Photos)
    {
        FProductImage Photo;
        FTCHARToUTF8 UrlUtf8(*Url);
        TArray<uint8> UrlBytes;
        UrlBytes.Append(reinterpret_cast<const uint8 *>(UrlUtf8.Get()), UrlUtf8.Length());
        Photo.Id = Sha256(UrlBytes).Left(32);
        Photo.Url = Url;
        V.Images.Add(Photo);
    }
    V.ImageUrl = V.Images[0].Url;
    P.Variants.Add(V);
    if (!DecodeProduct(ProductToJson(P), Out))
        return Fail(TEXT("商品ページの内容を確認できませんでした。"));
    return true;
}
bool DecodeProduct(const TSharedPtr<FJsonObject> &O, FProductSource &Out)
{
    double Schema = 0;
    if (O && O->HasField(TEXT("schemaVersion")) && (!O->TryGetNumberField(TEXT("schemaVersion"), Schema) || (Schema != 2 && Schema != 3 && Schema != 4 && Schema != 5))) return false;
    // The variant layout: schema 5 keeps whichever of the 2, 3 or 4 layouts its first variant row shows.
    double Layout = Schema;
    if (Schema == 5)
    {
        const TArray<TSharedPtr<FJsonValue>> *FirstRows;
        const TSharedPtr<FJsonObject> *First;
        Layout = 2;
        if (O->TryGetArrayField(TEXT("variants"), FirstRows) && !FirstRows->IsEmpty() && (*FirstRows)[0] &&
            (*FirstRows)[0]->TryGetObject(First))
            Layout = (*First)->HasField(TEXT("dimensions")) ? 4 : (*First)->HasField(TEXT("sourceIdKind")) ? 3 : 2;
    }
    const bool Advanced = Layout == 4;
    const bool Featured = Layout == 3;
    const bool Modern = Schema >= 2;
    if (!O || O->Values.Num() != (Modern ? 12 : 11) + (Schema == 5 ? 1 : 0) + (O->HasField(TEXT("dimensionEvidence")) ? 1 : 0))
        return false;
    FProductSource P;
    FString DimensionStatus, ModelStatus, Canonical, Error;
    if (!O->TryGetStringField(TEXT("productId"), P.ProductId) || !O->TryGetStringField(TEXT("name"), P.Name) ||
        !O->TryGetStringField(TEXT("brand"), P.Brand) || !O->TryGetStringField(TEXT("sourceUrl"), P.SourceUrl) ||
        !O->TryGetStringField(TEXT("retrievedAt"), P.RetrievedAt) ||
        !O->TryGetStringField(TEXT("contentHash"), P.ContentHash) ||
        !O->TryGetStringField(TEXT("alternateConfiguration"), P.AlternateConfiguration) ||
        !O->TryGetStringField(TEXT("dimensionStatus"), DimensionStatus) ||
        !O->TryGetStringField(TEXT("modelStatus"), ModelStatus))
        return false;
    if (Schema == 5 && (!O->HasTypedField<EJson::String>(TEXT("materialText")) ||
                        !O->TryGetStringField(TEXT("materialText"), P.MaterialText) || P.MaterialText.Len() > 1000))
        return false;
    FDateTime Time;
    if (P.Name.TrimStartAndEnd().IsEmpty() || P.Name.Len() > 500 || P.Brand.Len() > 200 ||
        P.AlternateConfiguration.Len() > 4000 || !Match(P.ContentHash, TEXT("^[0-9a-f]{64}$")) ||
        !P.RetrievedAt.EndsWith(TEXT("Z")) || !FDateTime::ParseIso8601(*P.RetrievedAt, Time) ||
        (DimensionStatus != TEXT("single-source-unverified") &&
         (DimensionStatus != TEXT("unit-or-specification-unresolved") || !IsUnicoProductId(P.ProductId))) ||
        ModelStatus != TEXT("not-generated") ||
        (IsOwnedProductId(P.ProductId)
             // The user's own furniture: photos copied into the local library, no web page behind it.
             ? P.SourceUrl != OwnedSourceUrl(P.ProductId)
         : IsUnicoProductId(P.ProductId)
             ? P.SourceUrl != UnicoBase + P.ProductId.Mid(6)
             : (!ValidateProductUrl(P.SourceUrl, Canonical, Error) || Canonical != P.SourceUrl ||
                !P.SourceUrl.StartsWith(TEXT("https://flymee.jp/product/") + P.ProductId + TEXT("/")) ||
                !Match(P.ProductId, TEXT("^[0-9]+$")))))
        return false;
    const bool Owned = IsOwnedProductId(P.ProductId);
    const bool Unico = IsUnicoProductId(P.ProductId);
    P.bDimensionsUnresolved = DimensionStatus == TEXT("unit-or-specification-unresolved");
    auto PhotoUrlValid = [&](const FString &Url) {
        if (Url.Contains(TEXT("..")))
            return false;
        if (Unico)
            return Match(Url, UnicoPhotoPattern);
        if (Owned)
            return Url.StartsWith(P.SourceUrl) && Match(Url.Mid(P.SourceUrl.Len()), TEXT("^[0-9a-f]{32}[.](jpg|png|webp)$"));
        return Url.Contains(TEXT("-") + P.ProductId + TEXT("/")) &&
               Match(Url, TEXT("^https://static2[.]flymee[.]jp/product_images/[A-Za-z0-9_./-]+$"));
    };
    const TSharedPtr<FJsonObject> *D;
    const TArray<TSharedPtr<FJsonValue>> *Rows;
    if (!O->TryGetObjectField(TEXT("dimensions"), D) || (*D)->Values.Num() != 3 || !DimensionsFromJson(*D, P.WidthMm, P.DepthMm, P.HeightMm) ||
        !O->TryGetArrayField(TEXT("variants"), Rows) ||
        Rows->Num() < 1 || Rows->Num() > 100)
        return false;
    for (double V : {P.WidthMm, P.DepthMm, P.HeightMm})
        if (!FMath::IsFinite(V) || (P.bDimensionsUnresolved ? V != 0 : V <= 0 || V > 30000))
            return false;
    if (O->HasField(TEXT("dimensionEvidence")))
    {
        const TSharedPtr<FJsonObject> *Row;
        FProductDimensionEvidence Evidence;
        if (P.bDimensionsUnresolved || !O->TryGetObjectField(TEXT("dimensionEvidence"), Row) || (*Row)->Values.Num() != 7 ||
            !(*Row)->TryGetStringField(TEXT("url"), Evidence.Url) ||
            !(*Row)->TryGetStringField(TEXT("sha256"), Evidence.Hash) || !Match(Evidence.Hash, TEXT("^[0-9a-f]{64}$")) ||
            !(*Row)->TryGetStringField(TEXT("retrievedAt"), Evidence.RetrievedAt) ||
            !Evidence.RetrievedAt.EndsWith(TEXT("Z")) || !FDateTime::ParseIso8601(*Evidence.RetrievedAt, Time) ||
            !(*Row)->TryGetStringField(TEXT("unit"), Evidence.Unit) || (Evidence.Unit != TEXT("mm") && Evidence.Unit != TEXT("cm")) ||
            !DimensionsFromJson(*Row, Evidence.Mm.X, Evidence.Mm.Y, Evidence.Mm.Z) || Evidence.Url.IsEmpty() ||
            (Unico ? Evidence.Url != P.SourceUrl || Evidence.Hash != P.ContentHash || Evidence.RetrievedAt != P.RetrievedAt ||
                         !P.AlternateConfiguration.IsEmpty() : Evidence.Url != OfficialDimensionUrl(P)))
            return false;
        for (double Value : {Evidence.Mm.X, Evidence.Mm.Y, Evidence.Mm.Z})
            if (!FMath::IsFinite(Value) || Value <= 0 || Value > 30000) return false;
        P.DimensionEvidence = MoveTemp(Evidence);
    }
    TSet<FString> Ids;
    for (const auto &Row : *Rows)
    {
        const TSharedPtr<FJsonObject> *V = nullptr;
        FProductVariant Item;
        if (!Row || !Row->TryGetObject(V) || (Modern ? (*V)->Values.Num() != (Advanced ? 10 : Featured ? 9 : 6) : ((*V)->Values.Num() != 3 && (*V)->Values.Num() != 5)) || !(*V)->TryGetStringField(TEXT("id"), Item.Id) ||
            !(*V)->TryGetStringField(TEXT("name"), Item.Name) || (!Featured && !Advanced && !Match(Item.Id, TEXT("^[0-9]+$"))) ||
            Ids.Contains(Item.Id) || Item.Name.TrimStartAndEnd().IsEmpty() || Item.Name.Len() > 200)
            return false;
        if (Advanced)
        {
            const TSharedPtr<FJsonObject> *VariantDimensions;
            if (!(*V)->TryGetStringField(TEXT("sourceIdKind"),Item.SourceIdKind) ||
                !(*V)->TryGetStringField(TEXT("sourceGroupId"),Item.SourceGroupId) || !(*V)->TryGetStringField(TEXT("sourceId"),Item.SourceId) ||
                Item.Id != Item.SourceIdKind+TEXT(":")+Item.SourceGroupId+TEXT(":")+Item.SourceId || Item.Id.Len()>400 ||
                !(*V)->TryGetObjectField(TEXT("dimensions"),VariantDimensions) || (*VariantDimensions)->Values.Num()!=3 ||
                !DimensionsFromJson(*VariantDimensions, Item.WidthMm, Item.DepthMm, Item.HeightMm))return false;
            for(double Size:{Item.WidthMm,Item.DepthMm,Item.HeightMm})if(!FMath::IsFinite(Size)||Size<=0||Size>30000)return false;
            if(Item.SourceIdKind==TEXT("featured-rank"))
            {if(!Match(Item.SourceGroupId,TEXT("^[1-9][0-9]*$"))||!Match(Item.SourceId,TEXT("^[1-9][0-9]*$")))return false;}
            else if(Item.SourceIdKind==TEXT("featured-fabric"))
            {if(!Match(Item.SourceGroupId,TEXT("^[1-9][0-9]*$"))||!Match(Item.SourceId,TEXT("^[1-9][0-9]*:[0-9a-f]{64}$"))||!Item.SourceId.EndsWith(LabelHash(Item.Name)))return false;}
            else if(Item.SourceIdKind==TEXT("spec-combination"))
            {
                TArray<FString> G,Parts;Item.SourceGroupId.ParseIntoArray(G,TEXT("+"),false);Item.SourceId.ParseIntoArray(Parts,TEXT("+"),false);
                if(G.Num()<2||G.Num()>8||Parts.Num()!=G.Num())return false;
                for(int32 K=0;K<G.Num();++K)if(G[K]!=FString::FromInt(K)||!Match(Parts[K],TEXT("^(spec:[1-9][0-9]*|rank:[1-9][0-9]*:[1-9][0-9]*)$")))return false;
            }
            else return false;
        }
        if (Featured && (!(*V)->TryGetStringField(TEXT("sourceIdKind"), Item.SourceIdKind) || Item.SourceIdKind != TEXT("featured-rank") ||
            !(*V)->TryGetStringField(TEXT("sourceGroupId"), Item.SourceGroupId) || !Match(Item.SourceGroupId, TEXT("^[1-9][0-9]*$")) ||
            !(*V)->TryGetStringField(TEXT("sourceId"), Item.SourceId) || !Match(Item.SourceId, TEXT("^[1-9][0-9]*$")) ||
            Item.Id != TEXT("featured-rank:") + Item.SourceGroupId + TEXT(":") + Item.SourceId)) return false;
        if ((Modern || (*V)->Values.Num() == 5) &&
            (!(*V)->HasTypedField<EJson::String>(TEXT("groupName")) || !(*V)->HasTypedField<EJson::String>(TEXT("imageNote")) ||
             !(*V)->TryGetStringField(TEXT("groupName"), Item.GroupName) || Item.GroupName.Len() > 200 ||
             !(*V)->TryGetStringField(TEXT("imageNote"), Item.ImageNote) || Item.ImageNote.Len() > 1000)) return false;
        if (Modern)
        {
            const TArray<TSharedPtr<FJsonValue>> *Photos;
            if (!(*V)->TryGetArrayField(TEXT("images"), Photos) || Photos->Num() > 128) return false;
            TSet<FString> PhotoIds, PhotoUrls;
            for (const auto &Value : *Photos)
            {
                const TSharedPtr<FJsonObject> *Photo; FProductImage PhotoItem;
                if (!Value || !Value->TryGetObject(Photo) || (*Photo)->Values.Num() != 3 ||
                    !(*Photo)->TryGetStringField(TEXT("id"), PhotoItem.Id) || !Match(PhotoItem.Id, TEXT("^[0-9a-f]{32}$")) ||
                    !(*Photo)->TryGetStringField(TEXT("url"), PhotoItem.Url) || !PhotoUrlValid(PhotoItem.Url) ||
                    !(*Photo)->HasTypedField<EJson::String>(TEXT("caption")) || !(*Photo)->TryGetStringField(TEXT("caption"), PhotoItem.Caption) ||
                    PhotoItem.Caption.Len() > 2000 || PhotoIds.Contains(PhotoItem.Id) || PhotoUrls.Contains(PhotoItem.Url)) return false;
                PhotoIds.Add(PhotoItem.Id); PhotoUrls.Add(PhotoItem.Url); Item.Images.Add(PhotoItem);
            }
        }
        const auto Image = (*V)->TryGetField(TEXT("imageUrl"));
        if (!Image ||
            (!Image->IsNull() &&
             (!Image->TryGetString(Item.ImageUrl) || Item.ImageUrl.Contains(TEXT("..")) ||
              (Owned || Unico ? !PhotoUrlValid(Item.ImageUrl) ||
                           !Item.Images.ContainsByPredicate([&](const FProductImage &I) { return I.Url == Item.ImageUrl; })
                     : !Match(Item.ImageUrl, TEXT("^https://static2\\.flymee\\.jp/product_images/[A-Za-z0-9_./-]+$"))))))
            return false;
        Ids.Add(Item.Id);
        if (Advanced && !Item.ImageUrl.IsEmpty())
        {
            const auto *Photo=Item.Images.FindByPredicate([&](auto Image){return Image.Url==Item.ImageUrl;});
            if(!Photo||Photo->Caption.Contains(TEXT("旧仕様"))||Photo->Caption.Contains(TEXT("取扱いを終了")))return false;
            if(Item.SourceIdKind==TEXT("featured-fabric") && Photo->Caption!=Item.GroupName+TEXT("：")+Item.Name)return false;
            if(Item.SourceIdKind==TEXT("featured-rank"))return false;
        }
        P.Variants.Add(MoveTemp(Item));
    }
    Out = MoveTemp(P);
    return true;
}
} // namespace Yohaku
