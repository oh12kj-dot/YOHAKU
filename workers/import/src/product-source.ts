import { advancedOptions } from './product-options.ts';
import { load } from 'cheerio';
import { createHash } from 'node:crypto';

export type ProductSource = {
  schemaVersion?: 2 | 3 | 4;
  productId: string; name: string; brand: string; sourceUrl: string; retrievedAt: string; contentHash: string;
  dimensions: { widthMm: number; depthMm: number; heightMm: number };
  dimensionStatus: 'single-source-unverified';
  alternateConfiguration: string;
  variants: { id: string; name: string; imageUrl: string | null; groupName?: string; imageNote?: string; images?: {id:string;url:string;caption:string}[]; sourceIdKind?:'featured-rank'|'featured-fabric'|'spec-combination';dimensions?:{widthMm:number;depthMm:number;heightMm:number};sourceGroupId?:string;sourceId?:string }[];
  modelStatus: 'not-generated';
};
export function validateProductUrl(input: string): URL {
  if (!/^https:\/\/flymee\.jp\/product\/[0-9]+\/(?:\?pi_id=[0-9]+)?$/.test(input) || /[\r\n]/.test(input) || input.length > 2048) throw new Error('現在はFLYMEeの商品URL（https://flymee.jp/product/番号/）に対応しています。');
  const url = new URL(input);
  if (url.protocol !== 'https:' || url.hostname !== 'flymee.jp' || url.port || url.username || url.password || !/^\/product\/\d+\/$/.test(url.pathname) || url.hash) throw new Error('現在はFLYMEeの商品URL（https://flymee.jp/product/番号/）に対応しています。');
  for (const [key, value] of url.searchParams) if (key !== 'pi_id' || !/^\d+$/.test(value)) throw new Error('商品URLのパラメーターを確認してください。');
  return url;
}
export function parseFlymee(html: string, input: string, retrievedAt = new Date().toISOString()): ProductSource {
  const url = validateProductUrl(input), $ = load(html);
  const dimensions: Record<string, number> = {};
  $('.spec_area_list._size').each((_i, el) => {
    const label = $(el).find('.title').text().trim(), text = $(el).find('.text').text().trim();
    const match = text.match(/^(\d+(?:\.\d+)?)\s*(cm|mm)$/i), axis = ({ 幅: 'widthMm', 奥行: 'depthMm', 高さ: 'heightMm' } as Record<string, string>)[label];
    if (!match && axis && /^\d+(?:\.\d+)?[〜～]\d+(?:\.\d+)?cm$/.test(text)) dimensions[axis]=0;
    if (match && axis) {
      const value = Number(match[1]) * (match[2].toLowerCase() === 'cm' ? 10 : 1);
      if (dimensions[axis] !== undefined && dimensions[axis] !== value) throw new Error('同じ軸に複数の寸法候補があります。仕様別の追加調査が必要です。');
      dimensions[axis] = value;
    }
  });

  const groups = $('.option_area_table.js-spec').toArray().map(el => ({
    label: $(el).children('dt').text().trim(), rows: $(el).find('.js-specHandler').toArray(),
  }));
  const primary = groups.find(g => ['張地', 'カラー', 'ウッド', '本体カラー'].includes(g.label));
  const captionFields = new Set(groups.flatMap(g => g.rows.map(el => `${g.label}：${$(el).find('.js-specItemName').text().trim()}`)));
  const rows = primary?.rows ?? $('.js-specHandler').toArray();
  const photoFor = (name: string, groupName: string) => {
    let imageNote = '対応する仕様の写真を特定できません';
    const prefixes = !groupName ? ['張地', 'カラー', 'ウッド'] : ['張地', 'カラー'].includes(groupName) ? ['張地', 'カラー'] : [groupName];
    for (const el of $('img[data-caption]').toArray()) {
      const caption = $(el).attr('data-caption')?.trim() ?? '';
      for (const prefix of prefixes) {
        const expected = `${prefix}：${name}`;
        if (caption.startsWith(expected + '　')) {
          if (caption.includes('旧仕様')) imageNote = '掲載写真は旧仕様（現行仕様と異なる）のため使用できません';
          if (caption.includes('取扱いを終了')) imageNote = '掲載写真の仕様は取扱い終了です';
        }
        const fields = caption.split('、').map(field => field.trim());
        const compound = fields.length > 1 && fields.includes(expected) && fields.every(field => captionFields.has(field));
        if (caption !== expected && !compound) continue;
        const src = $(el).attr('src') ?? '';
        if (/^https:\/\/static2\.flymee\.jp\/product_images\/[A-Za-z0-9_./-]+$/.test(src) && !src.includes('..'))
          return { imageUrl: src, imageNote: '' };
      }
    }
    return { imageUrl: null, imageNote };
  };
  const productId = url.pathname.split('/')[2];
  const gallery = [...new Map($('img[data-caption]').toArray().map(el => {
    const src=$(el).attr('src')??'';
    return [src,{id:createHash('sha256').update(src).digest('hex').slice(0,32),url:src,caption:$(el).attr('data-caption')??''}] as const;
  }).filter(([src]) => src.includes(`-${productId}/`) && !src.includes('..') && /^https:\/\/static2\.flymee\.jp\/product_images\/[A-Za-z0-9_./-]+$/.test(src))).values()];
  if(gallery.length>128 || gallery.some(p=>p.caption.length>2000)) throw new Error('商品写真が取得上限を超えました');
  const variants: ProductSource['variants'] = rows.map(el => ({ id: $(el).attr('data-spec-item-id') ?? '', name: $(el).find('.js-specItemName').text().trim(), groupName: primary?.label ?? '' }))
    .filter(v => v.id && v.name).map(v => ({ ...v, ...photoFor(v.name, v.groupName), images:gallery }));
  const featured = $('[data-spec-type="featured"][data-rank-ids]').toArray();
  const advanced=advancedOptions($,gallery,dimensions);
  if (advanced) { variants.splice(0,variants.length,...advanced);Object.assign(dimensions,advanced.find(v=>v.imageUrl)!.dimensions); }
  if (featured.length && !advanced) {
    const fail = () => {throw new Error('カラー選択リストの対応を確認できません。');};
    if(featured.length!==1 || variants.length || groups.length!==1 || primary?.label!=='カラー') fail();
    const control=$(featured[0]),group=control.attr('data-featured-spec-rank-group-id')??'',target=`featured-spec-rank-group-${group}`;
    if(control.attr('data-featured-spec-type-id')!=='2' || !/^[1-9][0-9]*$/.test(group) || !control.parent('.js-specSelector').is(`[data-target="${target}"]`)) fail();
    const modal=$(`[id="${target}"]`),lists=modal.find('.js-featuredSpecRankList');
    if(modal.length!==1 || lists.length!==1) fail();
    const ids=(control.attr('data-rank-ids')??'').split(',');
    if(ids.length>100 || ids.some(id=>!/^[1-9][0-9]*$/.test(id)) || new Set(ids).size!==ids.length) fail();
    const labels=new Map<string,string>(),names=new Set<string>();
    for(const el of lists.find('.select_name').toArray()) {
      const id=$(el).attr('data-id')??'',name=$(el).text().trim();if(id==='0')continue;
      if(!ids.includes(id) || labels.has(id) || !name || name.length>200 || names.has(name))fail();
      labels.set(id,name);names.add(name);
    }
    if(labels.size!==ids.length)fail();
    for(const id of ids) {
      const name=labels.get(id)!,expected=`カラー：${name}`,alternate=expected.replace('（海外取り寄せ品）','（海外取り寄せ）');
      const exact=gallery.filter(p=>p.caption===expected),alias=gallery.filter(p=>alternate!==expected && p.caption===alternate),matches=exact.length?exact:alias;
      variants.push({id:`featured-rank:${group}:${id}`,name,groupName:'カラー',sourceIdKind:'featured-rank',sourceGroupId:group,sourceId:id,images:gallery,
        imageUrl:matches.length===1?matches[0].url:null,imageNote:matches.length===1?'':'対応する仕様の写真を特定できません'});
    }
  }
  if (!variants.length && !groups.length && !$('.js-specHandler').length) {
    const products: Record<string, unknown>[] = [];
    $('script[type="application/ld+json"]').each((_i, el) => {
      try {
        const json: unknown = JSON.parse($(el).text());
        for (const item of Array.isArray(json) ? json : [json])
          if (item && typeof item === 'object' && item['@type'] === 'Product') products.push(item);
      } catch { /* Other metadata is not evidence of a single product. */ }
    });
    if (products.length === 1 && products[0].mpn === productId && typeof products[0].image === 'string' &&
        gallery.some(photo => photo.url === products[0].image))
      variants.push({id:productId,name:'掲載仕様',groupName:'仕様',imageUrl:products[0].image,imageNote:'',images:gallery});
  }
  if (!Object.values(dimensions).every(v=>Number.isFinite(v)&&v>0)||Object.keys(dimensions).length!==3) throw new Error('選択仕様の3軸寸法を特定できません');
  if (!variants.length) throw new Error('この商品の仕様選択を特定できません。');
  const title = $('title').text().split(' - インテリア')[0].trim();
  if (!title) throw new Error('商品名がありません。');
  let alternateConfiguration = $('.spec_area_table').first().find('dd.separate').text().trim().replace(/\s+/g, ' ');
  for (const group of groups.filter(g => !advanced && primary && g !== primary)) {
    const names = group.rows.map(el => $(el).find('.js-specItemName').text().trim());
    if (names.length) alternateConfiguration += `\n未選択の追加仕様：${group.label}（${names.join('／')}）。この仕様は3D生成に反映されません。`;
  }
  return { schemaVersion:advanced?4:featured.length?3:2, productId, name: title.split(' / ')[0], brand: title.split(' / ')[0].split(' PSF')[0], sourceUrl: url.href, retrievedAt, contentHash: createHash('sha256').update(html).digest('hex'), dimensions: dimensions as ProductSource['dimensions'], dimensionStatus: 'single-source-unverified', alternateConfiguration, variants, modelStatus: 'not-generated' };
}
export async function fetchProduct(input: string): Promise<ProductSource> {
  const url = validateProductUrl(input);
  const response = await fetch(url, { redirect: 'manual', signal: AbortSignal.timeout(12000), headers: { Accept: 'text/html' } });
  if (!response.ok || response.headers.get('content-type')?.split(';')[0].trim().toLowerCase() !== 'text/html') throw new Error('商品ページを取得できませんでした。アクセス制限は回避しません。');
  const reader = response.body?.getReader(); if (!reader) throw new Error('本文がありません。');
  const chunks: Uint8Array[] = []; let size = 0;
  try {
    for (;;) {
      const { done, value } = await reader.read(); if (done) break;
      size += value.byteLength; if (size > 2 * 1024 * 1024) throw new Error('商品ページが取得上限を超えました。');
      chunks.push(value);
    }
  } catch (error) { await reader.cancel(); throw error; }
  return parseFlymee(Buffer.concat(chunks).toString('utf8'), url.href);
}
