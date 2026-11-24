import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import crypto from 'node:crypto';
import assert from 'node:assert/strict';
import * as THREE from 'three';
import {GLTFExporter} from 'three/addons/exporters/GLTFExporter.js';
import {chromium} from '@playwright/test';
import {createSofaStudy} from './sofa-model-v4.ts';

const root=path.dirname(fileURLToPath(import.meta.url));
const hash=b=>crypto.createHash('sha256').update(b).digest('hex');
globalThis.FileReader=class {
  readAsArrayBuffer(blob){blob.arrayBuffer().then(result=>{this.result=result;this.onloadend?.();});}
  readAsDataURL(blob){blob.arrayBuffer().then(result=>{this.result='data:application/octet-stream;base64,'+Buffer.from(result).toString('base64');this.onloadend?.();});}
};
const model=createSofaStudy('brown');
model.name='PSF UE-only proportion and upholstery study v4';
model.userData={...model.userData,modelRevision:4,materialProvenance:'independent UE v4 native material',componentDimensions:'photo-estimated, not measured',placementEligible:false};
const names=['Upholstery','Stitch','Leg','PowerPlate','Socket','USB'];
const seen=new Map();
model.traverse(o=>{if(o.isMesh){if(!seen.has(o.material))seen.set(o.material,seen.size);o.material.name='UE_SLOT_'+names[seen.get(o.material)];}});
const bounds=new THREE.Box3().setFromObject(model);
const size=bounds.getSize(new THREE.Vector3());
assert(Math.abs(size.x-1.5)<1e-5&&Math.abs(size.y-.82)<1e-5&&Math.abs(size.z-.87)<1e-5);
assert(Math.abs(bounds.min.y)<1e-6);
const records=[];
model.traverse(o=>{if(o.isMesh){const b=new THREE.Box3().setFromObject(o);records.push({name:o.name,min:b.min.toArray(),max:b.max.toArray(),size:b.getSize(new THREE.Vector3()).toArray()});}});
const base=records.find(r=>r.name==='upholstered-base');
const seat=records.find(r=>r.name==='single-seat-cushion');
assert(Math.abs(base.size[1]-.115)<1e-5);
assert(seat.size[1]>.168&&seat.size[1]<.18,'Cushion thickness must exceed 158mm');
assert(seat.size[1]/base.size[1]>1.2,'Cushion must be thicker than the base');
assert(Math.abs(seat.max[1]-.41)<1e-5);
assert(Math.abs(base.max[1]-seat.min[1])<.02,'No visible vertical separation of base and cushion');
const glb=Buffer.from(await new GLTFExporter().parseAsync(model,{binary:true}));
const j=JSON.parse(glb.subarray(20,20+glb.readUInt32LE(12)));
assert.equal(j.images,undefined);assert(j.meshes.length>=36);
fs.writeFileSync(path.join(root,'material-source-v4/sofa-geometry-only.glb'),glb);
const evidence={modelRevision:4,geometryOnlySha256:hash(glb),boundsMetres:{min:bounds.min.toArray(),max:bounds.max.toArray()},components:records,photoEstimates:{baseThicknessMm:115,seatCushionThicknessMm:seat.size[1]*1000,seatHeightMm:410},materialOrigin:'new reference-guided built-in ImageGen albedo; native inferred roughness and local-detail normal; no v3 reuse',colors:{}};

fs.writeFileSync(path.join(root,"material-source-v4/provenance.json"),JSON.stringify(evidence,null,2));console.log(JSON.stringify(evidence.photoEstimates));
