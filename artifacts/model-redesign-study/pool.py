import json,itertools,random,truth as A,truth2 as B
P={'Gemma12B':('g4-12b-s-img','g4-12b-img-H'),'Gemma26B':('g4-26b-s-img','g4-26b-img-H'),'Qwen35B':('q36-35b-s','q36-35b-H'),'Qwen9B':('q35-9b-q4-s','q35-9b-q4-H'),'Qwen4Bq8':('q3vl4b-q8-s','q3vl4b-q8-H'),'current':('q3vl4b-now-s','q3vl4b-now-H')}
def items(r,G):
    o={};a=r['answers']
    for n,(i,d) in G.STRUCT.items():
        x=a['struct'][n]
        for k,v in d.items():
            g=(x.get('drawers',-9)+x.get('doors',-9)) if k=='closed_fronts' else x.get(k);o[n,k]=int(g in v)
    for n,d in G.VIEW.items():
        for i,v in d.items():o[n,'view',i]=int(a['view'][f'{n}{i}'] in v)
    for (n,i,j,v),x in zip(G.PAIR,a['pair']):o[n,'pair',i,j]=int(x[3] is v)
    for x in a['box']:o[x[0],'box',x[1]]=int(x[3]>=.7)
    return o
R={};F={}
for m,(t,h) in P.items():
    r={};f={}
    for tag,G in ((t,A),(h,B)):
        j=json.load(open(f'result-{tag}.json',encoding='utf-8'));r.update(items(j,G))
        for k,v in j['field'].items():
            a,b=map(int,v.split('/'));f.setdefault(k,[0,0]);f[k][0]+=a;f[k][1]+=b
    R[m]=r;F[m]=f;print(m,sum(r.values()),len(r),round(100*sum(r.values())/len(r),1))
prods=sorted({k[0] for k in R['current']});print(len(prods))
random.seed(1);ref='Gemma12B'
by={p:[k for k in R[ref] if k[0]==p] for p in prods}
for m in P:
    if m==ref:continue
    b=sum(R[ref][k]>R[m][k] for k in R[ref]);c=sum(R[ref][k]<R[m][k] for k in R[ref]);D=[]
    for _ in range(3000):
        s=random.choices(prods,k=len(prods));kk=[k for p in s for k in by[p]];D.append(100*sum(R[ref][k]-R[m][k] for k in kk)/len(kk))
    D.sort();print(ref,'vs',m,b,c,'diff 95%',round(D[75],1),round(D[2924],1))
ks=sorted({k for f in F.values() for k in f});print(list(P))
for k in ks:print(k,[f"{F[m].get(k,[0,0])[0]}/{F[m].get(k,[0,0])[1]}" for m in P])
# oracle majority
for c in itertools.combinations(P,3):
    s=sum(sum(R[m][k] for m in c)>=2 for k in R[ref]);print('2of3',c,round(100*s/len(R[ref]),1)) if 'current' not in c else 0
