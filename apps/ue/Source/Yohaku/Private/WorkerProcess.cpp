#include "WorkerProcess.h"
#include "FileJson.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif
namespace Yohaku
{
bool FYohakuWorkerProcess::Launch(const FString &Python, const FString &Args, const FString &GroupName,
                                  const TCHAR *WorkingDir, uint32 *OutProcessId, bool *bJobFailed)
{
    if (bJobFailed)
        *bJobFailed = false;
#if PLATFORM_WINDOWS
    ProcessGroup = ::CreateJobObjectW(nullptr, *GroupName);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
    Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!ProcessGroup || !::SetInformationJobObject(ProcessGroup, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
    {
        if (bJobFailed)
            *bJobFailed = true;
        CloseProcessGroup();
        return false;
    }
    Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, OutProcessId, 0, WorkingDir, nullptr);
#else
    Handle = FPlatformProcess::CreateProc(*Python, *Args, false, true, true, OutProcessId, 0, WorkingDir, nullptr);
#endif
    if (!Handle.IsValid())
    {
        CloseProcessGroup();
        return false;
    }
    Started = FPlatformTime::Seconds();
    return true;
}

int32 FYohakuWorkerProcess::Reap()
{
    int32 Code = -1;
    if (Handle.IsValid())
    {
        FPlatformProcess::GetProcReturnCode(Handle, &Code);
        FPlatformProcess::CloseProc(Handle);
        Handle.Reset();
    }
    CloseProcessGroup();
    return Code;
}

void FYohakuWorkerProcess::Stop()
{
    if (!Handle.IsValid())
        return;
    // Stop the sole external membership producer before draining the Job.
    // A worker interrupted between OpenJobObject and AssignProcess cannot
    // join after the zero-members check and start another child.
    FPlatformProcess::TerminateProc(Handle, false);
    FPlatformProcess::WaitForProc(Handle);
    CloseProcessGroup();
    FPlatformProcess::CloseProc(Handle);
    Handle.Reset();
}

void FYohakuWorkerProcess::CloseProcessGroup()
{
#if PLATFORM_WINDOWS
    if (!ProcessGroup)
        return;
    // Membership precedes every worker child launch. This also contains children
    // created during cancellation, unlike a one-time descendant PID snapshot.
    // Windows removes a terminated CUDA process from Job accounting before its
    // process handle signals (measured ~67ms). Retain member handles before the
    // termination request and wait on the actual process objects as well.
    TArray<FProcHandle> Members;
    TArray<uint8> IdBuffer;
    IdBuffer.SetNumZeroed(65536);
    auto *Ids = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST *>(IdBuffer.GetData());
    if (::QueryInformationJobObject(ProcessGroup, JobObjectBasicProcessIdList, Ids, IdBuffer.Num(), nullptr))
        for (DWORD I = 0; I < Ids->NumberOfProcessIdsInList; ++I)
        {
            auto Member = FPlatformProcess::OpenProcess(uint32(Ids->ProcessIdList[I]));
            if (Member.IsValid())
                Members.Add(Member);
        }
    ::TerminateJobObject(ProcessGroup, 0);
    for (auto &Member : Members)
    {
        FPlatformProcess::WaitForProc(Member);
        FPlatformProcess::CloseProc(Member);
    }
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION Accounting{};
    while (::QueryInformationJobObject(ProcessGroup, JobObjectBasicAccountingInformation, &Accounting, sizeof(Accounting), nullptr) &&
           Accounting.ActiveProcesses)
        FPlatformProcess::Sleep(.01f);
    ::CloseHandle(ProcessGroup);
#endif
    ProcessGroup = nullptr;
}

bool ReadWorkerStatus(const FString &Directory, FString &Message, FString &State)
{
    Message.Reset();
    State.Reset();
    TSharedPtr<FJsonObject> O;
    if (!ReadJsonObjectFile(Directory / TEXT("status.json"), 16384, O))
        return false;
    O->TryGetStringField(TEXT("message"), Message);
    O->TryGetStringField(TEXT("state"), State);
    return true;
}
} // namespace Yohaku
