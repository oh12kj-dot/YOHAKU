#include "RoomController.h"
#include "Camera/CameraActor.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "SceneProjection.h"
#include "WalkNavigation.h"

namespace
{
constexpr const TCHAR *SeatSettings = TEXT("Yohaku.Seating");

bool SeatFrontIsPositiveY(const FString &AssetId)
{
    // Photo models use the editor frame of shape_generation.py. Text recipes have the front at Y=0.
    return !AssetId.StartsWith(TEXT("text-"));
}

FSeatProfile EstimateSeat(const Yohaku::FAsset &Asset)
{
    // Both built-in PSF revisions have a cushion at Y=8.5cm, with the top at 41cm.
    if (Asset.Id.StartsWith(TEXT("study-psf-v"))) return {{0, 8.5, 41}, 0};

    const FString Name = Asset.Name + TEXT(" ") + Asset.ProductName;
    const bool IsStool = Name.Contains(TEXT("スツール")) || Name.Contains(TEXT("stool")) ||
                         Name.Contains(TEXT("オットマン")) || Name.Contains(TEXT("ottoman"));
    const double Front = SeatFrontIsPositiveY(Asset.Id) ? 1. : -1.;
    FSeatProfile Seat;
    Seat.OffsetCm = {0, IsStool ? 0. : Front * Asset.Size.Y * .012,
                     IsStool ? Asset.Size.Z * .09 : FMath::Min(45., Asset.Size.Z * .055)};
    for (int32 Index = 0; Index < Asset.TextParts.Num(); ++Index)
    {
        const FString &Role = Asset.TextParts[Index].Role;
        if ((Role.Equals(TEXT("seat"), ESearchCase::IgnoreCase) || Role.StartsWith(TEXT("seat:")) ||
             Role.StartsWith(TEXT("seat cushion")) || Role.StartsWith(TEXT("座面"))) &&
            Asset.Parts.IsValidIndex(Index))
        {
            const auto &Part = Asset.Parts[Index];
            Seat.OffsetCm = {Part.Center.X / 10, Part.Center.Y / 10, (Part.Center.Z + Part.Size.Z / 2) / 10};
            break;
        }
    }
    return Seat;
}

FSeatProfile SeatForModel(const Yohaku::FAsset &Asset)
{
    FVector4 Saved;
    if (GConfig && GConfig->GetVector4(SeatSettings, *Asset.Id, Saved, GGameUserSettingsIni) &&
        FMath::IsFinite(Saved.X) && FMath::IsFinite(Saved.Y) && FMath::IsFinite(Saved.Z) && FMath::IsFinite(Saved.W) &&
        FMath::Abs(Saved.X) <= Asset.Size.X / 20 && FMath::Abs(Saved.Y) <= Asset.Size.Y / 20 &&
        Saved.Z >= 0 && Saved.Z <= Asset.Size.Z / 10 && FMath::Abs(Saved.W) <= 180)
        return {{Saved.X, Saved.Y, Saved.Z}, Saved.W};

    const FString Name = Asset.Name + TEXT(" ") + Asset.ProductName;
    for (const TCHAR *Label : {TEXT("椅子"), TEXT("チェア"), TEXT("ソファ"), TEXT("スツール"), TEXT("ベンチ"),
                              TEXT("オットマン"), TEXT("chair"), TEXT("sofa"), TEXT("couch"),
                              TEXT("stool"), TEXT("bench"), TEXT("ottoman"), TEXT("loveseat"), TEXT("settee")})
        if (Name.Contains(Label)) return EstimateSeat(Asset);
    return {};
}

}

FSeatProfile ARoomController::SelectedSeatProfile() const
{
    const auto *Item = SelectedItem();
    const auto *Asset = Item ? Document.Get().Asset(Item->AssetId) : nullptr;
    return Asset ? SeatForModel(*Asset) : FSeatProfile{};
}

void ARoomController::SetSelectedSeatEnabled(bool Enabled)
{
    const auto *Item = SelectedItem();
    const auto *Asset = Item ? Document.Get().Asset(Item->AssetId) : nullptr;
    if (Asset) SetSelectedSeatProfile(Enabled ? EstimateSeat(*Asset) : FSeatProfile{});
}

void ARoomController::SetSelectedSeatProfile(const FSeatProfile &Profile)
{
    const auto *Item = SelectedItem();
    const auto *Asset = Item ? Document.Get().Asset(Item->AssetId) : nullptr;
    if (!Asset || !GConfig) return;
    const FVector P = Profile.OffsetCm;
    if (P.ContainsNaN() || FMath::Abs(P.X) > Asset->Size.X / 20 || FMath::Abs(P.Y) > Asset->Size.Y / 20 ||
        P.Z < 0 || P.Z > Asset->Size.Z / 10 || !FMath::IsFinite(Profile.FacingCorrection) ||
        FMath::Abs(Profile.FacingCorrection) > 180)
    {
        Notice = TEXT("座面の位置は家具の外寸内で指定してください");
        return;
    }
    const FString Saved = FVector4(P.X, P.Y, P.Z, Profile.FacingCorrection).ToString();
    GConfig->SetString(SeatSettings, *Asset->Id, *Saved, GGameUserSettingsIni);
    if (!FApp::IsUnattended()) GConfig->Flush(false, GGameUserSettingsIni);
}

void ARoomController::ResetSelectedSeatProfile()
{
    const auto *Item = SelectedItem();
    if (Item && GConfig)
    {
        GConfig->RemoveKey(SeatSettings, *Item->AssetId, GGameUserSettingsIni);
        if (!FApp::IsUnattended()) GConfig->Flush(false, GGameUserSettingsIni);
    }
}

AYFurnitureActor *ARoomController::FindWalkSeat(FSeatProfile &Profile) const
{
    const FVector From = ViewCamera->GetActorLocation();
    const FVector To = From + ViewCamera->GetActorForwardVector() * 200;
    FHitResult Hit;
    if (!GetWorld()->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility)) return nullptr;
    auto *Actor = Cast<AYFurnitureActor>(Hit.GetActor());
    if (!Actor || !Actor->InstanceId.IsValid() || Projection->Find(Actor->InstanceId) != Actor) return nullptr;
    const auto *Asset = Document.Get().Asset(Actor->AssetId);
    if (!Asset) return nullptr;
    Profile = SeatForModel(*Asset);
    return Profile.OffsetCm.Z > 0 ? Actor : nullptr;
}

bool ARoomController::HasSeatedEyeClearance(const FWalkSeat &Seat, double HeightCm) const
{
    const auto *Actor = Projection->Find(Seat.ItemId);
    if (!Actor) return false;
    const FVector Eye = Seat.EyeLocation(HeightCm);
    const FVector2D FloorMm(Eye.X * 10, Eye.Y * 10);
    constexpr double RadiusCm = 8;
    if (!Document.Get().Rooms.ContainsByPredicate([&](const auto &Room) {
            return Eye.Z + RadiusCm < Room.Height / 10 && Yohaku::PointInRoom(Room, FloorMm);
        })) return false;
    FCollisionQueryParams Query;
    Query.AddIgnoredActor(Actor);
    return !GetWorld()->OverlapBlockingTestByChannel(Eye, FQuat::Identity, ECC_Visibility,
                                                      FCollisionShape::MakeSphere(RadiusCm), Query);
}

FString ARoomController::WalkSeatHint() const
{
    if (!bWalking || bShowSettings || bHideInterface || bShowResearch || bShowBrowser || bGenerationFocus) return {};
    if (WalkSeatMotion.IsSet()) return {};
    if (WalkSeat.IsSet()) return TEXT("E  立つ");
    return bWalkSeatInView ? TEXT("E  座る") : FString();
}

void ARoomController::InteractWhileWalking()
{
    if (WalkSeatMotion.IsSet()) return;
    if (WalkSeat.IsSet())
    {
        const auto Closed = Projection->ClosedDoors();
        if (!Yohaku::CanWalk(Document.Get(), WalkPosition, PersonHeightCm * 10, &Closed))
        {
            Notice = TEXT("元の位置に立てません。Escで編集に戻れます");
            return;
        }
        const FVector From = ViewCamera->GetActorLocation();
        const FVector To(WalkPosition.X / 10, WalkPosition.Y / 10, PersonHeightCm * .93);
        const auto Facing = ViewCamera->GetActorRotation();
        FWalkSeatMotion Motion{From, FMath::FindDeltaAngleDegrees(WalkYaw, Facing.Yaw), Facing.Pitch - WalkPitch, 0., true, true};
        FCollisionQueryParams Query;
        if (const auto *SeatActor = Projection->Find(WalkSeat->ItemId)) Query.AddIgnoredActor(SeatActor);
        auto Clear = [&] {
            FVector Previous = From;
            for (int32 Step = 1; Step <= 12; ++Step)
            {
                const FVector Next = Motion.Position(To, Step / 12.);
                if (GetWorld()->SweepTestByChannel(Previous, Next, FQuat::Identity, ECC_Visibility,
                                                   FCollisionShape::MakeSphere(8), Query)) return false;
                Previous = Next;
            }
            return true;
        };
        if (!Clear())
        {
            Motion.bLean = false;
            if (!Clear())
            {
                Notice = TEXT("立ち上がる経路に壁や家具があります。Escで編集に戻れます");
                return;
            }
        }
        WalkSeat.Reset();
        WalkKeys.Reset();
        WalkSeatMotion = Motion;
        UpdateCamera();
        return;
    }
    FSeatProfile Profile;
    auto *Actor = FindWalkSeat(Profile);
    if (!Actor)
    {
        ToggleDoorAtCursor();
        return;
    }
    const FWalkSeat Seat{Actor->InstanceId, Actor->GetActorTransform().TransformPosition(Profile.OffsetCm)};
    if (!HasSeatedEyeClearance(Seat, PersonHeightCm))
    {
        Notice = TEXT("この座面では目線の位置が壁や家具に重なります");
        return;
    }
    const FVector From = ViewCamera->GetActorLocation();
    const FRotator FromRotation = ViewCamera->GetActorRotation();
    WalkSeat = Seat;
    WalkKeys.Reset();
    const double LocalFrontYaw = SeatFrontIsPositiveY(Actor->AssetId) ? 90. : -90.;
    WalkYaw = Actor->GetActorRotation().Yaw + LocalFrontYaw + Profile.FacingCorrection;
    WalkPitch = 0;
    // Keep the existing valid seat reachable if an obstacle lies between the two eye positions.
    FCollisionQueryParams Query;
    Query.AddIgnoredActor(Actor);
    if (!GetWorld()->SweepTestByChannel(From, Seat.EyeLocation(PersonHeightCm), FQuat::Identity, ECC_Visibility,
                                        FCollisionShape::MakeSphere(8), Query))
        WalkSeatMotion = FWalkSeatMotion{From, FMath::FindDeltaAngleDegrees(WalkYaw, FromRotation.Yaw), FromRotation.Pitch};
    UpdateCamera();
}
