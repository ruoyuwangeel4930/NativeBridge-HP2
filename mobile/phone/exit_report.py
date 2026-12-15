"""Check numeric nb-status snapshots for stale looping audio on a game exit."""
import argparse
import json
from pathlib import Path

def report(path):
    rows=[json.loads(line.split('NB_STATUS ',1)[1])
          for line in path.read_text().splitlines() if 'NB_STATUS ' in line]
    if len(rows)<2 or not any(row[10] for row in rows):
        raise ValueError('Need a capture through normal exit, including retirement')
    active=[row for row in rows if not row[10]]
    # Sampling may straddle a refill. Compare only complete observations
    # *after* the last write, up to (but excluding) process retirement.
    tail=[row for row in active if row[5]==rows[-1][5]]
    if len(tail)<2 or not tail[0][5] or tail[-1][6]-tail[0][6]<2:
        raise ValueError('Need two complete revolutions with stable write count')
    first,last=tail[0],tail[-1]
    print(path,'last write count',first[5], 'observed tail',last[0]-first[0],'ms',
          'wraps',last[6]-first[6],'mix bytes',last[8]-first[8],
          'nonzero bytes',last[9]-first[9])
    print('Nonzero byte increases per sample:',[b[9]-a[9] for a,b in zip(tail,tail[1:])])

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('capture',type=Path,nargs='+')
    for path in ap.parse_args().capture:
        report(path)
