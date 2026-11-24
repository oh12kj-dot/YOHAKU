"""Deterministic part templates for storage furniture and tables (ADR-028).

A spec holds only enumerations, counts, ratios and bounded millimetre values.
The listed outer size is authoritative; nothing here samples randomness.
Coordinates: mm, x width centred, y depth with the front at +y, z up, floor z=0.
"""
import math
import numpy as np

CELL_KINDS=('door','drawer','open','glass','flap')
BASE_TYPES=('legs','plinth','feet','none')
HANDLES=('none','knob','bar','recessed')
FRAMES=('panel','metal-frame')
TOP_SHAPES=('rect','rounded','oval','round','d-left','d-right')
SUPPORTS=('four-legs','pedestal','two-panels','panel-and-column')
LEG_SHAPES=('square','round')
ROLES=('body','top','front','leg','glass','metal','handle','back')

class SpecError(ValueError):pass

def _number(value,lo,hi,name):
    if type(value) not in (int,float) or not math.isfinite(value) or not lo<=value<=hi:raise SpecError(f'{name} is out of range')
    return float(value)

def _choice(value,options,name):
    if value not in options:raise SpecError(f'{name} must be one of {options}')
    return value

def _ratios(items,name):
    if not isinstance(items,list) or not 1<=len(items)<=8:raise SpecError(f'{name} count is out of range')
    values=[_number(i.get('heightRatio' if name!='columns' else 'widthRatio') if isinstance(i,dict) else None,.02,1,name) for i in items]
    total=sum(values)
    return [v/total for v in values]

def validate(spec,size):
    """Raise SpecError for anything outside the templates; returns normalised ratios."""
    W,D,H=(_number(v,100,4000,'size') for v in size)
    if not isinstance(spec,dict):raise SpecError('spec must be an object')
    category=_choice(spec.get('category'),('cabinet','table'),'category')
    if category=='cabinet':
        base=spec['base'];_choice(base['type'],BASE_TYPES,'base.type')
        hb=_number(base['heightMm'],0,H*.6,'base.heightMm')
        if base['type']=='none' and hb!=0:raise SpecError('base none must have zero height')
        _choice(base['legShape'],LEG_SHAPES,'legShape');_number(base['legThicknessMm'],8,min(W,D)/3,'legThicknessMm')
        _number(base['legInsetMm'],0,min(W,D)/3,'legInsetMm')
        if type(base['stretcher']) is not bool:raise SpecError('stretcher must be boolean')
        tt=_number(spec['top']['thicknessMm'],5,80,'top.thicknessMm');_number(spec['top']['overhangMm'],0,min(W,D)/6,'top.overhangMm')
        _number(spec['panelThicknessMm'],5,40,'panelThicknessMm')
        _choice(spec['frame'],FRAMES,'frame');_choice(spec['handle'],HANDLES,'handle')
        if hb+tt>=H*.9:raise SpecError('base and top leave no body')
        sections=spec['sections'];_ratios(sections,'sections')
        for s in sections:
            _ratios(s['columns'],'columns')
            for c in s['columns']:
                _ratios(c['cells'],'cells')
                for cell in c['cells']:_choice(cell['kind'],CELL_KINDS,'cell.kind')
    else:
        top=spec['top'];_choice(top['shape'],TOP_SHAPES,'top.shape')
        _number(top['thicknessMm'],8,120,'top.thicknessMm');_number(top['cornerRadiusMm'],0,min(W,D)/2,'cornerRadiusMm')
        sup=spec['support'];_choice(sup['type'],SUPPORTS,'support.type');_choice(sup['legShape'],LEG_SHAPES,'legShape')
        _number(sup['legThicknessMm'],15,min(W,D)/2,'legThicknessMm');_number(sup['insetMm'],0,min(W,D)/3,'insetMm')
        _number(sup['columnDiameterMm'],40,min(W,D)*.8,'columnDiameterMm')
        _number(spec['apronHeightMm'],0,H*.3,'apronHeightMm')
    return category

# ---------- primitives (closed, outward-wound) ----------
def box(lo,hi):
    (x0,y0,z0),(x1,y1,z1)=lo,hi
    v=np.array([[x,y,z] for z in (z0,z1) for y in (y0,y1) for x in (x0,x1)],float)
    q=[(0,2,3,1),(4,5,7,6),(0,1,5,4),(2,6,7,3),(0,4,6,2),(1,3,7,5)]
    return v,np.array([t for a,b,c,d in q for t in ((a,b,c),(a,c,d))])

def prism(polygon,z0,z1):
    """Extrude a convex counter-clockwise polygon (N x 2)."""
    p=np.asarray(polygon,float);n=len(p)
    v=np.vstack([np.column_stack([p,np.full(n,z0)]),np.column_stack([p,np.full(n,z1)])])
    f=[(0,i+1,i) for i in range(1,n-1)]+[(n,n+i,n+i+1) for i in range(1,n-1)]
    for i in range(n):
        j=(i+1)%n;f+=[(i,j,n+j),(i,n+j,n+i)]
    return v,np.array(f)

def circle(cx,cy,rx,ry=None,segments=32,start=0.,sweep=2*math.pi):
    ry=rx if ry is None else ry;closed=abs(sweep-2*math.pi)<1e-9
    count=segments if closed else segments+1
    a=start+np.arange(count)*sweep/(segments)
    return np.column_stack([cx+rx*np.cos(a),cy+ry*np.sin(a)])

def cylinder_z(cx,cy,z0,z1,r,segments=24):return prism(circle(cx,cy,r,segments=segments),z0,z1)

def tube(a,b,r,segments=12):
    """Cylinder between two points along a principal axis."""
    a=np.asarray(a,float);b=np.asarray(b,float);axis=int(np.argmax(np.abs(b-a)))
    ring=circle(0,0,r,segments=segments)
    v,f=prism(ring,0,abs(b[axis]-a[axis]))
    order={2:[0,1,2],0:[2,0,1],1:[1,2,0]}[axis]
    v=v[:,order];v+=np.minimum(a,b)*(np.arange(3)==axis)+a*(np.arange(3)!=axis)
    return v,f

class Builder:
    def __init__(self):self.parts=[]
    def add(self,role,geometry,name):
        assert role in ROLES
        v,f=geometry
        if np.ptp(v,axis=0).min()<=1e-6:return
        self.parts.append(dict(role=role,name=name,vertices=np.asarray(v,float),faces=np.asarray(f,np.int64)))
    def mesh(self):
        vs=[];fs=[];owner=[];offset=0
        for i,p in enumerate(self.parts):
            vs.append(p['vertices']);fs.append(p['faces']+offset);owner+= [i]*len(p['faces']);offset+=len(p['vertices'])
        return np.vstack(vs),np.vstack(fs),np.array(owner)

# ---------- cabinet ----------
def cabinet(spec,size):
    W,D,H=map(float,size);b=Builder();base=spec['base']
    hb=float(base['heightMm']);tt=float(spec['top']['thicknessMm']);ov=float(spec['top']['overhangMm']);pt=float(spec['panelThicknessMm'])
    metal=spec['frame']=='metal-frame'
    x0,x1=-W/2+ov,W/2-ov;yb,yf=-D/2,D/2-ov;z0,z1=hb,H-tt
    b.add('top',box((-W/2,-D/2,z1),(W/2,D/2,H)),'top')
    b.add('body',box((x0,yb,z0),(x0+pt,yf,z1)),'side-left');b.add('body',box((x1-pt,yb,z0),(x1,yf,z1)),'side-right')
    b.add('body',box((x0+pt,yb,z0),(x1-pt,yf,z0+pt)),'bottom');b.add('back',box((x0+pt,yb,z0+pt),(x1-pt,yb+pt,z1)),'back')
    if metal:
        r=min(12.,pt*.8)
        for x in (x0,x1):
            for y in (yb,yf):b.add('metal',tube((x,y,z0),(x,y,H),r),'frame-post')
        for z in (z0,H):
            for y in (yb,yf):b.add('metal',tube((x0,y,z),(x1,y,z),r),'frame-rail')
            for x in (x0,x1):b.add('metal',tube((x,yb,z),(x,yf,z),r),'frame-rail')
    # front grid, sections listed top to bottom
    inner_x0,inner_x1=x0+pt,x1-pt;top_z=z1;bottom_z=z0+pt
    section_ratios=_ratios(spec['sections'],'sections');gap=3.;front_t=min(20.,pt+2)
    z=top_z
    for si,(section,sr) in enumerate(zip(spec['sections'],section_ratios)):
        sh=(top_z-bottom_z)*sr;sz0=z-sh
        if si>0:b.add('body',box((inner_x0,yb+pt,z-pt/2),(inner_x1,yf,z+pt/2)),'shelf')
        col_ratios=_ratios(section['columns'],'columns');x=inner_x0
        for ci,(column,cr) in enumerate(zip(section['columns'],col_ratios)):
            cw=(inner_x1-inner_x0)*cr;cx1=x+cw
            if ci>0:b.add('body',box((x-pt/2,yb+pt,sz0),(x+pt/2,yf,z)),'divider')
            cell_ratios=_ratios(column['cells'],'cells');cz=z
            for ki,(cell,kr) in enumerate(zip(column['cells'],cell_ratios)):
                ch=sh*kr;cz0=cz-ch;kind=cell['kind']
                if ki>0:b.add('body',box((x,yb+pt,cz-pt/2),(cx1,yf,cz+pt/2)),'shelf')
                lo=(x+gap/2,yf-front_t,cz0+gap/2);hi=(cx1-gap/2,yf,cz-gap/2)
                if kind in ('door','drawer','flap'):
                    b.add('front',box(lo,hi),kind)
                    handle=spec['handle'];hx=(lo[0]+hi[0])/2;hz=hi[2]-min(40.,ch*.2) if kind!='door' else (lo[2]+hi[2])/2
                    if kind=='door':hx=hi[0]-min(40.,cw*.15) if ci==0 and len(col_ratios)>1 else lo[0]+min(40.,cw*.15) if ci==len(col_ratios)-1 and len(col_ratios)>1 else hx
                    if handle=='knob':b.add('handle',_knob(hx,yf,hz),'knob')
                    elif handle=='bar':b.add('handle',box((hx-min(60.,cw*.2),yf,hz-6),(hx+min(60.,cw*.2),yf+18,hz+6)),'bar')
                elif kind=='glass':
                    f=min(45.,cw*.12,ch*.12)
                    for a,c in [((lo[0],lo[1],lo[2]),(hi[0],hi[1],lo[2]+f)),((lo[0],lo[1],hi[2]-f),(hi[0],hi[1],hi[2])),
                                ((lo[0],lo[1],lo[2]+f),(lo[0]+f,hi[1],hi[2]-f)),((hi[0]-f,lo[1],lo[2]+f),(hi[0],hi[1],hi[2]-f))]:b.add('front',box(a,c),'glass-frame')
                    b.add('glass',box((lo[0]+f,yf-front_t/2-2,lo[2]+f),(hi[0]-f,yf-front_t/2+2,hi[2]-f)),'glass')
                cz=cz0
            x=cx1
        z=sz0
    # base
    t=float(base['legThicknessMm']);inset=float(base['legInsetMm'])
    if base['type']=='plinth':b.add('body',box((x0+inset,yb+inset,0),(x1-inset,yf-inset,hb)),'plinth')
    elif base['type'] in ('legs','feet'):
        if base['type']=='feet':t=min(t,40.)
        xs=(x0+inset+t/2,x1-inset-t/2);ys=(yb+inset+t/2,yf-inset-t/2)
        for x in xs:
            for y in ys:
                b.add('leg',cylinder_z(x,y,0,hb,t/2) if base['legShape']=='round' else box((x-t/2,y-t/2,0),(x+t/2,y+t/2,hb)),'leg')
        if base['stretcher'] and base['type']=='legs':
            s=t*.6;zs=hb*.3
            for x in xs:b.add('leg',box((x-s/2,ys[0],zs-s/2),(x+s/2,ys[1],zs+s/2)),'stretcher')
            b.add('leg',box((xs[0],-s/2,zs-s/2),(xs[1],s/2,zs+s/2)),'stretcher')
    return b

def _knob(x,y,z):
    # Extrude a disc along +y from the front face; swapping y/z mirrors, so flip winding.
    v,f=prism(circle(x,z,11,segments=16),0,22)
    return v[:,[0,2,1]]+[0,y,0],f[:,::-1]

# ---------- table ----------
def top_polygon(shape,W,D,radius):
    if shape=='rect':return np.array([[-W/2,-D/2],[W/2,-D/2],[W/2,D/2],[-W/2,D/2]])
    if shape=='oval':return circle(0,0,W/2,D/2,segments=48)
    if shape=='round':return circle(0,0,W/2,D/2,segments=48)
    if shape=='rounded':
        r=min(radius,W/2,D/2);pts=[]
        for cx,cy,a in [(W/2-r,-D/2+r,-math.pi/2),(W/2-r,D/2-r,0),(-W/2+r,D/2-r,math.pi/2),(-W/2+r,-D/2+r,math.pi)]:
            pts+=list(circle(cx,cy,r,segments=8,start=a,sweep=math.pi/2))
        return np.array(pts)
    r=D/2
    if shape=='d-right':return np.vstack([[[-W/2,-D/2]],circle(W/2-r,0,r,segments=24,start=-math.pi/2,sweep=math.pi),[[-W/2,D/2]]])
    return np.vstack([[[W/2,D/2]],circle(-W/2+r,0,r,segments=24,start=math.pi/2,sweep=math.pi),[[W/2,-D/2]]])

def table(spec,size):
    W,D,H=map(float,size);b=Builder();top=spec['top'];sup=spec['support']
    tt=float(top['thicknessMm']);t=float(sup['legThicknessMm']);inset=float(sup['insetMm']);zt=H-tt
    b.add('top',prism(top_polygon(top['shape'],W,D,float(top['cornerRadiusMm'])),zt,H),'top')
    apron=float(spec['apronHeightMm'])
    if apron>0:
        a=18.;x0,x1=-W/2+inset+t,W/2-inset-t;y0,y1=-D/2+inset+t,D/2-inset-t
        for lo,hi in [((x0,y0,zt-apron),(x1,y0+a,zt)),((x0,y1-a,zt-apron),(x1,y1,zt)),((x0,y0,zt-apron),(x0+a,y1,zt)),((x1-a,y0,zt-apron),(x1,y1,zt))]:b.add('body',box(lo,hi),'apron')
    leg=lambda x,y,h=zt:cylinder_z(x,y,0,h,t/2) if sup['legShape']=='round' else box((x-t/2,y-t/2,0),(x+t/2,y+t/2,h))
    kind=sup['type']
    if kind=='four-legs':
        for x in (-W/2+inset+t/2,W/2-inset-t/2):
            for y in (-D/2+inset+t/2,D/2-inset-t/2):b.add('leg',leg(x,y),'leg')
    elif kind=='pedestal':
        cd=float(sup['columnDiameterMm']);b.add('leg',cylinder_z(0,0,0,zt,cd/2,32),'column');b.add('leg',cylinder_z(0,0,0,min(30.,zt*.05),min(W,D)*.3,32),'foot')
    else:
        pw=D-2*inset
        def panel(x):return box((x-t/2,-pw/2,0),(x+t/2,pw/2,zt))
        if kind=='two-panels':
            for x in (-W/2+inset+t/2,W/2-inset-t/2):b.add('leg',panel(x),'panel')
        else:
            column_left=top['shape']!='d-right'   # the column sits under the rounded end
            px=W/2-inset-t/2 if column_left else -W/2+inset+t/2
            cx=-W/2+D/2 if column_left else W/2-D/2
            b.add('leg',panel(px),'panel');b.add('leg',cylinder_z(cx,0,0,zt,float(sup['columnDiameterMm'])/2,32),'column')
    return b

def build(spec,size):
    category=validate(spec,size)
    builder=cabinet(spec,size) if category=='cabinet' else table(spec,size)
    v,f,owner=builder.mesh()
    return v,f,owner,builder.parts
