#include "ProductSource.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuProductContract, "Yohaku.Core.ProductSource",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuProductContract::RunTest(const FString &)
{
    using namespace Yohaku;
    const FString Url = TEXT("https://flymee.jp/product/106294/?pi_id=326211");
    FString Canonical, Error;
    TestTrue(TEXT("Supported URL"), ValidateProductUrl(Url, Canonical, Error));
    for (const FString Bad :
         {TEXT("http://flymee.jp/product/106294/"), TEXT("https://flymee.jp.evil.test/product/106294/"),
          TEXT("https://user@flymee.jp/product/106294/"), TEXT("https://flymee.jp:443/product/106294/"),
          TEXT("https://flymee.jp/product/106294/?pi_id=1&pi_id=2"), TEXT("https://flymee.jp/product/106294/#x"),
          TEXT("https://127.0.0.1/product/106294/"), TEXT("https://flymee.jp/product/106294/\n"),
          TEXT("https://flymee.jp/product/../106294/"), TEXT("https://flymee.jp/product/106294/?redirect=x")})
        TestFalse(TEXT("URL bypass rejected"), ValidateProductUrl(Bad, Canonical, Error));
    TArray<uint8> Bytes;
    TestTrue(TEXT("Shared captured fixture"),
             FFileHelper::LoadFileToArray(Bytes,
                                          *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-product.html"))));
    FProductSource P;
    TestTrue(TEXT("Parse captured HTML"), ParseProduct(Bytes, Url, P, Error));
    TestEqual(TEXT("Product ID"), P.ProductId, FString(TEXT("106294")));
    TestEqual(TEXT("Width mm"), P.WidthMm, 1500.0);
    TestEqual(TEXT("Depth mm"), P.DepthMm, 870.0);
    TestEqual(TEXT("Overall not seat height"), P.HeightMm, 820.0);
    TestEqual(TEXT("Two variants"), P.Variants.Num(), 2);
    if (P.Variants.Num() == 2)
    {
        TestEqual(TEXT("Brown"), P.Variants[0].Name, FString(TEXT("ブラウン")));
        TestEqual(TEXT("Blue gray"), P.Variants[1].Name, FString(TEXT("ブルーグレー")));
        TestFalse(TEXT("Brown source photo"), P.Variants[0].ImageUrl.IsEmpty());
        TestFalse(TEXT("Blue source photo"), P.Variants[1].ImageUrl.IsEmpty());
    }
    TestEqual(TEXT("SHA256 length"), P.ContentHash.Len(), 64);
    const FString Json = EncodeProduct(P);
    TestTrue(TEXT("Unverified status"), Json.Contains(TEXT("single-source-unverified")));
    TestTrue(TEXT("No generated model claim"), Json.Contains(TEXT("not-generated")));
    auto ParseText = [&](const FString &Html, FProductSource &Out) {
        FTCHARToUTF8 Data(*Html);
        TArray<uint8> Body;
        Body.Append(reinterpret_cast<const uint8 *>(Data.Get()), Data.Length());
        return ParseProduct(Body, Url, Out, Error);
    };
    const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR *>(Bytes.GetData()), Bytes.Num());
    const FString Html(Converted.Length(), Converted.Get());
    // Captured product pages exercise fabric ranks, combinations and size-specific choices.
    for (const auto &Case : TArray<TTuple<FString, FString, int32, double>>{
             {TEXT("114886"), TEXT("594216"), 8, 1180}, {TEXT("120694"), TEXT("835316"), 10, 1545},
             {TEXT("14486"), TEXT("834181"), 2, 1300}})
    {
        TArray<uint8> Captured;
        const FString Id = Case.Get<0>();
        TestTrue(TEXT("Advanced fixture exists"), FFileHelper::LoadFileToArray(Captured,
            *(FPaths::ProjectDir() / TEXT("../../tests/fixtures") / (TEXT("flymee-") + Id + TEXT(".html")))));
        FProductSource Advanced;
        if (!TestTrue(FString::Printf(TEXT("Advanced fixture %s parses"), *Id), ParseProduct(Captured,
            TEXT("https://flymee.jp/product/") + Id + TEXT("/?pi_id=") + Case.Get<1>(), Advanced, Error))) continue;
        TestEqual(TEXT("Advanced count"), Advanced.Variants.Num(), Case.Get<2>());
        TestEqual(TEXT("Advanced base width"), Advanced.WidthMm, Case.Get<3>());
        if (Id == TEXT("14486") && Advanced.Variants.Num() == 2)
            TestEqual(TEXT("Selected table width"), Advanced.Variants[1].WidthMm, 1500.0);
        auto Obj = ProductToJson(Advanced);
        TestEqual(TEXT("Schema 4"), Obj->GetIntegerField(TEXT("schemaVersion")), 4);
        FProductSource Roundtrip;
        TestTrue(TEXT("Schema 4 roundtrip"), DecodeProduct(Obj, Roundtrip));
        if (Roundtrip.Variants.Num() == Advanced.Variants.Num())
            TestEqual(TEXT("Variant width preserved"), Roundtrip.Variants.Last().WidthMm, Advanced.Variants.Last().WidthMm);
        const auto &Rows = Obj->GetArrayField(TEXT("variants"));
        auto Dimensions = Rows[0]->AsObject()->GetObjectField(TEXT("dimensions"));
        Dimensions->SetNumberField(TEXT("widthMm"), 0);
        TestFalse(TEXT("Invalid variant dimensions rejected"), DecodeProduct(Obj, Roundtrip));
        TestTrue(TEXT("Legacy schema 2 still decodes"), DecodeProduct(ProductToJson(P), Roundtrip));
    }
    FProductSource Kept = P;
    TestFalse(TEXT("Conflicting overall dimensions"),
              ParseText(Html + TEXT("<div class='spec_area_list _size'><span class='title'>高さ</span><span "
                                    "class='text'>70cm</span></div>"),
                        P));
    TestEqual(TEXT("Failure retains previous output"), EncodeProduct(P), EncodeProduct(Kept));
    TestFalse(TEXT("Missing axis"), ParseText(Html.Replace(TEXT("82cm"), TEXT("不明")), P));
    TestTrue(TEXT("Missing matching color photo is allowed"),
             ParseText(Html.Replace(TEXT("張地：ブルーグレー"), TEXT("張地：未知色")), P));
    if (P.Variants.Num() == 2)
        TestTrue(TEXT("No other color substitution"), P.Variants[1].ImageUrl.IsEmpty());
    const FString TableUrl = TEXT("https://flymee.jp/product/118522/?pi_id=721906");
    TArray<uint8> TableBytes;
    TestTrue(TEXT("Captured table fixture"), FFileHelper::LoadFileToArray(
        TableBytes, *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-table.html"))));
    FProductSource Table;
    TestTrue(TEXT("Parse table color captions"), ParseProduct(TableBytes, TableUrl, Table, Error));
    TestEqual(TEXT("Table variants"), Table.Variants.Num(), 2);
    if (Table.Variants.Num() == 2)
    {
        TestEqual(TEXT("Natural exact photo, not annotated group photo"), Table.Variants[0].ImageUrl,
                  FString(TEXT("https://static2.flymee.jp/product_images/304b-118522/202411071746288731.jpg")));
        TestEqual(TEXT("Brown exact photo"), Table.Variants[1].ImageUrl,
                  FString(TEXT("https://static2.flymee.jp/product_images/304b-118522/202411071746281098.jpg")));
    }
    TestTrue(TEXT("Color captions supported without fabric label"),
             ParseText(Html.Replace(TEXT("張地："), TEXT("カラー：")), P));
    if (P.Variants.Num() == 2)
        TestFalse(TEXT("Color source photo"), P.Variants[1].ImageUrl.IsEmpty());
    TestTrue(TEXT("Color annotations do not match a variant"),
             ParseText(Html.Replace(TEXT("張地：ブルーグレー"), TEXT("カラー：ブルーグレー ※別仕様")), P));
    if (P.Variants.Num() == 2)
        TestTrue(TEXT("No annotated photo substitution"), P.Variants[1].ImageUrl.IsEmpty());
    TArray<uint8> AvBytes;
    TestTrue(TEXT("AV fixture"), FFileHelper::LoadFileToArray(AvBytes,
        *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-av-board.html"))));
    FProductSource Av;
    TestTrue(TEXT("AV source parses"), ParseProduct(AvBytes, TEXT("https://flymee.jp/product/105853/?pi_id=329229"), Av, Error));
    TestEqual(TEXT("Only three wood variants, no drawers"), Av.Variants.Num(), 3);
    if (Av.Variants.Num() == 3)
    {
        TestEqual(TEXT("Wood grouping"), Av.Variants[1].GroupName, FString(TEXT("ウッド")));
        TestEqual(TEXT("Exact walnut photo wins"), Av.Variants[1].ImageUrl,
            FString(TEXT("https://static2.flymee.jp/product_images/525b-105853/202009231745471422.jpg")));
        TestTrue(TEXT("Historical photo rejected"), Av.Variants[0].ImageUrl.IsEmpty() && Av.Variants[0].ImageNote.Contains(TEXT("旧仕様")));
        TestTrue(TEXT("Discontinued photo rejected"), Av.Variants[2].ImageUrl.IsEmpty() && Av.Variants[2].ImageNote.Contains(TEXT("取扱い終了")));
    }
    TestTrue(TEXT("Drawer limitation visible"), Av.AlternateConfiguration.Contains(TEXT("3D生成に反映されません")));
    TestTrue(TEXT("All gallery candidates retained for later visual association"), Av.Variants.Num() == 3 && Av.Variants[1].Images.Num() >= 20);
    FProductSource Restored;
    TestTrue(TEXT("Extended metadata roundtrip"), DecodeProduct(ProductToJson(Av), Restored));
    TestEqual(TEXT("Notes retained"), EncodeProduct(Restored), EncodeProduct(Av));
    auto Legacy = ProductToJson(Kept);
    Legacy->RemoveField(TEXT("schemaVersion"));
    for (const auto &Row : Legacy->GetArrayField(TEXT("variants")))
    { Row->AsObject()->RemoveField(TEXT("groupName")); Row->AsObject()->RemoveField(TEXT("imageNote")); Row->AsObject()->RemoveField(TEXT("images")); }
    TestTrue(TEXT("Three-field legacy source accepted"), DecodeProduct(Legacy, Restored));
    auto BadMetadata = ProductToJson(Av);
    BadMetadata->GetArrayField(TEXT("variants"))[0]->AsObject()->SetNumberField(TEXT("imageNote"), 1);
    TestFalse(TEXT("Malformed note rejected"), DecodeProduct(BadMetadata, Restored));
    auto WrongGallery = ProductToJson(Av);
    WrongGallery->GetArrayField(TEXT("variants"))[1]->AsObject()->GetArrayField(TEXT("images"))[0]->AsObject()->SetStringField(
        TEXT("url"), TEXT("https://static2.flymee.jp/product_images/other-111/photo.jpg"));
    TestFalse(TEXT("Different product gallery rejected"), DecodeProduct(WrongGallery, Restored));
    TestFalse(TEXT("Malformed quote"), ParseText(TEXT("<title x='unclosed>"), P));
    TArray<uint8> BodyColorBytes;
    TestTrue(TEXT("Compound body/handle fixture"), FFileHelper::LoadFileToArray(BodyColorBytes,
        *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-body-handle-colors.html"))));
    FProductSource BodyColor;
    const FString BodyColorUrl = TEXT("https://flymee.jp/product/119617/?pi_id=896328");
    TestTrue(TEXT("Compound captions parse"), ParseProduct(BodyColorBytes, BodyColorUrl, BodyColor, Error));
    TestEqual(TEXT("Only two body color choices, handles separate"), BodyColor.Variants.Num(), 2);
    if (BodyColor.Variants.Num() == 2)
    {
        TestEqual(TEXT("Natural body photo"), BodyColor.Variants[0].ImageUrl,
            FString(TEXT("https://static2.flymee.jp/product_images/cad7-119617/202608031156030138.jpg")));
        TestEqual(TEXT("Brown body photo"), BodyColor.Variants[1].ImageUrl,
            FString(TEXT("https://static2.flymee.jp/product_images/cad7-119617/202608031156033521.jpg")));
        TestEqual(TEXT("Body grouping"), BodyColor.Variants[0].GroupName, FString(TEXT("本体カラー")));
    }
    TestTrue(TEXT("Handle limitation retained"), BodyColor.AlternateConfiguration.Contains(TEXT("取手カラー")));
    FUTF8ToTCHAR BodyColorText(reinterpret_cast<const ANSICHAR*>(BodyColorBytes.GetData()), BodyColorBytes.Num());
    const FString BadCaption = FString(BodyColorText.Length(), BodyColorText.Get())
        .Replace(TEXT("取手カラー：ホワイト"), TEXT("取手カラー：未知色"))
        .Replace(TEXT("取手カラー：ブラック"), TEXT("取手カラー：未知色"));
    FTCHARToUTF8 BadCaptionUtf8(*BadCaption); TArray<uint8> BadCaptionBytes;
    BadCaptionBytes.Append(reinterpret_cast<const uint8*>(BadCaptionUtf8.Get()), BadCaptionUtf8.Length());
    TestTrue(TEXT("Unknown caption metadata does not break dimensions"), ParseProduct(BadCaptionBytes, BodyColorUrl, BodyColor, Error));
    for (const auto &V : BodyColor.Variants) TestTrue(TEXT("Unknown extra caption is not an exact photo match"), V.ImageUrl.IsEmpty());
    TArray<uint8> SingleBytes;
    TestTrue(TEXT("Single-spec fixture"), FFileHelper::LoadFileToArray(SingleBytes,
        *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-single-spec.html"))));
    const FString SingleUrl = TEXT("https://flymee.jp/product/116681/?pi_id=660178");
    FProductSource Single;
    TestTrue(TEXT("Single listed specification parses"), ParseProduct(SingleBytes, SingleUrl, Single, Error));
    TestEqual(TEXT("Cabinet width"), Single.WidthMm, 840.0);
    TestEqual(TEXT("Cabinet depth"), Single.DepthMm, 350.0);
    TestEqual(TEXT("Cabinet height"), Single.HeightMm, 1820.0);
    TestEqual(TEXT("Single choice"), Single.Variants.Num(), 1);
    if (Single.Variants.Num() == 1)
    {
        TestEqual(TEXT("Stable listing specification ID"), Single.Variants[0].Id, FString(TEXT("116681")));
        TestEqual(TEXT("No invented color"), Single.Variants[0].Name, FString(TEXT("掲載仕様")));
        TestEqual(TEXT("Only this product's gallery"), Single.Variants[0].Images.Num(), 6);
        TestEqual(TEXT("Structured main photo"), Single.Variants[0].ImageUrl,
            FString(TEXT("https://static2.flymee.jp/product_images/7901-116681/202404181843182955.jpg")));
    }
    TestTrue(TEXT("Single spec persists"), DecodeProduct(ProductToJson(Single), Restored));
    TestEqual(TEXT("Single spec roundtrip"), EncodeProduct(Single), EncodeProduct(Restored));
    FUTF8ToTCHAR SingleText(reinterpret_cast<const ANSICHAR*>(SingleBytes.GetData()), SingleBytes.Num());
    const FString SingleHtml(SingleText.Length(), SingleText.Get());
    auto ParseSingle = [&](const FString &Html) {
        FTCHARToUTF8 Data(*Html); TArray<uint8> Body;
        Body.Append(reinterpret_cast<const uint8*>(Data.Get()), Data.Length());
        return ParseProduct(Body, SingleUrl, Single, Error);
    };
    const FString SingleBefore = EncodeProduct(Single);
    TestFalse(TEXT("Wrong structured product rejected"), ParseSingle(SingleHtml.Replace(TEXT("\"mpn\": \"116681\""), TEXT("\"mpn\": \"999999\""))));
    TestFalse(TEXT("Missing overall size stays rejected"), ParseSingle(SingleHtml.Replace(TEXT("182cm"), TEXT("不明"))));
    TestFalse(TEXT("Unknown option group is not a single specification"), ParseSingle(SingleHtml + TEXT("<dl class='option_area_table js-spec'><dt>未対応仕様</dt></dl>")));
    TestEqual(TEXT("Failed single-spec parse preserves previous output"), EncodeProduct(Single), SingleBefore);
    TArray<uint8> FeaturedBytes;
    TestTrue(TEXT("Featured captured fixture"), FFileHelper::LoadFileToArray(FeaturedBytes, *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/flymee-featured-colors.html"))));
    const FString FeaturedUrl = TEXT("https://flymee.jp/product/106700/?pi_id=338316");
    FProductSource Featured;
    TestTrue(TEXT("Featured colors parse"), ParseProduct(FeaturedBytes, FeaturedUrl, Featured, Error));
    TestEqual(TEXT("Featured overall width"), Featured.WidthMm, 773.0);
    TestEqual(TEXT("Featured color count"), Featured.Variants.Num(), 17);
    if (Featured.Variants.Num() == 17)
    {
        TestEqual(TEXT("Rank identity is not spec item"), Featured.Variants[0].Id, FString(TEXT("featured-rank:653:7863")));
        TestFalse(TEXT("White has photo"), Featured.Variants[0].ImageUrl.IsEmpty());
        TestFalse(TEXT("Delivery suffix equivalence"), Featured.Variants[3].ImageUrl.IsEmpty());
        TestTrue(TEXT("Historical green has no current photo"), Featured.Variants[15].ImageUrl.IsEmpty());
    }
    TestTrue(TEXT("Featured schema3 roundtrip"), DecodeProduct(ProductToJson(Featured), Restored));
    TestEqual(TEXT("Featured source identity preserved"), EncodeProduct(Featured), EncodeProduct(Restored));
    auto Corrupt = ProductToJson(Featured);
    Corrupt->GetArrayField(TEXT("variants"))[0]->AsObject()->SetStringField(TEXT("sourceId"), TEXT("999"));
    TestFalse(TEXT("Mismatched source rank refused"), DecodeProduct(Corrupt, Restored));
    FUTF8ToTCHAR FeaturedText(reinterpret_cast<const ANSICHAR*>(FeaturedBytes.GetData()), FeaturedBytes.Num());
    const FString FeaturedHtml(FeaturedText.Length(), FeaturedText.Get());
    for (const FString Broken : {FeaturedHtml.Replace(TEXT("data-target=\"featured-spec-rank-group-653\""), TEXT("data-target=\"unrelated\"")),
        FeaturedHtml.Replace(TEXT("data-featured-spec-type-id=\"2\""), TEXT("data-featured-spec-type-id=\"1\"")),
        FeaturedHtml.Replace(TEXT("data-id=\"7864\""), TEXT("data-id=\"7863\""))})
    {
        FTCHARToUTF8 Data(*Broken); TArray<uint8> Body; Body.Append(reinterpret_cast<const uint8*>(Data.Get()), Data.Length());
        TestFalse(TEXT("Corrupt featured linkage refused"), ParseProduct(Body, FeaturedUrl, Featured, Error));
    }
    TArray<uint8> Large;
    Large.SetNumZeroed(ProductBodyLimit + 1);
    TestFalse(TEXT("Body limit"), ParseProduct(Large, Url, P, Error));
    TArray<uint8> InvalidUtf8{0xff, 0xfe};
    TestFalse(TEXT("Invalid UTF8"), ParseProduct(InvalidUtf8, Url, P, Error));
    // unico: product pages under /products/ or /collections/<c>/products/, read from the page the in-app browser loaded.
    {
        FString UnicoCanonical;
        TestTrue(TEXT("unico collection URL"),
                 ValidateProductUrl(TEXT("https://www.unico-fan.co.jp/collections/sofa/products/U13960112027025Z0900?variant=1"), UnicoCanonical, Error) &&
                     UnicoCanonical == TEXT("https://www.unico-fan.co.jp/products/u13960112027025z0900") && IsUnicoProductUrl(UnicoCanonical));
        TestTrue(TEXT("unico bare host"), ValidateProductUrl(TEXT("https://unico-fan.co.jp/products/u1"), UnicoCanonical, Error) &&
                                              UnicoCanonical == TEXT("https://www.unico-fan.co.jp/products/u1"));
        for (const FString Bad : {TEXT("http://www.unico-fan.co.jp/products/u1"), TEXT("https://www.unico-fan.co.jp.evil.test/products/u1"),
                                  TEXT("https://www.unico-fan.co.jp/products/../u1"), TEXT("https://www.unico-fan.co.jp/products/"),
                                  TEXT("https://user@www.unico-fan.co.jp/products/u1"), TEXT("https://www.unico-fan.co.jp/cart/u1")})
            TestFalse(TEXT("unico URL bypass rejected"), ValidateProductUrl(Bad, UnicoCanonical, Error));
        TArray<uint8> Page;
        TestTrue(TEXT("unico fixture"), FFileHelper::LoadFileToArray(Page, *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/unico-product.html"))));
        FProductSource U;
        const FString UnicoUrl = TEXT("https://www.unico-fan.co.jp/collections/sofa/products/u13960112027025z0900");
        TestTrue(TEXT("Parse unico page"), ParseProduct(Page, UnicoUrl, U, Error));
        TestEqual(TEXT("unico product id"), U.ProductId, FString(TEXT("unico-u13960112027025z0900")));
        TestEqual(TEXT("unico source"), U.SourceUrl, FString(TEXT("https://www.unico-fan.co.jp/products/u13960112027025z0900")));
        TestTrue(TEXT("unico name from the store's own product block"), U.Name.Contains(TEXT("KRUKI")) && U.Brand == TEXT("unico"));
        TestTrue(TEXT("unico outer size mm"), U.WidthMm == 680 && U.DepthMm == 805 && U.HeightMm == 970);
        TestTrue(TEXT("unico one configuration named by color"), U.Variants.Num() == 1 && U.Variants[0].Name == TEXT("グレー"));
        // Resize parameter dropped (duplicate merged), preview thumbnails and other hosts skipped.
        TestTrue(TEXT("unico photos"), U.Variants.Num() == 1 && U.Variants[0].Images.Num() == 3 &&
                                           U.Variants[0].ImageUrl == TEXT("https://www.unico-fan.co.jp/cdn/shop/files/20260401_26SS_KRUKI_CH_GY_345.jpg?v=1775012498") &&
                                           U.Variants[0].Images[2].Url == TEXT("https://www.unico-fan.co.jp/cdn/shop/files/26SS_KRUKI_CH_GY_back.jpg?v=1766652062"));
        FProductSource Round;
        TestTrue(TEXT("unico product round trip"), DecodeProduct(ProductToJson(U), Round) && Round.ProductId == U.ProductId && Round.Variants[0].Images.Num() == 3);
        FProductSource Tampered = U;
        Tampered.Variants[0].Images[0].Url = TEXT("https://static2.flymee.jp/product_images/1-1/x.jpg");
        Tampered.Variants[0].ImageUrl = Tampered.Variants[0].Images[0].Url;
        TestFalse(TEXT("unico photo host enforced"), DecodeProduct(ProductToJson(Tampered), Round));
        Tampered = U;
        Tampered.SourceUrl = TEXT("https://www.unico-fan.co.jp/products/other");
        TestFalse(TEXT("unico source bound to id"), DecodeProduct(ProductToJson(Tampered), Round));
        // A set without an outer size, and a page for a different product, are refused with a reason.
        auto ToBytes = [](const FString &Text) {
            FTCHARToUTF8 Data(*Text);
            TArray<uint8> Out;
            Out.Append(reinterpret_cast<const uint8 *>(Data.Get()), Data.Length());
            return Out;
        };
        FString Raw;
        FFileHelper::LoadFileToString(Raw, *(FPaths::ProjectDir() / TEXT("../../tests/fixtures/unico-product.html")));
        TestFalse(TEXT("unico page without size refused"),
                  ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970"), TEXT("セット内容による"))), UnicoUrl, U, Error) || Error.IsEmpty());
        TestFalse(TEXT("unico set with a size per piece refused"),
                  ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970(SH420)(mm)"), TEXT("3シーター：W1800×D910×H670(mm) 2シーター：W1250×D910×H670(mm)"))), UnicoUrl, U, Error));
        TestFalse(TEXT("unico page of another product refused"),
                  ParseProduct(Page, TEXT("https://www.unico-fan.co.jp/products/u999"), U, Error));
        TestTrue(TEXT("unico size in cm converted"),
                 ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970(SH420)(mm)"), TEXT("W68×D80.5×H97cm"))), UnicoUrl, U, Error) &&
                     U.WidthMm == 680 && U.DepthMm == 805 && U.HeightMm == 970);
    }
    return true;
}
#endif
