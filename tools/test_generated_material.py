from pathlib import Path
import sys,unittest,tempfile,json,hashlib,copy
ROOT=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(ROOT/'apps/ue/Tools'),str(ROOT/'local-runtime/python_packages')]
import numpy as np
from PIL import Image
from generated_material import apply_generated

class GeneratedMaterialTests(unittest.TestCase):
 def fixture(self,root):
  study=root/'study';out=root/'out';study.mkdir();out.mkdir();Image.new('RGB',(512,512),(140,90,60)).save(study/'generated.png')
  digest=hashlib.sha256((study/'generated.png').read_bytes()).hexdigest();photo='1'*32;sha='a'*64
  names={'diffusion':('1','unet_name','qwen_image_2.1_turbo_int8_convrot.safetensors'),'textEncoder':('2','clip_name','qwen3vl_8b_w4a8.safetensors'),'vae':('3','vae_name','qwen_image_2.1_vae_bf16.safetensors')}
  graph={node:dict(inputs={key:name}) for _,(node,key,name) in names.items()}
  files=dict(source=dict(sha256=sha,roiPixels=[0,0,10,10],decodedRoiSha256='b'*64,decoding='exif-transpose-rgb'),execution=dict(endpoint='http://127.0.0.1:8191',status='generated-needs-visual-and-3d-review',promptId='pid',generatedSha256=digest),submission=dict(prompt_id='pid'),history=dict(prompt=[0,'pid',graph],status=dict(status_str='success',completed=True)),workflow=graph,runtime=dict(compilerDisabled=True,customNodesDisabled=True,weightsHashedBeforeSubmission=True,weights={role:dict(file=name,sha256=sha) for role,(_,_,name) in names.items()},implementations={n:sha for n in ['comfy_extras/nodes_qwen.py','comfy/ldm/qwen_image21/model.py','comfy/cli_args.py']}))
  for name,value in files.items():(study/(name+'.json')).write_text(json.dumps(value),encoding='utf-8')
  plan=dict(samples=[dict(kind='fabric',meanRgb=[.5,.3,.2]),dict(kind='metal',meanRgb=[.1,.1,.1])],estimated=[],analysis=dict(surfaceEvidence=dict(closeupMaterial=dict(sourceId=photo,roiPixels=[0,0,10,10],sampleSha256='b'*64),sources=[dict(id=photo,sha256=sha)],materialGroups=dict(result=dict(sameUpholstery=True)))))
  return study,out,plan
 def test_generated_pixels_are_separate_from_applied_tile_and_only_upholstery_changes(self):
  with tempfile.TemporaryDirectory() as d:
   study,out,plan=self.fixture(Path(d));record=apply_generated(study,out,plan,350.)
   self.assertNotEqual(record['rawSha256'],record['tileSha256']);self.assertEqual(record['dimensions'],[512,512]);self.assertEqual(record['affectedSampleIndices'],[0]);self.assertFalse((out/'evidence-tile-1.png').exists())
   tile=np.asarray(Image.open(out/'generated-material-tile.png'));np.testing.assert_array_equal(tile[0],tile[-1]);np.testing.assert_array_equal(tile[:,0],tile[:,-1])
 def test_wrong_source_and_corrupt_output_fail_before_mutation(self):
  for kind in ['source','raw','workflow','model','group']:
   with self.subTest(kind=kind),tempfile.TemporaryDirectory() as d:
    study,out,plan=self.fixture(Path(d));before=copy.deepcopy(plan)
    if kind=='raw':(study/'generated.png').write_bytes(b'changed')
    elif kind=='group':plan['analysis']['surfaceEvidence']['materialGroups']['result']['sameUpholstery']=False;before=copy.deepcopy(plan)
    else:
     file={'source':'source','workflow':'workflow','model':'runtime'}[kind];p=study/(file+'.json');row=json.loads(p.read_text())
     if kind=='source':row['decodedRoiSha256']='c'*64
     elif kind=='workflow':row['1']['inputs']['unet_name']='different.safetensors'
     else:row['weights']['diffusion']['file']='different.safetensors'
     p.write_text(json.dumps(row))
    with self.assertRaises(ValueError):apply_generated(study,out,plan,350.)
    self.assertEqual(plan,before);self.assertEqual(list(out.iterdir()),[])
 def test_invalid_span_rejected(self):
  with tempfile.TemporaryDirectory() as d:
   study,out,plan=self.fixture(Path(d))
   with self.assertRaises(ValueError):apply_generated(study,out,plan,float('nan'))

if __name__=='__main__':unittest.main()
