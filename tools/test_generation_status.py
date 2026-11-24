"""Windows progress reader/writer sharing regression; no model or GPU needed."""
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'apps/ue/Tools'))
from reconstruction_recipe import atomic_json


@unittest.skipUnless(sys.platform == 'win32', 'Windows sharing semantics')
class AtomicProgressTests(unittest.TestCase):
    def test_reader_releases_lock_during_replace(self):
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                      ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'status.json'
            atomic_json(path, {'state': 'running'})
            # UE Shipping reads with FILE_SHARE_READ, without FILE_SHARE_DELETE.
            handle = kernel.CreateFileW(str(path), 0x80000000, 1, None, 3, 0, None)
            self.assertNotEqual(handle, wintypes.HANDLE(-1).value)
            timer = threading.Timer(.15, lambda: kernel.CloseHandle(handle))
            timer.start()
            try:
                atomic_json(path, {'state': 'completed'})
                self.assertEqual(json.loads(path.read_text()), {'state': 'completed'})
                self.assertFalse(path.with_suffix('.tmp').exists())
            finally:
                timer.join()

    def test_persistent_lock_is_bounded_and_keeps_old_json(self):
        error = PermissionError(13, 'locked')
        error.winerror = 5
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'status.json'
            atomic_json(path, {'state': 'running'})
            with patch.object(Path, 'replace', side_effect=error) as replace, \
                 patch('reconstruction_recipe.time.sleep'):
                with self.assertRaises(PermissionError):
                    atomic_json(path, {'state': 'completed'})
                self.assertLessEqual(replace.call_count, 10)
            self.assertEqual(json.loads(path.read_text()), {'state': 'running'})

    def test_unrelated_error_is_not_retried(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'status.json'
            with patch.object(Path, 'replace', side_effect=OSError('disk failure')) as replace:
                with self.assertRaises(OSError):
                    atomic_json(path, {'state': 'completed'})
                self.assertEqual(replace.call_count, 1)


if __name__ == '__main__':
    unittest.main()
