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
#include "ProductOptions.inl"
} // namespace
const TCHAR *const UnicoBase = TEXT("https://www.unico-fan.co.jp/products/");
const TCHAR *const UnicoPhotoPattern = TEXT("^https://www[.]unico-fan[.]co[.]jp/cdn/shop/files/[A-Za-z0-9_.%-]+([?]v=[0-9]+)?$");
bool ParseUnicoPage(const TArray<uint8> &Bytes, const FString &Canonical, FProductSource &Out, FString &Error);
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
bool ParseProduct(const TArray<uint8> &Bytes, const FString &Url, FProductSource &Out, FString &Error)
{
    FProductSource Result;
    if (!ValidateProductUrl(Url, Result.SourceUrl, Error))
        return false;
    if (IsUnicoProductUrl(Result.SourceUrl))
        return ParseUnicoPage(Bytes, Result.SourceUrl, Out, Error);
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
    Result.RetrievedAt = FDateTime::UtcNow().ToIso8601();
    Out = MoveTemp(Result);
    Error.Reset();
    return true;
}
TSharedRef<FJsonObject> ProductToJson(const FProductSource &P)
{
    const auto O = MakeShared<FJsonObject>();
    const bool Advanced = P.Variants.ContainsByPredicate([](const FProductVariant &V) { return V.WidthMm>0; });
    const bool Featured = P.Variants.ContainsByPredicate([](const FProductVariant &V) { return V.SourceIdKind == TEXT("featured-rank"); });
    O->SetNumberField(TEXT("schemaVersion"), Advanced ? 4 : Featured ? 3 : 2);
    O->SetStringField(TEXT("productId"), P.ProductId);
    O->SetStringField(TEXT("name"), P.Name);
    O->SetStringField(TEXT("brand"), P.Brand);
    O->SetStringField(TEXT("sourceUrl"), P.SourceUrl);
    O->SetStringField(TEXT("retrievedAt"), P.RetrievedAt);
    O->SetStringField(TEXT("contentHash"), P.ContentHash);
    O->SetStringField(TEXT("dimensionStatus"), TEXT("single-source-unverified"));
    O->SetStringField(TEXT("modelStatus"), TEXT("not-generated"));
    O->SetStringField(TEXT("alternateConfiguration"), P.AlternateConfiguration);
    const auto D = MakeShared<FJsonObject>();
    D->SetNumberField(TEXT("widthMm"), P.WidthMm);
    D->SetNumberField(TEXT("depthMm"), P.DepthMm);
    D->SetNumberField(TEXT("heightMm"), P.HeightMm);
    O->SetObjectField(TEXT("dimensions"), D);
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
            auto VariantDimensions=MakeShared<FJsonObject>();VariantDimensions->SetNumberField(TEXT("widthMm"),V.WidthMm);VariantDimensions->SetNumberField(TEXT("depthMm"),V.DepthMm);VariantDimensions->SetNumberField(TEXT("heightMm"),V.HeightMm);Row->SetObjectField(TEXT("dimensions"),VariantDimensions);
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
bool ParseUnicoPage(const TArray<uint8> &Bytes, const FString &Canonical, FProductSource &Out, FString &Error)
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
        const TArray<TSharedPtr<FJsonValue>> *Images = nullptr, *OfferRows = nullptr;
        if (O->TryGetArrayField(TEXT("image"), Images))
            for (const auto &V : *Images)
            {
                FString Url;
                if (!V || !V->TryGetString(Url))
                    continue;
                // Keep the file and its version; drop the resize parameter (the original is the largest).
                int32 Amp;
                if (Url.FindChar('&', Amp))
                    Url.LeftInline(Amp);
                if (!Url.Contains(TEXT("..")) && Match(Url, UnicoPhotoPattern) && !Photos.Contains(Url) && Photos.Num() < 40)
                    Photos.Add(Url);
            }
        if (O->TryGetArrayField(TEXT("offers"), OfferRows))
            Offers = OfferRows->Num();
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
    if (SizeText.IsEmpty())
    {
        const int32 Row = Html.Find(TEXT(">サイズ<"));
        if (Row != INDEX_NONE)
            SizeText = Html.Mid(Row, 400);
    }
    FRegexMatcher Size(FRegexPattern(TEXT("W\\s*([0-9]+(?:[.][0-9]+)?)\\s*[×xX]\\s*D\\s*([0-9]+(?:[.][0-9]+)?)\\s*[×xX]\\s*H\\s*([0-9]+(?:[.][0-9]+)?)([^<]{0,40})")), SizeText);
    if (!Size.FindNext())
        return Fail(TEXT("この商品ページには外寸（幅×奥行×高さ）が載っていません。セット商品は1点ずつのページから追加してください。"));
    const FString Unit = Size.GetCaptureGroup(4);
    {
        // A set lists one size per piece ("3シーター：W1800… 2シーター：W1250…"): one model cannot stand for it.
        FRegexMatcher More(FRegexPattern(TEXT("W\\s*[0-9]+(?:[.][0-9]+)?\\s*[×xX]\\s*D\\s*[0-9]")), SizeText);
        int32 Count = 0;
        while (More.FindNext())
            ++Count;
        if (Count > 1)
            return Fail(TEXT("このページには複数の家具の寸法が載っています（セット商品など）。1点ずつの商品ページから追加してください。"));
    }
    const double Scale = Unit.Contains(TEXT("mm")) || !Unit.Contains(TEXT("cm")) ? 1 : 10;
    P.WidthMm = FCString::Atod(*Size.GetCaptureGroup(1)) * Scale;
    P.DepthMm = FCString::Atod(*Size.GetCaptureGroup(2)) * Scale;
    P.HeightMm = FCString::Atod(*Size.GetCaptureGroup(3)) * Scale;
    for (double V : {P.WidthMm, P.DepthMm, P.HeightMm})
        if (!FMath::IsFinite(V) || V < 50 || V > 30000)
            return Fail(TEXT("商品ページの外寸を読み取れません。"));
    if (Offers > 1)
        P.AlternateConfiguration = FString::Printf(TEXT("この商品には仕様違いが%d件あります。寸法と写真はページの既定の内容です。"), Offers);
    FProductVariant V;
    V.Id = TEXT("1");
    V.Name = Color.IsEmpty() ? FString(TEXT("掲載品")) : Color.Left(200);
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
    if (O && O->HasField(TEXT("schemaVersion")) && (!O->TryGetNumberField(TEXT("schemaVersion"), Schema) || (Schema != 2 && Schema != 3 && Schema != 4))) return false;
    const bool Advanced = Schema == 4;
    const bool Featured = Schema == 3;
    const bool Modern = Schema == 2 || Featured || Advanced;
    if (!O || O->Values.Num() != (Modern ? 12 : 11))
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
    FDateTime Time;
    if (P.Name.TrimStartAndEnd().IsEmpty() || P.Name.Len() > 500 || P.Brand.Len() > 200 ||
        P.AlternateConfiguration.Len() > 4000 || !Match(P.ContentHash, TEXT("^[0-9a-f]{64}$")) ||
        !P.RetrievedAt.EndsWith(TEXT("Z")) || !FDateTime::ParseIso8601(*P.RetrievedAt, Time) ||
        DimensionStatus != TEXT("single-source-unverified") || ModelStatus != TEXT("not-generated") ||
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
    if (!O->TryGetObjectField(TEXT("dimensions"), D) || (*D)->Values.Num() != 3 ||
        !(*D)->TryGetNumberField(TEXT("widthMm"), P.WidthMm) || !(*D)->TryGetNumberField(TEXT("depthMm"), P.DepthMm) ||
        !(*D)->TryGetNumberField(TEXT("heightMm"), P.HeightMm) || !O->TryGetArrayField(TEXT("variants"), Rows) ||
        Rows->Num() < 1 || Rows->Num() > 100)
        return false;
    for (double V : {P.WidthMm, P.DepthMm, P.HeightMm})
        if (!FMath::IsFinite(V) || V <= 0 || V > 30000)
            return false;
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
                !(*VariantDimensions)->TryGetNumberField(TEXT("widthMm"),Item.WidthMm) || !(*VariantDimensions)->TryGetNumberField(TEXT("depthMm"),Item.DepthMm) || !(*VariantDimensions)->TryGetNumberField(TEXT("heightMm"),Item.HeightMm))return false;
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
