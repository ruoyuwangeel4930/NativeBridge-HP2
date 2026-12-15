#!/bin/bash
# Local build only. --java prepares the cache, --verify checks a previous build.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
if [[ -z "${JAVA_HOME:-}" && -x /opt/homebrew/opt/openjdk@17/bin/java ]]; then
  export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
fi
export PATH="${JAVA_HOME:?Set JAVA_HOME to JDK 17}/bin:$PATH"
exec python3.11 -I - "$@" <<'PY'
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path

args = argparse.ArgumentParser()
mode = args.add_mutually_exclusive_group()
mode.add_argument('--java', action='store_true', help='build and cache resources and DEX only')
mode.add_argument('--verify', action='store_true', help='check local APK against the current inputs')
opt = args.parse_args()
out = Path('out/mobile')
out.mkdir(parents=True,exist_ok=True)
apk = out/'HP2-ARM64-v078.apk'
store = Path(os.environ.get('NB_SIGNING_DIR', Path.home()/'.config/nativebridge-hp2/signing'))
sdk = Path(os.getenv('ANDROID_HOME') or os.getenv('ANDROID_SDK_ROOT') or Path.home()/'Library/Android/sdk')
ndk = Path(os.getenv('ANDROID_NDK_HOME') or sdk/'ndk/27.1.12297006')
tools = sdk/'build-tools/35.0.0'
host = {'Darwin':'darwin-x86_64','Linux':'linux-x86_64'}[os.uname().sysname]
readelf = ndk/'toolchains/llvm/prebuilt'/host/'bin/llvm-readelf'
sdl = Path('out/deps/SDL-release-3.4.10/android-project/app/src/main/java/org/libsdl/app')
dx = Path('out/dx-local')
base = Path('mobile/app')
# Android installation ID is independent of the original Java/JNI namespace.
app_id = 'dev.nativebridge.nfshp2'
activity = 'dev.nativebridge.racer.MainActivity'
jni = ['SDL_main'] + ['Java_'+activity.replace('.','_')+'_'+suffix for suffix in ('controls','frameRate','frameHistory','frameStatus','frameTick','uiState')]
asset = out/'data/assets/retail.nbp'
abi = 'arm64-v8a'

def need(ok, why):
    if not ok: raise SystemExit('package: '+str(why))

def run(*cmd):
    return subprocess.check_output(cmd, text=True, encoding='utf8', errors='replace')

def digest(p):
    with p.open('rb') as f:
        return hashlib.file_digest(f,'sha256').hexdigest()

def java():
    # Hash source and tool contents so edited files with old timestamps invalidate the cache.
    h = hashlib.sha256()
    sources = [base/'AndroidManifest.xml', base/'check.sh', tools/'aapt2', tools/'lib/d8.jar',
               tools/'core-lambda-stubs.jar',sdk/'platforms/android-35/android.jar',
               Path(os.environ['JAVA_HOME'])/'release', *sdl.glob('*.java')]
    for folder in ('res','src','tests'):
        sources += [p for p in (base/folder).rglob('*') if p.is_file()]
    for p in sorted(sources):
        h.update(str(p).encode()+b'\0'+bytes.fromhex(digest(p)))
    cache = out/'java-cache'/h.hexdigest()
    if not cache.is_dir():
        cache.parent.mkdir(exist_ok=True)
        # check.sh invokes aapt2, javac and d8, and exercises the Java pad layout.
        log = run('bash',base/'check.sh')
        print(log,end='',flush=True)
        build = Path(log.splitlines()[0])
        need(build.resolve().parent==(out/'uicheck').resolve(),'unknown Java build path')
        with tempfile.TemporaryDirectory(dir=cache.parent) as t:
            pending = Path(t)/'java'
            pending.mkdir()
            shutil.copyfile(build/'base.apk',pending/'base.apk')
            shutil.copyfile(build/'dex/classes.dex',pending/'classes.dex')
            (pending/'sha.json').write_text(json.dumps({n:digest(pending/n) for n in ('base.apk','classes.dex')}))
            if not cache.is_dir(): pending.rename(cache)
    else:
        print('Java cache hit',cache.name[:12],flush=True)
    hashes = json.loads((cache/'sha.json').read_text())
    for n in ('base.apk','classes.dex'):
        need(digest(cache/n)==hashes[n],'damaged Java cache: '+str(cache))
    text = run(tools/'dexdump',cache/'classes.dex')
    block = text.split("Class descriptor  : 'Ldev/nativebridge/racer/MainActivity;'",1)
    need(len(block)==2,'activity missing from DEX')
    methods = block[1].split('Class descriptor  :',1)[0]
    for name,sig in [('controls','(III)V'),('frameRate','(Z)I'),('frameHistory','()[I'),('frameStatus','()[J'),('frameTick','(J)V'),('uiState','()J'),('resolutionChanged','(Ljava/lang/String;)V'),('graphicsClosed','()V'),('gameReady','()V'),('gameFinished','()V'),('reportError','(Ljava/lang/String;)V')]:
        pattern = r"name\s*:\s*'"+name+r"'\s*type\s*:\s*'"+re.escape(sig)+r"'\s*access[^\n]*"
        match = re.search(pattern,methods)
        need(match and ('STATIC NATIVE' if name in ('controls','frameRate','frameHistory','frameStatus','frameTick','uiState') else 'PUBLIC') in match.group(0),name+' signature')
    print('Java, DEX and JNI declarations verified.',flush=True)
    return cache

cache = java()
if opt.java: raise SystemExit(0)

libs = {name:dx/abi/name for name in ('libSDL3.so','libdxvk_d3d8.so','libdxvk_d3d9.so','libc++_shared.so')}
libs['libmain.so'] = out/'disc/libmain.so'
notices = {p.name:p for p in (dx/'notices').iterdir() if p.is_file() and p.suffix in {'.txt','.md'}}
need({'DXVK.txt','SDL3.txt','MinGW-w64.txt','MODIFICATIONS.txt'}<=set(notices),'missing dependency notices')
notices['PCRecomp.txt'] = Path('out/upstream/pcrecomp-main/LICENSE')
payload = {'classes.dex':cache/'classes.dex','assets/retail.nbp':asset}
payload.update({'lib/'+abi+'/'+name:p for name,p in libs.items()})
payload.update({'assets/notices/'+name:p for name,p in notices.items()})
for p in payload.values():
    need(p.is_file() and not p.is_symlink() and p.stat().st_size>0,'missing or invalid input '+str(p))
dx_report = json.loads((dx/'verified.json').read_text())
need(dx_report.get('allocation_pool_locking') is True,'expected synchronized DXVK allocation pool')
need(dx_report.get('prefer_opaque_rgba8_sdr') is True,'rebuild DXVK for opaque RGBA8 presentation')
need(dx_report.get('skip_unchanged_float_constants') is True,'rebuild DXVK with float register comparison')
need(dx_report.get('preserve_map_on_discard_failure') is True,'rebuild DXVK with transactional buffer remapping')
need(dx_report['api']==28 and dx_report['target']==abi,'DXVK ABI/API')
system_libs = {p.name for p in (readelf.parent.parent/'sysroot/usr/lib/aarch64-linux-android/28').glob('*.so')}
library_info = {}
for name,p in libs.items():
    meta = run(readelf,'-h','-lW','-d','-n',p)
    need('ELF64' in meta and 'AArch64' in meta and 'DYN (Shared object file)' in meta, name+' ABI')
    loads = [int(row.split()[-1],16) for row in meta.splitlines() if row.strip().startswith('LOAD ')]
    need(loads and min(loads)>=16384,name+' needs 16 KiB ELF alignment')
    api = re.search(r'NT_ANDROID_TYPE_IDENT\s+description data: ((?:[0-9a-fA-F]{2}\s+){4})',meta)
    level = int.from_bytes(bytes.fromhex(api[1]),'little') if api else None
    need(level and level<=28,name+' NDK target API')
    deps = re.findall(r'\(NEEDED\).*?\[(.*?)\]',meta)
    missing = set(deps)-set(libs)-system_libs
    need(not missing,name+' missing dependencies '+str(missing))
    if name=='libmain.so':
        syms = run(readelf,'--dyn-syms','--wide',p)
        for sym in jni:
            need(re.search(r'FUNC\s+GLOBAL\s+DEFAULT\s+\d+\s+'+sym+r'(@|\s|$)',syms), 'missing '+sym)
    else:
        need(digest(p)==dx_report['libraries'][name]['sha256'],name+' differs from DXVK build report')
    library_info[name] = dict(min_api=level,alignment=min(loads),needed=deps)
print('Five arm64-v8a libraries, ELF alignment, dependencies and JNI exports verified.',flush=True)

sha = {key:digest(p) for key,p in payload.items()}
test_report = out/'data/test/check.json'
if test_report.is_file():
    expected = json.loads(test_report.read_text())
    need(expected['asset_sha256']==sha['assets/retail.nbp'] and expected['byte_identical'],
         'retail asset changed since extraction test, run bash mobile/data/check.sh')

# Local signing material is outside staging. The password never appears in the command line.
need(store.is_dir(),'Missing signing directory. Use ./build-apk for the first build.')
key,secret = store/'local.p12',store/'secret'
for p in (store,key,secret):
    need(p.exists() and not p.is_symlink() and p.stat().st_uid==os.getuid() and not (p.stat().st_mode & 0o077),
         'missing or insecure local signing material: '+str(p))
der = subprocess.check_output(['keytool','-exportcert','-alias','local','-keystore',key,
                               '-storetype','PKCS12','-storepass:file',secret])
cert = hashlib.sha256(der).hexdigest()
# Older private builds predate per-user signing directories and used a single pinned certificate.
pin = store/'certificate.sha256'
expected_cert = 'e5cafe20a9cc3b36ba478735a7a9b8f34d8579c4ea47b0ae442082dad9440ac1'
if pin.exists() or pin.is_symlink():
    need(pin.is_file() and not pin.is_symlink() and pin.stat().st_uid == os.getuid()
         and not (pin.stat().st_mode & 0o077), 'insecure certificate pin')
    expected_cert = pin.read_text('ascii').strip()
need(cert == expected_cert,'signing certificate differs from the local pin')

def assemble(work, dest):
    raw = work/'base.apk'
    aligned = work/'aligned.apk'
    shutil.copyfile(cache/'base.apk',raw)
    with zipfile.ZipFile(raw,'a') as z:
        for path,p in payload.items():
            z.write(p,path,compress_type=zipfile.ZIP_DEFLATED if path.startswith('assets/notices/') else zipfile.ZIP_STORED)
    subprocess.run([tools/'zipalign','-P','16','-f','4',raw,aligned],check=True)
    subprocess.run([tools/'apksigner','sign','--ks',key,'--ks-type','PKCS12',
                    '--ks-key-alias','local','--ks-pass','file:'+str(secret),
                    '--v1-signing-enabled','false','--v2-signing-enabled','true',
                    '--v3-signing-enabled','true','--v4-signing-enabled','false',
                    '--out',dest,aligned],check=True)

def verify(path):
    subprocess.run([tools/'zipalign','-c','-P','16','4',path],check=True)
    # Also check Android 7-8 signing compatibility to force verification of v2 and v3.
    signatures = run(tools/'apksigner','verify','--min-sdk-version','24','--verbose','--print-certs',path)
    for n in [2,3]:
        need(re.search(r'Verified using v'+str(n)+r' .*: true',signatures),'APK v%d signature'%n)
    need(re.findall(r'Signer #\d+ certificate SHA-256 digest: ([0-9a-fA-F]+)',signatures)==[cert],
         'certificate mismatch')
    badging = run(tools/'aapt','dump','badging',path)
    need('application-debuggable' not in badging, 'refuse debug APK for normal installs')
    for text in ("package: name='"+app_id+"' versionCode='21' versionName='0.7.8'",
                 "launchable-activity: name='"+activity+"'", "sdkVersion:'28'",
                 "targetSdkVersion:'35'","native-code: 'arm64-v8a'"):
        need(text in badging,'manifest mismatch '+text)
    icon = "res/mipmap-anydpi-v26/ic_nfs_hp2.xml"
    for entry in ('application:', 'launchable-activity:'):
        line = next((s for s in badging.splitlines() if s.startswith(entry)), '')
        need("label='NFS HP2'" in line and "icon='"+icon+"'" in line, entry+' launcher metadata')
    manifest = run(tools/'aapt','dump','xmltree',path,'AndroidManifest.xml')
    icons = re.findall(r'android:(?:icon|roundIcon)\(0x[0-9a-f]+\)=@(0x[0-9a-f]+)',manifest)
    need(len(icons)==4 and len(set(icons))==1, 'application and launcher icon mismatch')
    permissions = re.findall(r"uses-permission[^:]*: name='([^']+)'",run(tools/'aapt','dump','permissions',path))
    need(set(permissions)=={'android.permission.VIBRATE'},'unexpected permissions '+str(permissions))
    with zipfile.ZipFile(path) as z, zipfile.ZipFile(cache/'base.apk') as original:
        entries = z.namelist()
        need(len(entries)==len(set(entries)) and set(entries)==set(original.namelist())|set(payload),
             'APK contains unexpected, duplicate or missing entries')
        need({n for n in entries if n.endswith('.so')}=={'lib/'+abi+'/'+n for n in libs},'native library list')
        for name in original.namelist():
            need(original.read(name)==z.read(name),'resource mismatch '+name)
        for name,expected in sha.items():
            if name.endswith(('.so','.nbp')):
                need(z.getinfo(name).compress_type==zipfile.ZIP_STORED,'must be uncompressed '+name)
            with z.open(name) as f:
                need(hashlib.file_digest(f,'sha256').hexdigest()==expected,'payload hash mismatch '+name)
    return dict(package=app_id,version='0.7.8',version_code=21,min_sdk=28,target_sdk=35,abi=abi,
                apk=apk.name,bytes=path.stat().st_size,sha256=digest(path),certificate_sha256=cert,
                signatures=[2,3],permissions=permissions,stored_asset=True,asset_sha256=sha['assets/retail.nbp'],
                asset_bytes=asset.stat().st_size,notices=len(notices),libraries=library_info,
                apk_alignment=16384,jni_exports=jni,device_tested=False)

with tempfile.TemporaryDirectory(dir=out) as tmp:
    candidate = apk if opt.verify else Path(tmp)/'pending.apk'
    if not opt.verify:
        assemble(Path(tmp),candidate)
    report = verify(candidate)
    if not opt.verify:
        report_path = Path(tmp)/'package.json'
        report_path.write_text(json.dumps(report,indent=2)+'\n')
        candidate.replace(apk)
        report_path.replace(out/'package.json')
    print('Verified',apk,report['bytes'],'bytes')
    print('Certificate SHA-256',cert)
    print('APK SHA-256',report['sha256'])
PY
