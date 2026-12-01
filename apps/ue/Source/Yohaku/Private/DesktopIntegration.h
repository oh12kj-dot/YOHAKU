#pragma once
#include "CoreMinimal.h"

// Small OS-level helpers for the editor window. All are no-ops off Windows or without a window.
namespace YohakuDesktop
{
// A Windows notification (tray balloon / toast) plus a taskbar flash; used when YOHAKU is in the background.
void Notify(const FString &Title, const FString &Body);
// Removes the tray icon the notification added (call on shutdown).
void ClearNotification();
void ShowInformation(const FString &Title, const FString &Message);
// Native multi-select picker for JPEG / PNG / WebP photos. False when cancelled.
bool PickImageFiles(const FString &Title, TArray<FString> &Out);
// Japanese IME on or off for the editor window. Number fields turn it off while focused so digits are typed
// half-width directly; turning it back on first cancels any unfinished composition and closes the candidate list
// (otherwise it stayed on screen after leaving the field).
// Moves a file or folder to the Recycle Bin (restorable from Windows). True once it is gone from its place.
bool MoveToRecycleBin(const FString &Path);
bool StageForRecycle(const FString &Path, FString &Staged);
}
