"""Preserve whole-object proportions when a supplier gives component height only."""
import re

def component_height_evidence(source):
    text=source.get('alternateConfiguration','')
    explicit=re.search(r'上記は[^。\n]{0,30}(?:本体|ベース|座面)[^。\n]{0,20}(?:サイズ|寸法)|高さ(?:は|：)[^。\n]{0,15}(?:座面|ベース|本体)',text)
    if not explicit:return None
    if not re.search(r'背(?:山部|クッション|もたれ)[^\n]{0,100}高さ\s*[0-9]',text):
        raise ValueError('掲載高さが部分寸法のため、組み立てた全体の寸法を確認できません。全体を押し縮めて生成する処理は中止しました。')
    return text.strip()[:1000]

def fit_dimensions(source, span):
    import numpy as np
    span=np.asarray(span,dtype=float)
    dims=np.array([source['dimensions'][k] for k in ['widthMm','depthMm','heightMm']],dtype=float)
    if span.shape!=(3,) or not np.isfinite(span).all() or (span<=.01).any():raise ValueError('生成形状の外寸が不正です。')
    evidence=component_height_evidence(source)
    if not evidence:return dims,None
    fitted=dims.copy();fitted[2]=span[2]*dims[0]/span[0]
    if not dims[2]<fitted[2]<=min(30000,dims[2]*4):raise ValueError('部分寸法と生成形状の全高が整合しません。')
    scale=fitted/span
    record=dict(heightScope='component',method='partial-height-width-reference',evidence=evidence,
        sourceSizeMm=dims.tolist(),rawAlignedSpan=span.tolist(),axisScale=scale.tolist(),
        fittedSizeMm=fitted.tolist(),estimatedAxes=['height'])
    return fitted,record
