#pragma once
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
namespace Yohaku
{
// One worker-process lifecycle (Windows Job Object with KILL_ON_JOB_CLOSE, launch,
// status polling primitives, cancellation) shared by the local 3D generation and the
// local text generation engines. The two engines previously carried parallel copies
// whose process-group shutdown had diverged: the 3D path drains member processes and
// waits for Job accounting (a terminated CUDA process leaves Job accounting before its
// handle signals, measured ~67 ms), while the text path terminated blindly and could
// orphan worker children on cancel. CloseProcessGroup here is the draining version.
class FYohakuWorkerProcess
{
  public:
    // Creates the Job Object named GroupName with kill-on-close limits and launches
    // Python with Args inside it. On failure the group is closed again and false is
    // returned; *bJobFailed distinguishes job-setup failure from launch failure so
    // callers can keep their specific error messages.
    bool Launch(const FString &Python, const FString &Args, const FString &GroupName,
                const TCHAR *WorkingDir = nullptr, uint32 *OutProcessId = nullptr, bool *bJobFailed = nullptr);
    bool Busy() const { return Handle.IsValid(); }
    bool IsRunning() { return Handle.IsValid() && FPlatformProcess::IsProcRunning(Handle); }
    // Reaps a finished process: return code, handle close, process-group close.
    int32 Reap();
    // Cancel core: terminate the worker, drain the Job Object, close handles.
    void Stop();
    void CloseProcessGroup();
    double Started = 0;

  private:
    FProcHandle Handle;
    void *ProcessGroup = nullptr;
};

// Reads <Directory>/status.json strictly (16 KiB cap, see ReadJsonObjectFile) and
// extracts its "message" / "state" strings. Either output may be left empty.
bool ReadWorkerStatus(const FString &Directory, FString &Message, FString &State);
} // namespace Yohaku
