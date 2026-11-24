#include "RoomController.h"
#include "ProductResearch.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "HAL/PlatformTime.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Kismet/KismetSystemLibrary.h"

void ARoomController::RunGenerationQueueSmokeTest()
{
    FString Layouts, Models, Candidates, Inputs, Text;
    if (!FParse::Value(FCommandLine::Get(),TEXT("YohakuLayoutRoot="),Layouts) ||
        !FParse::Value(FCommandLine::Get(),TEXT("YohakuModelRoot="),Models) ||
        !FParse::Value(FCommandLine::Get(),TEXT("YohakuCandidateRoot="),Candidates) ||
        !FParse::Value(FCommandLine::Get(),TEXT("YohakuQueueInput="),Inputs) ||
        !FFileHelper::LoadFileToString(Text,*Inputs))
    { UE_LOG(LogTemp,Error,TEXT("QUEUE_SMOKE_REQUIRES_ISOLATED_INPUTS")); return; }
    TArray<TSharedPtr<FJsonValue>> Values;
    bool Valid = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Values) && Values.Num()==4;
    const FString Before=Yohaku::Encode(Document.Get());
    const bool Dirty=Document.Dirty(); const int32 Undo=Document.UndoCount();
    for(int32 I=0; Valid && I<Values.Num(); ++I)
    {
        const auto O=Values[I]->AsObject();
        FString Kind;
        if (!O.IsValid()) { Valid=false; break; }
        O->TryGetStringField(TEXT("kind"), Kind);
        const int32 Count=Research->GenerationQueue().Entries().Num();
        if (Kind == TEXT("text"))
        {
            FString Prompt, Error;
            Valid=O->TryGetStringField(TEXT("prompt"),Prompt);
            if (Valid) { FurniturePrompt=Prompt; Valid=Research->GenerateText(FurniturePrompt,Error); }
            FurniturePrompt=TEXT("入力欄は予約後に変更しました");
        }
        else if (Kind.IsEmpty() || Kind == TEXT("product"))
        {
            Yohaku::FProductSource Source; FString Variant; const TSharedPtr<FJsonObject> *P;
            Valid=O->TryGetObjectField(TEXT("source"),P) && Yohaku::DecodeProduct(*P,Source) &&
                O->TryGetStringField(TEXT("variantId"),Variant);
            if (Valid) { Research->SetInput(Source.SourceUrl); Research->Result=Source; Research->Generate(Variant); }
        }
        else Valid=false;
        Valid &= Research->GenerationQueue().Entries().Num()==Count+1;
        if(I==1 && Valid) Research->CancelGeneration(Research->GenerationQueue().Entries().Last().Id);
    }
    auto Expected=MakeShared<TArray<FString>>();
    for (const auto &Value : Values)
    {
        FString Prompt; if (Value.IsValid() && Value->AsObject().IsValid()) Value->AsObject()->TryGetStringField(TEXT("prompt"),Prompt);
        Expected->Add(Prompt);
    }
    bShowResearch=false; // Exercise controller polling without a mounted/open modal.
    auto Timer=MakeShared<FTimerHandle>(); const double Started=FPlatformTime::Seconds();
    auto Unfocused=MakeShared<int32>(0); auto Running=MakeShared<TArray<FGuid>>(); auto Overlap=MakeShared<bool>(false);
    const bool CancelMaterial=FParse::Param(FCommandLine::Get(),TEXT("YohakuQueueCancelMaterial"));
    auto MaterialCancelled=MakeShared<bool>(false);auto MaterialStopped=MakeShared<bool>(false);
    GetWorldTimerManager().SetTimer(*Timer,FTimerDelegate::CreateWeakLambda(this,
        [this,Layouts,Models,Before,Dirty,Undo,Valid,Timer,Started,Unfocused,Running,Overlap,Expected,CancelMaterial,MaterialCancelled,MaterialStopped]() {
        if(!FApp::HasFocus()) ++*Unfocused;
        *Overlap |= Research->LocalGeneration.Busy() && Research->TextGeneration.Busy();
        if(const auto *Job=Research->GenerationQueue().Active()) Running->AddUnique(Job->Id);
        if(CancelMaterial&&!*MaterialCancelled&&Research->LocalGeneration.Busy())
        {
            const TArray<FString> ActiveRoots{Research->LocalGeneration.JobDirectoryForDiagnostics()};
            for(const auto &JobRoot:ActiveRoots)
            {
                FString Text;
                if((!FParse::Param(FCommandLine::Get(),TEXT("YohakuQueueCancelMaterialStartup"))&&!IFileManager::Get().FileExists(*(JobRoot/TEXT("material-generation/submission.json"))))||!FFileHelper::LoadFileToString(Text,*(JobRoot/TEXT("material-runtime/ownership.json"))))continue;
                TSharedPtr<FJsonObject> Owner;if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Owner))continue;
                const uint32 Pid=uint32(Owner->GetNumberField(TEXT("pid")));
                if(!FPlatformProcess::IsApplicationRunning(Pid))continue;
                if(const auto *Job=Research->GenerationQueue().Active()){const FGuid Id=Job->Id;Research->CancelGeneration(Id);*MaterialCancelled=true;*MaterialStopped=!FPlatformProcess::IsApplicationRunning(Pid);}break;
            }
        }
        if(Research->HasGenerationWork() && FPlatformTime::Seconds()-Started<1200) return;
        auto O=MakeShared<FJsonObject>();
        const auto &Jobs=Research->GenerationQueue().Entries();
        bool Ok=Valid && Jobs.Num()==4 && !Research->HasGenerationWork() && *Unfocused>0;
        if(Jobs.Num()==4)
            Ok &= Jobs[0].State==(CancelMaterial?EGenerationJobState::Cancelled:EGenerationJobState::Succeeded) && Jobs[1].State==EGenerationJobState::Cancelled &&
                Jobs[2].State==EGenerationJobState::Failed && Jobs[3].State==EGenerationJobState::Succeeded &&
                (CancelMaterial?!Jobs[0].Result.IsSet():Jobs[0].Result.IsSet()) && Jobs[3].Result.IsSet() &&
                (CancelMaterial||Jobs[0].Kind != Jobs[3].Kind || Jobs[0].Result->ProductId!=Jobs[3].Result->ProductId);
        Ok &= !*Overlap;
        for (int32 I=0; I<Jobs.Num() && I<Expected->Num(); ++I)
            if (Jobs[I].Kind == EGenerationJobKind::Text) Ok &= Jobs[I].Prompt == (*Expected)[I];
        Ok &= Research->GenerationQueue().LibraryRevision==(CancelMaterial?1:2) && LastLibraryRevision==(CancelMaterial?1:2);
        if(CancelMaterial)Ok &= *MaterialCancelled&&*MaterialStopped;
        const bool ScenePreserved=Before==Yohaku::Encode(Document.Get()) && Dirty==Document.Dirty() && Undo==Document.UndoCount();
        const bool FpsRestored=GEngine && !bGenerationFrameLimit && FMath::IsNearlyEqual(GEngine->GetMaxFPS(),GenerationPreviousMaxFPS);
        Ok &= ScenePreserved && FpsRestored;
        TArray<TSharedPtr<FJsonValue>> Results;
        for(const auto &Job:Jobs)
        {
            auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("product"),Job.Source.ProductId);
            Row->SetStringField(TEXT("kind"),Job.Kind==EGenerationJobKind::Text?TEXT("text"):TEXT("product"));
            Row->SetStringField(TEXT("prompt"),Job.Prompt); Row->SetStringField(TEXT("jobId"),Job.Id.ToString(EGuidFormats::Digits));
            Row->SetStringField(TEXT("status"),Job.Status);Row->SetNumberField(TEXT("state"),int32(Job.State));
            Row->SetStringField(TEXT("asset"),Job.Result.IsSet()?Job.Result->Id:FString());
            if(Job.Result.IsSet())
            { Yohaku::FAsset A;FString Error; Ok &= Job.Kind == EGenerationJobKind::Text
                ? Yohaku::FTextModels::Resolve(Job.Result->Id,Job.Result->ManifestHash,A,Error)
                : Yohaku::FLocalModels::Resolve(Job.Result->Id,Job.Result->ManifestHash,A,Error); }
            Results.Add(MakeShared<FJsonValueObject>(Row));
        }
        TArray<TSharedPtr<FJsonValue>> ActiveIds;
        for (const auto &Id : *Running) ActiveIds.Add(MakeShared<FJsonValueString>(Id.ToString(EGuidFormats::Digits)));
        O->SetArrayField(TEXT("observedActiveIds"),ActiveIds); O->SetBoolField(TEXT("workersOverlapped"),*Overlap);
        O->SetBoolField(TEXT("passed"),Ok);O->SetBoolField(TEXT("scenePreserved"),ScenePreserved);
        O->SetBoolField(TEXT("materialCancelled"),*MaterialCancelled);O->SetBoolField(TEXT("materialProcessStopped"),*MaterialStopped);
        O->SetBoolField(TEXT("frameLimitRestored"),FpsRestored);O->SetNumberField(TEXT("unfocusedSamples"),*Unfocused);
        O->SetNumberField(TEXT("seconds"),FPlatformTime::Seconds()-Started);O->SetArrayField(TEXT("jobs"),Results);
        FString Json;FJsonSerializer::Serialize(O,TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json,*(Layouts/TEXT("queue-runtime.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        // Clearing this timer destroys the currently executing delegate and its
        // captures. Finish all capture reads first, then use only stack locals.
        ARoomController *Owner=this;
        FTimerHandle CompletedTimer=*Timer;
        GetWorldTimerManager().ClearTimer(CompletedTimer);
        UKismetSystemLibrary::QuitGame(Owner,Owner,EQuitPreference::Quit,false);
    }),1.f,true);
}
