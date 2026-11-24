import { describe, expect, it } from 'vitest';
import { parseFlymee, validateProductUrl } from './product-source';
import { readFileSync } from 'node:fs';
describe('product source extraction, not D/M gate approval', () => {
  it('reads featured color choices linked to the product modal', () => {
    const html = readFileSync(new URL('../../../tests/fixtures/flymee-featured-colors.html', import.meta.url), 'utf8');
    const p = parseFlymee(html, 'https://flymee.jp/product/106700/?pi_id=338316');
    expect(p.dimensions).toEqual({widthMm:773,depthMm:373,heightMm:740});
    expect(p.variants).toHaveLength(17);
    expect(p.schemaVersion).toBe(3);
    expect(p.variants[0]).toMatchObject({id:'featured-rank:653:7863',sourceIdKind:'featured-rank',sourceGroupId:'653',sourceId:'7863'});
    expect(p.variants[0].name).toBe('ピュアホワイト（基本定番色）');
    expect(p.variants[0].imageUrl).toContain('-106700/');
    expect(p.variants.find(v=>v.name.startsWith('ライトグレー'))?.imageUrl).toContain('-106700/');
    expect(p.variants.find(v=>v.name.startsWith('クロムグリーン'))?.imageUrl).toBeNull();
    expect(()=>parseFlymee(html.replace('data-target="featured-spec-rank-group-653"','data-target="unrelated"'),p.sourceUrl)).toThrow();
    expect(()=>parseFlymee(html.replace('data-featured-spec-type-id="2"','data-featured-spec-type-id="1"'),p.sourceUrl)).toThrow();
    expect(()=>parseFlymee(html.replace('data-id="7864"','data-id="7863"'),p.sourceUrl)).toThrow();
    const ambiguous=html+'<img data-caption="カラー：ライトグレー（海外取り寄せ）" src="https://static2.flymee.jp/product_images/1739-106700/other.jpg">';
    expect(parseFlymee(ambiguous,p.sourceUrl).variants.find(v=>v.name.startsWith('ライトグレー'))?.imageUrl).toBeNull();
  });
  it.each([
    ['114886', '594216', 8, 1180, 570, 690],
    ['120694', '835316', 10, 1545, 880, 400],
    ['14486', '834181', 2, 1300, 800, 700],
  ])('extracts schema 4 choices from captured product %s', (id, pi, count, widthMm, depthMm, heightMm) => {
    const html = readFileSync(new URL(`../../../tests/fixtures/flymee-${id}.html`, import.meta.url), 'utf8');
    const p = parseFlymee(html, `https://flymee.jp/product/${id}/?pi_id=${pi}`);
    expect(p.schemaVersion).toBe(4);
    expect(p.dimensions).toEqual({widthMm, depthMm, heightMm});
    expect(p.variants).toHaveLength(count);
    expect(p.variants.every(v => v.dimensions && v.sourceIdKind && v.sourceGroupId && v.sourceId)).toBe(true);
    if (id === '14486') expect(p.variants[1].dimensions).toEqual({widthMm:1500,depthMm:800,heightMm:700});
    if (id === '120694') expect(p.variants[0].images!.length).toBeGreaterThan(64);
  });
  const url = 'https://flymee.jp/product/106294/?pi_id=326211';
  const html = `<title>JOURNAL STANDARD FURNITURE PSF SOFA 2P / 商品名 - インテリア</title>
  <dl class="spec_area_table"><dd class="separate">ロータイプ脚部使用時：高さ70cm</dd></dl>
  <div class="spec_area_list _size"><span class="title">幅</span><span class="text">150cm</span></div>
  <div class="spec_area_list _size"><span class="title">奥行</span><span class="text">87cm</span></div>
  <div class="spec_area_list _size"><span class="title">高さ</span><span class="text">82cm</span></div>
  <div class="spec_area_list"><span class="title">座面高</span><span class="text">41cm</span></div>
  <li class="js-specHandler" data-spec-item-id="1"><span class="js-specItemName">ブラウン</span></li>
  <li class="js-specHandler" data-spec-item-id="2"><span class="js-specItemName">ブルーグレー</span></li>
  <img data-caption="張地：ブラウン" src="https://static2.flymee.jp/product_images/brown.jpg">
  <img data-caption="張地：ブルーグレー" src="https://static2.flymee.jp/product_images/blue.jpg">`;
  it('maps overall cm axes and exact color photos without claiming validated or generated', () => {
    const product = parseFlymee(html, url, '2026-11-07T00:00:00.000Z');
    expect(product.dimensions).toEqual({ widthMm: 1500, depthMm: 870, heightMm: 820 });
    expect(product.alternateConfiguration).toContain('高さ70cm');
    expect(product.variants.map(v => v.imageUrl)).toEqual(['https://static2.flymee.jp/product_images/brown.jpg', 'https://static2.flymee.jp/product_images/blue.jpg']);
    expect(product.dimensionStatus).toBe('single-source-unverified'); expect(product.modelStatus).toBe('not-generated'); expect(product.contentHash).toMatch(/^[a-f\d]{64}$/);
  });
  it('does not substitute another color photo or incomplete dimensions', () => {
    expect(parseFlymee(html.replace('張地：ブルーグレー', '張地：未知色'), url).variants[1].imageUrl).toBeNull();
    expect(() => parseFlymee(html.replace('82cm', '不明'), url)).toThrow('3軸');
    expect(() => parseFlymee(html + '<div class="spec_area_list _size"><span class="title">高さ</span><span class="text">70cm</span></div>', url)).toThrow('複数');
  });
  it('shares captured fixture expectations with the native parser', () => {
    const captured = readFileSync(new URL('../../../tests/fixtures/flymee-product.html', import.meta.url), 'utf8');
    const product = parseFlymee(captured, url);
    expect(product.productId).toBe('106294');
    expect(product.dimensions).toEqual({ widthMm: 1500, depthMm: 870, heightMm: 820 });
    expect(product.variants.map(v => v.name)).toEqual(['ブラウン', 'ブルーグレー']);
    expect(product.variants.every(v => v.imageUrl?.startsWith('https://static2.flymee.jp/product_images/'))).toBe(true);
  });
  it('maps table color captions to exact variant photos', () => {
    const captured = readFileSync(new URL('../../../tests/fixtures/flymee-table.html', import.meta.url), 'utf8');
    const product = parseFlymee(captured, 'https://flymee.jp/product/118522/?pi_id=721906');
    expect(product.dimensions).toEqual({ widthMm: 1000, depthMm: 750, heightMm: 720 });
    expect(product.variants.map(({ id, name, imageUrl }) => ({ id, name, imageUrl }))).toEqual([
      { id: '23834', name: 'ナチュラル', imageUrl: 'https://static2.flymee.jp/product_images/304b-118522/202411071746288731.jpg' },
      { id: '23835', name: 'ブラウン', imageUrl: 'https://static2.flymee.jp/product_images/304b-118522/202411071746281098.jpg' },
    ]);
    const unknown = captured.replaceAll('data-caption="カラー：ナチュラル"', 'data-caption="カラー：未知色"');
    expect(parseFlymee(unknown, product.sourceUrl).variants[0].imageUrl).toBeNull();
    const unsafe = captured.replaceAll('https://static2.flymee.jp/product_images/', 'https://example.com/product_images/');
    expect(parseFlymee(unsafe, product.sourceUrl).variants.every(v => v.imageUrl === null)).toBe(true);
  });
  it('matches body colors in compound captions and keeps handle colors separate', () => {
    const html = readFileSync(new URL('../../../tests/fixtures/flymee-body-handle-colors.html', import.meta.url), 'utf8');
    const p = parseFlymee(html, 'https://flymee.jp/product/119617/?pi_id=896328');
    expect(p.variants.map(v=>v.name)).toEqual(['ナチュラル（オーク柄）','ブラウン（ウォールナット柄）']);
    expect(p.variants.every(v=>v.groupName==='本体カラー' && v.imageUrl)).toBe(true);
    expect(p.variants.map(v=>v.imageUrl)).toEqual([
      'https://static2.flymee.jp/product_images/cad7-119617/202608031156030138.jpg',
      'https://static2.flymee.jp/product_images/cad7-119617/202608031156033521.jpg']);
    expect(p.alternateConfiguration).toContain('取手カラー');
    expect(parseFlymee(html.replaceAll('取手カラー：ホワイト','取手カラー：未知色').replaceAll('取手カラー：ブラック','取手カラー：未知色'),p.sourceUrl).variants.every(v=>v.imageUrl===null)).toBe(true);
  });
  it('loads a single listed specification without inventing color choices', () => {
    const html = readFileSync(new URL('../../../tests/fixtures/flymee-single-spec.html', import.meta.url), 'utf8');
    const p = parseFlymee(html, 'https://flymee.jp/product/116681/?pi_id=660178');
    expect(p.dimensions).toEqual({widthMm:840, depthMm:350, heightMm:1820});
    expect(p.variants).toHaveLength(1);
    expect(p.variants[0]).toMatchObject({id:'116681',name:'掲載仕様',groupName:'仕様',imageUrl:'https://static2.flymee.jp/product_images/7901-116681/202404181843182955.jpg'});
    expect(p.variants[0].images).toHaveLength(6);
    expect(() => parseFlymee(html.replace('"mpn": "116681"','"mpn": "999999"'), p.sourceUrl)).toThrow();
    expect(() => parseFlymee(html.replace('182cm','不明'), p.sourceUrl)).toThrow();
    expect(() => parseFlymee(html + '<dl class="option_area_table js-spec"><dt>未対応仕様</dt></dl>', p.sourceUrl)).toThrow();
  });
  it('keeps AV wood choices separate from drawers and identifies usable and historical photos', () => {
    const captured = readFileSync(new URL('../../../tests/fixtures/flymee-av-board.html', import.meta.url), 'utf8');
    const p = parseFlymee(captured, 'https://flymee.jp/product/105853/?pi_id=329229');
    expect(p.variants.map(v => v.name)).toEqual(['レッドオーク', 'ウォルナット', 'レッドオーク（アンティークブラウン塗装）']);
    expect(p.variants[1].imageUrl).toBe('https://static2.flymee.jp/product_images/525b-105853/202009231745471422.jpg');
    expect(p.variants[0]).toMatchObject({ imageUrl: null, imageNote: expect.stringContaining('旧仕様'), groupName: 'ウッド' });
    expect(p.variants[2]).toMatchObject({ imageUrl: null, imageNote: expect.stringContaining('取扱い終了') });
    expect(p.alternateConfiguration).toContain('オプション 引出し');
    expect(p.alternateConfiguration).toContain('3D生成に反映されません');
    expect(p.schemaVersion).toBe(2);
    expect(p.variants[1].images!.length).toBeGreaterThanOrEqual(20);
    expect(p.variants[1].images!.some(p=>p.caption==='背面イメージ')).toBe(true);
    expect(new Set(p.variants[1].images!.map(p=>p.url)).size).toBe(p.variants[1].images!.length);
  });
  it.each(['https://flymee.jp:443/product/106294/', 'https://flymee.jp/product/106294/?pi_id=1&pi_id=2', 'https://flymee.jp/product/106294/\n'])('rejects URL ambiguity %s', input => expect(() => validateProductUrl(input)).toThrow());
  it.each(['http://flymee.jp/product/106294/', 'https://flymee.jp.evil.test/product/106294/', 'https://localhost/product/106294/', 'https://flymee.jp:9999/product/106294/', 'https://user:password@flymee.jp/product/106294/', 'https://flymee.jp/product/106294/?redirect=https://example.com', 'https://flymee.jp/guide/'])('rejects unsupported URLs %s', input => expect(() => validateProductUrl(input)).toThrow());
});

