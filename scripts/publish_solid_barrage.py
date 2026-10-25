"""Publish only this benchmark's reviewed files to the existing demo branch."""
from pathlib import Path
from datetime import datetime,timezone
import argparse
import base64
import hashlib
import json
import subprocess
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
REPO='repos/nbstarhkc/QianSai_RISC-V_FPGA'
BRANCH='feature/competition-demo-640x480'
PARENT='6ca2fbc70501f6c7701bbe162a367333aa0fa823'
MAIN='34b34dff4a4a5abd8f55abbd962240189c9292ad'
DEST='docs/benchmarks/20261026/solid-bullets-60frames/'
SOURCES=['docs/file-index.md','firmware/solid_barrage.c','firmware/game.h','game_center/firmware/hub.c',
         'scripts/build_firmware.py','scripts/measure_solid_barrage.py',
         'scripts/package_solid_barrage.py','scripts/publish_solid_barrage.py',
         'tests/test_solid_barrage.c','tests/test_solid_barrage_measure.py']

def api(path,payload=None,method='POST'):
    with tempfile.TemporaryDirectory(prefix='solid_upload_') as temp:
        args=['gh','api',REPO+path]
        if payload is not None:
            request=Path(temp)/'request.json'
            request.write_text(json.dumps(payload,ensure_ascii=False),encoding='utf-8')
            args+=['--method',method,'--input',str(request)]
        for attempt in range(4):
            try:
                r=subprocess.run(args,capture_output=True,timeout=60)
                if not r.returncode:return json.loads(r.stdout)
                error=r.stderr.decode('utf-8',errors='replace')
                transient=any(word in error.lower() for word in ['timeout','handshake','eof','connection reset','502','503','504'])
            except subprocess.TimeoutExpired:
                error='API request timed out';transient=True
            if not transient or attempt==3:raise RuntimeError(error)
            print('Retrying '+path,flush=True);time.sleep(attempt+1)

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path,required=True)
    args=ap.parse_args();out=args.out.resolve()
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==PARENT
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    parent=api('/git/commits/'+PARENT)
    entries=[];published={}
    def add(path,file):
        data=file.read_bytes()
        expected=hashlib.sha1(f'blob {len(data)}\0'.encode()+data).hexdigest()
        blob=api('/git/blobs',{'content':base64.b64encode(data).decode(),'encoding':'base64'})
        assert blob['sha']==expected
        entries.append({'path':path,'mode':'100644','type':'blob','sha':expected})
        published[path]={'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest(),'git_blob_sha1':expected}
        print('Uploaded '+path,flush=True)
    # Existing cloud files must differ only by the three reviewed additions.
    edits={'firmware/game.h':('void gc_run_solid_barrage(uint32_t *fb);\n',''),
           'game_center/firmware/hub.c':("    } else if(in.ch=='8') {\n      gc_run_solid_barrage(&fb);\n      hub_preview=-1;\n      gc_reset_input();\n",''),
           'scripts/build_firmware.py':("'bench.c','solid_barrage.c'","'bench.c'")}
    for name,(addition,original) in edits.items():
        remote=api('/contents/'+name+'?ref='+PARENT)
        baseline=base64.b64decode(remote['content']).decode().replace('\r','')
        local=(ROOT/name).read_text(encoding='utf-8').replace('\r','')
        assert local.count(addition)==1 and local.replace(addition,original)==baseline,name
    index=(ROOT/'docs/file-index.md').read_text(encoding='utf-8').replace('\r','')
    before,section=index.split('## 独立纯色弹幕（2026-10-26）\n',1)
    addition,after=section.split('=== rtl/ ===\n',1)
    baseline=base64.b64decode(api('/contents/docs/file-index.md?ref='+PARENT)['content']).decode().replace('\r','')
    assert before+'=== rtl/ ===\n'+after==baseline
    for name in SOURCES:
        assert (ROOT/name).read_bytes()==(out/'source'/name).read_bytes()
        add(name,ROOT/name)
    for name in ['README.md','results.json','uart.log','solid_bullets.png','solid_bullets_3x.png',
                 'SHA256SUMS.txt','solid_barrage_evidence.zip']:
        add(DEST+name,out/name)
    tree=api('/git/trees',{'base_tree':parent['tree']['sha'],'tree':entries})
    commit=api('/git/commits',{'message':'Benchmark black 640x480 opaque moving bullets at 60 FPS and compare identical CPU replay',
                             'tree':tree['sha'],'parents':[PARENT]})
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==PARENT
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    api('/git/refs/heads/'+BRANCH,{'sha':commit['sha'],'force':False},method='PATCH')
    remote=api('/git/trees/'+tree['sha']+'?recursive=1')
    assert not remote.get('truncated')
    remote={x['path']:x for x in remote['tree'] if x['type']=='blob'}
    for path,entry in published.items():
        assert remote[path]['sha']==entry['git_blob_sha1'] and remote[path]['size']==entry['bytes']
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==commit['sha']
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    result={'verified_at':datetime.now(timezone.utc).isoformat(),'branch':BRANCH,'commit':commit['sha'],
            'parent':PARENT,'main_before':MAIN,'main_after':MAIN,'main_unchanged':True,
            'all_published_files_verified':True,'files':published,
            'url':'https://github.com/nbstarhkc/QianSai_RISC-V_FPGA/tree/'+BRANCH+'/'+DEST}
    (out/'cloud_verification.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps({k:v for k,v in result.items() if k!='files'},ensure_ascii=False,indent=2))

if __name__=='__main__':main()
