"""Summarize the host's bounded game test without distributing game data."""
from pathlib import Path
import re, sys, json
log=Path(sys.argv[1])
text=log.read_text(errors='replace')
report=log.parents[2]/'run-summary.json'
opened=[line.split('"')[1].lower().replace('\\','/') for line in text.splitlines() if line.startswith('[file] CreateFileA "') and line.endswith(' ok')]
stats=re.findall(r'\[host\] (\w+) frames=(\d+) draws=(\d+) vertices=(\d+)',text)
if not stats: raise SystemExit("No completed frame reports")
reason,frames,draws,verts=stats[-1]
count=lambda suffix:len(set(name for name in opened if suffix in name))
track_reads=[name for name in opened if '/tracks/' in name and '/level' in name]
roster=[name.split('/')[-2] for name in opened if '/cars/' in name and name.endswith('/car.viv')]
issues=[s for s in text.splitlines() if s.startswith(('ICALL: unresolved','ITAIL: unresolved','[crash]','[MessageBox]','[win32hle] FATAL','[host] unsupported'))]
after_ai=text.split('aipaths.dat')[-1] if 'aipaths.dat' in text else ''
saves=list((log.parent/'save').rglob('*.sav'))
data={'target':'macOS ARM64, offscreen command counter, dummy audio device',
      'program':'local retail build (third-party modified, not the CD root EXE)',
      'bound_slots':291 if '[pe] bound 291 imports, 0 unresolved' in text else None,
      'last_status':reason, 'presents':int(frames),'draw_calls':int(draws),'vertices':int(verts),
      'clicks':text.count('[host] clicked'),'enter_presses':text.count('[host] Enter press'),
      'profile_saved':any(p.stat().st_size for p in saves),
      'cars_opened':sorted(set(roster)),'track_level_files_opened':len(set(track_reads)),
      'ai_paths_opened':count('aipaths.dat')>0,
      'last_present_count_after_ai_load':int(frames) if '[host] limit' in after_ai else None,
      'problems_logged':len(issues),'device_tested':False,'pixels_or_audio_verified':False,
      'observed_DirectInput_masks':[int(v) for v in re.findall(r'\[pad-read\] mask=(\d+)',text)],
      'race_control_verified':False,'scope':'Asset reads and calls only. No Android execution or rendered frames.'}
print(json.dumps(data,indent=2))
if reason=='limit' and not issues:
    report.write_text(json.dumps(data,indent=2)+'\n')
