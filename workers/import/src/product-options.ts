import { createHash } from 'node:crypto';
import type { CheerioAPI } from 'cheerio';
import type { ProductSource } from './product-source.ts';

type Variant = ProductSource['variants'][number];
type Photo = NonNullable<Variant['images']>[number];
export function advancedOptions($: CheerioAPI, photos: Photo[], fixed: Record<string, number>): Variant[] | null {
  const groups = $('.option_area_table.js-spec').toArray().map((el, index) => {
    const node=$(el), control=node.find('[data-spec-type="featured"][data-rank-ids]').first();
    const options=node.find('.js-specHandler').toArray().map(row=>({id:$(row).attr('data-spec-item-id')??'',name:$(row).find('.js-specItemName').text().trim()}));
    const group=control.attr('data-featured-spec-rank-group-id')??'', type=control.attr('data-featured-spec-type-id')??'';
    if(control.length) {
      if(!['1','2'].includes(type) || !/^[1-9]\d*$/.test(group) || !control.parent('.js-specSelector').is(`[data-target="featured-spec-rank-group-${group}"]`)) throw Error('仕様リストの参照が不正です');
      const ids=(control.attr('data-rank-ids')??'').split(','), modal=$(`[id="featured-spec-rank-group-${group}"]`);
      if(modal.length!==1 || ids.length>100 || ids.some(id=>!/^[1-9]\d*$/.test(id)) || new Set(ids).size!==ids.length) throw Error('仕様リストの対応が不正です');
      for(const row of modal.find('.js-featuredSpecRankList .select_name').toArray()) {
        const id=$(row).attr('data-id')??'',name=$(row).text().trim();if(id==='0')continue;
        if(!ids.includes(id)||!name||options.some(v=>v.id===id||v.name===name))throw Error('仕様リストが重複しています');
        options.push({id,name});
      }
      if(options.length!==ids.length)throw Error('仕様リストが不足しています');
    }
    return {index,label:node.children('dt').text().trim(),group,type,options};
  });
  const fabric=groups.length===1 && groups[0].type==='1';
  // Preserve the established primary appearance choice when other groups are supplemental.
  // A size range requires the combination parser so dimensions are resolved per photo.
  if (!fabric && groups.some(g => ['張地','カラー','ウッド','本体カラー'].includes(g.label)) && !Object.values(fixed).some(v => v === 0)) return null;
  if(!fabric && !(groups.length>1 && (groups.every(g=>g.options.length>0) || Object.values(fixed).some(v=>v===0)))) return null;
  const sizeFor=(caption:string) => {
    const dims={...fixed};
    const m=caption.match(/サイズ：幅(\d+(?:\.\d+)?)\s*[×x]\s*奥行(\d+(?:\.\d+)?)cm/);
    if(m) { dims.widthMm=Number(m[1])*10;dims.depthMm=Number(m[2])*10; }
    if(!['widthMm','depthMm','heightMm'].every(k=>Number.isFinite(dims[k])&&dims[k]>0&&dims[k]<=30000))return null;
    return dims as NonNullable<Variant['dimensions']>;
  };
  const out:Variant[]=[];
  if(fabric) {
    const g=groups[0],dimensions=sizeFor('');if(!dimensions)throw Error('寸法を特定できません');
    for(const rank of g.options) out.push({id:`featured-rank:${g.group}:${rank.id}`,name:rank.name,groupName:g.label,sourceIdKind:'featured-rank',sourceGroupId:g.group,sourceId:rank.id,dimensions,imageUrl:null,imageNote:'ランクだけでは張地を特定できません。掲載写真の仕様を選んでください',images:photos});
    for(const photo of photos) {
      if(!photo.caption.startsWith(g.label+'：') || /旧仕様|取扱いを終了/.test(photo.caption))continue;
      const name=photo.caption.slice(g.label.length+1).trim(),rank=g.options.find(v=>name.endsWith(`（${v.name}）`));
      if(!rank || name===rank.name)continue;
      const sourceId=`${rank.id}:${createHash('sha256').update(name).digest('hex')}`,id=`featured-fabric:${g.group}:${sourceId}`;
      if(out.some(v=>v.id===id))continue;
      out.push({id,name,groupName:g.label,sourceIdKind:'featured-fabric',sourceGroupId:g.group,sourceId,dimensions,imageUrl:photo.url,imageNote:'',images:photos});
    }
  } else {
    for(const photo of photos) {
      if(/旧仕様|取扱いを終了/.test(photo.caption))continue;
      const caption=photo.caption.trim(),dimensions=sizeFor(caption);if(!dimensions)continue;
      const fields=caption.split('、').map(v=>v.trim()),selected: {id:string;name:string}[]=[];
      let valid=true;
      for(const g of groups) {
        let matching=g.options.filter(v=>{
          const alias=v.name.match(/^.+ \/ [A-Z]{1,3} (.+)$/)?.[1];
          return fields.includes(`${g.label}：${v.name}`)||(alias!==undefined&&fields.includes(`${g.label}：${alias}`));
        });
        if(['幅','奥行','高さ'].includes(g.label)) {
          const value=dimensions[({幅:'widthMm',奥行:'depthMm',高さ:'heightMm'} as const)[g.label as '幅'|'奥行'|'高さ']];
          matching=g.options.filter(v=>{const m=v.name.match(/^(\d+(?:\.\d+)?)(cm|mm)$/);return m&&Number(m[1])*(m[2]==='cm'?10:1)===value;});
        }
        if(matching.length!==1) {valid=false;break;}
        const v=matching[0];selected.push({id:g.group?`rank:${g.group}:${v.id}`:`spec:${v.id}`,name:`${g.label}：${v.name}`});
      }
      if(!valid)continue;
      const sourceGroupId=groups.map(g=>g.index).join('+'),sourceId=selected.map(v=>v.id).join('+'),id=`spec-combination:${sourceGroupId}:${sourceId}`;
      if(out.some(v=>v.id===id))continue;
      out.push({id,name:selected.map(v=>v.name).join('／'),groupName:'組合せ仕様',sourceIdKind:'spec-combination',sourceGroupId,sourceId,dimensions,imageUrl:photo.url,imageNote:'',images:photos});
    }
  }
  if(!out.some(v=>v.imageUrl)||out.length>100)throw Error('写真と一致する組合せ仕様を特定できません');
  return out;
}
