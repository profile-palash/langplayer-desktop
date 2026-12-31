#!/usr/bin/env python3
"""Release guards: verbatim notes, sums, pins, stable-core boundary, Pro keys."""
import argparse, re, sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
# Known sandbox/test Pro keys; keep in sync with _lp_denied_keys in CMakeLists.txt.
DENIED_KEYS={'9bab975aab32d27b1bce51f0f8cfbb0df090f93ca296dbe3b880cff69d78629d',
 '7ff9b1f6c494eaa7fd1eccfd48bca136c1a66ea67eab4fc189b42a5e4ed042ad',
 'c166ca097d584459021c1419bbf46655cc755fbe89d8ed5caf706d7f95357cf9',
 '22ac2c8c47580823380ffd1abc99b7cc8f720173f6ba85d7149939d76308df58',
 '4ad73277704cb2ef60cc233f38929fa609f9fed8832e4d677d8cc10e40324c1b',
 'd75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a',
 'b93984b79f56292816f7f7ef00d31aeb3be9dfe3ab9cab5144ae50675ffff635',
 'd9ca01fe10ca60db8ef7ea53629310b1c44f90c8908c0be5183e0baeddb18aec',
 '82f5f133c24f442158c0d3c9d0bf23163b1ef8c0d0260eaa2727a831e9a466f0',
 '096375c3c95aef3cde345995f7994e1810b025caae0a19d8fcd8809c1093ed73',
 '0'*64}
def pinned_keys(cmake,name):
 m=re.search(rf'^set\({name}\s+"([^"]*)"\)',cmake,re.M)
 return [k.strip().lower() for k in re.split(r'[;,]',m.group(1)) if k.strip()] if m else None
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
 # Every packaging entry point must force the production Pro gate
 # (pinned keys required, env overrides compiled out).
 for f in ('packaging/linux/appimage.sh','packaging/linux/build-linux-packages.sh',
           'packaging/macos/deploy.sh','packaging/windows/deploy.sh','packaging/arch/PKGBUILD'):
  if '-DLANGPLAYER_PRODUCTION_BUILD=ON' not in (ROOT/f).read_text():
   bad|=fail(f'production Pro gate missing in {f}')
 if x.version or x.dist:
  # A release must never ship empty/sandbox Pro keys. CMake enforces
  # this at configure time; check the pinned source lists here too so
  # the publish job fails even if a package was built some other way.
  cmake=(ROOT/'CMakeLists.txt').read_text(); seen={}
  for name in ('LANGPLAYER_PRO_PUBLIC_KEYS_HEX','LANGPLAYER_PLUGIN_PUBLIC_KEYS_HEX'):
   keys=pinned_keys(cmake,name)
   if not keys: bad|=fail(f'no pinned {name} (key ceremony not done, docs/PRO.md)'); continue
   for k in keys:
    if not re.fullmatch(r'[0-9a-f]{64}',k): bad|=fail(f'{name} entry not 64 hex')
    elif k in DENIED_KEYS: bad|=fail(f'{name} contains a sandbox/test key')
    elif k in seen: bad|=fail(f'Pro key reused across {seen[k]} and {name}')
    seen[k]=name
 if x.version:
  notes=section(x.version)
  if not notes: bad|=fail(f'no changelog {x.version}')
  elif x.notes_out: Path(x.notes_out).write_text(notes)
 if x.dist:
  d=Path(x.dist); sums=d/'SHA256SUMS.txt'
  if not sums.exists(): bad|=fail('dist sums missing')
 print('preflight', 'FAILED' if bad else 'ok'); return bad
if __name__=='__main__': sys.exit(main())
