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
        TestEqual(TEXT("Schema 5"), Obj->GetIntegerField(TEXT("schemaVersion")), 5);
        FProductSource Roundtrip;
        TestTrue(TEXT("Schema 5 roundtrip"), DecodeProduct(Obj, Roundtrip));
        {
            // A record saved before schema 5 keeps verifying; its material text reads as empty.
            auto Old = ProductToJson(Advanced);
            Old->SetNumberField(TEXT("schemaVersion"), 4);
            Old->RemoveField(TEXT("materialText"));
            FProductSource OldRead; OldRead.MaterialText = TEXT("stale");
            TestTrue(TEXT("Schema 4 record still decodes"), DecodeProduct(Old, OldRead) && OldRead.MaterialText.IsEmpty());
            auto Extra = ProductToJson(Advanced);
            Extra->SetNumberField(TEXT("schemaVersion"), 4);
            TestFalse(TEXT("Schema 4 record with materialText refused"), DecodeProduct(Extra, OldRead));
        }
        if (Roundtrip.Variants.Num() == Advanced.Variants.Num())
            TestEqual(TEXT("Variant width preserved"), Roundtrip.Variants.Last().WidthMm, Advanced.Variants.Last().WidthMm);
        const auto &Rows = Obj->GetArrayField(TEXT("variants"));
        auto Dimensions = Rows[0]->AsObject()->GetObjectField(TEXT("dimensions"));
        Dimensions->SetNumberField(TEXT("widthMm"), 0);
        TestFalse(TEXT("Invalid variant dimensions rejected"), DecodeProduct(Obj, Roundtrip));
        {
            auto Old = ProductToJson(P);
            Old->SetNumberField(TEXT("schemaVersion"), 2);
            Old->RemoveField(TEXT("materialText"));
            TestTrue(TEXT("Legacy schema 2 still decodes"), DecodeProduct(Old, Roundtrip) && Roundtrip.MaterialText.IsEmpty());
        }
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
    Legacy->RemoveField(TEXT("materialText"));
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
    TestTrue(TEXT("Featured schema5 roundtrip"), DecodeProduct(ProductToJson(Featured), Restored));
    {
        auto Old = ProductToJson(Featured);
        Old->SetNumberField(TEXT("schemaVersion"), 3);
        Old->RemoveField(TEXT("materialText"));
        TestTrue(TEXT("Featured schema 3 record still decodes"), DecodeProduct(Old, Restored) && Restored.Variants.Num() == 17);
    }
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
        TestEqual(TEXT("unico material row"), U.MaterialText, FString(TEXT("前面・側面・脚部・取手：アッシュ\n天板：アッシュ突板")));
        TestEqual(TEXT("unico product id"), U.ProductId, FString(TEXT("unico-u13960112027025z0900")));
        TestEqual(TEXT("unico source"), U.SourceUrl, FString(TEXT("https://www.unico-fan.co.jp/products/u13960112027025z0900")));
        TestTrue(TEXT("unico name from the store's own product block"), U.Name.Contains(TEXT("KRUKI")) && U.Brand == TEXT("unico"));
        TestTrue(TEXT("unico outer size mm"), U.WidthMm == 680 && U.DepthMm == 805 && U.HeightMm == 970);
        TestTrue(TEXT("unico visible size follows explicit units"), U.DimensionEvidence.IsSet() &&
            U.DimensionEvidence->Mm == FVector(680, 805, 970) &&
            DescribeDimensionEvidence(U).Contains(TEXT("同一資料")));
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
        TestTrue(TEXT("unico visible and structured differences are inspectable"),
            ParseProduct(ToBytes(Raw.Replace(TEXT("<td>W680"), TEXT("<td>W690"))), UnicoUrl, U, Error) &&
            U.WidthMm == 680 && U.DimensionEvidence.IsSet() && U.DimensionEvidence->Mm.X == 690 &&
            DescribeDimensionEvidence(U).Contains(TEXT("差あり")) && !ProductGenerationBlock(U).IsEmpty());
        TestTrue(TEXT("unico explicit metadata can supply missing visible units"),
            ParseProduct(ToBytes(Raw.Replace(TEXT("<td>W680×D805×H970(SH420)(mm)"), TEXT("<td>W680×D805×H970(SH420)"))), UnicoUrl, U, Error) &&
            U.DimensionEvidence.IsSet() && ProductGenerationBlock(U).IsEmpty());
        TestTrue(TEXT("unico unresolved units remain a readable candidate"),
            ParseProduct(ToBytes(Raw.Replace(TEXT("(mm)"), TEXT(""))), UnicoUrl, U, Error) &&
            U.bDimensionsUnresolved && U.WidthMm == 0 && !ProductGenerationBlock(U).IsEmpty() &&
            DecodeProduct(ProductToJson(U), Round) && Round.bDimensionsUnresolved);
        TestTrue(TEXT("unico variant query cannot use unbound default dimensions"),
            ParseProduct(Page, UnicoUrl + TEXT("?variant=1234"), U, Error) && U.bDimensionsUnresolved);
        const FString Bound = Raw.Replace(TEXT("\"priceCurrency\": \"JPY\"}"), TEXT("\"priceCurrency\": \"JPY\", \"url\":\"https://www.unico-fan.co.jp/products/u13960112027025z0900?variant=1234\"}"));
        TestTrue(TEXT("unico single offer can verify the requested variant"),
            ParseProduct(ToBytes(Bound), UnicoUrl + TEXT("?variant=1234"), U, Error) && ProductGenerationBlock(U).IsEmpty());
        TestTrue(TEXT("unico repeated variant query is unresolved"),
            ParseProduct(ToBytes(Bound), UnicoUrl + TEXT("?variant=1234&variant=9876"), U, Error) && U.bDimensionsUnresolved);
        TestTrue(TEXT("unico empty variant query is unresolved"),
            ParseProduct(ToBytes(Bound), UnicoUrl + TEXT("?variant="), U, Error) && U.bDimensionsUnresolved);
        const FString Multiple = Raw.Replace(TEXT("\"priceCurrency\": \"JPY\"}]"), TEXT("\"priceCurrency\": \"JPY\"},{\"@type\":\"Offer\",\"sku\":\"other\"}]"));
        TestTrue(TEXT("unico multiple offers cannot borrow a default size"),
            ParseProduct(ToBytes(Multiple), UnicoUrl, U, Error) && U.bDimensionsUnresolved && !ProductGenerationBlock(U).IsEmpty());
        const FString LinkedOffer = TEXT("{\"@type\":\"Offer\",\"url\":\"https://www.unico-fan.co.jp/products/u13960112027025z0900?variant=5678\",")
            TEXT("\"itemOffered\":{\"@type\":\"Product\",\"url\":\"https://www.unico-fan.co.jp/products/u13960112027025z0900?variant=5678\",")
            TEXT("\"name\":\"Wide / gray\",\"size\":\"W168 D90 H80 cm\",\"image\":[\"https://www.unico-fan.co.jp/cdn/shop/files/gray-wide.jpg\"]}}");
        const FString StructuredOfferPage = Multiple.Replace(TEXT("{\"@type\":\"Offer\",\"sku\":\"other\"}"), *LinkedOffer);
        TestTrue(TEXT("unico imports only the explicitly selected offer's dimensions and photo"),
            ParseProduct(ToBytes(StructuredOfferPage), UnicoUrl + TEXT("?variant=5678"), U, Error) &&
            U.WidthMm == 1680 && U.DepthMm == 900 && U.HeightMm == 800 &&
            U.Variants.Num() == 1 && U.Variants[0].Id == TEXT("5678") && U.Variants[0].Images.Num() == 1 &&
            U.Variants[0].ImageUrl.EndsWith(TEXT("/gray-wide.jpg")) && ProductGenerationBlock(U).IsEmpty());
        TestTrue(TEXT("unico selected offer with dimensions missing units remains unresolved"),
            ParseProduct(ToBytes(StructuredOfferPage.Replace(TEXT("H80 cm"), TEXT("H80"))), UnicoUrl + TEXT("?variant=5678"), U, Error) &&
            U.bDimensionsUnresolved);
        const FString SelectedPage = Bound
            .Replace(TEXT("?variant=1234\"}]"), *(TEXT("?variant=1234\"},{\"@type\":\"Offer\",\"sku\":\"other\",\"url\":\"") + UnicoUrl + TEXT("?variant=5678\"}]")))
            .Replace(TEXT("<table class=\"unico-product-detail\">"), TEXT("<table class=\"unico-product-detail\"><tr><th>商品コード</th><td>19055027025Z0900</td></tr>"));
        TestTrue(TEXT("unico selected color can bind by offer, product and specification SKU"),
            ParseProduct(ToBytes(SelectedPage), UnicoUrl + TEXT("?variant=1234"), U, Error) &&
            ProductGenerationBlock(U).IsEmpty() && U.WidthMm == 680 && U.Variants.Num() == 1 &&
            U.Variants[0].Id == TEXT("1234") && U.Variants[0].Name == TEXT("グレー"));
        TestTrue(TEXT("unico another offer cannot use the selected color page"),
            ParseProduct(ToBytes(SelectedPage), UnicoUrl + TEXT("?variant=5678"), U, Error) && U.bDimensionsUnresolved);
        const FString MismatchedPage = SelectedPage.Replace(TEXT("<td>19055027025Z0900</td>"), TEXT("<td>other</td>"));
        TestTrue(TEXT("unico selected color with mismatched specification SKU remains blocked"),
            ParseProduct(ToBytes(MismatchedPage), UnicoUrl + TEXT("?variant=1234"), U, Error) && U.bDimensionsUnresolved);
        FProductSource Sala = P;
        Sala.ProductId = TEXT("119808");
        Sala.Name = TEXT("SALA Side Board 117");
        Sala.SourceUrl = TEXT("https://flymee.jp/product/119808/");
        Sala.WidthMm = 1168; Sala.DepthMm = 415; Sala.HeightMm = 795;
        const FString Manufacturer = TEXT("<h1>サイドボード 117 SALA/サラ</h1><p>商品コード：H3031C</p><strong>サイズ</strong><br>\nW117 D41.5 H79.5 cm<br>");
        TestFalse(TEXT("manufacturer wrong item does not attach"),
            ParseOfficialDimensionEvidence(ToBytes(Manufacturer.Replace(TEXT("H3031C"), TEXT("different"))), Sala));
        TestTrue(TEXT("manufacturer size attaches without replacing retailer size"),
            ParseOfficialDimensionEvidence(ToBytes(Manufacturer), Sala) && Sala.DimensionEvidence.IsSet() &&
            Sala.DimensionEvidence->Mm == FVector(1170, 415, 795) && Sala.WidthMm == 1168 &&
            DescribeDimensionEvidence(Sala).Contains(TEXT("差あり")));
        TestTrue(TEXT("unico page without an outer size can be saved only for review"),
                 ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970"), TEXT("外寸調査中"))), UnicoUrl, U, Error) &&
                 U.bDimensionsUnresolved && !ProductGenerationBlock(U).IsEmpty());
        TestFalse(TEXT("unico set with a size per piece refused"),
                  ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970(SH420)(mm)"), TEXT("3シーター：W1800×D910×H670(mm) 2シーター：W1250×D910×H670(mm)"))), UnicoUrl, U, Error));
        TestFalse(TEXT("unico page of another product refused"),
                  ParseProduct(Page, TEXT("https://www.unico-fan.co.jp/products/u999"), U, Error));
        TestTrue(TEXT("unico size in cm converted"),
                 ParseProduct(ToBytes(Raw.Replace(TEXT("W680×D805×H970(SH420)(mm)"), TEXT("W68×D80.5×H97cm"))), UnicoUrl, U, Error) &&
                     U.WidthMm == 680 && U.DepthMm == 805 && U.HeightMm == 970);
    }
    // ADR-044 section 10: the page's material field.
    {
        auto Material = [&](const TCHAR *File, const TCHAR *ProductUrl) {
            TArray<uint8> Page; FProductSource Parsed; FString Why;
            TestTrue(FString::Printf(TEXT("Material fixture %s"), File), FFileHelper::LoadFileToArray(Page, *(FPaths::ProjectDir() / TEXT("../../tests/fixtures") / File)));
            TestTrue(FString::Printf(TEXT("Material page %s parses"), File), ParseProduct(Page, ProductUrl, Parsed, Why));
            return Parsed.MaterialText;
        };
        TestEqual(TEXT("FLYMEe sofa material"), Material(TEXT("flymee-product.html"), *Url), FString(TEXT("張地：ポリエステル（撥水加工）\nフレーム：アイアン\n中材：ウレタン")));
        TestEqual(TEXT("FLYMEe table material"), Material(TEXT("flymee-table.html"), *TableUrl), FString(TEXT("オーク材（ウレタン樹脂塗装）")));
        TestEqual(TEXT("FLYMEe board material"), Material(TEXT("flymee-av-board.html"), TEXT("https://flymee.jp/product/105853/?pi_id=329229")),
                  FString(TEXT("本体：レッドオーク、またはウォルナット（ドイツOSMO社製 オイル仕上）\n金具：真鍮")));
        TestEqual(TEXT("FLYMEe body/handle material"), Material(TEXT("flymee-body-handle-colors.html"), *BodyColorUrl),
                  FString(TEXT("天板：ステンレス\n前板、棚板：強化紙\n側面：プリント紙\nオープン部上部：モイス")));
        TestEqual(TEXT("FLYMEe cabinet material"), Material(TEXT("flymee-single-spec.html"), *SingleUrl),
                  FString(TEXT("天板：ベリーゼ材（ウレタン塗装）\n前板：ベリーゼ材（ウレタン塗装）、ガラス\n側板：バーチ突板（ウレタン塗装）")));
        TestEqual(TEXT("FLYMEe single line"), Material(TEXT("flymee-14486.html"), TEXT("https://flymee.jp/product/14486/?pi_id=834181")), FString(TEXT("オーク無垢材（ウレタン塗装）")));
        TestEqual(TEXT("FLYMEe stool material"), Material(TEXT("flymee-114886.html"), TEXT("https://flymee.jp/product/114886/?pi_id=594216")), FString(TEXT("脚部：ブナ\n張地：選択可")));
        const FString Long = Material(TEXT("flymee-120694.html"), TEXT("https://flymee.jp/product/120694/?pi_id=835316"));
        TestTrue(TEXT("FLYMEe multi-block material keeps lines and drops blanks"), Long.StartsWith(TEXT("・ベース\n張地：ポリエステル100％\n本体：パイン材\n")) && !Long.Contains(TEXT("\n\n")) && Long.Len() <= 1000);
        TestTrue(TEXT("Page without a material field is empty"), Material(TEXT("flymee-featured-colors.html"), *FeaturedUrl).IsEmpty());
        // Stored form: schema 5 needs materialText as a string of at most 1000 characters.
        auto Stored = ProductToJson(P);
        FProductSource Back;
        Stored->SetStringField(TEXT("materialText"), TEXT("張地：ポリエステル"));
        TestTrue(TEXT("materialText roundtrip"), DecodeProduct(Stored, Back) && Back.MaterialText == TEXT("張地：ポリエステル"));
        Stored->RemoveField(TEXT("materialText"));
        TestFalse(TEXT("schema 5 without materialText refused"), DecodeProduct(Stored, Back));
        Stored->SetNumberField(TEXT("materialText"), 1);
        TestFalse(TEXT("non-string materialText refused"), DecodeProduct(Stored, Back));
        Stored->SetStringField(TEXT("materialText"), FString::ChrN(1001, TEXT('あ')));
        TestFalse(TEXT("materialText over 1000 characters refused"), DecodeProduct(Stored, Back));
        Stored->SetStringField(TEXT("materialText"), FString::ChrN(1000, TEXT('あ')));
        TestTrue(TEXT("materialText of exactly 1000 characters accepted"), DecodeProduct(Stored, Back));
        FProductSource Huge = P;
        Huge.MaterialText = FString::ChrN(1001, TEXT('あ'));
        TestFalse(TEXT("an oversize material text never validates"), DecodeProduct(ProductToJson(Huge), Back));
    }
    return true;
}
#endif
