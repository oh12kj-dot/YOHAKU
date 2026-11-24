#include "RoomController.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/App.h"
#include "Framework/Application/SlateApplication.h"
void ARoomController::SetMouseSettings(double Sensitivity, bool X, bool Y)
{
    if (!FMath::IsFinite(Sensitivity) || Sensitivity < .01 || Sensitivity > 2) return;
    MouseSensitivity = Sensitivity; bInvertMouseX = X; bInvertMouseY = Y;
    if (GConfig && !FApp::IsUnattended())
    {
        GConfig->SetDouble(TEXT("Yohaku.Walk"),TEXT("MouseSensitivity"),Sensitivity,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Yohaku.Walk"),TEXT("InvertX"),X,GGameUserSettingsIni);
        GConfig->SetBool(TEXT("Yohaku.Walk"),TEXT("InvertY"),Y,GGameUserSettingsIni);
        GConfig->Flush(false,GGameUserSettingsIni);
    }
}
void ARoomController::ConfigureWalkInput()
{
    WalkKeys.Reset(); bRightGesture = false;
    if (bWalking && !bShowSettings)
    {
        FInputModeGameOnly Mode; Mode.SetConsumeCaptureMouseDown(false);
        SetInputMode(Mode); bShowMouseCursor = false;
    }
    else
    {
        FInputModeGameAndUI Mode; Mode.SetHideCursorDuringCapture(false);
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        SetInputMode(Mode); bShowMouseCursor = true;
    }
}
void ARoomController::ToggleSettings()
{
    bShowSettings = !bShowSettings;
    ConfigureWalkInput();
    if (!bShowSettings) FSlateApplication::Get().SetAllUserFocusToGameViewport();
}
