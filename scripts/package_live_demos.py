"""Archive the live demo evidence; optionally publish only this change to demo."""
import argparse
import base64
from datetime import datetime,timezone
import difflib
import hashlib
import json
from pathlib import Path
import shutil
import zipfile
from PIL import Image
from publish_solid_barrage import api

ROOT=Path(__file__).resolve().parents[1]
PARENT='5a09ce82bedb9de808f5fb21f8e4dcdb37c1533f'
MAIN='34b34dff4a4a5abd8f55abbd962240189c9292ad'
BRANCH='feature/competition-demo-640x480'
DEST='docs/demos/20261027/gamepad-live/'
EXISTING=['firmware/game.h','firmware/render.c','firmware/solid_barrage.c',
          'game_center/firmware/hub.c','scripts/build_firmware.py','docs/file-index.md']
NEW=['firmware/presentation.h','firmware/presentation.c','tests/test_presentation.c',
     'scripts/test_presentation_board.py','scripts/package_live_demos.py','docs/live-demos-20261027.md']
IMAGES=['demo_menu','demo1_hardware','demo1_cpu','demo2_hardware','demo2_cpu','demo1_background1']

def package(out):
    assert json.loads((out/'board_results.json').read_text())['uart_control_routes_passed']
    for name in IMAGES:
        raw=(out/(name+'.bgra')).read_bytes();assert len(raw)==640*480*4
        image=Image.open(out/(name+'.bmp')).convert('RGB')
        expected=Image.frombytes('RGBA',(640,480),raw,'raw','BGRA').convert('RGB')
        assert image.tobytes()==expected.tobytes()
        image.save(out/(name+'.png'))
        assert Image.open(out/(name+'.png')).tobytes()==expected.tobytes()
    for name in EXISTING+NEW+['scripts/publish_solid_barrage.py']:
        target=out/'source'/name;target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(ROOT/name,target)
    image=(ROOT/'firmware/build/blit.bin').read_bytes()
    assert image==(ROOT/'logs/ddr_readback.bin').read_bytes()
    (out/'application.bin').write_bytes(image)
    metadata={'client_delivery_date':'2026-10-27','packaged_at':datetime.now(timezone.utc).isoformat(),
              'application_sha256':hashlib.sha256(image).hexdigest(),'application_bytes':len(image),
              'ddr_readback_equal':True,'resynthesized':False,'flash_written':False,
              'physical_buttons_pressed_by_agent':False,'uart_equivalent_routes_tested':True,
              'default_state':'demo selector; periodic UART disabled',
              'controls':{'A':'hardware','B':'CPU','X':'toggle backend','Y':'other demo','START/BACK':'demo menu',
                          'RT+LEFT/RIGHT':'cycle basic-demo background','keyboard [/]':'cycle basic-demo background'},
              'basic_demo_backgrounds':{'0':'black','1':'generated full-screen blue grid','2':'generated full-screen red grid'}}
    (out/'metadata.json').write_text(json.dumps(metadata,ensure_ascii=False,indent=2),encoding='utf-8')
    shutil.copyfile(ROOT/'docs/live-demos-20261027.md',out/'README.md')
    files=sorted(p for p in out.rglob('*') if p.is_file() and p.suffix!='.zip'
                 and p.name not in ('SHA256SUMS.txt','cloud_verification.json','publish.log'))
    manifest=out/'SHA256SUMS.txt'
    manifest.write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.relative_to(out).as_posix()+'\n' for p in files),encoding='utf-8')
    with zipfile.ZipFile(out/'live_demo_evidence.zip','w',zipfile.ZIP_DEFLATED) as archive:
        for p in files+[manifest]:archive.write(p,p.relative_to(out).as_posix())
    with zipfile.ZipFile(out/'live_demo_evidence.zip') as archive:assert archive.testzip() is None
    print(json.dumps(metadata,ensure_ascii=False,indent=2),flush=True)

def publish(out):
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==PARENT
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    delta=[]
    for name in EXISTING:
        cloud=base64.b64decode(api('/contents/'+name+'?ref='+PARENT)['content']).decode().replace('\r','')
        local=(ROOT/name).read_text(encoding='utf-8').replace('\r','')
        delta.extend(difflib.unified_diff(cloud.splitlines(True),local.splitlines(True),fromfile='a/'+name,tofile='b/'+name))
    # The reviewed diff was saved before packing; no unrelated workspace file
    # may sneak into the branch through a whole-worktree upload.
    assert ''.join(delta)==(out/'cloud_parent.patch').read_text(encoding='utf-8')
    entries=[];published={}
    def add(path,file):
        data=file.read_bytes();sha=hashlib.sha1(f'blob {len(data)}\0'.encode()+data).hexdigest()
        remote=api('/git/blobs',{'content':base64.b64encode(data).decode(),'encoding':'base64'})
        assert remote['sha']==sha
        entries.append({'path':path,'mode':'100644','type':'blob','sha':sha})
        published[path]={'sha':sha,'bytes':len(data),'sha256':hashlib.sha256(data).hexdigest()}
        print('Uploaded '+path,flush=True)
    for name in EXISTING+NEW:
        assert (ROOT/name).read_bytes()==(out/'source'/name).read_bytes()
        add(name,ROOT/name)
    for name in ['README.md','metadata.json','board_results.json','SHA256SUMS.txt','live_demo_evidence.zip']+[n+'.png' for n in IMAGES]:
        add(DEST+name,out/name)
    parent=api('/git/commits/'+PARENT)
    tree=api('/git/trees',{'base_tree':parent['tree']['sha'],'tree':entries})
    commit=api('/git/commits',{'message':'Add two live competition demos with direct gamepad CPU/FPGA switching',
                             'tree':tree['sha'],'parents':[PARENT]})
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==PARENT
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    api('/git/refs/heads/'+BRANCH,{'sha':commit['sha'],'force':False},method='PATCH')
    remote=api('/git/trees/'+tree['sha']+'?recursive=1');assert not remote.get('truncated')
    blobs={v['path']:v for v in remote['tree'] if v['type']=='blob'}
    for path,row in published.items():assert blobs[path]['sha']==row['sha'] and blobs[path]['size']==row['bytes']
    assert api('/git/ref/heads/'+BRANCH)['object']['sha']==commit['sha']
    assert api('/git/ref/heads/main')['object']['sha']==MAIN
    result={'branch':BRANCH,'commit':commit['sha'],'parent':PARENT,'main_before':MAIN,'main_after':MAIN,
            'main_unchanged':True,'all_blobs_verified':True,'files':published,
            'url':'https://github.com/nbstarhkc/QianSai_RISC-V_FPGA/tree/'+BRANCH+'/'+DEST}
    (out/'cloud_verification.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print('Verified commit '+commit['sha']+'; main unchanged.',flush=True)

def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out',type=Path,required=True)
    ap.add_argument('--publish',action='store_true');args=ap.parse_args();out=args.out.resolve()
    package(out)
    if args.publish:publish(out)

if __name__=='__main__':main()
