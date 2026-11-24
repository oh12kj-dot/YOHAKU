"""Read a part-template layout from product photos with the local 4B (ADR-028).

The model answers only enumerations, booleans and integer percentages. Outer size comes
from the listing; millimetre details start from category defaults and are fitted to
photos afterwards (structured_fit). Unsupported or unreadable layouts raise LayoutError,
which callers treat as "use the existing generator".
"""
import re
from structured_parts import CELL_KINDS,TOP_SHAPES,SUPPORTS,LEG_SHAPES,HANDLES,validate,SpecError

class LayoutError(ValueError):pass

CABINET_WORDS=r'board|cabinet|chest|sideboard|cupboard|dresser|shelf|ボード|キャビネット|チェスト|収納|食器棚|箪笥|タンス|カップボード|キッチンボード'
TABLE_WORDS=r'table|desk|テーブル|デスク|机'

def category_from_name(name):
    """Name evidence only; ambiguous names are not guessed."""
    cabinet=bool(re.search(CABINET_WORDS,name,re.I));table=bool(re.search(TABLE_WORDS,name,re.I))
    if cabinet==table:return None
    return 'cabinet' if cabinet else 'table'

def _o(p):return dict(type='object',properties=p,required=list(p),additionalProperties=False)
_pct=dict(type='integer',minimum=2,maximum=100)
CELL=_o(dict(kind=dict(type='string',enum=list(CELL_KINDS)),height_percent=_pct))
COLUMN=_o(dict(width_percent=_pct,cells=dict(type='array',minItems=1,maxItems=5,items=CELL)))
SECTION=_o(dict(height_percent=_pct,columns=dict(type='array',minItems=1,maxItems=4,items=COLUMN)))
CABINET_SCHEMA=_o(dict(base=dict(type='string',enum=['legs','plinth','feet','none']),leg_shape=dict(type='string',enum=list(LEG_SHAPES)),
    leg_frame=dict(type='boolean'),metal_frame=dict(type='boolean'),handle=dict(type='string',enum=list(HANDLES)),
    sections=dict(type='array',minItems=1,maxItems=4,items=SECTION)))
TABLE_SCHEMA=_o(dict(top_shape=dict(type='string',enum=list(TOP_SHAPES)),support=dict(type='string',enum=list(SUPPORTS)),
    leg_shape=dict(type='string',enum=list(LEG_SHAPES)),apron=dict(type='boolean')))

CABINET_PROMPT=('This is a product photo of ONE storage cabinet. Describe its FRONT layout as JSON for a 3D template. '
    'base: legs (separate legs raise the body), plinth (closed recessed base), feet (very short feet or levelers), none (body on the floor). '
    'leg_frame: true only when bars connect the legs. metal_frame: true only for a visible metal tube frame on the edges. '
    'handle: knob, bar, recessed (finger groove or cut-out) or none. '
    'sections are horizontal bands listed from TOP to BOTTOM; a band starts wherever the column division changes. '
    'Each section has columns from LEFT to RIGHT; each column lists its cells from TOP to BOTTOM. '
    'kind: door (hinged door), drawer, open (open shelf space, nothing in front), glass (glass door), flap (one door hinged at the bottom or top). '
    'A drawer front counts once even if it is wide. height_percent and width_percent are approximate shares of the band/column. '
    'Count only what is visible; do not invent hidden parts.')
TABLE_PROMPT=('This is a product photo of ONE table. Describe it as JSON for a 3D template. '
    'top_shape: rect, rounded (rectangle with clearly rounded corners), oval, round, d-left or d-right (one end straight, the other end a half circle; '
    'd-left means the half circle is at the LEFT end as seen from the front). '
    'support: four-legs, pedestal (one central column), two-panels (a solid slab at each end), panel-and-column (a slab under the straight end and a thick round column under the curved end). '
    'apron: true when boards run under the top between the legs.')

def defaults(category,size):
    W,D,H=size
    if category=='cabinet':
        return dict(legs=dict(heightMm=max(80.,min(250.,H*.16)),legThicknessMm=40.,legInsetMm=20.),
            plinth=dict(heightMm=60.,legThicknessMm=40.,legInsetMm=15.),feet=dict(heightMm=25.,legThicknessMm=25.,legInsetMm=5.),
            none=dict(heightMm=0.,legThicknessMm=40.,legInsetMm=0.),top=dict(thicknessMm=22.,overhangMm=10.),panelThicknessMm=20.)
    return dict(thicknessMm=30.,legThicknessMm=50.,insetMm=40.,columnDiameterMm=max(60.,min(W,D)*.25),apronHeightMm=80.)

def to_spec(category,answer,size):
    d=defaults(category,size)
    if category=='cabinet':
        base=answer['base'];b=d[base]
        metal=answer['metal_frame']
        spec=dict(category='cabinet',base=dict(type=base,heightMm=b['heightMm'],legShape=answer['leg_shape'],legThicknessMm=b['legThicknessMm'],
                legInsetMm=b['legInsetMm'],stretcher=bool(answer['leg_frame'] and base=='legs')),
            top=dict(thicknessMm=8. if metal else d['top']['thicknessMm'],overhangMm=0. if metal else d['top']['overhangMm']),
            panelThicknessMm=12. if metal else d['panelThicknessMm'],frame='metal-frame' if metal else 'panel',handle=answer['handle'],
            sections=[dict(heightRatio=s['height_percent']/100,columns=[dict(widthRatio=c['width_percent']/100,
                cells=[dict(kind=k['kind'],heightRatio=k['height_percent']/100) for k in c['cells']]) for c in s['columns']]) for s in answer['sections']])
    else:
        spec=dict(category='table',top=dict(shape=answer['top_shape'],thicknessMm=d['thicknessMm'],cornerRadiusMm=min(size[0],size[1])*.1 if answer['top_shape']=='rounded' else 0.),
            apronHeightMm=d['apronHeightMm'] if answer['apron'] else 0.,
            support=dict(type=answer['support'],legShape=answer['leg_shape'],legThicknessMm=d['legThicknessMm'],insetMm=d['insetMm'],columnDiameterMm=d['columnDiameterMm']))
        if answer['support']=='panel-and-column' and answer['top_shape'] not in ('d-left','d-right'):raise LayoutError('slab-and-column support needs a D-shaped top')
    try:validate(spec,size)
    except (SpecError,KeyError,TypeError) as error:raise LayoutError(str(error)) from error
    return spec

def read_layout(analyzer,image,category,size):
    """One bounded question; schema-enforced output is converted and validated."""
    schema=CABINET_SCHEMA if category=='cabinet' else TABLE_SCHEMA
    prompt=CABINET_PROMPT if category=='cabinet' else TABLE_PROMPT
    answer=analyzer.ask([image],prompt,schema,max_tokens=900)
    return answer,to_spec(category,answer,size)
