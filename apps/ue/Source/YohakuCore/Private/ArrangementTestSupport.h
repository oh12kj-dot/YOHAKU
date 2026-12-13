#pragma once
#include "Arrangement.h"
#include "Misc/AutomationTest.h"
#include "Misc/SecureHash.h"
// Shared fixtures for the arrangement automation tests. ArrangementTests.cpp and
// ArrangementSelectTests.cpp previously carried near-verbatim copies of the model
// struct, Hash64/MakeAsset/ProfileJson, FFixture::Add and the door/window setup.
// Each test file keeps its own model table and room scatter; everything else is here.
#if WITH_DEV_AUTOMATION_TESTS
namespace Yohaku
{
namespace ArrangementTestSupport
{
inline const FString Hash64(const TCHAR *Seed)
{
    const FString Md5 = FMD5::HashAnsiString(Seed); // 32 lowercase hex digits
    return Md5 + Md5;
}
struct FTestModel
{
    const TCHAR *Id, *Category, *Placement, *Front;
    double W, D, H;
    const TCHAR *Hex;
    bool bLegs = false;
    const TCHAR *Taste = TEXT("");
    const TCHAR *Material = TEXT("wood");
};
inline FAsset MakeAsset(const FTestModel &M)
{
    FAsset A;
    A.Id = M.Id;
    A.Name = M.Id;
    A.ManifestHash = Hash64(M.Id);
    A.Size = FVector(M.W, M.D, M.H);
    A.Parts.Add({{0, 0, M.H / 2}, FVector(M.W, M.D, M.H)});
    return A;
}
// bDetailed=false: the plain profile (Lab 50,0,0) the planner tests were written
// against. bDetailed=true: per-hex Lab, real material and taste, as the selector
// tests need. Both files' previous outputs are reproduced exactly by their mode
// (the plain models carry Taste="" / Material="wood" / bLegs=false defaults).
inline FString ProfileJson(const TArray<FTestModel> &Models, bool bDetailed)
{
    FString Body;
    for (const FTestModel &M : Models)
    {
        const FString Hash = Hash64(M.Id).ToLower();
        FString Taste = FCString::Strlen(M.Taste) ? FString::Printf(TEXT("{\"name\":\"%s\",\"confidence\":0.8}"), M.Taste) : FString();
        // a rough Lab for the hex colours used here (the planner only compares them)
        const TCHAR *Lab = TEXT("50.0,0.0,0.0");
        if (bDetailed)
            Lab = FCString::Strcmp(M.Hex, TEXT("#6a7f98")) == 0 ? TEXT("52.0,-3.0,-18.0")
                  : FCString::Strcmp(M.Hex, TEXT("#8a6a4a")) == 0   ? TEXT("46.0,10.0,22.0")
                  : FCString::Strcmp(M.Hex, TEXT("#a68550")) == 0   ? TEXT("56.0,8.0,30.0")
                  : FCString::Strcmp(M.Hex, TEXT("#a09080")) == 0   ? TEXT("62.0,5.0,12.0")
                  : FCString::Strcmp(M.Hex, TEXT("#202020")) == 0   ? TEXT("10.0,0.0,0.0")
                                                                    : TEXT("85.0,0.0,0.0");
        Body += FString::Printf(TEXT("%s\"%s\":{\"versionHash\":\"%s\",\"category\":\"%s\",\"placement\":\"%s\",\"front\":\"%s\",\"sizeMm\":[%f,%f,%f],\"hasLegs\":%s,")
                                TEXT("\"colours\":[{\"lab\":[%s],\"hex\":\"%s\",\"share\":1.0,\"metal\":false}],\"materials\":[\"%s\"],\"tastes\":[%s],")
                                TEXT("\"sources\":{\"category\":\"name\",\"tastes\":\"none\",\"colours\":\"texture\"},\"user\":{}}"),
                                Body.IsEmpty() ? TEXT("") : TEXT(","), M.Id, *Hash, M.Category, M.Placement, M.Front, M.W, M.D, M.H,
                                M.bLegs ? TEXT("true") : TEXT("false"), Lab, M.Hex, M.Material, *Taste);
    }
    return TEXT("{\"schema\":1,\"profiles\":{") + Body + TEXT("}}");
}
struct FTestFixtureBase
{
    FDocument Doc;
    FFurnitureProfiles Profiles;
    FGuid Door, Window;
    FGuid AddModel(const FTestModel &M, double X, double Z, double Yaw, double Base = 0, bool bLock = false)
    {
        FEdit E;
        E.Type = EEditType::Add;
        E.Asset = MakeAsset(M);
        E.Item.Id = FGuid::NewGuid();
        E.Item.AssetId = E.Asset.Id;
        E.Item.X = X, E.Item.Z = Z, E.Item.Yaw = Yaw, E.Item.BaseHeight = Base;
        FString Error;
        check(Doc.Commit(E, Error));
        if (bLock)
        {
            FEdit L;
            L.Type = EEditType::TogglePositionLock;
            L.Target = E.Item.Id;
            check(Doc.Commit(L, Error));
        }
        return E.Item.Id;
    }
    void ParseProfiles(const TArray<FTestModel> &Models, bool bDetailed)
    {
        FString Error;
        check(Profiles.Parse(ProfileJson(Models, bDetailed), Error));
    }
    FGuid AddDoor()
    {
        FEdit D;
        D.Type = EEditType::Opening;
        D.Opening = DoorDefaults(EDoorType::Hinged);
        D.Opening.WallId = FGuid(0, 0, 0, 3); // the wall at Z = 0
        D.Opening.Offset = 500;
        FString Error;
        check(Doc.Commit(D, Error));
        Door = D.Opening.Id;
        return Door;
    }
    FGuid AddWindow()
    {
        FEdit W;
        W.Type = EEditType::Opening;
        W.Opening = WindowDefaults(EWindowType::Generic);
        W.Opening.WallId = FGuid(0, 0, 0, 2); // the wall at Z = 4000
        W.Opening.Offset = 1500, W.Opening.Width = 1800, W.Opening.Sill = 900, W.Opening.Height = 1200;
        FString Error;
        check(Doc.Commit(W, Error));
        Window = W.Opening.Id;
        return Window;
    }
};
} // namespace ArrangementTestSupport
} // namespace Yohaku
#endif
