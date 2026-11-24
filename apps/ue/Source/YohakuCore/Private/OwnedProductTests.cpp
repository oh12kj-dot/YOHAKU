#include "ProductSource.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuOwnedProduct, "Yohaku.Core.OwnedProduct",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuOwnedProduct::RunTest(const FString &)
{
    using namespace Yohaku;
    const FString Id = TEXT("0123456789abcdef0123456789abcdef"), Hash = FString::ChrN(64, TEXT('a'));
    const TArray<FString> Photos = {TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.jpg"), TEXT("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png")};
    FProductSource P;
    FString Error;
    TestTrue(TEXT("Owned product builds"), MakeOwnedProduct(Id, TEXT(" ローテーブル "), 900, 450, 380, Photos, Hash, P, Error));
    TestEqual(TEXT("Id"), P.ProductId, TEXT("own-") + Id);
    TestEqual(TEXT("Local source, no web page"), P.SourceUrl, TEXT("yohaku-own://") + Id + TEXT("/"));
    TestEqual(TEXT("Name trimmed"), P.Name, FString(TEXT("ローテーブル")));
    TestTrue(TEXT("Measured size kept"), P.WidthMm == 900 && P.DepthMm == 450 && P.HeightMm == 380);
    TestTrue(TEXT("First photo is the main photo"), P.Variants.Num() == 1 && P.Variants[0].Images.Num() == 2 &&
                                                     P.Variants[0].ImageUrl == P.SourceUrl + Photos[0]);
    FProductSource Round;
    TestTrue(TEXT("Round-trips through the shared validator"), DecodeProduct(ProductToJson(P), Round) && Round.ProductId == P.ProductId);
    FProductSource Alternate;
    TestTrue(TEXT("Second photo can be the reference"),
             MakeOwnedProduct(Id, TEXT("ローテーブル"), 900, 450, 380, Photos, Hash, Alternate, Error, 1) &&
                 Alternate.Variants.Num() == 1 && Alternate.Variants[0].Images.Num() == 2 &&
                 Alternate.Variants[0].ImageUrl == Alternate.SourceUrl + Photos[1] &&
                 Alternate.Variants[0].Images[0].Url == Alternate.SourceUrl + Photos[0]);
    TestFalse(TEXT("Reference outside the selection is rejected"),
              MakeOwnedProduct(Id, TEXT("ローテーブル"), 900, 450, 380, Photos, Hash, Alternate, Error, 2));
    TestTrue(TEXT("Web products still validate as before"), IsOwnedProductId(P.ProductId) && !IsOwnedProductId(TEXT("106294")));

    // Boundaries: inputs and every way the local reference could escape its own folder.
    FProductSource Out;
    TestFalse(TEXT("Empty name"), MakeOwnedProduct(Id, TEXT("  "), 900, 450, 380, Photos, Hash, Out, Error));
    TestFalse(TEXT("Size under 5cm"), MakeOwnedProduct(Id, TEXT("x"), 40, 450, 380, Photos, Hash, Out, Error));
    TestFalse(TEXT("Size over 10m"), MakeOwnedProduct(Id, TEXT("x"), 900, 10001, 380, Photos, Hash, Out, Error));
    TestFalse(TEXT("No photos"), MakeOwnedProduct(Id, TEXT("x"), 900, 450, 380, {}, Hash, Out, Error));
    TArray<FString> Nine;
    for (int32 I = 0; I < 9; ++I) Nine.Add(FString::ChrN(32, TEXT('a') + I) + TEXT(".jpg"));
    TestFalse(TEXT("More than eight photos"), MakeOwnedProduct(Id, TEXT("x"), 900, 450, 380, Nine, Hash, Out, Error));
    TestFalse(TEXT("Unsupported file type"), MakeOwnedProduct(Id, TEXT("x"), 900, 450, 380, {TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.gif")}, Hash, Out, Error));
    TestFalse(TEXT("Malformed id"), MakeOwnedProduct(TEXT("XYZ"), TEXT("x"), 900, 450, 380, Photos, Hash, Out, Error));
    auto Tampered = [&](TFunction<void(TSharedRef<FJsonObject>)> Change) {
        auto Json = ProductToJson(P);
        Change(Json);
        return DecodeProduct(Json, Out);
    };
    auto Photo = [](TSharedRef<FJsonObject> J) { return J->GetArrayField(TEXT("variants"))[0]->AsObject(); };
    TestFalse(TEXT("Photo from another registration"), Tampered([&](TSharedRef<FJsonObject> J) {
        Photo(J)->GetArrayField(TEXT("images"))[1]->AsObject()->SetStringField(TEXT("url"), TEXT("yohaku-own://ffffffffffffffffffffffffffffffff/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png"));
    }));
    TestFalse(TEXT("Parent-directory photo"), Tampered([&](TSharedRef<FJsonObject> J) {
        Photo(J)->GetArrayField(TEXT("images"))[1]->AsObject()->SetStringField(TEXT("url"), P.SourceUrl + TEXT("../bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png"));
    }));
    TestFalse(TEXT("Web photo on an owned product"), Tampered([&](TSharedRef<FJsonObject> J) {
        Photo(J)->SetStringField(TEXT("imageUrl"), TEXT("https://static2.flymee.jp/product_images/x-1/a.jpg"));
    }));
    TestFalse(TEXT("Main photo outside the gallery"), Tampered([&](TSharedRef<FJsonObject> J) {
        Photo(J)->SetStringField(TEXT("imageUrl"), P.SourceUrl + TEXT("cccccccccccccccccccccccccccccccc.jpg"));
    }));
    TestFalse(TEXT("Source URL for another id"), Tampered([&](TSharedRef<FJsonObject> J) {
        J->SetStringField(TEXT("sourceUrl"), TEXT("yohaku-own://ffffffffffffffffffffffffffffffff/"));
    }));
    TestFalse(TEXT("Owned id with a web source"), Tampered([&](TSharedRef<FJsonObject> J) {
        J->SetStringField(TEXT("sourceUrl"), TEXT("https://flymee.jp/product/106294/"));
    }));
    return true;
}
#endif
