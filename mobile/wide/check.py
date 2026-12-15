"""Run the current translation's camera and mode selection in an isolated address space."""
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
os.chdir(root)
gen = Path(os.environ.get("NB_SOURCE","out/mobile/translation"))/"gen"
if not gen.is_dir():
    gen = Path("out/mobile/translation/gen")
ext = Path("out/mobile/extended")
pc = Path("out/upstream/pcrecomp-main/runtime/recomp32")

def car_scene(path):
    data=path.read_bytes()
    at=16
    for _ in range(struct.unpack_from(">I",data,8)[0]):
        start,size=struct.unpack_from(">II",data,at)
        end=data.index(0,at+8)
        if data[at+8:end].lower()==b"pc\\pc.scn.carselect":
            return data[start:start+size].decode("latin1").replace("\r","")
        at=end+1
    raise AssertionError("Car Select missing")

def check_floor(exe,tmp):
    game=Path("out/mobile/data/game")
    archive=Path("FrontEnd/gui/GUI.viv")
    if not (game/archive).is_file():
        print("No packed PC data, skipping showroom layout test")
        return
    for w,h in ((2160,1215),(2680,1206),(2688,1216),(2394,1083),(800,600)):
        subprocess.run([exe,game,tmp,str(w),str(h)],check=True)
        width=(w*600+h//2)//h
        if width==800:
            assert not (tmp/archive).exists()
            continue
        scene=car_scene(tmp/archive)
        for name,y,height,alpha,end in (("plat2",340,140,0,132),("plat1",480,120,132,232)):
            part=scene.split(f"[{name}.GImageBox]\n")[1].split("\n[")[0]
            assert f"GUI.mBounds=[0, {y}] {width}, {height}\n" in part
            for corner,x in (("UL",alpha),("UR",alpha),("BL",end),("BR",end)):
                assert f"GImageBox.mColor{corner}=[{x}, 0, 0, 0]" in part
        assert "EAGLWidget.mMirrorImage=1" in scene
        assert re.search(r"\[<TRANY>\.ToggleButton\].*?GUI.mBounds=\[\d+, 241\] 182, 21",scene,re.S)
    print("Showroom floor, mirror and transmission at 16:9, 20:9 and native, 4:3 restoration passed")

with tempfile.TemporaryDirectory(dir="out/mobile") as tmp:
    with (Path(tmp)/"projection.inc").open("w") as file:
        for folder, unit, fn in ((ext, 2, "0040D620"), (ext, 60, "0053F280"),
                                 (gen, 63, "0054D6A0"), (gen, 107, "00600673")):
            code = (folder/f"recomp_{unit:04d}.c").read_text()
            a = code.index("void sub_" + fn + "(void) {")
            b = code.index("\n}",a) + 2
            file.write(code[a:b] + "\n")
    exe = Path(tmp)/"projection"
    subprocess.run(["clang","-std=gnu11","-O1","-fwrapv","-ffp-contract=off",
                    "-fno-strict-aliasing","-DRECOMP_LOCAL_REGS","-DRECOMP_X87_RING",
                    "-DRECOMP_X87_LOCAL","-I",tmp,"-I",pc,"-I",gen,
                    "mobile/wide/test.c","mobile/wide/wide.c","-lm","-o",exe],check=True)
    subprocess.run([exe],check=True)
    check_floor(exe,Path(tmp))
