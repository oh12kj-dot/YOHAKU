"""Held-out check: five products never used while questions and settings were chosen. Written before any model answered."""
KEY={}
STRUCT={'kruki':(14,dict(category=['chair'],legs=[4],leg_shape=['tapered_round','round'],armrests=[2],drawers=[0],doors=[0],seat_cushions=[1],open_compartments=[0])),
'fumi':(0,dict(category=['sofa_or_bench'],seat_cushions=[1],back_cushions=[2],armrests=[0],drawers=[0],doors=[0],open_compartments=[0])),
'playa':(11,dict(category=['sofa_or_bench'],seat_cushions=[1],back_cushions=[2],armrests=[0],leg_shape=['tapered_round','round'],drawers=[0],doors=[0],open_compartments=[0])),
'hilma':(6,dict(category=['table','desk'],legs=[4],drawers=[0],doors=[0],top_outline=['half_round'],armrests=[0],open_compartments=[0])),
'lunam':(4,dict(category=['chair','sofa_or_bench'],seat_cushions=[1],drawers=[0],doors=[0],open_compartments=[0]))}
F,B,E,A,N='front','back','end','angled','not_whole'
VIEW={'kruki':{0:[N],2:[N],3:[N],6:[N],7:[A],8:[F],9:[N],10:[N],13:[N],14:[A],15:[A,E]},'fumi':{0:[F],3:[N],7:[N],8:[F],10:[N]},'playa':{0:[F,A],1:[N],2:[N],3:[N],4:[N],5:[N],9:[N],11:[F],13:[N],14:[N]},
'hilma':{1:[N],2:[N],3:[N],4:[A],5:[N],6:[A],7:[N],8:[E],9:[N]},'lunam':{0:[A],1:[N],4:[A],5:[A,F],6:[A,B]}}
PAIR=[('kruki',14,8,True),('kruki',14,15,True),('kruki',14,4,False),('kruki',14,11,False),('fumi',0,8,False),('fumi',4,8,True),('fumi',0,3,True),('playa',0,11,True),('playa',0,13,False),('playa',1,2,False),('playa',2,10,True),('hilma',6,4,True),('lunam',0,5,True),('lunam',0,3,False),('lunam',5,6,True),('lunam',4,3,False)]
BOX={('kruki',11):[93,359,424,797],('fumi',8):[97,276,896,818],('fumi',13):[300,482,703,735],('lunam',0):[254,52,890,966],('lunam',2):[312,550,615,932],('lunam',3):[276,493,586,887]}
