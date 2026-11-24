#include "FurnitureSupport.h"
namespace Yohaku
{
namespace
{
FVector2D Local(FVector2D P, const FItem &I)
{
    const auto D = P - FVector2D(I.X, I.Z);
    const double C = FMath::Cos(I.Yaw), S = FMath::Sin(I.Yaw);
    return {C * D.X - S * D.Y, S * D.X + C * D.Y};
}
FVector2D World(FVector2D P, const FItem &I)
{
    const double C = FMath::Cos(I.Yaw), S = FMath::Sin(I.Yaw);
    return {I.X + C * P.X + S * P.Y, I.Z - S * P.X + C * P.Y};
}
}
bool FurnitureSupports(const FScene &S, const FItem &Support, const FItem &Upper, const FAsset &A)
{
    const auto *B = S.Asset(Support.AssetId);
    if (!B || Support.Id == Upper.Id || Support.RoomId != Upper.RoomId ||
        FMath::Abs(Support.BaseHeight + B->Size.Z - Upper.BaseHeight) > 1 || Upper.BaseHeight <= Support.BaseHeight) return false;
    // Use the bottom-contact parts, so the screen can overhang a cabinet while its stand fits.
    double Bottom = DBL_MAX;
    for (const auto &P : A.Parts) Bottom = FMath::Min(Bottom, P.Center.Z - P.Size.Z / 2);
    if (!FMath::IsFinite(Bottom)) return false;
    for (const auto &P : A.Parts)
        if (P.Center.Z - P.Size.Z / 2 <= Bottom + 1)
            for (double X : {-1., 1.}) for (double Y : {-1., 1.})
            {
                const auto V = Local(World({P.Center.X + X * P.Size.X / 2, P.Center.Y + Y * P.Size.Y / 2}, Upper), Support);
                if (FMath::Abs(V.X) > B->Size.X / 2 + 1 || FMath::Abs(V.Y) > B->Size.Y / 2 + 1) return false;
            }
    return true;
}
bool PreservesFurnitureSupport(const FScene &Before, const FScene &After, FString &Error)
{
    for (const auto &Upper : Before.Items)
    {
        if (Upper.BaseHeight <= 0) continue;
        const auto *OldAsset = Before.Asset(Upper.AssetId);
        const auto *NewUpper = After.Items.FindByPredicate([&](const auto &I) { return I.Id == Upper.Id; });
        // Explicitly moving/removing the upper item is allowed; unrelated edits must preserve contact.
        if (!OldAsset || !NewUpper || !(*NewUpper == Upper)) continue;
        bool SupportedBefore = false, SupportedAfter = false;
        for (const auto &I : Before.Items) SupportedBefore |= FurnitureSupports(Before, I, Upper, *OldAsset);
        if (!SupportedBefore) continue;
        for (const auto &I : After.Items) SupportedAfter |= FurnitureSupports(After, I, *NewUpper, *OldAsset);
        if (!SupportedAfter)
        { Error = TEXT("上に置いた家具を先に移動してください。台を動かす・削除する・交換する操作は適用していません。"); return false; }
    }
    return true;
}
bool PickFurnitureTop(const FScene &S, const FItem &Moving, FVector Origin, FVector Direction,
                      FVector2D &Position, double &Height, FString &Name)
{
    if (Origin.ContainsNaN() || Direction.ContainsNaN() || Direction.Z >= -.00001) return false;
    double Nearest = DBL_MAX;
    for (const auto &I : S.Items)
    {
        if (I.Id == Moving.Id || I.RoomId != Moving.RoomId) continue;
        const auto *A = S.Asset(I.AssetId);
        if (!A) continue;
        const double Top = I.BaseHeight + A->Size.Z, T = (Top - Origin.Z) / Direction.Z;
        if (T <= 0 || T >= Nearest) continue;
        const auto Hit = Origin + Direction * T;
        const auto P = Local({Hit.X, Hit.Y}, I);
        if (FMath::Abs(P.X) <= A->Size.X / 2 && FMath::Abs(P.Y) <= A->Size.Y / 2)
        { Position = {Hit.X, Hit.Y}; Height = Top; Name = A->Name; Nearest = T; }
    }
    return Nearest < DBL_MAX;
}
}
