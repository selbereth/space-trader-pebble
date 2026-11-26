#!/usr/bin/env python3
"""Rule-faithful Python port of main.c (v3: ships, range, shields, wealth-scaled pirates) with persona bots.
Usage: python3 -I sim.py [persona ...]   (default: the 5 standard personas, 4 seeds each = 20 games)
Env overrides for tuning: GRAD IMPACT INTR BD DMAX.  Keep constants in sync with main.c."""
import random, sys, os
NAME=["Food","Water","Ore","Metals","Medicine","Machinery","Luxuries","Arms"]
BASE=[30,20,60,110,200,350,600,450]
HOME=[1,7,6,2,4,0,3,5]
SYS=[(10,10,1,1),(4,14,1,1),(16,12,2,0),(15,3,2,1),(3,4,2,0),(19,18,4,0),(2,19,3,0),(10,19,1,1)]  # x,y,danger,law
ARMS=7; FP=8
IMPACT=int(os.environ.get('IMPACT',2)); GRAD=int(os.environ.get('GRAD',7))
INTR=int(os.environ.get('INTR',2)); DMAX=int(os.environ.get('DMAX',5000)); BD=int(os.environ.get('BD',6))
TRADE_IN=70
#        name       hold fuel gun shld eff flee hull price
SHIPS=[("Skiff",     20, 15,  0,  0,100, 35,  80,    0),
       ("Courier",   20, 22, 12, 20, 80, 60, 100, 3000),
       ("Hauler",    50, 20,  0, 20,100, 25, 120, 4500),
       ("Corvette",  30, 22, 40, 60, 90, 45, 160, 9000),
       ("Freighter", 90, 26, 25, 80,100, 20, 250,22000)]
THRESH=[(2000,"Space Hobo"),(8000,"Peddler"),(20000,"Merchant"),(50000,"Trade Baron")]
def rank(v):
    if v<0: return "Bankrupt"
    for lim,n in THRESH:
        if v<lim: return n
    return "Galactic Magnate"
def td(a,b): return a//b if (a>=0)==(b>0) else -((-a)//b)   # C-style truncating division

class G:
    def __init__(s,seed):
        s.r=random.Random(seed); s.loc=0; s.day=0; s.ship=0; s.hull=80; s.fuel=15; s.shield=0
        s.cash=1500; s.debt=2000; s.bank=0; s.qty=[0]*8; s.avg=[0]*8; s.ev=None; s.dead=False
        s.mkt=[[td(s.target(a,i)*(90+s.r.randrange(21)),100) for i in range(8)] for a in range(8)]
        s.st=dict(pirates=0,won=0,bribes=0,jumps=0,customs=0,fees=0,ships=[])
    S=property(lambda s:SHIPS[s.ship])
    hold=property(lambda s:s.S[1]); tank=property(lambda s:s.S[2]); gun=property(lambda s:s.S[3])
    mshield=property(lambda s:s.S[4]); eff=property(lambda s:s.S[5]); flee=property(lambda s:s.S[6])
    mhull=property(lambda s:s.S[7]); price_=property(lambda s:s.S[8])
    def used(s): return sum(s.qty)
    def dist(s,a,b):
        dx=abs(SYS[a][0]-SYS[b][0]); dy=abs(SYS[a][1]-SYS[b][1]); return max(dx,dy)+min(dx,dy)//2
    def need_base(s,to): return max(1,s.dist(s.loc,to)*s.eff//100)
    def need(s,to): return s.need_base(to)+s.used()//8
    def days(s,to): return 2+s.need(to)//6
    def target(s,sys,i):
        pct=65+GRAD*s.dist(HOME[i],sys)
        if s.ev and s.ev[0]==sys and s.ev[1]==i: pct=td(pct*s.ev[2],100)
        return max(2*FP,td(BASE[i]*FP*pct,100))
    def px(s,i): return (s.mkt[s.loc][i]+FP//2)//FP
    def charge(s,a):
        if s.cash>=a: s.cash-=a
        else: s.debt+=a-s.cash; s.cash=0
    def wage(s): return 2+4*s.ship
    def fee(s): return 15+s.hold
    def damage(s,d):
        a=min(d,s.shield); s.shield-=a; s.hull-=d-a
    def new_day(s):
        s.day+=1; s.debt+=s.debt*INTR//100; s.bank+=s.bank*3//1000; s.charge(s.wage())
        if s.ev and s.day>=s.ev[3]: s.ev=None
        for a in range(8):
            for i in range(8):
                p=s.mkt[a][i]; p+=td(s.target(a,i)-p,8); p+=td((s.r.randrange(7)-3)*p,100)
                s.mkt[a][i]=max(2*FP,p)
        if not s.ev and s.r.randrange(100)<14:
            a=s.r.randrange(8); i=s.r.randrange(8); pct=220 if s.r.randrange(2) else 45
            s.ev=(a,i,pct,s.day+8+s.r.randrange(7)); s.mkt[a][i]=s.target(a,i)
    def banned(s,sys,i): return i==ARMS and SYS[sys][3]
    def buy(s,i,n):
        k=0
        while k<n:
            p=s.px(i)
            if p>s.cash or s.used()>=s.hold: break
            s.avg[i]=(s.avg[i]*s.qty[i]+p)//(s.qty[i]+1); s.qty[i]+=1; s.cash-=p
            m=s.mkt[s.loc][i]; m+=td(m*IMPACT,100); s.mkt[s.loc][i]=min(30000,m); k+=1
    def sell(s,i,n):
        k=0
        while k<n and s.qty[i]>0:
            s.cash+=s.px(i); s.qty[i]-=1
            m=s.mkt[s.loc][i]; m-=td(m*IMPACT,100); s.mkt[s.loc][i]=max(2*FP,m); k+=1
        if not s.qty[i]: s.avg[i]=0
    def cargo_value(s):
        v=0
        for i in range(8):
            m=s.mkt[s.loc][i]
            for _ in range(s.qty[i]): v+=(m+FP//2)//FP; m-=td(m*IMPACT,100)
        return v
    def lose(s,n,d):
        for i in range(8):
            l=s.qty[i]*n//d; s.qty[i]-=l
            if not s.qty[i]: s.avg[i]=0
    def ship_net(s,i): return SHIPS[i][8]-s.price_*TRADE_IN//100
    def buy_ship(s,i):
        net=s.ship_net(i)
        if s.used()>SHIPS[i][1] or (net>0 and s.cash<net): return False
        s.cash-=net; s.hull=s.hull*SHIPS[i][7]//s.mhull; s.ship=i; s.fuel=min(s.fuel,s.tank); s.shield=s.mshield
        s.st['ships'].append((s.day,SHIPS[i][0])); return True
    def worth(s): return s.cash+s.bank-s.debt+s.cargo_value()+s.price_*TRADE_IN//100

def plan_for(g,d,cash,maxload):
    bp=[g.mkt[g.loc][i] for i in range(8)]; sp=[g.target(d,i) for i in range(8)]
    n=[0]*8; space=min(g.hold-g.used(),maxload); prof=0
    while space>0:
        best=None
        for i in range(8):
            if g.banned(g.loc,i) or g.banned(d,i): continue
            b=(bp[i]+FP//2)//FP; s=(sp[i]+FP//2)//FP
            if b>cash: continue
            m=s-b
            if m>0.08*b and (best is None or m>best[0]): best=(m,i,b,s)
        if best is None: break
        m,i,b,s=best
        n[i]+=1; space-=1; cash-=b; prof+=m
        bp[i]+=td(bp[i]*IMPACT,100); sp[i]-=td(sp[i]*IMPACT,100)
    return n,prof

# persona: ladder = ships to move to in order (bought when cash >= net*mult); 'best' = most expensive affordable
PERSONAS={
 'greedy':    dict(name='Greedy Merchant', ladder=[2,4], mult=1.4, keep=(800,2500), mind=0, maxd=99),
 'hoarder':   dict(name='Penny Pincher',   ladder=[],    mult=1.4, keep=(300,1000), mind=0, maxd=99, bank=True),
 'junkie':    dict(name='Upgrade Junkie',  ladder='best',mult=1.1, keep=(3500,3500),  mind=0, maxd=99),
 'courier':   dict(name='Courier Runner',  ladder=[1],   mult=1.4, keep=(800,2500), mind=0, maxd=99),
 'random':    dict(name='Random Drifter',  ladder=[2,4], mult=1.4, keep=(800,2500), mind=0, maxd=99, rand=True),
 'fighter':   dict(name='Bounty Hunter',   ladder=[3,4], mult=1.4, keep=(800,2500), mind=0, maxd=99),
 'short-hop': dict(name='Short Hopper',    ladder=[2,4], mult=1.4, keep=(800,2500), mind=0, maxd=4),
}
STANDARD=['greedy','hoarder','junkie','courier','random']

def play(seed,pn='greedy'):
    P=PERSONAS[pn]; g=G(seed)
    while True:
        if P.get('bank') and g.bank>0: g.cash+=g.bank; g.bank=0
        for i in range(8):
            if g.qty[i] and not g.banned(g.loc,i) and (g.px(i)>=g.avg[i]*0.97 or g.day>=95): g.sell(i,g.qty[i])
        if g.cash<400:
            amt=min(1000,DMAX-g.debt)
            if amt>0: g.cash+=amt; g.debt+=amt
        keep=P['keep'][0] if g.cash<8000 else P['keep'][1]
        if g.debt>0 and g.cash>keep:
            pay=min(g.debt,g.cash-keep); g.cash-=pay; g.debt-=pay
        # ship purchases
        if g.day<80:
            if P['ladder']=='best':
                cands=[i for i in range(len(SHIPS)) if i!=g.ship and g.price_<SHIPS[i][8] and g.cash>g.ship_net(i)*P['mult']]
                if cands: g.buy_ship(max(cands,key=lambda i:SHIPS[i][8]))
            else:
                for i in P['ladder']:
                    if SHIPS[i][8]>g.price_ and g.cash>g.ship_net(i)*P['mult']:
                        if g.buy_ship(i): break
        fp=6+(g.loc*3)%5; rp=4+(g.loc*2)%4
        n=min(g.tank-g.fuel,g.cash//fp); g.fuel+=n; g.cash-=n*fp
        if g.hull<g.mhull*0.7:
            n=min(g.mhull-g.hull,g.cash//rp); g.hull+=n; g.cash-=n*rp
        best=None
        for d in range(8):
            if d==g.loc or g.day+g.days(d)>100: continue
            nb=g.need_base(d)
            if nb>g.fuel: continue
            if not (P['mind']<=g.days(d)<=P['maxd']): continue
            maxload=max(0,(g.fuel-nb)*8+7-g.used())
            reserve=g.fee()+g.wage()*g.days(d)+30
            n,prof=plan_for(g,d,max(0,g.cash-reserve),maxload)
            tot=g.used()+sum(n); nd=nb+tot//8
            score=(prof*(1-0.04*SYS[d][2])-nd*fp-g.fee()-g.wage()*g.days(d))/g.days(d)
            if P.get('rand'): score=g.r.random()
            if best is None or score>best[0]: best=(score,d,n)
        if best is None: break
        _,d,plan=best
        for i in range(8):
            if plan[i]: g.buy(i,plan[i])
        if P.get('bank') and g.cash>300: g.bank+=g.cash-300; g.cash=300
        g.fuel-=g.need(d); g.shield=g.mshield
        for _ in range(g.days(d)): g.new_day()
        g.loc=d; g.st['jumps']+=1; g.charge(g.fee()); g.st['fees']+=g.fee()
        if g.qty[ARMS] and SYS[d][3] and g.r.randrange(100)<40:
            lost=g.qty[ARMS]; g.qty[ARMS]=0; g.avg[ARMS]=0; g.charge(200+lost*20); g.st['customs']+=1
        cv=g.cargo_value()
        r=g.r.randrange(100); pc=6+SYS[d][2]*4+min(10,cv//2500)
        if r<pc:
            g.st['pirates']+=1
            power=25+g.day//3+SYS[d][2]*5+g.r.randrange(30)+min(40,(cv+g.cash)//1500)
            need=power-(g.gun+(g.hull+g.shield)//6); w=(1.0 if need<=0 else 0.0 if need>=35 else (35-need)/35)
            fee=max(100,g.cash//BD); fl=g.flee/100
            opts={'fight':(1-w)*(0.2*g.cash+0.5*cv)-w*150,'flee':(1-fl)*(0.1*g.cash+0.33*cv),
                  'surr':0.5*cv,'bribe':fee if g.cash>=fee else 1e18}
            ch=min(opts,key=opts.get)
            if ch=='fight':
                if g.gun+(g.hull+g.shield)//6+g.r.randrange(35)>=power:
                    g.cash+=100+g.r.randrange(200); g.damage(g.r.randrange(20)); g.st['won']+=1
                else: g.damage(20+g.r.randrange(31)); g.lose(1,2); g.cash-=g.cash//5
            elif ch=='flee':
                if g.r.randrange(100)>=g.flee: g.damage(10+g.r.randrange(16)); g.lose(1,3); g.cash-=g.cash//10
            elif ch=='surr': g.lose(1,2)
            else: g.cash-=fee; g.st['bribes']+=1
        elif r<pc+6:
            g.damage(5+g.r.randrange(15)); g.fuel=max(0,g.fuel-(1+g.r.randrange(3)))
        elif r<pc+13:
            if g.r.randrange(2): g.cash+=100+g.r.randrange(400)
            else:
                gi=g.r.randrange(8); n=min(1+g.r.randrange(8),g.hold-g.used())
                if n>0: g.qty[gi]+=n
        if g.hull<=0: g.dead=True; break
        if g.day>=100: break
    w=(g.cash+g.bank-g.debt) if g.dead else g.worth()
    return w,g

if __name__=="__main__":
    pols=sys.argv[1:] or STANDARD; seeds=[1,2,3,4]; res={}
    for p in pols:
        for sd in seeds:
            w,g=play(sd,p); res.setdefault(p,[]).append(w)
            ships=">".join(x[1] for x in g.st['ships']) or "-"
            print(f"{PERSONAS[p]['name']:16s} seed {sd}: ${w:>9,} {rank(w):17s} {'DESTROYED d%d'%g.day if g.dead else 'ok':13s} "
                  f"ship={SHIPS[g.ship][0]:9s} path={ships} jumps={g.st['jumps']} pir={g.st['pirates']}")
    print()
    for p,v in res.items(): print(f"{PERSONAS[p]['name']:16s} mean ${sum(v)//len(v):>8,}  min ${min(v):,}  max ${max(v):,}")
