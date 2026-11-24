#include "RoomController.h"
#include "ProductResearch.h"
#include "RoomEditorWidget.h"
#include "ProductBrowser.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/PlatformTime.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Kismet/KismetSystemLibrary.h"

// -YohakuBrowserSmoke=<product page URL> -YohakuLayoutRoot=<folder>: opens the page in the in-app browser, waits for it
// to load, presses "この商品を追加" and writes browser.json with what the product panel received. Network required.
void ARoomController::RunBrowserSmokeTest()
{
    FString Url, Root;
    if (!FParse::Value(FCommandLine::Get(), TEXT("YohakuBrowserSmoke="), Url) || !FParse::Value(FCommandLine::Get(), TEXT("YohakuLayoutRoot="), Root) ||
        !Widget.IsValid())
    {
        UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
        return;
    }
    Research->Cancel();
    OpenProductBrowser(Url);
    const double Started = FPlatformTime::Seconds();
    const TWeakObjectPtr<ARoomController> Weak(this);
    TSharedRef<bool> Pressed = MakeShared<bool>(false), Generating = MakeShared<bool>(false);
    // -YohakuBrowserGenerate (with an isolated -YohakuModelRoot): also generate the 3D model from the added page.
    const bool bGenerate = FParse::Param(FCommandLine::Get(), TEXT("YohakuBrowserGenerate"));
    TSharedRef<FTimerHandle> Handle = MakeShared<FTimerHandle>();
    GetWorldTimerManager().SetTimer(*Handle, FTimerDelegate::CreateLambda([Weak, Url, Root, Started, Pressed, Generating, bGenerate, Handle]() {
        if (!Weak.IsValid())
            return;
        auto &C = *Weak.Get();
        const auto Browser = C.Widget.IsValid() ? C.Widget->ProductBrowser() : nullptr;
        const double Elapsed = FPlatformTime::Seconds() - Started;
        // Done: the product arrived, or the browser reported why it could not add the page, or the fetch failed.
        const bool BrowserFailed = *Pressed && Browser.IsValid() && !Browser->IsReading() && !Browser->LastStatus().IsEmpty();
        const bool FetchFailed = *Pressed && !Browser.IsValid() && !C.Research->IsFetching() && !C.Research->Result.IsSet();
        if (bGenerate && !*Generating && C.Research->Result.IsSet() && !C.Research->IsFetching())
        {
            *Generating = true;
            const auto *V = C.Research->Result->Variants.FindByPredicate([](const auto &X) { return !X.ImageUrl.IsEmpty(); });
            if (V)
                C.Research->Generate(V->Id);
        }
        C.Research->PollGenerationQueue();
        const bool GenerationDone = !bGenerate || (*Generating && !C.Research->HasGenerationWork());
        const bool Done = (C.Research->Result.IsSet() && GenerationDone) || BrowserFailed || FetchFailed;
        if (!*Pressed && Browser.IsValid() && Browser->IsPageLoaded() && Browser->CanImport() && Elapsed > 3)
        {
            *Pressed = true;
            Browser->ImportNow();
        }
        if (FMath::Fmod(Elapsed, 5.) < .5)
            UE_LOG(LogTemp, Display, TEXT("BROWSER_SMOKE t=%.0f shown=%d widget=%d loaded=%d canImport=%d pressed=%d url=%s status=%s research=%s"),
                   Elapsed, C.bShowBrowser, Browser.IsValid(), Browser.IsValid() && Browser->IsPageLoaded(), Browser.IsValid() && Browser->CanImport(),
                   *Pressed, Browser.IsValid() ? *Browser->PageUrl() : TEXT(""), Browser.IsValid() ? *Browser->LastStatus() : TEXT(""), *C.Research->Status);
        if (!Done && Elapsed < (bGenerate ? 1800 : 90))
            return;
        const bool WasPressed = *Pressed, WasGenerate = bGenerate;
        const FString OutRoot = Root, OutUrl = Url;
        // Clearing the timer destroys this lambda's captures: use only the copies above afterwards.
        C.GetWorldTimerManager().ClearTimer(*Handle);
        const auto O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("url"), OutUrl);
        O->SetNumberField(TEXT("seconds"), Elapsed);
        O->SetBoolField(TEXT("pressed"), WasPressed);
        O->SetStringField(TEXT("researchStatus"), C.Research->Status);
        O->SetStringField(TEXT("browserStatus"), Browser.IsValid() ? Browser->LastStatus() : FString(TEXT("(closed)")));
        O->SetStringField(TEXT("browserUrl"), Browser.IsValid() ? Browser->PageUrl() : FString());
        const bool Ok = C.Research->Result.IsSet();
        O->SetBoolField(TEXT("passed"), Ok);
        if (Ok)
        {
            const auto &P = C.Research->Result.GetValue();
            O->SetObjectField(TEXT("product"), Yohaku::ProductToJson(P));
        }
        if (WasGenerate)
        {
            const auto Model = C.Research->DisplayedModel();
            O->SetBoolField(TEXT("generated"), Model.IsSet());
            O->SetStringField(TEXT("generationStatus"), C.Research->DisplayedGenerationStatus());
            O->SetStringField(TEXT("candidateStatus"), C.Research->CandidateStatus);
            if (Model.IsSet())
            {
                O->SetStringField(TEXT("modelId"), Model->Id);
                O->SetStringField(TEXT("modelSize"), Model->Size.ToString());
                O->SetStringField(TEXT("quality"), Model->QualitySummary);
            }
            O->SetBoolField(TEXT("passed"), Ok && Model.IsSet());
        }
        FString Json;
        FJsonSerializer::Serialize(O, TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(OutRoot / TEXT("browser.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
        C.CloseProductBrowser(false);
        UKismetSystemLibrary::QuitGame(&C, &C, EQuitPreference::Quit, false);
    }), .5f, true);
}
