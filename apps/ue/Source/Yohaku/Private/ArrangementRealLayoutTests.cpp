#include "Arrangement.h"
#include "LocalModels.h"
#include "TextModels.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
// Performance acceptance of ADR-044 section 11 (2-1): runs the planner on a copy of a real layout, for every room.
//   -YohakuArrangeLayout=<layout json>   (skipped without it, like the EvidenceManifest test)
//   -YohakuModelRoot=<folder> -YohakuTextModelRoot=<folder>   where the models of the layout resolve from (use COPIES: resolving
//        may write verification-cache.json next to the models); furniture-profiles.json is read from the model root
//   -YohakuArrangeSeed=<n> (default 1)   -YohakuArrangeReport=<file>  (JSON table of the run)
// The rule settings are the built-in defaults; the user's Preferences file is not read or written.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangeRealLayout, "Yohaku.Native.ArrangeRealLayout",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangeRealLayout::RunTest(const FString &)
{
    using namespace Yohaku;
    FString LayoutFile;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeLayout="), LayoutFile))
    {
        AddInfo(TEXT("Skipped: give -YohakuArrangeLayout=<layout json> (a copy of a real layout) and -YohakuModelRoot / -YohakuTextModelRoot (copies)"));
        return true;
    }
    int32 Seed = 1;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeSeed="), Seed);
    FString Json, Error;
    if (!TestTrue(TEXT("Layout file readable"), FFileHelper::LoadFileToString(Json, *LayoutFile))) return false;
    Yohaku::FScene Scene;
    const FAssetResolver Resolver = [](const FString &Id, const FString &Hash, FAsset &A, FString &E) {
        if (Id.StartsWith(TEXT("text-v2-"))) return FTextModels::Resolve(Id, Hash, A, E);
        if (Id.StartsWith(TEXT("text-")) || Id.StartsWith(TEXT("study-psf-"))) return BuiltinAsset(Id, Hash, A, E);
        return FLocalModels::Resolve(Id, Hash, A, E);
    };
    if (!TestTrue(*FString::Printf(TEXT("Layout decodes (%s)"), *Error), Decode(Json, Scene, Error, Resolver))) return false;
    FFurnitureProfiles Profiles;
    FString ProfileJson;
    TArray<FString> Rejected;
    const bool bProfiles = FFileHelper::LoadFileToString(ProfileJson, *(FLocalModels::Root() / TEXT("furniture-profiles.json"))) && Profiles.Parse(ProfileJson, Error, &Rejected);
    AddInfo(FString::Printf(TEXT("%d rooms, %d items, %d assets, profiles %s (%d), seed %d"), Scene.Rooms.Num(), Scene.Items.Num(), Scene.Assets.Num(), bProfiles ? TEXT("loaded") : TEXT("MISSING"), Profiles.Num(), Seed));

    FArrangementSettings Settings;
    FArrangeOptions Options;
    Options.Seed = static_cast<uint32>(Seed);
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRestarts="), Options.Restarts); // experiments only; 0 = automatic
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeIterations="), Options.Iterations);
    FString OnlyRoom;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRoom="), OnlyRoom);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FRoom &Room : Scene.Rooms)
    {
        if (!OnlyRoom.IsEmpty() && !Room.Id.ToString().StartsWith(OnlyRoom)) continue;
        int32 Items = 0;
        for (const FItem &I : Scene.Items) Items += I.RoomId == Room.Id;
        const double Start = FPlatformTime::Seconds();
        const FArrangeResult R = ArrangeRoom(Scene, Room.Id, bProfiles ? &Profiles : nullptr, Settings, Options);
        const double Seconds = FPlatformTime::Seconds() - Start;
        FString Totals;
        for (const FArrangePlan &P : R.Plans) Totals += FString::Printf(TEXT("%s%.1f"), Totals.IsEmpty() ? TEXT("") : TEXT(", "), P.Total);
        const FString Line = FString::Printf(TEXT("room '%s': %d items, %d movable (+%d fixed), %.2f s, %d evaluations, %d plans [%s], current %.1f (%s), %s | %s"),
                                             *Room.Name, Items, R.MovableItemIds.Num(), R.FixedItemCount, Seconds, R.Evaluations, R.Plans.Num(), *Totals,
                                             R.Current.Total, R.bCurrentValid ? TEXT("valid") : TEXT("violates section 3"), *R.Message, *R.Diagnostics);
        AddInfo(Line);
        TestTrue(*FString::Printf(TEXT("Room '%s' finishes within 5 seconds (%.2f s)"), *Room.Name, Seconds), Seconds <= 5.0);
        if (R.bOk && !R.Plans.IsEmpty())
        {
            for (int32 PlanIndex = 0; PlanIndex < R.Plans.Num(); ++PlanIndex)
            {
                const FArrangePlan &Plan = R.Plans[PlanIndex];
                FDocument Doc;
                FString Why;
                Doc.ApplyLoaded(Yohaku::FScene(Scene));
                TestTrue(*FString::Printf(TEXT("Room '%s' plan %d applies as one ArrangeFurniture edit (%s)"), *Room.Name, PlanIndex, *Why), Doc.Commit(ArrangementEdit(Plan), Why));
                TArray<FGuid> Moved;
                for (const FItem &I : Plan.Poses) Moved.Add(I.Id);
                for (const FItem &I : Plan.Poses) TestFalse(TEXT("A locked item is never in a plan"), Scene.Items.ContainsByPredicate([&](const FItem &S) { return S.Id == I.Id && S.bPositionLocked; }));
                for (const FWarning &W : Warnings(Doc.Get()))
                    if (Moved.Contains(W.First) || Moved.Contains(W.Second))
                        AddError(FString::Printf(TEXT("Room '%s' plan %d: %s"), *Room.Name, PlanIndex, *W.Message));
                double Sum = 0;
                for (const FRuleScore &S : Plan.Breakdown) Sum += S.Points;
                TestTrue(TEXT("Breakdown adds up to the total"), FMath::Abs(Sum - Plan.Total) < 1e-9);
            }
        }
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("room"), Room.Name);
        Row->SetNumberField(TEXT("items"), Items);
        Row->SetNumberField(TEXT("movable"), R.MovableItemIds.Num());
        Row->SetNumberField(TEXT("fixed"), R.FixedItemCount);
        Row->SetNumberField(TEXT("seconds"), Seconds);
        Row->SetNumberField(TEXT("evaluations"), R.Evaluations);
        Row->SetNumberField(TEXT("plans"), R.Plans.Num());
        Row->SetNumberField(TEXT("currentTotal"), R.Current.Total);
        Row->SetBoolField(TEXT("currentValid"), R.bCurrentValid);
        TArray<TSharedPtr<FJsonValue>> PlanTotals;
        for (const FArrangePlan &P : R.Plans) PlanTotals.Add(MakeShared<FJsonValueNumber>(P.Total));
        Row->SetArrayField(TEXT("planTotals"), PlanTotals);
        Row->SetStringField(TEXT("message"), R.Message);
        Row->SetStringField(TEXT("diagnostics"), R.Diagnostics);
        TArray<TSharedPtr<FJsonValue>> Notes;
        for (const FString &N : R.Notes) Notes.Add(MakeShared<FJsonValueString>(N));
        Row->SetArrayField(TEXT("notes"), Notes);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    FString ReportFile;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeReport="), ReportFile))
    {
        const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
        Root->SetNumberField(TEXT("seed"), Seed);
        Root->SetArrayField(TEXT("rooms"), Rows);
        FString Out;
        FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out));
        FFileHelper::SaveStringToFile(Out, *ReportFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    return true;
}
#endif
