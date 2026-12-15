"""Exercise the two real DXVK setters with host storage and no Vulkan driver."""
import os
from pathlib import Path
import subprocess as sp
from zipfile import ZipFile
root=Path(__file__).resolve().parents[2]
src=root/'out/dx-local/dxvk-2.6.1/src'
test=root/'mobile/renderdiag'
dest=root/'out/mobile/renderdiag/constants'
dest.mkdir(parents=True,exist_ok=True)
cache=Path(os.environ.get('ARCHIVES',Path.home()/'Downloads'))
commit='2b1a284f8453baa2bd193709b67e5183074c74ba'
archive=cache/f'dxvk-{commit}.zip'
if not archive.exists(): archive=cache/'dxvk-2.6.1.zip'
with ZipFile(archive) as z:
    assert z.comment==commit.encode()
    path,=[f for f in z.namelist() if f.endswith('/src/d3d9/d3d9_device.cpp')]
    old=z.read(path).decode()
new=(src/'d3d9/d3d9_device.cpp').read_text()
pos=new.index('      // Keep the original path for any extension')
end=new.index('      constSet.maxChangedConstF = std::max',pos)
guard='      if (unlikely(!bufferSlice))\n        return D3DERR_OUTOFVIDEOMEMORY;\n'
assert new.count(guard)==1 and (new[:pos]+new[end:]).replace(guard,'')==old
def extract(content, signature):
    i=content.index(signature)
    return content[content.rindex('  template <',0,i):content.index('\n  }',i)+4]+'\n'
state=(src/'d3d9/d3d9_state.h').read_text()
code=extract(state,'HRESULT UpdateStateConstants(')
for method,source in [('original',old),('candidate',new)]:
    sig='HRESULT D3D9DeviceEx::SetShaderConstants('
    code+=extract(source,sig).replace(sig,'HRESULT Device::'+method+'(')
(dest/'setters.inc').write_text(code)
cc=['clang++','-std=c++20','-O2','-ffp-contract=off','-I'+str(dest),'-isystem',str(src),str(test/'constants.cpp')]
sp.run(cc+['-fsanitize=address,undefined','-fno-sanitize-recover=all','-o',dest/'constants'],check=True)
sp.run([dest/'constants'],check=True)
sp.run(cc+['-DNB_DRIVE','-c','-o',dest/'replay.o'],check=True)
