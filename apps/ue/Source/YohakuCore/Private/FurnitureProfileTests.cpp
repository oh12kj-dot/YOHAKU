#include "FurnitureProfile.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const FString Hash = TEXT("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
// One entry in exactly the shape furniture_profile.py writes; Patch(...) swaps one fragment to make a single bad entry.
FString Entry(const FString &Patch = FString(), const FString &With = FString())
{
    FString S = TEXT(R"({"versionHash":"@HASH@","category":"sofa","placement":"either","front":"+y","sizeMm":[1500.0,870.0,820.0],"hasLegs":false,)"
                     R"("colours":[{"lab":[48.2,3.1,-20.4],"hex":"#6a7f98","share":0.62,"metal":false},{"lab":[80.0,0.5,1.0],"hex":"#cfcfcb","share":0.38,"metal":true}],)"
                     R"("materials":["fabric","wood"],"tastes":[{"name":"scandinavian","confidence":0.8}],)"
                     R"("sources":{"category":"name","tastes":"ai","colours":"texture"},"user":{"note":"hand"}})");
    S = S.Replace(TEXT("@HASH@"), *Hash, ESearchCase::CaseSensitive);
    return Patch.IsEmpty() ? S : S.Replace(*Patch, *With, ESearchCase::CaseSensitive);
}
FString File(const TArray<TPair<FString, FString>> &Entries, const TCHAR *Schema = TEXT("1"))
{
    FString Body;
    for (const auto &E : Entries) Body += (Body.IsEmpty() ? TEXT("") : TEXT(",")) + FString::Printf(TEXT("\"%s\":%s"), *E.Key, *E.Value);
    return FString::Printf(TEXT("{\"schema\":%s,\"profiles\":{%s}}"), Schema, *Body);
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuFurnitureProfile, "Yohaku.Core.FurnitureProfile",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuFurnitureProfile::RunTest(const FString &)
{
    using namespace Yohaku;
    FString Error;
    TArray<FString> Rejected;

    // A valid entry reads back every field and is found by id + version hash only.
    FFurnitureProfiles Good;
    TestTrue(TEXT("Valid file parses"), Good.Parse(File({{TEXT("study-mv-a"), Entry()}}), Error, &Rejected));
    TestEqual(TEXT("One profile"), Good.Num(), 1);
    TestEqual(*FString::Printf(TEXT("Nothing rejected (%s)"), Rejected.Num() ? *Rejected[0] : TEXT("")), Rejected.Num(), 0);
    const FFurnitureProfile *P = Good.Find(TEXT("study-mv-a"), Hash);
    if (!TestNotNull(TEXT("Found by id and hash"), P)) return false;
    TestTrue(TEXT("Category / placement / front"), P->Category == EFurnitureCategory::Sofa && P->Placement == EFurniturePlacement::Either && P->bFrontPositiveY);
    TestTrue(TEXT("Size"), P->SizeMm.Equals(FVector(1500, 870, 820)) && !P->bHasLegs);
    // Every category name reads back as its own enum value (a name added without its enum shifted the later ones).
    {
        const TPair<const TCHAR *, EFurnitureCategory> Names[] = {
            {TEXT("tv_board"), EFurnitureCategory::TvBoard}, {TEXT("tv"), EFurnitureCategory::Tv}, {TEXT("open_shelf"), EFurnitureCategory::OpenShelf},
            {TEXT("cabinet"), EFurnitureCategory::Cabinet}, {TEXT("bed"), EFurnitureCategory::Bed}, {TEXT("appliance"), EFurnitureCategory::Appliance},
            {TEXT("other"), EFurnitureCategory::Other}};
        for (const auto &N : Names)
        {
            FFurnitureProfiles One;
            const FString Json = File({{TEXT("study-mv-a"), Entry(TEXT("\"category\":\"sofa\""), FString::Printf(TEXT("\"category\":\"%s\""), N.Key))}});
            const FFurnitureProfile *Q = One.Parse(Json, Error) ? One.Find(TEXT("study-mv-a"), Hash) : nullptr;
            TestTrue(*FString::Printf(TEXT("Category %s reads back"), N.Key), Q && Q->Category == N.Value && FurnitureCategoryName(Q->Category) == N.Key);
        }
    }
    TestTrue(TEXT("Colours"), P->Colours.Num() == 2 && P->Colours[0].Hex == TEXT("#6a7f98") && FMath::IsNearlyEqual(P->Colours[0].Share, 0.62) &&
                                  FMath::IsNearlyEqual(P->Colours[0].B, -20.4) && !P->Colours[0].bMetal && P->Colours[1].bMetal);
    TestTrue(TEXT("Materials and tastes"), P->Materials == TArray<FString>({TEXT("fabric"), TEXT("wood")}) && P->Tastes.Num() == 1 &&
                                               P->Tastes[0].Name == TEXT("scandinavian") && FMath::IsNearlyEqual(P->Tastes[0].Confidence, 0.8));
    TestTrue(TEXT("Sources and user"), P->CategorySource == TEXT("name") && P->TastesSource == TEXT("ai") && P->ColoursSource == TEXT("texture") &&
                                           P->User.IsValid() && P->User->GetStringField(TEXT("note")) == TEXT("hand"));
    TestTrue(TEXT("No user override and no rules version"), !P->bUserCategory && !P->bUserFront && P->RulesVersion == 0 && !Good.IsCurrent(TEXT("study-mv-a"), Hash));
    // 2026-12-13 review, item 4: the user's category and front win over the profiler's; the placement follows the user's category; an unknown
    // user value is ignored (the entry stays); the rules version says whether the profiler has to rebuild the entry.
    {
        struct FCase { const TCHAR *User; EFurnitureCategory Cat; EFurniturePlacement Place; bool bFront; bool bUserCat; bool bUserFront; };
        const FCase Cases[] = {
            {TEXT("{\"category\":\"armchair\"}"), EFurnitureCategory::Armchair, EFurniturePlacement::Either, true, true, false},
            {TEXT("{\"category\":\"cabinet\"}"), EFurnitureCategory::Cabinet, EFurniturePlacement::Wall, true, true, false},
            {TEXT("{\"category\":\"cabinet\",\"placement\":\"free\"}"), EFurnitureCategory::Cabinet, EFurniturePlacement::Free, true, true, false},
            {TEXT("{\"front\":\"-y\"}"), EFurnitureCategory::Sofa, EFurniturePlacement::Either, false, false, true},
            {TEXT("{\"category\":\"throne\",\"front\":\"left\"}"), EFurnitureCategory::Sofa, EFurniturePlacement::Either, true, false, false}};
        for (const FCase &K : Cases)
        {
            FFurnitureProfiles One;
            Rejected.Reset();
            const FString Json = File({{TEXT("study-mv-a"), Entry(TEXT("\"user\":{\"note\":\"hand\"}"), FString(TEXT("\"user\":")) + K.User)}});
            const FFurnitureProfile *Q = One.Parse(Json, Error, &Rejected) ? One.Find(TEXT("study-mv-a"), Hash) : nullptr;
            TestTrue(*FString::Printf(TEXT("User values %s"), K.User), Q && Rejected.Num() == 0 && Q->Category == K.Cat && Q->Placement == K.Place &&
                                                                         Q->bFrontPositiveY == K.bFront && Q->bUserCategory == K.bUserCat && Q->bUserFront == K.bUserFront &&
                                                                         (Q->CategorySource == TEXT("user")) == K.bUserCat);
        }
        FFurnitureProfiles Fresh;
        const FString Json = File({{TEXT("study-mv-a"), Entry(TEXT("\"hasLegs\":false,"), FString::Printf(TEXT("\"hasLegs\":false,\"rulesVersion\":%d,"), FurnitureProfileRulesVersion))}});
        TestTrue(TEXT("Rules version read and current"), Fresh.Parse(Json, Error) && Fresh.Find(TEXT("study-mv-a"), Hash) &&
                                                          Fresh.Find(TEXT("study-mv-a"), Hash)->RulesVersion == FurnitureProfileRulesVersion && Fresh.IsCurrent(TEXT("study-mv-a"), Hash));
        TestFalse(TEXT("Not current for another hash"), Fresh.IsCurrent(TEXT("study-mv-a"), Hash.Replace(TEXT("0123"), TEXT("ffff"))));
    }
    TestEqual(TEXT("Category name"), FurnitureCategoryName(P->Category), FString(TEXT("sofa")));
    TestNull(TEXT("A changed model (other hash) has no profile"), Good.Find(TEXT("study-mv-a"), Hash.Replace(TEXT("0123"), TEXT("ffff"))));
    TestNull(TEXT("Unknown id"), Good.Find(TEXT("study-mv-b"), Hash));

    // Each of these breaks one entry only; the valid neighbour must survive in every case.
    const TPair<FString, FString> Bad[] = {
        {TEXT("\"front\":\"+y\""), TEXT("\"front\":\"left\"")},                       // enum
        {TEXT("\"category\":\"sofa\""), TEXT("\"category\":\"throne\"")},             // enum
        {TEXT("\"sizeMm\":[1500.0,870.0,820.0]"), TEXT("\"sizeMm\":[1500.0,-1,820.0]")}, // range
        {TEXT("\"sizeMm\":[1500.0,870.0,820.0]"), TEXT("\"sizeMm\":[1500.0,870.0]")}, // length
        {TEXT("\"share\":0.62"), TEXT("\"share\":1.5")},                              // range
        {TEXT("[48.2,3.1,-20.4]"), TEXT("[148.2,3.1,-20.4]")},                        // L out of range
        {TEXT("#6a7f98"), TEXT("#6A7F9")},                                            // hex
        {TEXT("\"confidence\":0.8"), TEXT("\"confidence\":2")},                       // range
        {TEXT("\"hasLegs\":false"), TEXT("\"hasLegs\":0")},                           // type
        {TEXT("\"user\":{\"note\":\"hand\"}"), TEXT("\"user\":[]")},                // type
        {TEXT("\"hasLegs\":false,"), TEXT("\"hasLegs\":false,\"rulesVersion\":\"2\",")},     // rulesVersion type
        {TEXT("\"hasLegs\":false,"), TEXT("\"hasLegs\":false,\"rulesVersion\":1.5,")},       // rulesVersion not whole
        {TEXT("\"colours\":[{\"lab\":[48.2,3.1,-20.4],\"hex\":\"#6a7f98\",\"share\":0.62,\"metal\":false},{\"lab\":[80.0,0.5,1.0],\"hex\":\"#cfcfcb\",\"share\":0.38,\"metal\":true}]"),
         TEXT("\"colours\":[]")},                                                      // empty
        {TEXT("\"hasLegs\":false,"), TEXT("\"hasLegs\":false,\"surprise\":1,")},      // unknown key
        {TEXT("\"metal\":false}"), TEXT("\"metal\":false,\"glow\":1}")},             // unknown nested key
        {TEXT("\"tastes\":\"ai\""), TEXT("\"tastes\":\"magic\"")},                   // source enum
        {TEXT("\"materials\":[\"fabric\",\"wood\"]"), TEXT("\"materials\":[\"fabric\",\"fabric\"]")}, // duplicate
        {Hash, TEXT("xyz")},                                                            // versionHash
        {TEXT("\"colours\":\"texture\""), TEXT("\"colours\":\"texture\",\"materials\":\"guess\"")},               // materials source enum
        {TEXT("\"tastes\":[{"), TEXT("\"materialParts\":[{\"part\":\"x\",\"material\":\"wood\",\"text\":\"y\"}],\"tastes\":[{")}, // materialParts need the page source
        {TEXT("\"tastes\":[{"), TEXT("\"materialParts\":5,\"tastes\":[{")}};                                          // materialParts not an array

    for (const auto &B : Bad)
    {
        FFurnitureProfiles Mixed;
        Rejected.Reset();
        const FString Broken = Entry(B.Key, B.Value);
        TestTrue(TEXT("Broken entry is not the whole file's failure"), Mixed.Parse(File({{TEXT("bad"), Broken}, {TEXT("good"), Entry()}}), Error, &Rejected));
        TestEqual(*FString::Printf(TEXT("Only the good entry remains (%s)"), *B.Value), Mixed.Num(), 1);
        TestNotNull(TEXT("Good neighbour found"), Mixed.Find(TEXT("good"), Hash));
        TestTrue(TEXT("Bad one is reported"), Rejected.Num() == 1 && Rejected[0].StartsWith(TEXT("bad:")));
    }
    {
        // ADR-044 section 10: the page source, its lines, and the limits on them.
        const FString Page = Entry(TEXT("\"colours\":\"texture\""), TEXT("\"colours\":\"texture\",\"materials\":\"page\""))
                                 .Replace(TEXT("\"tastes\":[{"), TEXT("\"materialParts\":[{\"part\":\"張地\",\"material\":\"fabric\",\"text\":\"ポリエステル\"},{\"part\":\"\",\"material\":\"metal\",\"text\":\"アイアン\"}],\"tastes\":[{"));
        FFurnitureProfiles WithPage;
        Rejected.Reset();
        TestTrue(TEXT("Page materials parse"), WithPage.Parse(File({{TEXT("page"), Page}}), Error, &Rejected) && Rejected.Num() == 0 && WithPage.Num() == 1);
        const FFurnitureProfile *Q = WithPage.Find(TEXT("page"), Hash);
        if (TestNotNull(TEXT("Page entry found"), Q))
        {
            TestEqual(TEXT("Materials source"), Q->MaterialsSource, FString(TEXT("page")));
            TestTrue(TEXT("Material parts"), Q->MaterialParts.Num() == 2 && Q->MaterialParts[0].Part == TEXT("張地") && Q->MaterialParts[0].Material == TEXT("fabric") &&
                                                 Q->MaterialParts[0].Text == TEXT("ポリエステル") && Q->MaterialParts[1].Part.IsEmpty());
        }
        TestTrue(TEXT("Files without the new keys have empty source and parts"), Good.Find(TEXT("study-mv-a"), Hash)->MaterialsSource.IsEmpty() && Good.Find(TEXT("study-mv-a"), Hash)->MaterialParts.IsEmpty());
        for (const auto &B : TArray<TPair<FString, FString>>{
                 {TEXT("\"material\":\"fabric\""), TEXT("\"material\":\"cloth\"")},             // unknown material
                 {TEXT("\"text\":\"アイアン\""), TEXT("\"text\":\"アイアン\",\"extra\":1")},     // unknown key
                 {TEXT("\"text\":\"アイアン\""), TEXT("\"text\":5")},                              // type
                 {TEXT("\"materials\":\"page\""), TEXT("\"materials\":\"ai\"")}})               // parts with a source other than page
        {
            FFurnitureProfiles Bad2;
            Rejected.Reset();
            TestTrue(TEXT("Bad page entry rejected alone"), Bad2.Parse(File({{TEXT("bad"), Page.Replace(*B.Key, *B.Value)}, {TEXT("good"), Entry()}}), Error, &Rejected) &&
                                                               Bad2.Num() == 1 && Rejected.Num() == 1);
        }
        FString Many;
        for (int32 I = 0; I < 13; ++I) Many += FString(I ? TEXT(",") : TEXT("")) + TEXT("{\"part\":\"\",\"material\":\"wood\",\"text\":\"木\"}");
        FFurnitureProfiles TooMany;
        Rejected.Reset();
        TestTrue(TEXT("Thirteen parts are refused alone"), TooMany.Parse(File({{TEXT("many"), Entry(TEXT("\"colours\":\"texture\""), TEXT("\"colours\":\"texture\",\"materials\":\"page\""))
                                                                                          .Replace(TEXT("\"tastes\":[{"), *(TEXT("\"materialParts\":[") + Many + TEXT("],\"tastes\":[{")))}}), Error, &Rejected) &&
                                                         TooMany.Num() == 0 && Rejected.Num() == 1);
    }
    {
        FFurnitureProfiles NotObject;
        Rejected.Reset();
        TestTrue(TEXT("Non-object entry rejected alone"), NotObject.Parse(File({{TEXT("bad"), TEXT("5")}, {TEXT("good"), Entry()}}), Error, &Rejected) && NotObject.Num() == 1 && Rejected.Num() == 1);
    }

    // Whole-file problems: wrong schema, junk, extra top-level key.
    FFurnitureProfiles Whole;
    TestFalse(TEXT("Schema 2 is refused"), Whole.Parse(File({{TEXT("a"), Entry()}}, TEXT("2")), Error));
    TestEqual(TEXT("A refused file leaves nothing behind"), Whole.Num(), 0);
    TestFalse(TEXT("Junk is refused"), Whole.Parse(TEXT("{not json"), Error));
    TestFalse(TEXT("Extra top-level key is refused"), Whole.Parse(TEXT("{\"schema\":1,\"profiles\":{},\"x\":1}"), Error));
    TestTrue(TEXT("An empty table is valid"), Whole.Parse(File({}), Error) && Whole.Num() == 0);
    return true;
}
#endif
