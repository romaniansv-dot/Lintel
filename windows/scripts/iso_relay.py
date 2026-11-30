#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Private GitHub release transport; never executes uploaded media as host code."""
import argparse, hashlib, json, os, re, urllib.request
from pathlib import Path
PART=256*1024*1024
MAX_ISO=16*1024**3
MAX_DISK=128*1024**3
def valid_hash(value):return isinstance(value,str) and re.fullmatch(r'[a-f0-9]{64}',value) is not None
def validate_manifest(data,kind):
 limit=MAX_ISO if kind=='iso' else MAX_DISK
 maximum_part=64*1024*1024 if kind=='iso' else PART
 if data.get('version')!=1 or data.get('kind')!=kind or not valid_hash(data.get('sha256')):raise ValueError('Invalid transport manifest')
 total,parts=data.get('bytes'),data.get('parts')
 if type(total) is not int or not 64*1024*1024<=total<=limit or not isinstance(parts,list) or not 1<=len(parts)<=512:raise ValueError('Invalid transport size/part count')
 offset=0
 for index,part in enumerate(parts):
  if part.get('name')!=f'{kind}-{index:05d}.part' or type(part.get('bytes')) is not int or not 0<part['bytes']<=maximum_part or not valid_hash(part.get('sha256')):raise ValueError('Invalid or unordered transport part')
  offset+=part['bytes']
 if offset!=total:raise ValueError('Manifest part sizes do not sum to declared file size')
 return data
class NoCredentialRedirect(urllib.request.HTTPRedirectHandler):
 def redirect_request(self,req,fp,code,msg,headers,newurl):
  from urllib.parse import urlsplit
  host=(urlsplit(newurl).hostname or '').lower()
  if urlsplit(newurl).scheme!='https' or not host.endswith('.githubusercontent.com'):raise ValueError('Unexpected GitHub asset redirect')
  result=super().redirect_request(req,fp,code,msg,headers,newurl)
  if result is not None:result.remove_header('Authorization')
  return result
class GitHub:
 def __init__(self,repo,token):
  if not re.fullmatch(r'[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+',repo):raise ValueError('Invalid repository')
  self.base='https://api.github.com/repos/'+repo;self.token=token
  self.opener=urllib.request.build_opener(NoCredentialRedirect())
  if self.json('')['private'] is not True:raise ValueError('ISO conversion requires a private repository')
 def open(self,path,binary=False,method='GET',data=None):
  req=urllib.request.Request(self.base+path,data=data,method=method,headers={'Authorization':'Bearer '+self.token,'Accept':'application/octet-stream' if binary else 'application/vnd.github+json','X-GitHub-Api-Version':'2022-11-28'})
  return self.opener.open(req,timeout=120)
 def json(self,path):
  with self.open(path) as response:data=response.read(1024*1024+1)
  if len(data)>1024*1024:raise ValueError('Oversized metadata')
  return json.loads(data)
 def assets(self,release):
  assets=[]
  for page in range(1,12):
   batch=self.json(f'/releases/{release}/assets?per_page=100&page={page}');assets.extend(batch)
   if len(batch)<100:return assets
  raise ValueError('Too many release assets')
 def upload(self,release,name,path):
  import http.client
  connection=http.client.HTTPSConnection('uploads.github.com',timeout=120)
  try:
   connection.putrequest('POST','/repos/'+os.environ['GITHUB_REPOSITORY']+f'/releases/{release}/assets?name={name}')
   connection.putheader('Authorization','Bearer '+self.token);connection.putheader('Content-Type','application/octet-stream');connection.putheader('Content-Length',str(path.stat().st_size));connection.endheaders()
   with path.open('rb') as source:
    while block:=source.read(1024*1024):connection.send(block)
   response=connection.getresponse()
   if response.status!=201:raise ValueError('GitHub asset upload HTTP '+str(response.status))
   response.read()
  finally:connection.close()
def receive(api,tag,destination,expected):
 if not re.fullmatch(r'lintel-iso-[a-f0-9-]{36}',tag) or not valid_hash(expected):raise ValueError('Invalid request')
 release=api.json('/releases/tags/'+tag);assets={a['name']:a for a in api.assets(release['id'])}
 if 'iso.json' not in assets:raise ValueError('ISO upload is incomplete')
 with api.open('/releases/assets/'+str(assets['iso.json']['id']),binary=True) as response:blob=response.read(512*1024+1)
 if len(blob)>512*1024:raise ValueError('Manifest too large')
 manifest=validate_manifest(json.loads(blob),'iso')
 if manifest['sha256']!=expected:raise ValueError('ISO request hash mismatch')
 created=False
 try:
  with Path(destination).open('xb') as output:
   created=True;whole=hashlib.sha256()
   for part in manifest['parts']:
    asset=assets.get(part['name'])
    if not asset or asset['size']!=part['bytes']:raise ValueError('Missing or wrong-size ISO part')
    digest=hashlib.sha256();count=0
    with api.open('/releases/assets/'+str(asset['id']),binary=True) as response:
     while block:=response.read(1024*1024):
      count+=len(block)
      if count>part['bytes']:raise ValueError('Oversized ISO part')
      digest.update(block);whole.update(block);output.write(block)
    if count!=part['bytes'] or digest.hexdigest()!=part['sha256']:raise ValueError('ISO part verification failed')
   if whole.hexdigest()!=expected:raise ValueError('Complete ISO checksum mismatch')
  return release['id']
 except BaseException:
  if created:Path(destination).unlink(missing_ok=True)
  raise
def publish(api,tag,source):
 release=api.json('/releases/tags/'+tag);source=Path(source);total=source.stat().st_size
 if not 64*1024*1024<=total<=MAX_DISK:raise ValueError('Output disk size outside bounds')
 manifest={'version':1,'kind':'disk','bytes':total,'sha256':'','parts':[]};whole=hashlib.sha256()
 with source.open('rb') as stream:
  index=0
  while True:
   temp=source.parent/f'disk-{index:05d}.part';count=0;digest=hashlib.sha256()
   try:
    with temp.open('xb') as output:
     while count<PART:
      block=stream.read(min(1024*1024,PART-count))
      if not block:break
      output.write(block);digest.update(block);whole.update(block);count+=len(block)
    if not count:break
    api.upload(release['id'],temp.name,temp);manifest['parts'].append({'name':temp.name,'bytes':count,'sha256':digest.hexdigest()});index+=1
   finally:temp.unlink(missing_ok=True)
 manifest['sha256']=whole.hexdigest();validate_manifest(manifest,'disk')
 temp=source.parent/'disk.json';temp.write_text(json.dumps(manifest));api.upload(release['id'],temp.name,temp)
 for asset in api.assets(release['id']):
  if asset['name']=='iso.json' or re.fullmatch(r'iso-[0-9]{5}\.part',asset['name']):
   with api.open('/releases/assets/'+str(asset['id']),method='DELETE'):pass
def main():
 p=argparse.ArgumentParser();p.add_argument('operation',choices=['receive','publish']);p.add_argument('tag');p.add_argument('path');p.add_argument('--sha256');a=p.parse_args()
 api=GitHub(os.environ['GITHUB_REPOSITORY'],os.environ['GH_TOKEN'])
 if a.operation=='receive':receive(api,a.tag,a.path,a.sha256)
 else:publish(api,a.tag,a.path)
if __name__=='__main__':main()
