"""Ground truth written by looking at the photos, before any model answered. Values that a photo cannot decide are left out; several accepted answers are listed."""
KEY={'kaino':'KAINO(カイノ) チェア グレージュ','meraki':'InRoom MERAKI DESK DRESSER','demi':'DEMI(デミ) TVボード W1400','adday':'ADDAY(アディ) ベッド ロータイプ'}
STRUCT={ # product:(main photo index, answers)
'porto':(0,dict(category=['table','desk'],leg_shape=['round'],drawers=[0],doors=[0],top_outline=['half_round'])),
'coccole':(0,dict(category=['table','desk'],legs=[4],leg_shape=['turned'],drawers=[0],doors=[0],top_outline=['rectangle'])),
'greeniche':(3,dict(category=['cabinet'],legs=[4],leg_shape=['straight_square'],drawers=[0],doors=[1],open_compartments=[2],top_outline=['rectangle'])),
'nora':(0,dict(category=['cabinet'],drawers=[1],doors=[1],open_compartments=[2])),
'psf':(0,dict(category=['sofa_or_bench'],legs=[4],leg_shape=['metal_bar','straight_square','round'],seat_cushions=[1],back_cushions=[2],armrests=[2],drawers=[0])),
'sala':(7,dict(category=['cabinet'],legs=[4],leg_shape=['round'],drawers=[4],doors=[1],open_compartments=[0],top_outline=['rectangle'])),
'usm':(0,dict(category=['cabinet'],closed_fronts=[2],open_compartments=[0],top_outline=['rectangle'])),
'flymee':(0,dict(category=['sofa_or_bench'],legs=[4],leg_shape=['round','tapered_round'],seat_cushions=[1],drawers=[0])),
'tron':(0,dict(category=['sofa_or_bench'],leg_shape=['metal_bar'],seat_cushions=[1],back_cushions=[2],armrests=[1],drawers=[0])),
'fika':(0,dict(category=['table','desk'],legs=[4],leg_shape=['tapered_square','tapered_round'],drawers=[0],doors=[0],top_outline=['half_round'])),
'kaino':(1,dict(category=['chair'],legs=[4],leg_shape=['round','tapered_round'],armrests=[0],seat_cushions=[1],drawers=[0])),
'meraki':(0,dict(category=['desk','table'],leg_shape=['panel'],drawers=[2],doors=[0],top_outline=['rectangle'])),
'demi':(1,dict(category=['cabinet'],legs=[4,5],leg_shape=['round','tapered_round'],drawers=[0],doors=[2],open_compartments=[0],top_outline=['oval_or_capsule'])),
'adday':(0,dict(category=['bed'],legs=[4],drawers=[0],headboard=[True])),
'dining':(2,dict(category=['table','desk'],legs=[4],leg_shape=['tapered_square'],drawers=[1],doors=[0],top_outline=['cut_corners']))}
F,B,E,A,N='front','back','end','angled','not_whole'
VIEW={'porto':{0:[A],3:[A],7:[N],8:[N]},'coccole':{0:[A],2:[N],3:[N]},'greeniche':{3:[F],4:[B],5:[E],8:[F],9:[A],10:[N],11:[N]},'nora':{0:[F],5:[N],8:[N]},
'psf':{0:[A],1:[F],2:[A],9:[N],10:[N]},'sala':{0:[F],1:[A],6:[A],7:[F],9:[A],10:[E],11:[B]},'usm':{0:[A],1:[F]},'flymee':{0:[A]},'tron':{0:[F],1:[B]},'fika':{0:[A],9:[N]},
'kaino':{0:[A],1:[A],2:[E],3:[A,B],4:[N],10:[N]},'meraki':{1:[F],4:[N],5:[N]},'demi':{1:[A],2:[E],8:[N],10:[N]},'adday':{0:[A],3:[N]},'dining':{1:[E],2:[F,A],3:[F,A]}}
PAIR=[('porto',0,4,True),('porto',0,8,True),('porto',0,10,False),('porto',0,11,False),('psf',0,2,True),('psf',0,11,False),('usm',0,3,False),('usm',0,1,False),('sala',7,0,True),('sala',7,4,False),('fika',0,9,True),('fika',0,4,False),('demi',1,7,False),('coccole',0,1,False),('flymee',0,1,False),('kaino',1,5,True),('kaino',0,1,True),('tron',0,1,False)]
BOX={('porto',3):[264,356,860,960],('psf',1):[62,268,802,763],('sala',0):[160,258,857,871],('usm',3):[468,522,785,915],('usm',5):[361,372,790,968],('flymee',1):[322,180,888,753],('fika',3):[234,176,836,918],('meraki',1):[221,206,822,902],('demi',4):[120,519,899,872],('kaino',5):[283,225,741,893],('adday',4):[200,385,1000,795],('greeniche',9):[54,325,953,897],('dining',0):[23,130,990,945],('dining',2):[23,100,943,933],('dining',3):[23,70,945,905],('dining',4):[110,130,925,920]}
