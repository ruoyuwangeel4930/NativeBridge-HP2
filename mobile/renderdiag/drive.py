"""Private Mac dry run. Check each full VB write and both VS register states."""
import os, subprocess as sp
from pathlib import Path
os.chdir(Path(__file__).resolve().parents[2])
d=Path('out/mobile/v078/drive')
d.mkdir(parents=True,exist_ok=True)
(d/'objects.txt').write_bytes(Path('out/mobile/mac/objects.txt').read_bytes())
def sub(s,old,new):
    assert s.count(old)==1,old
    return s.replace(old,new)
s=Path('hp2/d3d8.c').read_text()
s=sub(s,'#include "hp2.h"','''#include "hp2.h"
#include <assert.h>
extern void nb_vs_write(unsigned,const void*,unsigned);
extern void nb_vs_draw(void);
extern void nb_vs_stats(void);
static int sample(void){ return hp2_frames>=2100 && hp2_frames<2800; }
#define HP2_COUNT_DRAW() do { if(sample()) nb_vs_draw(); } while(0)
static unsigned renames, checked, nbytes, other_locks;
''')
s=sub(s,'    HRESULT hr = self->lpVtbl->SetVertexShaderConstant','''    if(sample()) nb_vs_write(reg,data,count);
    HRESULT hr = self->lpVtbl->SetVertexShaderConstant''')
s=sub(s,'        if (rename && FAILED(hr)) {','''        if (sample()) {
            if (rename) {
                assert(SUCCEEDED(hr) && p);
                memset(p, 0xa5, n);
                renames++;
            } else other_locks++;
        }
        if (rename && FAILED(hr)) {''')
s=sub(s,'        l->held--;','''        if(sample() && o->stream_vb && !l->read_only && l->hi==o->bytes && !l->lo) {
            assert(!memcmp(l->host,hle_ptr(l->va),o->bytes));
            checked++;
            nbytes+=o->bytes;
        }
        l->held--;''')
s=sub(s,'    hp2_frames++;','''    hp2_frames++;
    if (hp2_frames==2800) {
        fprintf(stderr,"STREAM full=%u verified=%u bytes=%u other=%u\\n",renames,checked,nbytes,other_locks);
        nb_vs_stats();
        assert(renames && renames==checked);
    }''')
(d/'d3d8.c').write_text(s)
(d/'run.c').write_text(sub(Path('mobile/run.c').read_text(),'1600,720','2394,1083'))
for name in ['test','mac']:
    s=Path('mobile/'+name+'.sh').read_text().replace('cd "$(dirname "$0")/.."','').replace('out/mobile/mac',str(d))
    if name=='mac':
        s=sub(s,'hp2/{d3d8,null8}.c','"$dest/d3d8.c" hp2/null8.c')
        s=sub(s,'mobile/{run,seh,hostmain}.c','-Imobile "$dest/run.c" mobile/{seh,hostmain}.c out/mobile/renderdiag/constants/replay.o -lc++')
        s=sub(s,'bash mobile/test.sh','bash '+str(d/'test.sh'))
    (d/(name+'.sh')).write_text(s)
sp.run(['bash',d/'mac.sh','run','3100'],env={**os.environ,'NB_SCRIPT':'1','HLE_FILETRACE':'1','PYTHONDONTWRITEBYTECODE':'1'},check=True)
