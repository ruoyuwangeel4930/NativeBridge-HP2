"""Compare successful game Presents with observed SurfaceView display intervals."""
import argparse
import csv
from itertools import pairwise
import math
import statistics as st
from pathlib import Path

def samples(path):
    lines=(s.split("NB_FRAME ",1)[-1].strip() for s in path.read_text().splitlines())
    rows=[s for s in lines if s.startswith("id,elapsed_us,") or (s and s[0].isdigit() and ',' in s)]
    if not rows or not rows[0].startswith('id,'):
        raise SystemExit(f'No NB_FRAME header in {path}')
    width=rows[0].count(',')+1
    if width not in (9,12,14,23,31) or any(s.count(',')!=width-1 for s in rows):
        raise SystemExit(f'Unexpected NB_FRAME column count in {path}')
    return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(rows)]

def pct(xs,q):
    return sorted(xs)[math.ceil(q*len(xs))-1]

def brief(rows,hz):
    dt=[r['elapsed_us']/1000 for r in rows]
    def avg(key): return st.mean(r[key] for r in rows)/1000
    def tail(q): return pct(dt,q)
    budget=''
    if 'pace_us' in rows[0]:
        active=[(r['elapsed_us']-r['pace_us'])/1000 for r in rows]
        budget=(f"  excl. pacing p99/max {pct(active,.99):.2f}/{max(active):.2f} ms"
                f" over budget {sum(x>1000/hz for x in active)}/{len(active)}")
    if 'yield_us' in rows[0]:
        yielded=[r['yield_us']/1000 for r in rows]
        budget+=(f"  HLE yields/frame {st.mean(r['yields'] for r in rows):.1f}"
                 f"  yield ms/frame mean/p99 {st.mean(yielded):.2f}/{pct(yielded,.99):.2f}"
                 f"  longest yield {max(r['max_yield_us'] for r in rows)/1000:.2f} ms"
                 f"  driving {sum(r['phase']==1 for r in rows)}/{len(rows)}")
    if 'vb_locks' in rows[0]:
        locks=[r['vb_lock_us']/1000 for r in rows]
        pairs=[(r['first_draw_core'],r['pre_present_core']) for r in rows
               if r['first_draw_core']>=0 and r['pre_present_core']>=0]
        changed=f"{sum(a!=b for a,b in pairs)}/{len(pairs)}" if pairs else "n/a"
        budget+=(f"  VB locks/discards/retries {sum(r['vb_locks'] for r in rows)}/"
                 f"{sum(r['vb_discards'] for r in rows)}/{sum(r['vb_fallbacks'] for r in rows)}"
                 f"  discarded bytes {sum(r['vb_bytes'] for r in rows)}"
                 f"  VB lock ms/frame mean/p99 {st.mean(locks):.3f}/{pct(locks,.99):.3f}"
                 f"  longest lock {max(r['vb_max_lock_us'] for r in rows)/1000:.3f} ms"
                 f"  different endpoint cores {changed}")
    return (f"{len(dt):4d} frames {sum(dt)/1000:5.2f}s  {1000/st.mean(dt):6.1f} FPS  "
            f"p50/p95/p99/max {tail(.5):5.2f}/{tail(.95):5.2f}/{tail(.99):5.2f}/{max(dt):6.2f} ms  "
            f">{1000/hz:.2f}ms {sum(t>1000/hz for t in dt):3d}  "
            f"CPU {avg('cpu_us'):5.2f}  Present {avg('present_us'):5.2f}  "
            f"lock {avg('reacquire_us'):4.2f}  waits {avg('waits_us'):4.2f}  "
            f"draws {st.mean(r['draws'] for r in rows):4.0f}" +
            (f"  I/O {avg('io_us'):4.2f}  pacing {avg('pace_us'):5.2f}" if 'io_us' in rows[0] else '') + budget)

def surface_runs(path,start,end):
    """Return continuous runs of actual display times (ns) inside [start,end) ms."""
    stamps=set()
    pairs=set()
    ready={}
    previous=None
    with path.open() as trace:
        for line in trace:
            cols=line.split()
            # Each raw --latency query starts with a refresh period. TICK,
            # other metadata, truncated rows and pending fences also break
            # adjacency. Never infer a dropped frame across these boundaries.
            if len(cols)!=3 or not all(c.isdigit() for c in cols):
                previous=None
                continue
            t=int(cols[1])
            if not (0<t<2**63-1 and start*1000000<=t<end*1000000):
                previous=None
                continue
            stamps.add(t)
            if previous is not None and t>previous:
                pairs.add((previous,t))
            previous=t
            if 0<int(cols[2])<=t:
                ready[t]=(t-int(cols[2]))/1000000
    # Merge overlapping histories only along observed edges. A later query
    # may resolve a previously pending frame between two older timestamps.
    runs=[]
    for t in sorted(stamps):
        if not runs or (runs[-1][-1],t) not in pairs:
            runs.append([])
        runs[-1].append(t)
    return runs,ready

def worst_second(times):
    # In a continuous run, counts can only decrease when the left boundary
    # passes a presentation. Count (t,t+1s] even when the next frame is >1s away.
    right=0
    worst=None
    for left,t in enumerate(times):
        limit=t+1000000000
        if limit>times[-1]: break
        while right<len(times) and times[right]<=limit:
            right+=1
        count=right-left-1
        if worst is None or count<worst: worst=count
    return worst

def display(path,start,end,hz):
    runs,ready=surface_runs(path,start,end)
    if not runs:
        raise SystemExit('No matching SurfaceView timestamps for this interval')
    unobserved=sum(b[0]-a[-1] for a,b in pairwise(runs))
    print(f'SurfaceView observation breaks {len(runs)-1}, {unobserved/1e9:.3f}s excluded')
    gaps=[]
    longest=0
    for run in runs:
        streak=0
        for a,b in pairwise(run):
            dt=(b-a)/1000000
            gaps.append(dt)
            streak=streak+1 if dt>1500/hz else 0
            longest=max(longest,streak)
    if not gaps:
        print('No adjacent SurfaceView timestamps for this interval')
        return
    missed=sum(max(0,math.floor(dt*hz/1000+.5)-1) for dt in gaps)
    worst=min((n for run in runs if (n:=worst_second(run)) is not None),default=None)
    print(f'SurfaceView {sum(gaps)/1000:.2f}s, {1000/st.mean(gaps):.2f} FPS, '
          f'{sum(x>1500/hz for x in gaps)}/{len(gaps)} intervals > {1500/hz:.2f} ms, max {max(gaps):.2f} ms')
    print(f'Estimated missed refreshes {missed}, longest slow streak {longest}, '
          f'worst rolling 1s {str(worst)+" frames" if worst is not None else "n/a"}')
    if ready:
        print(f'Median ready to actual display {st.median(ready.values()):.2f} ms '
              f'({len(ready)}/{sum(map(len,runs))} timestamps)')

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('capture',type=Path)
    ap.add_argument('--after',type=Path,help='exclude frames through the last ID of a previous capture')
    ap.add_argument('--hz',type=float,default=60.0)
    ap.add_argument('--surface',type=Path,help='matching raw SurfaceFlinger --latency samples or TICK log')
    ap.add_argument('--range',type=float,nargs=2,metavar=('START','END'),help='seconds after previous capture or first retained sample')
    ap.add_argument('--seconds',action='store_true')
    ap.add_argument('--worst',type=int,default=5)
    args=ap.parse_args()
    rows=samples(args.capture)
    if not rows: ap.error('No completed frames in the capture')
    origin=rows[0]['end_ms']
    start=origin
    if args.after:
        earlier=samples(args.after)
        if earlier:
            origin=earlier[-1]['end_ms']
            start=origin
            last=earlier[-1]['id']
            rows=[r for r in rows if r['id']>last]
            if rows and rows[0]['id']!=last+1:
                print('Gap since prior capture, reporting retained frames only.')
                start=rows[0]['end_ms']
    end=rows[-1]['end_ms']+1 if rows else origin
    if args.range:
        start=max(start,origin+args.range[0]*1000)
        end=min(end,origin+args.range[1]*1000)
        rows=[r for r in rows if start<=r['end_ms']<end]
    if not rows or not math.isfinite(args.hz) or args.hz<=0:
        ap.error('Enable the FPS display and capture completed frames. Supply a positive refresh rate.')
    print(args.capture,brief(rows,args.hz))
    if args.surface: display(args.surface,start,end,args.hz)
    if args.seconds:
        groups={}
        t=0
        for row in rows:
            groups.setdefault(t//1000000,[]).append(row)
            t+=row['elapsed_us']
        for sec,group in groups.items():
            print(f'{sec:3d}s',brief(group,args.hz))
    if args.worst>0:
        print(','.join(rows[0]))
        for r in sorted(rows,key=lambda r:-r['elapsed_us'])[:args.worst]:
            print(','.join(str(v) for v in r.values()))

if __name__=='__main__':
    main()
