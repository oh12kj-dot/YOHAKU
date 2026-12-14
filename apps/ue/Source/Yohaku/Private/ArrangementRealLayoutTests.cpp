#include "Arrangement.h"
#include "ArrangementStyle.h"
#include "LocalModels.h"
#include "TextModels.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
using namespace Yohaku;
// -YohakuArrangeDump=<folder>: for the independent checker (tools/check_arrangement.py) and the top-down pictures, the room, its openings and, for the
// present layout and for every plan applied to a copy, the furniture of the room with its kind, size and pose. ADR-046: also what the look of a layout
// is measured from (the colours and tastes of the furniture, the floor and wall colours) and the planner's own values (engine, layout type, M1..M11,
// S, C, J, the rules), which tools/style_metrics.py --check recomputes.
TSharedRef<FJsonObject> DumpState(const Yohaku::FScene &S, const FRoom &Room, const FFurnitureProfiles *Profiles, const FString &Name, double Total)
{
    const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("name"), Name);
    O->SetNumberField(TEXT("total"), Total);
    TArray<TSharedPtr<FJsonValue>> Items;
    for (const FItem &I : S.Items)
    {
        if (I.RoomId != Room.Id) continue;
        const FAsset *A = S.Asset(I.AssetId);
        if (!A) continue;
        const FFurnitureProfile *P = Profiles ? Profiles->Find(A->Id, A->ManifestHash) : nullptr;
        const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("id"), I.Id.ToString());
        J->SetStringField(TEXT("name"), A->Name.IsEmpty() ? A->Id : A->Name);
        J->SetStringField(TEXT("asset"), A->Id);
        J->SetStringField(TEXT("cat"), P ? FurnitureCategoryName(P->Category) : FString(TEXT("other")));
        J->SetBoolField(TEXT("locked"), I.bPositionLocked);
        J->SetNumberField(TEXT("x"), I.X), J->SetNumberField(TEXT("z"), I.Z), J->SetNumberField(TEXT("yaw"), I.Yaw);
        J->SetNumberField(TEXT("sx"), A->Size.X), J->SetNumberField(TEXT("sy"), A->Size.Y), J->SetNumberField(TEXT("sz"), A->Size.Z);
        J->SetNumberField(TEXT("base"), I.BaseHeight);
        J->SetBoolField(TEXT("frontPositiveY"), P ? P->bFrontPositiveY : !I.AssetId.StartsWith(TEXT("text-")));
        TArray<TSharedPtr<FJsonValue>> Labs;
        const TSharedRef<FJsonObject> Tastes = MakeShared<FJsonObject>();
        if (P)
        {
            for (const FFurnitureColour &C : P->Colours)
                Labs.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(C.L), MakeShared<FJsonValueNumber>(C.A),
                                                                                    MakeShared<FJsonValueNumber>(C.B), MakeShared<FJsonValueNumber>(C.Share)}));
            for (const FFurnitureTaste &T : P->Tastes) Tastes->SetNumberField(T.Name, T.Confidence);
        }
        J->SetArrayField(TEXT("lab"), Labs);
        J->SetObjectField(TEXT("tastes"), Tastes);
        Items.Add(MakeShared<FJsonValueObject>(J));
    }
    O->SetArrayField(TEXT("items"), Items);
    TArray<TSharedPtr<FJsonValue>> Lights;
    for (const FLight &L : S.Lights)
        if (L.RoomId == Room.Id && !L.bSwitch)
        {
            const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
            J->SetNumberField(TEXT("x"), L.X), J->SetNumberField(TEXT("z"), L.Z), J->SetBoolField(TEXT("pendant"), L.bPendant), J->SetBoolField(TEXT("ceiling"), L.bCeiling);
            Lights.Add(MakeShared<FJsonValueObject>(J));
        }
    O->SetArrayField(TEXT("lights"), Lights);
    return O;
}
// ADR-046: what the planner made of a plan (or of the present layout): the engine, the layout type, the look and the rules it was judged with
void DumpLook(const TSharedRef<FJsonObject> &St, const FArrangePlan &P)
{
    const auto RuleState = [](ERuleState X) {
        switch (X)
        {
        case ERuleState::Scored: return TEXT("scored");
        case ERuleState::Unchanged: return TEXT("unchanged");
        case ERuleState::NoTarget: return TEXT("notarget");
        default: return TEXT("off");
        }
    };
    St->SetStringField(TEXT("engine"), P.Engine);
    St->SetStringField(TEXT("layout"), P.Layout);
    St->SetStringField(TEXT("layoutName"), P.LayoutName);
    St->SetStringField(TEXT("reason"), P.Reason);
    TArray<TSharedPtr<FJsonValue>> Rules;
    for (const FRuleScore &R : P.Breakdown)
    {
        const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("key"), R.Key);
        J->SetStringField(TEXT("state"), RuleState(R.State));
        J->SetNumberField(TEXT("raw"), R.Raw);
        J->SetNumberField(TEXT("weight"), R.Weight);
        J->SetNumberField(TEXT("points"), R.Points);
        Rules.Add(MakeShared<FJsonValueObject>(J));
    }
    St->SetArrayField(TEXT("rules"), Rules);
    if (P.Style < 0) return; // not judged (the classic engine of the "今ある家具" mode)
    St->SetStringField(TEXT("target"), P.StyleTarget);
    St->SetNumberField(TEXT("style"), P.Style);
    St->SetNumberField(TEXT("comfort"), P.Comfort);
    St->SetNumberField(TEXT("rank"), P.Rank);
    TArray<TSharedPtr<FJsonValue>> Metrics;
    for (const double M : P.Metrics)
    {
        if (M < 0) Metrics.Add(MakeShared<FJsonValueNull>()); // not measured (no rug, no window ...)
        else Metrics.Add(MakeShared<FJsonValueNumber>(M));
    }
    St->SetArrayField(TEXT("metrics"), Metrics);
}
TSharedRef<FJsonObject> DumpRoom(const Yohaku::FScene &S, const FRoom &Room, const FFurnitureProfiles *Profiles)
{
    const TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
    O->SetStringField(TEXT("id"), Room.Id.ToString());
    O->SetStringField(TEXT("name"), Room.Name);
    O->SetNumberField(TEXT("height"), Room.Height);
    TArray<TSharedPtr<FJsonValue>> Poly, Built;
    for (const FVector2D &P : Room.Polygon) Poly.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(P.X), MakeShared<FJsonValueNumber>(P.Y)}));
    for (int32 I = 0; I < Room.Polygon.Num(); ++I) Built.Add(MakeShared<FJsonValueBoolean>(Room.Walls.IsValidIndex(I) && Room.Walls[I].bBuilt));
    O->SetArrayField(TEXT("polygon"), Poly);
    O->SetArrayField(TEXT("built"), Built);
    TArray<TSharedPtr<FJsonValue>> Doors, Windows;
    const TArray<FWallSegment> Ws = Walls(S);
    for (const FOpening &Op : S.Openings)
    {
        const FWallSegment *Primary = Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == Op.WallId; });
        if (!Primary) continue;
        const FWallSegment *Mine = Primary->RoomId == Room.Id ? Primary : Ws.FindByPredicate([&](const FWallSegment &W) { return W.Id == Op.OtherWallId && W.RoomId == Room.Id; });
        double Offset = 0;
        if (!Mine || !OpeningOnWall(S, Op, *Mine, Offset)) continue;
        const FVector2D Tm = (Mine->B - Mine->A).GetSafeNormal();
        FVector2D Nm(-Tm.Y, Tm.X);
        if (!PointInRoom(Room, (Mine->A + Mine->B) / 2 + Nm * 15, false)) Nm = -Nm;
        const FVector2D C = Mine->A + Tm * (Offset + Op.Width / 2);
        const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetNumberField(TEXT("x"), C.X), J->SetNumberField(TEXT("z"), C.Y), J->SetNumberField(TEXT("nx"), Nm.X), J->SetNumberField(TEXT("nz"), Nm.Y);
        J->SetNumberField(TEXT("tx"), Tm.X), J->SetNumberField(TEXT("tz"), Tm.Y), J->SetNumberField(TEXT("w"), Op.Width);
        if (Op.Kind == Yohaku::EOpeningKind::Window)
        {
            J->SetBoolField(TEXT("exit"), Op.WindowType == Yohaku::EWindowType::SlidingFullHeight || (Op.Sill <= 100 && Op.Height >= 1800));
            Windows.Add(MakeShared<FJsonValueObject>(J));
        }
        else
        {
            const FVector2D T = (Primary->B - Primary->A).GetSafeNormal(), Np = FVector2D(-T.Y, T.X) * (Op.SwingInward ? 1. : -1.);
            const FVector2D Hinge = Primary->A + T * (Op.Offset + (Op.HingeAtEnd ? Op.Width : 0));
            J->SetBoolField(TEXT("openable"), IsOpenableDoor(Op));
            J->SetBoolField(TEXT("sliding"), Op.DoorType == Yohaku::EDoorType::Sliding);
            J->SetBoolField(TEXT("pair"), Op.DoorType == Yohaku::EDoorType::Closet);
            J->SetBoolField(TEXT("hingeAtEnd"), Op.HingeAtEnd);
            J->SetNumberField(TEXT("swx"), Np.X), J->SetNumberField(TEXT("swz"), Np.Y);
            J->SetNumberField(TEXT("hx"), Hinge.X), J->SetNumberField(TEXT("hz"), Hinge.Y);
            J->SetNumberField(TEXT("ptx"), T.X), J->SetNumberField(TEXT("ptz"), T.Y);
            J->SetNumberField(TEXT("offset"), Op.Offset);
            Doors.Add(MakeShared<FJsonValueObject>(J));
        }
    }
    O->SetArrayField(TEXT("doors"), Doors);
    O->SetArrayField(TEXT("windows"), Windows);
    // ADR-046: the floor and wall colours the look is measured against, exactly as the planner reads them
    const FStyleScene Look = MakeStyleScene(S, Room, Profiles);
    if (Look.bFloorLab)
        O->SetArrayField(TEXT("floorLab"), TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(Look.FloorLab.X), MakeShared<FJsonValueNumber>(Look.FloorLab.Y),
                                                                          MakeShared<FJsonValueNumber>(Look.FloorLab.Z)});
    O->SetBoolField(TEXT("floorWood"), Look.bFloorWood);
    TArray<TSharedPtr<FJsonValue>> WallColours;
    for (const FVector4 &W : Look.Walls)
        WallColours.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(W.X), MakeShared<FJsonValueNumber>(W.Y),
                                                                                   MakeShared<FJsonValueNumber>(W.Z), MakeShared<FJsonValueNumber>(W.W)}));
    O->SetArrayField(TEXT("walls"), WallColours);
    return O;
}
void DumpResult(const Yohaku::FScene &Scene, const FRoom &Room, const FFurnitureProfiles *Profiles, const FArrangeResult &R, const TCHAR *Mode, double Seconds)
{
    FString Dir;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeDump="), Dir)) return;
    TArray<TSharedPtr<FJsonValue>> States;
    const TSharedRef<FJsonObject> Current = DumpState(Scene, Room, Profiles, TEXT("current"), R.Current.Total);
    DumpLook(Current, R.Current);
    States.Add(MakeShared<FJsonValueObject>(Current));
    for (int32 PlanIndex = 0; PlanIndex < R.Plans.Num(); ++PlanIndex)
    {
        FDocument Doc;
        FString Why;
        Doc.ApplyLoaded(Yohaku::FScene(Scene));
        if (Doc.Commit(ArrangementEdit(R.Plans[PlanIndex]), Why))
        {
            TSharedRef<FJsonObject> St = DumpState(Doc.Get(), Room, Profiles, FString::Printf(TEXT("plan%d"), PlanIndex + 1), R.Plans[PlanIndex].Total);
            St->SetStringField(TEXT("type"), R.Plans[PlanIndex].TypeName);
            TArray<TSharedPtr<FJsonValue>> Rm;
            for (const FRemovedItem &X : R.Plans[PlanIndex].Removed) Rm.Add(MakeShared<FJsonValueString>(X.Name + TEXT(" : ") + X.Reason));
            St->SetArrayField(TEXT("removed"), Rm);
            TArray<TSharedPtr<FJsonValue>> Rx; // 2026-12-13: the conditions a small-room plan relaxed (empty: the ADR's)
            for (const FString &X : R.Plans[PlanIndex].Relaxed) Rx.Add(MakeShared<FJsonValueString>(X));
            St->SetArrayField(TEXT("relaxed"), Rx);
            DumpLook(St, R.Plans[PlanIndex]);
            States.Add(MakeShared<FJsonValueObject>(St));
        }
    }
    const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("mode"), Mode);
    Root->SetObjectField(TEXT("room"), DumpRoom(Scene, Room, Profiles));
    Root->SetNumberField(TEXT("seconds"), Seconds);
    Root->SetArrayField(TEXT("states"), States);
    FString Out;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Out));
    FFileHelper::SaveStringToFile(Out, *(Dir / (FString(Mode) + TEXT("-") + Room.Id.ToString().Left(8) + TEXT(".json"))), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
} // namespace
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
    const bool bRead = FFileHelper::LoadFileToString(ProfileJson, *(FLocalModels::Root() / TEXT("furniture-profiles.json"))) && Profiles.Parse(ProfileJson, Error, &Rejected);
    AddBuiltinFurnitureProfiles(Profiles); // ADR-046 section 6: the built-in sofa, as in the application
    const bool bProfiles = bRead || Profiles.Num() > 0;
    AddInfo(FString::Printf(TEXT("%d rooms, %d items, %d assets, profiles %s (%d), seed %d"), Scene.Rooms.Num(), Scene.Items.Num(), Scene.Assets.Num(), bRead ? TEXT("loaded") : TEXT("MISSING"), Profiles.Num(), Seed));

    // EXPERIMENTS on the copy: -YohakuArrangeSofa=<W>x<D> resizes every sofa (mm, the height stays); -YohakuArrangePoses=<json file> sets item poses by hand:
    // [{"asset":"<part of the model name>","nth":0,"x":..,"z":..,"yaw":..}, ...] (nth counts the items of that name in layout order)
    {
        FString SofaSize;
        if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeSofa="), SofaSize))
        {
            FString W, D;
            if (SofaSize.Split(TEXT("x"), &W, &D))
                for (FAsset &A : Scene.Assets)
                {
                    const FFurnitureProfile *P = bProfiles ? Profiles.Find(A.Id, A.ManifestHash) : nullptr;
                    if (P && P->Category == EFurnitureCategory::Sofa)
                    {
                        const double Kx = FCString::Atod(*W) / FMath::Max(1.0, A.Size.X), Ky = FCString::Atod(*D) / FMath::Max(1.0, A.Size.Y);
                        for (FCollisionBox &Part : A.Parts) Part.Center.X *= Kx, Part.Size.X *= Kx, Part.Center.Y *= Ky, Part.Size.Y *= Ky; // the collision parts follow the footprint
                        A.Size.X = FCString::Atod(*W), A.Size.Y = FCString::Atod(*D);
                    }
                }
        }
        FString PoseFile, PoseJson;
        if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangePoses="), PoseFile) && FFileHelper::LoadFileToString(PoseJson, *PoseFile))
        {
            TArray<TSharedPtr<FJsonValue>> List;
            const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(PoseJson);
            if (FJsonSerializer::Deserialize(Reader, List))
                for (const TSharedPtr<FJsonValue> &V : List)
                {
                    const TSharedPtr<FJsonObject> O = V->AsObject();
                    if (!O.IsValid()) continue;
                    const FString Key = O->GetStringField(TEXT("asset"));
                    int32 Nth = static_cast<int32>(O->HasField(TEXT("nth")) ? O->GetNumberField(TEXT("nth")) : 0);
                    for (FItem &I : Scene.Items)
                    {
                        const FAsset *A = Scene.Asset(I.AssetId);
                        if (!A || !(A->Name.Contains(Key) || A->Id.Contains(Key))) continue;
                        if (Nth-- > 0) continue;
                        I.X = O->GetNumberField(TEXT("x")), I.Z = O->GetNumberField(TEXT("z")), I.Yaw = O->GetNumberField(TEXT("yaw"));
                        break;
                    }
                }
        }
    }
    FArrangementSettings Settings;
    FArrangeOptions Options;
    Options.Seed = static_cast<uint32>(Seed);
    // ADR-046: -YohakuArrangeEngine=classic runs the search of ADR-044 alone (default: composed, as the application)
    FString EngineName;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeEngine="), EngineName);
    Options.Engine = EngineName == TEXT("classic") ? EArrangeEngine::Classic : EArrangeEngine::Composed;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRestarts="), Options.Restarts); // experiments only; 0 = automatic
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeIterations="), Options.Iterations);
    FString OnlyRoom;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRoom="), OnlyRoom);
    // ADR-044 section 16.3: as in the application, "今ある家具" may take out a piece whose role another has (-YohakuArrangeNoRemove: not)
    Options.bRemoveDuplicates = !FParse::Param(FCommandLine::Get(), TEXT("YohakuArrangeNoRemove"));
    // 2026-12-13: -YohakuArrangeRelaxSmall turns on the small-room fallback the application uses in this mode (off here so the dumps keep the ADR's conditions,
    // which tools/check_arrangement.py checks; a relaxed plan says so in its "relaxed" lines of the report)
    Options.bRelaxSmallRooms = FParse::Param(FCommandLine::Get(), TEXT("YohakuArrangeRelaxSmall"));
    // EXPERIMENTS: -YohakuArrangeRelax=<walk|storage|tvboard|seat|appliance|chairback|bedside|deskfront|chairwall|chairtable|tip|view|tuck|extrareach|all> scales one condition
    // (distances halved, the others switched off); -YohakuArrangeSweep=<n> runs seeds Seed..Seed+n-1 and only prints one line per seed
    FString RelaxName;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRelax="), RelaxName);
    {
        FArrangeRelax &X = Options.Relax;
        const bool bAll = RelaxName == TEXT("all");
        if (bAll || RelaxName == TEXT("walk")) X.Walk = 0.7; // 450 -> 315mm (the existing Passage() refuses narrower paths)
        if (bAll || RelaxName == TEXT("storage")) X.Storage = 0.5;
        if (bAll || RelaxName == TEXT("tvboard")) X.TvBoard = 0.5;
        if (bAll || RelaxName == TEXT("seat")) X.Seat = 0.5;
        if (bAll || RelaxName == TEXT("appliance")) X.Appliance = 0.5;
        if (bAll || RelaxName == TEXT("chairback")) X.ChairBack = 0.5;
        if (bAll || RelaxName == TEXT("bedside")) X.BedSide = 0.5;
        if (bAll || RelaxName == TEXT("deskfront")) X.DeskFront = 0.5;
        if (bAll || RelaxName == TEXT("chairwall")) X.ChairWall = 0.5;
        if (bAll || RelaxName == TEXT("chairtable")) X.bNoChairNeedsTable = true;
        if (bAll || RelaxName == TEXT("tip")) X.bNoTip = true;
        if (bAll || RelaxName == TEXT("view")) X.bNoView = true;
        if (bAll || RelaxName == TEXT("tuck")) X.bNoTuckHeight = true;
        if (bAll || RelaxName == TEXT("extrareach")) X.bNoExtraReach = true;
    }
    int32 Sweep = 0;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeSweep="), Sweep);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FRoom &Room : Scene.Rooms)
    {
        if (!OnlyRoom.IsEmpty() && !Room.Id.ToString().StartsWith(OnlyRoom)) continue;
        if (Sweep > 0)
        {
            for (int32 K = 0; K < Sweep; ++K)
            {
                FArrangeOptions O = Options;
                O.Seed = static_cast<uint32>(Seed + K);
                const double T0 = FPlatformTime::Seconds();
                const FArrangeResult R = ArrangeRoom(Scene, Room.Id, bProfiles ? &Profiles : nullptr, Settings, O);
                int32 Taking = 0;
                FString Gone;
                for (const FArrangePlan &P : R.Plans) { Taking += !P.RemovedItemIds.IsEmpty(); for (const FRemovedItem &X : P.Removed) Gone += X.Name.Left(8) + TEXT(","); }
                AddInfo(FString::Printf(TEXT("SWEEP relax=%s room=%s seed=%d plans=%d withRemoval=%d seconds=%.2f removed=%s"), *RelaxName, *Room.Id.ToString().Left(8), Seed + K, R.Plans.Num(), Taking, FPlatformTime::Seconds() - T0, *Gone));
            }
            continue;
        }
        int32 Items = 0;
        for (const FItem &I : Scene.Items) Items += I.RoomId == Room.Id;
        const double Start = FPlatformTime::Seconds();
        const FArrangeResult R = ArrangeRoom(Scene, Room.Id, bProfiles ? &Profiles : nullptr, Settings, Options);
        const double Seconds = FPlatformTime::Seconds() - Start;
        FString Totals;
        for (const FArrangePlan &P : R.Plans) // ADR-046: with the layout type of the plan (the classic plans of the "今ある家具" mode have one too)
            Totals += FString::Printf(TEXT("%s%.1f%s%s"), Totals.IsEmpty() ? TEXT("") : TEXT(", "), P.Total, P.Layout.IsEmpty() ? TEXT("") : TEXT(" "), *P.Layout);
        for (const FArrangePlan &P : R.Plans) for (const FRemovedItem &X : P.Removed) Totals += TEXT(" -") + X.Name.Left(10);
        const FString Line = FString::Printf(TEXT("room '%s': %d items, %d movable (+%d fixed), %.2f s, %d evaluations, %d plans [%s], current %.1f (%s), %s | %s"),
                                             *Room.Name, Items, R.MovableItemIds.Num(), R.FixedItemCount, Seconds, R.Evaluations, R.Plans.Num(), *Totals,
                                             R.Current.Total, R.bCurrentValid ? TEXT("valid") : TEXT("violates section 3"), *R.Message, *R.Diagnostics);
        AddInfo(Line);
        for (const FString &N : R.Notes) AddInfo(TEXT("   note: ") + N);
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
        DumpResult(Scene, Room, bProfiles ? &Profiles : nullptr, R, TEXT("existing"), Seconds);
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
        TArray<TSharedPtr<FJsonValue>> PlanEngines, PlanLayouts, PlanRanks;
        for (const FArrangePlan &P : R.Plans)
        {
            PlanEngines.Add(MakeShared<FJsonValueString>(P.Engine));
            PlanLayouts.Add(MakeShared<FJsonValueString>(P.Layout));
            PlanRanks.Add(MakeShared<FJsonValueNumber>(P.Rank));
        }
        Row->SetArrayField(TEXT("planEngines"), PlanEngines);
        Row->SetArrayField(TEXT("planLayouts"), PlanLayouts);
        Row->SetArrayField(TEXT("planRanks"), PlanRanks);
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

// ADR-044 section 13: the "家具も選ぶ" mode on a copy of a real layout, for every room. Same arguments as above; the library is what the model roots
// hold (FLocalModels::List and FTextModels::List of the copies). Reports the time per room (must be 10 seconds or less) and what each plan adds
// and takes out.   -YohakuArrangeUse=living|bedroom|work|dining  (default: guessed)   -YohakuArrangeReport=<file>
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FYohakuArrangeRealLayoutSelect, "Yohaku.Native.ArrangeRealLayoutSelect",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FYohakuArrangeRealLayoutSelect::RunTest(const FString &)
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
    const bool bRead = FFileHelper::LoadFileToString(ProfileJson, *(FLocalModels::Root() / TEXT("furniture-profiles.json"))) && Profiles.Parse(ProfileJson, Error);
    AddBuiltinFurnitureProfiles(Profiles); // ADR-046 section 6: the built-in sofa, as in the application
    const bool bProfiles = bRead || Profiles.Num() > 0;
    TArray<FAsset> Library = FLocalModels::List(false);
    Library.Append(FTextModels::List());
    // ADR-046 section 6, as ARoomController::ArrangeLibraryModels: the built-in sofa (revision 4) and the models the layout uses are candidates too
    const auto Missing = [&](const FString &Id) { return !Library.ContainsByPredicate([&](const FAsset &A) { return A.Id == Id; }); };
    for (const FString &Id : {FString(TEXT("study-psf-v4-brown")), FString(TEXT("study-psf-v4-blue-gray"))})
    {
        FAsset Builtin;
        FString BuiltinError;
        if (Missing(Id) && BuiltinAsset(Id, TEXT("builtin-v4"), Builtin, BuiltinError)) Library.Add(Builtin);
    }
    for (const FAsset &Used : Scene.Assets)
        if (Scene.UsesAsset(Used.Id) && Missing(Used.Id)) Library.Add(Used);
    AddInfo(FString::Printf(TEXT("%d rooms, %d items, %d library models, profiles %s (%d), seed %d"), Scene.Rooms.Num(), Scene.Items.Num(), Library.Num(), bRead ? TEXT("loaded") : TEXT("MISSING"), Profiles.Num(), Seed));
    FString EngineName; // ADR-046: -YohakuArrangeEngine=classic (default: composed, as the application)
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeEngine="), EngineName);
    FArrangementSettings Settings;
    FString OnlyRoom, UseText;
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeRoom="), OnlyRoom);
    FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeUse="), UseText);
    TArray<FString> Lines;
    for (const FRoom &Room : Scene.Rooms)
    {
        if (!OnlyRoom.IsEmpty() && !Room.Id.ToString().StartsWith(OnlyRoom)) continue;
        int32 Items = 0;
        for (const FItem &I : Scene.Items) Items += I.RoomId == Room.Id;
        if (Items == 0) continue;
        FSelectOptions Options;
        Options.Arrange.Seed = static_cast<uint32>(Seed);
        Options.Arrange.Engine = EngineName == TEXT("classic") ? EArrangeEngine::Classic : EArrangeEngine::Composed;
        Options.Library = Library;
        if (!UseText.IsEmpty())
        {
            Options.bUseGiven = true;
            Options.Use = UseText == TEXT("bedroom") ? ERoomUse::Bedroom : UseText == TEXT("work") ? ERoomUse::Work : UseText == TEXT("dining") ? ERoomUse::Dining : ERoomUse::Living;
        }
        const double Start = FPlatformTime::Seconds();
        const FArrangeResult R = SelectAndArrange(Scene, Room.Id, bProfiles ? &Profiles : nullptr, Settings, Options);
        const double Seconds = FPlatformTime::Seconds() - Start;
        Lines.Add(FString::Printf(TEXT("room '%s' (%s): %d items, %.2f s, %d plans, current %.1f | %s | %s"), *Room.Name, *Room.Id.ToString().Left(8), Items, Seconds, R.Plans.Num(), R.Current.Total, *R.Message, *R.Diagnostics));
        AddInfo(Lines.Last());
        TestTrue(*FString::Printf(TEXT("Room '%s' finishes within 10 seconds (%.2f s)"), *Room.Name, Seconds), Seconds <= 10.0);
        DumpResult(Scene, Room, bProfiles ? &Profiles : nullptr, R, TEXT("select"), Seconds);
        for (const FString &N : R.SlotNotes) Lines.Add(TEXT("   slot note: ") + N);
        for (int32 PlanIndex = 0; PlanIndex < R.Plans.Num(); ++PlanIndex)
        {
            const FArrangePlan &Plan = R.Plans[PlanIndex];
            FString Line = FString::Printf(TEXT("   plan %d [%s] %.1f pts, moved %d, +%d -%d, lights %d+%d, %s %s S %.3f C %.3f J %.3f"), PlanIndex + 1, *Plan.TypeName, Plan.Total, Plan.Poses.Num(),
                                           Plan.AddedItems.Num(), Plan.Removed.Num(), Plan.ChangedLights.Num(), Plan.AddedLights.Num(), *Plan.Engine, *Plan.Layout, Plan.Style, Plan.Comfort, Plan.Rank);
            for (const FString &Name : Plan.AddedNames) Line += TEXT(" +") + Name;
            Lines.Add(Line);
            for (const FRemovedItem &Removed : Plan.Removed) Lines.Add(TEXT("      - ") + Removed.Name + TEXT(" : ") + Removed.Reason);
            FDocument Doc;
            FString Why;
            Doc.ApplyLoaded(Yohaku::FScene(Scene));
            TestTrue(*FString::Printf(TEXT("Room '%s' plan %d applies as one ArrangeFurniture edit (%s)"), *Room.Name, PlanIndex, *Why), Doc.Commit(ArrangementEdit(Plan), Why));
            TestEqual(TEXT("One history entry"), Doc.UndoCount(), 1);
            for (const FItem &I : Scene.Items)
                if (I.bPositionLocked)
                {
                    const FItem *Now = Doc.Get().Items.FindByPredicate([&](const FItem &X) { return X.Id == I.Id; });
                    TestTrue(TEXT("A locked item is neither moved nor taken out"), Now && Now->X == I.X && Now->Z == I.Z && Now->Yaw == I.Yaw);
                }
            for (const FGuid &Id : Plan.RemovedItemIds) TestFalse(TEXT("Removed furniture is out of the layout"), Doc.Get().Items.ContainsByPredicate([&](const FItem &X) { return X.Id == Id; }));
            TSet<FGuid> Touched;
            for (const FItem &I : Plan.Poses) Touched.Add(I.Id);
            for (const FItem &I : Plan.AddedItems) Touched.Add(I.Id);
            // A chair or stool tucked under a table (ADR-044 11.1) is reported by Warnings() as a conservative part overlap; that is known and accepted.
            const auto IsSeatItem = [&](const FGuid &Id) {
                const FItem *It = Doc.Get().Items.FindByPredicate([&](const FItem &X) { return X.Id == Id; });
                const FAsset *A = It ? Doc.Get().Asset(It->AssetId) : nullptr;
                const FFurnitureProfile *P = A && bProfiles ? Profiles.Find(A->Id, A->ManifestHash) : nullptr;
                return P && (P->Category == EFurnitureCategory::Chair || P->Category == EFurnitureCategory::Stool);
            };
            for (const FWarning &W : Warnings(Doc.Get()))
                if ((Touched.Contains(W.First) || Touched.Contains(W.Second)) && !(W.Message.Contains(TEXT("部品形状")) && (IsSeatItem(W.First) || IsSeatItem(W.Second))))
                    AddError(FString::Printf(TEXT("Room '%s' plan %d: %s"), *Room.Name, PlanIndex, *W.Message));
            double Sum = 0;
            for (const FRuleScore &S : Plan.Breakdown) Sum += S.Points;
            TestTrue(TEXT("Breakdown adds up to the total"), FMath::Abs(Sum - Plan.Total) < 1e-9);
            TestTrue(TEXT("One undo restores the layout"), Doc.Undo() && Doc.Get() == Scene);
        }
    }
    FString ReportFile;
    if (FParse::Value(FCommandLine::Get(), TEXT("YohakuArrangeReport="), ReportFile))
        FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")), *ReportFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    return true;
}
#endif
