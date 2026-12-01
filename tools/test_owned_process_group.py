from pathlib import Path
import sys,unittest,subprocess,ctypes,time,uuid,os
from ctypes import wintypes

@unittest.skipUnless(sys.platform=='win32','Windows containment')
class ContainmentTests(unittest.TestCase):
 def test_children_are_contained_before_execution_and_exit_together(self):
  kernel=ctypes.WinDLL('kernel32',use_last_error=True)
  kernel.CreateJobObjectW.argtypes=[ctypes.c_void_p,wintypes.LPCWSTR];kernel.CreateJobObjectW.restype=wintypes.HANDLE
  kernel.TerminateJobObject.argtypes=[wintypes.HANDLE,wintypes.UINT];kernel.TerminateJobObject.restype=wintypes.BOOL
  kernel.QueryInformationJobObject.argtypes=[wintypes.HANDLE,ctypes.c_int,ctypes.c_void_p,wintypes.DWORD,ctypes.c_void_p];kernel.QueryInformationJobObject.restype=wintypes.BOOL
  kernel.CloseHandle.argtypes=[wintypes.HANDLE]
  class Accounting(ctypes.Structure):
   _fields_=[('times',ctypes.c_int64*4),('faults',wintypes.DWORD),('total',wintypes.DWORD),('active',wintypes.DWORD),('terminated',wintypes.DWORD)]
  name='Local\\YohakuTest-'+uuid.uuid4().hex;handle=kernel.CreateJobObjectW(None,name);self.assertTrue(handle)
  module=str(Path(__file__).resolve().parents[1]/'apps/ue/Tools')
  code="import sys;sys.path.insert(0,sys.argv[1]);from owned_process_group import join;join(sys.argv[2:]);import subprocess,time;subprocess.Popen([sys.executable,'-c','import time;time.sleep(60)']);print('contained',flush=True);time.sleep(60)"
  process=None
  try:
   process=subprocess.Popen([sys.executable,'-X','utf8','-c',code,module,'--process-group='+name],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,creationflags=subprocess.CREATE_NO_WINDOW)
   self.assertEqual(process.stdout.readline().strip(),'contained');accounting=Accounting()
   deadline=time.monotonic()+5
   while time.monotonic()<deadline:
    self.assertTrue(kernel.QueryInformationJobObject(handle,1,ctypes.byref(accounting),ctypes.sizeof(accounting),None))
    if accounting.active>=2:break
    time.sleep(.01)
   self.assertEqual(accounting.active,2);self.assertTrue(kernel.TerminateJobObject(handle,0));process.wait(timeout=5)
   while time.monotonic()<deadline:
    self.assertTrue(kernel.QueryInformationJobObject(handle,1,ctypes.byref(accounting),ctypes.sizeof(accounting),None))
    if accounting.active==0:break
    time.sleep(.01)
   self.assertEqual(accounting.active,0)
  finally:
   kernel.TerminateJobObject(handle,0);kernel.CloseHandle(handle)
   if process:process.communicate(timeout=5)
 def test_missing_native_group_fails_before_spawning(self):
  module=str(Path(__file__).resolve().parents[1]/'apps/ue/Tools')
  code="import sys;sys.path.insert(0,sys.argv[1]);from owned_process_group import join;join(['--process-group=missing-'+sys.argv[2]]);print('unsafe')"
  result=subprocess.run([sys.executable,'-X','utf8','-c',code,module,uuid.uuid4().hex],capture_output=True,text=True,encoding='utf-8',creationflags=subprocess.CREATE_NO_WINDOW)
  self.assertNotEqual(result.returncode,0);self.assertNotIn('unsafe',result.stdout)

if __name__=='__main__':unittest.main()
