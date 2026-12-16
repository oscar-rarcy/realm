# Summarise a folder of 'REALM_VERIFY_ALLAI=1 ./realm --verify ...' outputs
# named a<ais>-s<seed>.txt:  python3 tools/sweep_analyze.py <dir>
import re,glob,os,sys,statistics as st
D=sys.argv[1]
rows=[]
for f in sorted(glob.glob(D+'/a*-s*.txt')):
    t=open(f).read()
    if not t.strip(): continue
    m=re.search(r"ais=(\d+) .*winner=(-?\d+)",t); ais=int(m.group(1)); win=int(m.group(2))
    mm=re.search(r"winTick=(\d+) winKind=(\d+) layout=(\d+)",t)
    wt,wk,lay=map(int,mm.groups())
    clim=int(re.search(r"weather climate=(\d)",t).group(1))
    seats=[]
    for s in re.finditer(r"P(\d) (.+?)\s+era=(\w+)\s+persona=(\d) (alive|DEAD ) peas=(\d+) mil=(\d+) blds=(\d+) farms=(\d+) g/w/f=(-?\d+)/(-?\d+)/(-?\d+) research=(\w+) raids=(\d+) eraT=(\d+)/(\d+) died=(\d+)",t):
        seats.append(dict(p=int(s.group(1))-1,civ=s.group(2).strip(),era=s.group(3),persona=int(s.group(4)),alive=s.group(5)=='alive',
            peas=int(s.group(6)),mil=int(s.group(7)),blds=int(s.group(8)),gold=int(s.group(10)),wood=int(s.group(11)),food=int(s.group(12)),
            raids=int(s.group(14)),t1=int(s.group(15)),t2=int(s.group(16)),died=int(s.group(17))))
    rows.append(dict(f=os.path.basename(f),ais=ais,win=win,wt=wt,wk=wk,lay=lay,clim=clim,seats=seats))
def fmt(ticks): return f"{ticks*80/60000:.1f}m" if ticks else "-"
for n in sorted(set(r['ais'] for r in rows)):
    R=[r for r in rows if r['ais']==n]
    print(f"\n=== {n+1}-player all-AI matches: {len(R)}")
    res=[r for r in R if r['wt']>0]
    print(f"resolved within 36k ticks (3 years, {fmt(36000)}): {len(res)}/{len(R)}; conquest={sum(r['wk']==1 for r in res)} sites={sum(r['wk']==2 for r in res)}")
    if res: print(f"  match length median {fmt(st.median(r['wt'] for r in res))}  min {fmt(min(r['wt'] for r in res))} max {fmt(max(r['wt'] for r in res))}")
    S=[s for r in R for s in r['seats']]
    t1=[s['t1'] for s in S if s['t1']]; t2=[s['t2'] for s in S if s['t2']]
    print(f"  seats reaching Township {len(t1)}/{len(S)} (median {fmt(st.median(t1)) if t1 else '-'}), Stronghold {len(t2)}/{len(S)} (median {fmt(st.median(t2)) if t2 else '-'})")
    deaths=[s for s in S if s['died']]
    print(f"  eliminated seats {len(deaths)}/{len(S)}; died still in Hamlet: {sum(1 for s in deaths if s['era']=='Hamlet')}; first death median {fmt(st.median(min(s['died'] for s in r['seats'] if s['died']) for r in R if any(s['died'] for s in r['seats'])))}")
    early=[s['died'] for s in deaths if s['died']<12000]
    print(f"  eliminated inside year 1: {len(early)}")
    hp=sum(1 for s in deaths if s['era']=='Hamlet')
    print(f"  share of eliminations still in Hamlet: {100*hp//max(1,len(deaths))}%")
    # Did the match live to see its first winter? (set WINTER_TICK if the
    # campaign doesn't start at the beginning of spring)
    wtick=int(os.environ.get('WINTER_TICK','9000'))
    sw=sum(1 for r in R if r['wt']==0 or r['wt']>=wtick)
    print(f"  matches that reached the first winter ({fmt(wtick)}): {sw}/{len(R)}")
    # wins by civ / persona
    from collections import Counter
    wc=Counter(); pc=Counter(); cc=Counter(); pp=Counter()
    for r in R:
        for s in r['seats']:
            cc[s['civ']]+=1; pp[s['persona']]+=1
            if r['wt'] and s['p']==r['win']: wc[s['civ']]+=1; pc[s['persona']]+=1
    print("  wins by civ:", {k:f"{wc[k]}/{cc[k]}" for k in cc})
    print("  wins by persona (1 Raider 2 Builder 3 Warlord):", {k:f"{pc[k]}/{pp[k]}" for k in sorted(pp)})
    # seat 0 bias
    w0=sum(1 for r in res if r['win']==0); print(f"  seat-0 wins {w0}/{len(res)} (fair = {len(res)/(n+1):.1f})")
    # hoards of the survivors
    surv=[s for r in R for s in r['seats'] if s['alive']]
    if surv: print(f"  survivor hoard median gold {st.median(s['gold'] for s in surv)} wood {st.median(s['wood'] for s in surv)} food {st.median(s['food'] for s in surv)}; army median {st.median(s['mil'] for s in surv)} peasants {st.median(s['peas'] for s in surv)}")
    print("  raids total", sum(s['raids'] for s in S))
