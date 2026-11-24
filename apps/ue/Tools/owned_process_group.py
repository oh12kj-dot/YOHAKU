"""Join the native-owned Windows Job before any inference subprocess starts."""
import sys

def join(arguments):
    names=[arg.split('=',1)[1] for arg in arguments if arg.startswith('--process-group=')]
    if not names:return # Standalone diagnostic workers own their subprocesses directly.
    if len(names)!=1 or sys.platform!='win32':raise RuntimeError('Invalid native process containment')
    import ctypes
    from ctypes import wintypes
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenJobObjectW.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.LPCWSTR];kernel.OpenJobObjectW.restype=wintypes.HANDLE
    kernel.GetCurrentProcess.restype=wintypes.HANDLE
    kernel.AssignProcessToJobObject.argtypes=[wintypes.HANDLE,wintypes.HANDLE];kernel.AssignProcessToJobObject.restype=wintypes.BOOL
    kernel.CloseHandle.argtypes=[wintypes.HANDLE]
    handle=kernel.OpenJobObjectW(1,False,names[0]) # JOB_OBJECT_ASSIGN_PROCESS
    if not handle:raise ctypes.WinError(ctypes.get_last_error())
    try:
        if not kernel.AssignProcessToJobObject(handle,kernel.GetCurrentProcess()):raise ctypes.WinError(ctypes.get_last_error())
    finally:kernel.CloseHandle(handle)
