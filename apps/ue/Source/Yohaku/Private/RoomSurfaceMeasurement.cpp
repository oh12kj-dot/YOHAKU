#include "RoomController.h"
#include "TextPrimitiveMesh.h"
#include "SurfaceDistance.h"
#include "FurnitureDefinition.h"
#include "LocalModels.h"
#include "SceneProjection.h"
#include "Async/Async.h"
#include "HAL/PlatformTime.h"

void ARoomController::MeasureSurfaceDistance()
{
    using namespace Yohaku;
    if (bSurfaceMeasureBusy || !SelectedItem())
        return;
    SurfaceMeasureItem = Selected;
    SurfaceMeasureStatus = TEXT("表面間の距離を計測中…");
    if (Document.Get().Items.Num() < 2)
    {
        SurfaceMeasureStatus = TEXT("比較する家具をもう1点置いてください");
        return;
    }
    if (Document.Get().Items.Num() > 64)
    {
        SurfaceMeasureStatus = TEXT("計測する家具が多すぎます。比較対象を減らしてください");
        return;
    }
    using FMeshPtr = TSharedPtr<FSurfaceMesh, ESPMode::ThreadSafe>;
    TMap<FString, FMeshPtr> Prepared;
    const auto Scene = Document.Get();
    const FString Expected = Encode(Scene);
    SurfaceMeasureScene=Expected;
    for (const auto &A : Scene.Assets)
        if (A.Id.StartsWith(TEXT("text-")))
        {
            FGeneratedMesh Generated; TextAssetMesh(A, Generated);
            auto Mesh = MakeShared<FSurfaceMesh, ESPMode::ThreadSafe>();
            Mesh->Vertices = MoveTemp(Generated.Vertices); Mesh->Triangles = MoveTemp(Generated.Triangles);
            Prepared.Add(A.Id, Mesh);
        }
        else if (!A.bGeneratedStudy)
        {
            auto *Definition =
                A.Id == VariantId(EVariant::Brown) ? Projection->Brown.Get() : Projection->BlueGray.Get();
            if (!Definition)
                continue;
            auto Mesh = MakeShared<FSurfaceMesh, ESPMode::ThreadSafe>();
            Mesh->Vertices = Definition->SurfaceVerticesMm;
            Mesh->Triangles = Definition->SurfaceTriangles;
            Prepared.Add(A.Id, Mesh);
        }
    const auto SelectedPose = *SelectedItem();
    const TWeakObjectPtr<ARoomController> Weak(this);
    bSurfaceMeasureBusy = true;
    Async(EAsyncExecution::ThreadPool, [Weak, Scene, Expected, SelectedPose, Prepared = MoveTemp(Prepared)]() mutable {
        const double Deadline = FPlatformTime::Seconds() + 2;
        FString Failure;
        auto GetMesh = [&](const FString &Id) -> FMeshPtr {
            if (auto *Found = Prepared.Find(Id))
                return *Found;
            const auto *A = Scene.Asset(Id);
            if (!A)
                return nullptr;
            FGeneratedMesh Generated;
            FString Error;
            if (!FLocalModels::ReadMesh(*A, Generated, Error))
            {
                Failure = Error;
                return nullptr;
            }
            auto Mesh = MakeShared<FSurfaceMesh, ESPMode::ThreadSafe>();
            Mesh->Vertices = MoveTemp(Generated.Vertices);
            Mesh->Triangles = MoveTemp(Generated.Triangles);
            Prepared.Add(Id, Mesh);
            return Mesh;
        };
        const auto SelectedMesh = GetMesh(SelectedPose.AssetId);
        double Nearest = TNumericLimits<double>::Max();
        bool Valid = SelectedMesh && !SelectedMesh->Triangles.IsEmpty();
        for (const auto &Item : Scene.Items)
            if (Valid && Item.Id != SelectedPose.Id)
            {
                if (FPlatformTime::Seconds() >= Deadline)
                {
                    Failure = TEXT("詳細距離の計測予算を超えました。結果は確定していません。");
                    Valid = false;
                    break;
                }
                const auto Other = GetMesh(Item.AssetId);
                if (!Other || Other->Triangles.IsEmpty())
                {
                    Valid = false;
                    break;
                }
                const auto Result = MeasureSurfaces(*SelectedMesh, SelectedPose, *Other, Item, Deadline);
                if (!Result.bValid)
                {
                    Failure = Result.bBudgetExceeded ? TEXT("詳細距離の計測予算を超えました。結果は確定していません。")
                                                     : TEXT("詳細形状を検証できませんでした。");
                    Valid = false;
                    break;
                }
                Nearest = FMath::Min(Nearest, Result.Millimeters);
            }
        const FString Message =
            Valid               ? FString::Printf(TEXT("最も近い家具の表面まで %.2f "
                                                                     "cm\n描画・元メッシュ上の距離です。内部への包含や実物の誤差は含みません。"),
                                                  Nearest / 10)
            : Failure.IsEmpty() ? TEXT("一部の家具に詳細形状がなく、比較を確定できません。")
                                : Failure;
        AsyncTask(ENamedThreads::GameThread, [Weak, Expected, SelectedPose, Message]() {
            if (!Weak.IsValid())
                return;
            auto &App = *Weak.Get();
            App.bSurfaceMeasureBusy = false;
            if (App.Selected != SelectedPose.Id)
                return;
            App.SurfaceMeasureStatus =
                Encode(App.Document.Get()) == Expected
                    ? Message
                    : TEXT("配置が変わったため計測結果を破棄しました。もう一度計測してください。");
        });
    });
}
