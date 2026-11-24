"""Conservative rigid alignment of strongly orthogonal furniture surfaces."""
import numpy as np

# Yaw-only fallback: share of upright face area within +-3 degrees of one direction (mod 90). A uniform spread
# gives 7/90=0.08; boxes give >0.8; a table with a cylinder leg and round top still gives 0.6.
YAW_MIN_UPRIGHT=.2
YAW_MIN_PEAK=.35
YAW_MIN_DEGREES=1.

def dominant_yaw(n,w):
    """Signed angle (degrees, within +-45) of the dominant upright-plane direction modulo 90, and its support."""
    angle=np.degrees(np.arctan2(n[:,1],n[:,0]))%90
    hist,_=np.histogram(angle,bins=90,range=(0,90),weights=w);hist=hist/max(w.sum(),1e-12)
    window=np.convolve(np.r_[hist[-3:],hist,hist[:3]],np.ones(7),'valid')
    peak=int(np.argmax(window));support=float(window[peak])
    near=np.abs((angle-peak-.5+45)%90-45)<=3.5      # refine: weighted circular mean inside the window
    offset=float(np.sum(w[near]*((angle[near]-peak-.5+45)%90-45))/max(w[near].sum(),1e-12))
    yaw=(peak+.5+offset+45)%90-45
    return float(yaw),support

def align(vertices,faces):
    v=np.asarray(vertices,np.float64);f=np.asarray(faces,np.int64)
    cross=np.cross(v[f[:,1]]-v[f[:,0]],v[f[:,2]]-v[f[:,0]])
    area=np.linalg.norm(cross,axis=1);keep=area>1e-12
    n=cross[keep]/area[keep,None];w=area[keep];w=w/w.sum()
    identity=np.eye(3)
    vertical=np.abs(n[:,2])<.3;horizontal=np.abs(n[:,2])>.94
    def reject(reason):
        # A rigid turn about the vertical axis cannot distort the shape. Without it, the per-axis dimension
        # fit stretches a yawed object along x/y and skews it (a single 3/4-view photo yields a yawed shape).
        yaw,support=dominant_yaw(n[vertical],w[vertical]) if w[vertical].sum()>=YAW_MIN_UPRIGHT else (0.,0.)
        report=dict(applied=False,reason=reason,rotation=identity.tolist(),yawPeakSupport=support)
        if support>=YAW_MIN_PEAK and abs(yaw)>=YAW_MIN_DEGREES:
            c,s=np.cos(np.deg2rad(yaw)),np.sin(np.deg2rad(yaw));rotation=np.array([[c,-s,0],[s,c,0],[0,0,1.]])
            report.update(applied=True,reason=reason+'; dominant-upright-plane-yaw',rotation=rotation.tolist(),yawCorrectionDegrees=float(-yaw),uprightCorrectionDegrees=0.,cameraGeometryConfirmed=False)
            return v@rotation,report
        return v.copy(),report
    if w[vertical].sum()<.35 or w[horizontal].sum()<.12:return reject('insufficient-upright-planar-support')
    angle=np.arctan2(n[vertical,1],n[vertical,0])
    moment=np.sum(w[vertical]*np.exp(4j*angle))/w[vertical].sum()
    if abs(moment)<.72:return reject('ambiguous-horizontal-axes')
    yaw=np.angle(moment)/4
    c,s=np.cos(yaw),np.sin(yaw);rotation=np.array([[c,-s,0],[s,c,0],[0,0,1.]])
    # Row vectors rotate toward their nearest signed canonical axis. Robustly
    # trim bevels/curved parts, then solve one proper rotation (never a shear).
    for _ in range(5):
        moved=n@rotation;axis=np.argmax(np.abs(moved),axis=1)
        target=np.eye(3)[axis]*np.sign(moved[np.arange(len(n)),axis,None])
        dot=np.sum(moved*target,axis=1);accepted=dot>np.cos(np.deg2rad(15))
        weights=w*accepted*np.maximum(dot,0)**8
        u,_,vh=np.linalg.svd(n.T@(weights[:,None]*target))
        fix=np.eye(3);fix[2,2]=np.linalg.det(u@vh);rotation=u@fix@vh
    moved=n@rotation;axis=np.argmax(np.abs(moved),axis=1)
    dot=np.max(np.abs(moved),axis=1);accepted=dot>np.cos(np.deg2rad(12))
    support=float(w[accepted].sum());families=[float(w[accepted&(axis==i)].sum()) for i in range(3)]
    before=float(np.sum(w*(1-np.max(np.abs(n),axis=1))))
    after=float(np.sum(w*(1-dot)))
    tilt=float(np.degrees(np.arccos(np.clip(rotation[2,2],-1,1))))
    yaw_degrees=float(np.degrees(np.arctan2(rotation[1,0],rotation[0,0])))
    report=dict(applied=False,reason='',rotation=rotation.tolist(),planeSupport=support,axisSupport=families,
        residualBefore=before,residualAfter=after,uprightCorrectionDegrees=tilt,yawCorrectionDegrees=yaw_degrees)
    report['cameraGeometryConfirmed']=bool(support>=.72 and min(families)>=.10 and tilt<=10 and abs(yaw_degrees)<=45 and after<.03 and (after<=before*.75 or before<.02))
    if support<.72 or min(families)<.10 or tilt>10 or abs(yaw_degrees)>45 or after>before*.75:
        corrected,fallback=reject('insufficient-rigid-alignment-confidence')
        report.update(fallback);return corrected,report
    report.update(applied=True,reason='supported-orthogonal-planes')
    return v@rotation,report
