#!/usr/bin/env python3
"""Release guards: verbatim notes, sums, pins, stable-core boundary."""
import argparse, re, sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def fail(m): print('FAIL:',m); return 1
def section(version):
 t=(ROOT/'CHANGELOG.md').read_text(); m=re.search(rf'^## \[{re.escape(version)}\][^\n]*\n(.*?)(?=^## \[|\Z)',t,re.M|re.S)
 return m.group(1).strip()+'\n' if m else ''
def main():
 a=argparse.ArgumentParser(); a.add_argument('--version'); a.add_argument('--notes-out'); a.add_argument('--dist'); x=a.parse_args(); bad=0
 rel=(ROOT/'.github/workflows/release.yml').read_text()
 for s in ('generate_release_notes: true','--generate-notes'):
  if s in rel: bad|=fail(f'generated notes {s}')
 if 'SHA256SUMS.txt' not in rel: bad|=fail('no SHA256SUMS')
 if 'release_preflight.py' not in rel: bad|=fail('preflight not in release')
 for p in (ROOT/'.github/workflows').glob('*.yml'):
  for u in re.findall(r'uses:\s*([^\s#]+)',p.read_text()):
   if '@' in u and not re.search(r'@[0-9a-f]{40}$',u): bad|=fail(f'unpinned action {u}')
 for f in ('src/mpvitem.cpp','src/asr.cpp'):
  if 'ytdl' not in (ROOT/f).read_text(): bad|=fail(f'ytdl guard {f}')
 src=' '.join(p.read_text(errors='ignore') for p in (ROOT/'src').glob('*.*'))
 if re.search(r'piper|ctranslate2',src,re.I): bad|=fail('add-on engine in main')
 if x.version:
  notes=section(x.version)
  if not notes: bad|=fail(f'no changelog {x.version}')
  elif x.notes_out: Path(x.notes_out).write_text(notes)
 if x.dist:
  d=Path(x.dist); sums=d/'SHA256SUMS.txt'
  if not sums.exists(): bad|=fail('dist sums missing')
 print('preflight', 'FAILED' if bad else 'ok'); return bad
if __name__=='__main__': sys.exit(main())
