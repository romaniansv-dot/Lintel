#!/usr/bin/env python3
import hashlib,importlib.util,io,json,tempfile,unittest
from pathlib import Path
spec=importlib.util.spec_from_file_location('relay',Path(__file__).resolve().parents[1]/'scripts/iso_relay.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
class RelayTests(unittest.TestCase):
 def manifest(self):return {'version':1,'kind':'iso','bytes':64*1024*1024,'sha256':'a'*64,'parts':[{'name':'iso-00000.part','bytes':64*1024*1024,'sha256':'b'*64}]}
 def test_valid(self):self.assertEqual(m.validate_manifest(self.manifest(),'iso')['bytes'],64*1024*1024)
 def test_path_traversal(self):
  x=self.manifest();x['parts'][0]['name']='../secret'
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_part_order(self):
  x=self.manifest();x['parts'][0]['name']='iso-00001.part'
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_size_sum(self):
  x=self.manifest();x['bytes']+=1
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_too_large(self):
  x=self.manifest();x['bytes']=m.MAX_ISO+1
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_bad_digest(self):
  x=self.manifest();x['parts'][0]['sha256']='not-a-hash'
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_empty_parts(self):
  x=self.manifest();x['parts']=[]
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_bool_not_size(self):
  x=self.manifest();x['parts'][0]['bytes']=True
  with self.assertRaises(ValueError):m.validate_manifest(x,'iso')
 def test_wrong_kind(self):
  with self.assertRaises(ValueError):m.validate_manifest(self.manifest(),'disk')
 def test_redirect_strips_token(self):
  import urllib.request
  original=urllib.request.Request('https://api.github.com/assets',headers=dict(Authorization='Bearer NEVER_SEND'))
  redirected=m.NoCredentialRedirect().redirect_request(original,None,302,'',{},'https://release-assets.githubusercontent.com/file')
  self.assertIsNone(redirected.get_header('Authorization'))
 def test_redirect_rejects_untrusted(self):
  import urllib.request
  r=urllib.request.Request('https://api.github.com/assets')
  for url in ['http://release-assets.githubusercontent.com/file','https://attacker.invalid/file']:
   with self.assertRaises(ValueError):m.NoCredentialRedirect().redirect_request(r,None,302,'',{},url)
 def test_failed_receive_cleans_partial(self):
  x=self.manifest()
  class Fake:
   def json(self,p):return {'id':1}
   def assets(self,r):return [{'id':2,'name':'iso.json','size':1024},{'id':3,'name':'iso-00000.part','size':64*1024*1024}]
   def open(self,p,**kw):return io.BytesIO(json.dumps(x).encode() if p.endswith('/2') else b'truncated')
  with tempfile.TemporaryDirectory() as d:
   out=Path(d)/'windows.iso'
   with self.assertRaises(ValueError):m.receive(Fake(),'lintel-iso-'+'a'*36,out,'a'*64)
   self.assertFalse(out.exists())
 def test_existing_receive_output_preserved(self):
  x=self.manifest()
  class Fake:
   def json(self,p):return {'id':1}
   def assets(self,r):return [{'id':2,'name':'iso.json','size':1024}]
   def open(self,p,**kw):return io.BytesIO(json.dumps(x).encode())
  with tempfile.TemporaryDirectory() as d:
   out=Path(d)/'windows.iso';out.write_bytes(b'KEEP')
   with self.assertRaises(FileExistsError):m.receive(Fake(),'lintel-iso-'+'a'*36,out,'a'*64)
   self.assertEqual(out.read_bytes(),b'KEEP')
if __name__=='__main__':unittest.main(verbosity=2)
