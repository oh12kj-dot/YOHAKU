from pathlib import Path
import sys,unittest,tempfile,os,time
from unittest.mock import patch
root=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(root/'apps/ue/Tools'),str(root/'local-runtime/triposr_packages'),str(root/'local-runtime/python_packages')]
import numpy as np

class ComfyRevision(unittest.TestCase):
    def test_wrong_or_missing_checkout_fails_preflight(self):
        from comfy_runtime import COMFY_REV, verify_revision
        profile = {'comfyRoot': 'fixture'}
        with patch('subprocess.check_output', return_value=COMFY_REV+'\n'):
            self.assertEqual(verify_revision(profile), COMFY_REV)
        with patch('subprocess.check_output', return_value='unexpected'):
            with self.assertRaisesRegex(RuntimeError, '一致しません'):
                verify_revision(profile)
        with patch('subprocess.check_output', side_effect=FileNotFoundError):
            with self.assertRaisesRegex(RuntimeError, 'Git'):
                verify_revision(profile)

class GpuMedian(unittest.TestCase):
    def test_same_values_as_scipy(self):
        from scipy.ndimage import median_filter
        import surface_normals as SN
        r=np.random.default_rng(3)
        for shape,size in (((513,700),5),((300,257),9),((9,6),9)):
            a=r.random(shape).astype(np.float32);a[::5]=.25          # ties
            self.assertTrue(np.array_equal(SN.median(a,size,rows=64),median_filter(a,size)),(shape,size))

class KnownDigest(unittest.TestCase):
    def test_hashed_once_per_file_version(self):
        import comfy_runtime as CR,hashlib
        d=tempfile.mkdtemp();f=Path(d)/'model.bin';f.write_bytes(b'a'*1000);profile=dict(_cacheRoot=d)
        first=CR.known_digest(f,profile);self.assertEqual(first,hashlib.sha256(b'a'*1000).hexdigest())
        CR._verified.clear();calls=[]
        original=hashlib.file_digest;hashlib.file_digest=lambda *a,**k:(calls.append(1),original(*a,**k))[1]
        try:
            self.assertEqual(CR.known_digest(f,profile),first);self.assertEqual(calls,[])     # from the record on disk
            f.write_bytes(b'b'*1000);os.utime(f,ns=(time.time_ns(),time.time_ns()+10**9))
            self.assertEqual(CR.known_digest(f,profile),hashlib.sha256(b'b'*1000).hexdigest());self.assertEqual(len(calls),1)   # changed: hashed again
        finally:hashlib.file_digest=original

if __name__=='__main__':unittest.main()
