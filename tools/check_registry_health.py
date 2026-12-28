#!/usr/bin/env python3
import json,urllib.request,sys
URL='https://raw.githubusercontent.com/profile-palash/langplayer-plugins/main/registry.json'
def get(u):
 with urllib.request.urlopen(u,timeout=30) as r: return json.load(r)
reg=get(URL); bad=[]
for e in reg.get('plugins',[]):
 try:
  info=get(e['latestUrl'])
  if not (info.get('sha256') or info.get('sha256s')): bad.append(e['id']+' no sha')
  if e.get('type') in ('voice','translate','context') and not e.get('minAppVersion'): bad.append(e['id']+' no minAppVersion')
 except Exception as ex: bad.append(f"{e.get('id')} {ex}")
print('\n'.join(bad) or f"registry ok {len(reg.get('plugins',[]))}")
sys.exit(1 if bad else 0)
