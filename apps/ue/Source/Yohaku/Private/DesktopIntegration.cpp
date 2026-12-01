#include "DesktopIntegration.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/MessageDialog.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/SWindow.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <shellapi.h>
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace YohakuDesktop
{
#if PLATFORM_WINDOWS
namespace
{
constexpr UINT IconId = 0x59484b;
bool bIconAdded = false;
HWND MainWindow()
{
    if (GEngine && GEngine->GameViewport)
        if (const auto Window = GEngine->GameViewport->GetWindow(); Window.IsValid() && Window->GetNativeWindow().IsValid())
            return static_cast<HWND>(Window->GetNativeWindow()->GetOSWindowHandle());
    return nullptr;
}
void Copy(wchar_t *To, size_t Capacity, const FString &From)
{
    const FString Clipped = From.Left(int32(Capacity) - 1);
    FCString::Strncpy(To, *Clipped, int32(Capacity));
}
}
void Notify(const FString &Title, const FString &Body)
{
    const HWND Window = MainWindow();
    if (!Window)
        return;
    NOTIFYICONDATAW Data{};
    Data.cbSize = sizeof(Data);
    Data.hWnd = Window;
    Data.uID = IconId;
    Data.uFlags = NIF_ICON | NIF_TIP | NIF_INFO;
    Data.hIcon = reinterpret_cast<HICON>(::SendMessageW(Window, WM_GETICON, ICON_SMALL2, 0));
    if (!Data.hIcon)
        Data.hIcon = reinterpret_cast<HICON>(::GetClassLongPtrW(Window, GCLP_HICONSM));
    if (!Data.hIcon)
        Data.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);
    Copy(Data.szTip, UE_ARRAY_COUNT(Data.szTip), TEXT("YOHAKU"));
    Copy(Data.szInfoTitle, UE_ARRAY_COUNT(Data.szInfoTitle), Title);
    Copy(Data.szInfo, UE_ARRAY_COUNT(Data.szInfo), Body);
    Data.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    bIconAdded = ::Shell_NotifyIconW(bIconAdded ? NIM_MODIFY : NIM_ADD, &Data) || bIconAdded;
    FLASHWINFO Flash{};
    Flash.cbSize = sizeof(Flash);
    Flash.hwnd = Window;
    Flash.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
    ::FlashWindowEx(&Flash);
}
void ClearNotification()
{
    if (!bIconAdded)
        return;
    NOTIFYICONDATAW Data{};
    Data.cbSize = sizeof(Data);
    Data.hWnd = MainWindow();
    Data.uID = IconId;
    ::Shell_NotifyIconW(NIM_DELETE, &Data);
    bIconAdded = false;
}
bool PickImageFiles(const FString &Title, TArray<FString> &Out)
{
    Out.Reset();
    TArray<wchar_t> Buffer;
    Buffer.SetNumZeroed(32768);
    const FString Caption = Title;
    OPENFILENAMEW Dialog{};
    Dialog.lStructSize = sizeof(Dialog);
    Dialog.hwndOwner = MainWindow();
    Dialog.lpstrFilter = L"写真 (JPEG / PNG / WebP)\0*.jpg;*.jpeg;*.png;*.webp\0";
    Dialog.lpstrFile = Buffer.GetData();
    Dialog.nMaxFile = Buffer.Num();
    Dialog.lpstrTitle = *Caption;
    Dialog.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!::GetOpenFileNameW(&Dialog))
        return false;
    // One file: the full path. Several: the folder, then each name, each NUL-terminated.
    const FString First(Buffer.GetData());
    const wchar_t *Next = Buffer.GetData() + First.Len() + 1;
    if (!*Next)
    {
        Out.Add(First);
        return true;
    }
    while (*Next)
    {
        const FString Name(Next);
        Out.Add(FPaths::Combine(First, Name));
        Next += Name.Len() + 1;
    }
    return !Out.IsEmpty();
}
#else
void Notify(const FString &, const FString &) {}
void ClearNotification() {}
bool PickImageFiles(const FString &, TArray<FString> &Out)
{
    Out.Reset();
    return false;
}
#endif
}

void YohakuDesktop::ShowInformation(const FString &Title, const FString &Message)
{
#if PLATFORM_WINDOWS
    ::MessageBoxW(::GetActiveWindow(), *Message, *Title, MB_OK | MB_ICONINFORMATION);
#else
    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Message), FText::FromString(Title));
#endif
}
bool YohakuDesktop::StageForRecycle(const FString &Path, FString &Staged)
{
    const FString Full = FPaths::ConvertRelativePathToFull(Path);
    const FString Pending = FPaths::GetPath(Full) /
        (TEXT("retired-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("-") + FPaths::GetCleanFilename(Full));
#if PLATFORM_WINDOWS
    if (!::MoveFileExW(*Full, *Pending, MOVEFILE_WRITE_THROUGH)) return false;
#else
    if (!IFileManager::Get().Move(*Pending, *Full, false, true)) return false;
#endif
    Staged = Pending;
    return true;
}
bool YohakuDesktop::MoveToRecycleBin(const FString &Path)
{
    const FString Full = FPaths::ConvertRelativePathToFull(Path).Replace(TEXT("/"), TEXT("\\"));
#if PLATFORM_WINDOWS
    TArray<TCHAR> From;
    From.Append(*Full, Full.Len());
    From.Add(0);
    From.Add(0);
    SHFILEOPSTRUCTW Op = {};
    Op.wFunc = FO_DELETE;
    Op.pFrom = From.GetData();
    Op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return ::SHFileOperationW(&Op) == 0 && !Op.fAnyOperationsAborted && !IFileManager::Get().FileExists(*Full) &&
           !IFileManager::Get().DirectoryExists(*Full);
#else
    return IFileManager::Get().DirectoryExists(*Full) ? IFileManager::Get().DeleteDirectory(*Full, false, true)
                                                      : IFileManager::Get().Delete(*Full);
#endif
}
