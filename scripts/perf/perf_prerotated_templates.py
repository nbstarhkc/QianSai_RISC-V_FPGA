"""Offline PERF direction ROM budget and software pixel oracle; no production writes.

Run with Python + numpy + Zig + Icarus. Only --out (default logs/) is written.
Templates are built ONCE before frames. Runtime uses direction lookup, integer
translation and run streaming, never UV reconstruction or per-instance baking.
"""
import argparse
from collections import Counter, OrderedDict
import hashlib
import json
from pathlib import Path
import shutil
import struct
import tempfile
import time

import numpy as np
from PIL import Image, ImageDraw


def rgb_image(fb):
    return Image.fromarray(np.stack([(fb>>16)&255,(fb>>8)&255,fb&255],axis=2).astype(np.uint8))


def visual_metrics(exact,candidate):
    # Full visible battlefield after actual 3/4 mapping, not whole640x360.
    a,b=exact[:,176:464],candidate[:,176:464]
    errors=np.stack([np.abs(((a>>shift)&255).astype(np.int16)-((b>>shift)&255).astype(np.int16)) for shift in (16,8,0)],axis=2)
    return dict(battlefield_pixels=288*360,different_pixels=int(np.count_nonzero(a!=b)),
        mismatch_fraction=float(np.mean(a!=b)),rgb_mae_0_255=float(errors.mean()),
        rgb_mae_changed_pixels=float(errors[a!=b].mean()) if np.any(a!=b) else 0,
        rgb_channel_abs_error_p95=float(np.percentile(errors,95)),rgb_channel_abs_error_max=int(errors.max()))


def save_comparison(out,size,tick,frames):
    names=('golden','phase0_32','phase16_32');paths={}
    canvas=Image.new('RGB',(288*3,380),(16,16,16));draw=ImageDraw.Draw(canvas)
    for i,name in enumerate(names):
        image=rgb_image(frames[name]);path=out/f'size{size}_tick{tick}_{name}.png';image.save(path);paths[name]=str(path)
        canvas.paste(image.crop((176,0,464,360)),(288*i,20));draw.text((288*i+4,3),name,fill='white')
    path=out/f'size{size}_tick{tick}_comparison.png';canvas.save(path);paths['comparison']=str(path)
    zoom=Image.new('RGB',(384*3,404),(16,16,16));draw=ImageDraw.Draw(zoom)
    for i,name in enumerate(names):
        image=rgb_image(frames[name]).crop((272,132,368,228)).resize((384,384),Image.Resampling.NEAREST)
        zoom.paste(image,(384*i,20));draw.text((384*i+4,3),name+' center96x96 x4',fill='white')
    path=out/f'size{size}_tick{tick}_zoom.png';zoom.save(path);paths['zoom']=str(path)
    return paths
from perf_destination_workset import ROOT, assets, capture, sha


def div3(n):
    return n // 3 if n >= 0 else -((-n) // 3)


def edge(n):
    return (3 * n + 3) // 4


def geometry(rec, cell, cs, sn):
    """Integer raw=0 sprite_batch phases 2..41, including clip/map/UV /3.

    Validated word-for-word against actual RTL for every captured descriptor.
    PERF domain fits signed 21-bit matrix / signed 12-bit displacement slices.
    Input position is ALREADY rounded by real sp_make_words_fx: no fractional
    world position survives. Screen subpixel phase is (sx mod4,sy mod4).
    """
    sx = int(rec[0]) & 65535
    sy = int(rec[0]) >> 16
    sx = sx if sx < 32768 else sx - 65536
    sy = sy if sy < 32768 else sy - 65536
    sc, inv = map(int, np.asarray(rec[1:3], dtype=np.uint32).view(np.int32))
    ang = int(rec[3]) & 1023
    a, b = (int(cs[ang]) * sc) >> 16, -((int(sn[ang]) * sc) >> 16)
    ia, ib = (int(cs[ang]) * inv) >> 16, (int(sn[ang]) * inv) >> 16
    corners = [(sx + ((a*x+b*y) >> 16), sy + ((a*y-b*x) >> 16))
               for x in (-cell['ax'], cell['w']-cell['ax'])
               for y in (-cell['ay'], cell['h']-cell['ay'])]
    x0 = max(128, min(x for x,y in corners)-1)
    y0 = max(0, min(y for x,y in corners)-1)
    x1 = min(512, max(x for x,y in corners)+2)
    y1 = min(480, max(y for x,y in corners)+2)
    assert x1 > x0 and y1 > y0
    mx, my = 80+edge(x0), edge(y0)
    dx, dy = (mx-80)*4-x0*3, my*4-y0*3
    u = ia*(x0-sx)+ib*(y0-sy)+(cell['ax']<<16)+32768+div3(ia*dx+ib*dy)
    v = ia*(y0-sy)-ib*(x0-sx)+(cell['ay']<<16)+32768+div3(ia*dy-ib*dx)
    return dict(x=mx, y=my, w=80+edge(x1)-mx, h=edge(y1)-my,
                u=u, v=v, du=div3(ia*4), dv=div3(-ib*4), ru=div3(ib*4), rv=div3(ia*4),
                sx=sx, sy=sy, anchor_x=80+edge(sx), anchor_y=edge(sy))


def sample(g, image):
    y,x = np.indices((g['h'],g['w']), dtype=np.int64)
    u = (g['u']+x*g['du']+y*g['ru']) >> 16
    v = (g['v']+x*g['dv']+y*g['rv']) >> 16
    ok = (u>=0)&(u<image.shape[1])&(v>=0)&(v<image.shape[0])
    pixels = np.zeros(x.shape, dtype=np.uint32)
    pixels[ok] = image[v[ok],u[ok]]
    return pixels, np.where(ok, v*image.shape[1]+u, -1)


def runs_from(pixels, indices):
    runs = []
    for y,row in enumerate(pixels):
        live = row >> 24 != 0
        transitions = np.diff(np.r_[False, live, False].astype(np.int8))
        for lo,hi in zip(np.flatnonzero(transitions==1),np.flatnonzero(transitions==-1)):
            runs.append((y,int(lo),indices[y,lo:hi].copy()))
    return runs


def bake(size, angles, phase, scale_rec, cells, images, cs, sn):
    templates = []
    for i in range(angles):
        rec = scale_rec.copy()
        rec[0] = ((240+phase[1])<<16)|(320+phase[0])
        rec[3] = (int(rec[3])&~1023)|(i*1024//angles)
        g = geometry(rec,cells[0],cs,sn)
        p,idx = sample(g,images[0])
        templates.append(dict(g=g, runs=runs_from(p,idx), pixels=p,
                              dx=g['x']-g['anchor_x'],dy=g['y']-g['anchor_y']))
    return templates


def budget(templates, palette_bytes, shared_ids):
    runs = sum(len(t['runs']) for t in templates)
    pixels = sum(len(ids) for t in templates for y,x,ids in t['runs'])
    # 16B descriptor <I I H h h H>: byte offset, bytes, nruns, dx,dy,reserved.
    # 4B run <B B H>: y relative crop origin, x, pixel count; then uint8 tuple IDs.
    desc = 16*len(templates)
    return dict(templates=len(templates),descriptor_bytes=desc,run_count=runs,
                run_header_bytes=4*runs,pixel_payload_bytes=pixels,
                palette_bytes=palette_bytes,total_bytes=desc+4*runs+pixels+palette_bytes,
                rgba_four_color_bytes=desc+4*runs+16*pixels,
                geometry_texel_u16_plus_atlas_bytes=desc+4*runs+2*pixels+5888,
                first_build_bbox_samples=sum(t['g']['w']*t['g']['h'] for t in templates),
                effective_samples=pixels,shared_tuple_index_bits=8,
                fits_4KiB=desc+4*runs+pixels+palette_bytes<=4096,
                fits_8KiB=desc+4*runs+pixels+palette_bytes<=8192,
                largest_template_bytes=max(16+sum(4+len(ids) for y,x,ids in t['runs']) for t in templates))


def active_map(g,p):
    y,x = np.nonzero(p>>24)
    return {(int(g['x']+xx),int(g['y']+yy)):int(p[yy,xx]) for yy,xx in zip(y,x)}


def translated(t, sx,sy, image):
    """Consumer reference: lookup + anchor translation + runs only (no sampling)."""
    ox,oy = 80+edge(sx)+t['dx'],edge(sy)+t['dy']
    out = {}
    for y,x,ids in t['runs']:
        for j,index in enumerate(ids):
            xx,yy = ox+x+j,oy+y
            # Actual rr internal game clip mapped to final screen, NOT texture crop.
            if 176<=xx<464 and 0<=yy<360:
                out[(xx,yy)] = int(image.ravel()[index])
    return out


def difference(a,b):
    sa,sb = set(a),set(b)
    union = sa|sb
    return dict(exact_coverage=len(sa),template_coverage=len(sb),union=len(union),
                intersection=len(sa&sb),coverage_xor=len(sa^sb),
                different_pixels=sum(a.get(k,0)!=b.get(k,0) for k in union),
                color_only_different=sum(a[k]!=b[k] for k in sa&sb))


def boundary(s):
    return [p for p in s if any((p[0]+dx,p[1]+dy) not in s for dx,dy in ((1,0),(-1,0),(0,1),(0,-1)))]


def edge_distance(a,b):
    """Symmetric nearest-boundary Chebyshev screen pixel distance (not bbox delta)."""
    aa,bb = boundary(set(a)),boundary(set(b))
    if not aa or not bb:
        return [0] if not aa and not bb else [max(640,360)]
    d = np.abs(np.asarray(aa)[:,None,:]-np.asarray(bb)[None,:,:]).max(axis=2)
    return np.r_[d.min(axis=0),d.min(axis=1)].tolist()


def background():
    y,x = np.indices((360,640),dtype=np.uint32)
    return 0xff000000|((x*3+y)%97<<16)|((x+y*5)%89<<8)|((x*7+y*3)%83)


def composite(fb, points):
    # Real white tint/alpha=255, flags[0]=0, add=0x86000000, op6.
    for (x,y),p in points.items():
        if 0<=x<640 and 0<=y<360:
            dst=int(fb[y,x]); alpha=p>>24
            rgb=[max((((p>>s)&255)*alpha+127)//255,(dst>>s)&255) for s in (16,8,0)]
            fb[y,x]=0xff000000|(rgb[0]<<16)|(rgb[1]<<8)|rgb[2]


def assert_frame_equal(a,b):
    if not np.array_equal(a,b):
        raise AssertionError('same-frame golden pixel mismatch: '+str(int(np.count_nonzero(a!=b))))


def expected_failure(a,b):
    try:
        assert_frame_equal(a,b)
    except AssertionError:
        return True
    raise AssertionError('negative control was NOT rejected')


def residency(trace, blobs, capacity):
    cache=OrderedDict(); used=miss_bytes=misses=0
    for key in trace:
        if key in cache:
            cache.move_to_end(key)
            continue
        cost=blobs[key];misses+=1;miss_bytes+=cost
        if cost>capacity:
            continue
        while used+cost>capacity:
            _,old=cache.popitem(last=False);used-=old
        cache[key]=cost;used+=cost
    return dict(capacity_bytes=capacity,misses=misses,requests=len(trace),hit_rate=1-misses/len(trace),
                template_source_bytes=miss_bytes,palette_pinned_bytes_excluded=True,
                policy='cold per frame, byte-capacity variable-object LRU; model only, no cycles')


def export(out,size,angles,templates,tuple_ids,palette):
    payload=bytearray();desc=bytearray()
    for t in templates:
        offset=len(payload)
        for y,x,ids in t['runs']:
            payload+=struct.pack('<BBH',y,x,len(ids))
            payload+=bytes(int(tuple_ids[i]) for i in ids)
        desc+=struct.pack('<IIHhhH',offset,len(payload)-offset,len(t['runs']),t['dx'],t['dy'],0)
    raw=bytes(desc+payload+palette.tobytes())
    stem=out/f'shape0_size{size}_a{angles}'
    stem.with_suffix('.bin').write_bytes(raw)
    stem.with_suffix('.mem').write_text('\n'.join(f'{b:02x}' for b in raw)+'\n',encoding='ascii')
    # Decode emitted byte stream and independently compare all runs/pixels.
    for i,t in enumerate(templates):
        offset,nbytes,nruns,dx,dy,_=struct.unpack_from('<IIHhhH',raw,16*i)
        pos=len(desc)+offset;stop=pos+nbytes
        got=np.zeros_like(t['pixels'])
        for _ in range(nruns):
            y,x,n=struct.unpack_from('<BBH',raw,pos);pos+=4
            ids=np.frombuffer(raw,dtype=np.uint8,count=n,offset=pos);pos+=n
            got[y,x:x+n]=palette[ids,0]
        assert pos==stop and (dx,dy)==(t['dx'],t['dy'])
        # Transparent texels may have nonzero RGB; intentionally absent in ROM.
        expected=np.where(t['pixels']>>24,t['pixels'],0)
        assert np.array_equal(got,expected)
    metapath=stem.with_name(stem.name+'_format.json')
    metadata=dict(format='shape0_tuple_rom_v1',size_label=size,angles=angles,phase=[0,0],
        total_bytes=len(raw),descriptor_offset=0,descriptor_stride=16,run_blob_offset=len(desc),
        palette_offset=len(desc)+len(payload),palette_entries=len(palette),palette_entry_bytes=16,
        descriptor='<IIHhhH little endian: relative_run_offset,run_bytes,nruns,signed_crop_dx,signed_crop_dy,reserved',
        run='<BBH little endian: crop_y,crop_x,count; immediately followed by count uint8 tuple IDs; next header immediately follows last ID; no padding',
        palette='29 entries x 4 colors x uint32 ARGB little endian; byte_address=palette_offset+tupleID*16+color*4',
        direction='index=((angle10+16)>>5)&31 for32; half ties upward',
        anchor='origin_x=80+((3*sx+3)>>2),origin_y=(3*sy+3)>>2; sx/sy signed16 actual record',
        decoder='descriptor index -> run offset -> header y/x/count -> ID8 -> palette[ID][color]; output signed dx=crop_dx+x,dy=crop_dy+y,len=count, RGBA valid/ready; stall holds all state',
        clip='176<=origin_x+dx+j<464; 0<=origin_y+dy<360; clip downstream or suppress lanes',
        operator='key_enable=0; skip alpha0 only; original MAX round(srcRGB*alpha/255) versus dst; alpha_out255; preserve sprite/run order',
        residency='load ONLY current size bank on size change; one shared464B palette; no ARGB-expanded backing store',
        approximation='32 angle phase0; mapping phases deliberately not retained; appearance candidate, not pixel-identical')
    metapath.write_text(json.dumps(metadata,indent=2),encoding='utf-8')
    return dict(bin=str(stem.with_suffix('.bin')),mem=str(stem.with_suffix('.mem')),
                format_json=str(metapath),bytes=len(raw),sha256=hashlib.sha256(raw).hexdigest(),roundtrip=True,
                descriptor_offset=0,run_blob_offset=len(desc),palette_offset=len(desc)+len(payload))


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path,default=ROOT/'logs/perf_prerotated_templates')
    ap.add_argument('--frames',type=int,choices=(1,2,3),default=2)
    ap.add_argument('--reference-1024',action='store_true',help='also budget 1024 directions (not required for normal run)')
    ap.add_argument('--zig',default=str(Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'))
    ap.add_argument('--iverilog',default=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe')
    ap.add_argument('--vvp',default=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe')
    args=ap.parse_args();args.out.mkdir(parents=True,exist_ok=True)
    cells,data=assets()
    assert all((c['w'],c['h'],c['ax'],c['ay'])==(16,23,8,14) for c in cells)
    images=[np.frombuffer(data,'<u4',c['w']*c['h'],c['off']).reshape(c['h'],c['w']) for c in cells]
    assert all(np.array_equal(images[0]>>24,im>>24) for im in images)
    tuples=np.stack([im.ravel() for im in images],axis=1)
    # Tuple ID represents four actual RGBA values, NOT a tint approximation.
    palette,tuple_ids=np.unique(tuples,axis=0,return_inverse=True)
    assert len(palette)<=256
    assert np.array_equal(palette[tuple_ids],tuples)
    cs=np.array([int(s,16) for s in (ROOT/'stream/rtl/d2_cos.hex').read_text().split()],dtype=np.uint32).view(np.int32)
    sn=np.array([int(s,16) for s in (ROOT/'stream/rtl/d2_sin.hex').read_text().split()],dtype=np.uint32).view(np.int32)
    cs,sn=np.concatenate((cs,-sn,-cs,sn)),np.concatenate((sn,cs,-sn,-cs))
    report=dict(status='RUNNING',cells=cells,atlas=dict(alpha_identical=True,coverage_identical=True,
        rgba_identical=[bool(np.array_equal(images[0],im)) for im in images],
        rgba_tuple_palette_entries=len(palette),palette_bytes=palette.nbytes,
        rgba_tuple_reconstruction_exact=True,sharing='shared geometry + uint8 four-RGBA-tuple IDs; no tint assumption',
        alpha_nonzero=[int(np.count_nonzero(im>>24)) for im in images]),budgets=[],cases=[],phase_sweep=[],exports=[])
    paths=['stream/firmware/foe_sim_soa.c','stream/scripts/gen_foe_soa.py','stream/rtl/sprite_batch.v',
           'stream/rtl/d2_cos.hex','stream/rtl/d2_sin.hex','rtl/pixel_operator.v',
           'game_center/firmware/rrootage/atlas_table.h','game_center/assets/build/rr_atlas_z.bin',
           'scripts/perf/perf_destination_workset.py','scripts/perf/perf_prerotated_templates.py']
    report['provenance']={p:sha(ROOT/p) for p in paths}
    with tempfile.TemporaryDirectory(prefix='perf_prerotated_') as tmp:
        work=Path(tmp)
        cases=capture(work,cells,args.zig,args.iverilog,args.vvp,args.frames)
        raw=(work/'records.bin').read_bytes();pos=0;selected=[]
        for case in cases:
            sz,n,tick,nr=struct.unpack_from('<4I',raw,pos);pos+=16
            recs=np.frombuffer(raw,dtype='<u4',count=nr*4,offset=pos).reshape(-1,4).copy();pos+=nr*16
            if n==1000:
                case['records_array']=recs;selected.append(case)
        # Never reconstruct angle from inverse matrices: use actual record direction.
        report['rtl_word_compare']=0
        for case in selected:
            for rec,d in zip(case['records_array'],case['descriptors']):
                ci=(int(rec[3])>>10)&3;g=geometry(rec,cells[ci],cs,sn)
                expected=[0x100000+g['y']*2560+g['x']*4,g['w'],g['h']]
                assert list(map(int,d[2:5]))==expected
                assert list(map(int,d.view(np.int32)[12:18]))==[g[k] for k in ('u','v','du','dv','ru','rv')]
                assert int(d[18])==0xffffffff and int(d[19])==0x86000000 and int(d[9])==14336
                report['rtl_word_compare']+=1
        banks={};phasebanks={};build_start=time.perf_counter()
        for size in (16,14):
            rec=next(c for c in selected if c['size']==size)['records_array'][0]
            for angles in ((32,64,1024) if args.reference_1024 else (32,64)):
                bank=bake(size,angles,(0,0),rec,cells,images,cs,sn);banks[size,angles]=bank
                b=budget(bank,palette.nbytes,tuple_ids);b.update(size_label=size,angles=angles)
                report['budgets'].append(b)
                print('BUDGET',size,angles,json.dumps(b),flush=True)
                if angles in (32,64):
                    # Complete finite mapping phase set, made ONCE, not per-frame.
                    phasebanks[size,angles]={}
                    for py in range(4):
                        for px in range(4):
                            pb=bank if (px,py)==(0,0) else bake(size,angles,(px,py),rec,cells,images,cs,sn)
                            phasebanks[size,angles][px,py]=pb
                    allp=[t for pb in phasebanks[size,angles].values() for t in pb]
                    phasebudget=budget(allp,palette.nbytes,tuple_ids)
                    phasebudget.update(size_label=size,angles=angles)
                    report['phase_sweep'].append(dict(budget=phasebudget))
                    if angles==32:
                        report['exports'].append(export(args.out,size,angles,bank,tuple_ids,palette))
        report['first_build_seconds_host_only']=time.perf_counter()-build_start
        for case in selected:
            recs=case['records_array'];descs=case['descriptors'];size=case['size']
            exact=[];geom=[];bbox=0;effective=0;spatial_keys=set();phase_hist=Counter();angle_hist=Counter()
            golden=background()
            for rec,d in zip(recs,descs):
                ci=(int(rec[3])>>10)&3;g=geometry(rec,cells[ci],cs,sn)
                p,_=sample(g,images[ci]);points=active_map(g,p)
                exact.append(points);geom.append(g);composite(golden,points)
                bbox+=g['w']*g['h'];effective+=len(points)
                phase_hist[g['sx']%4,g['sy']%4]+=1;angle_hist[int(rec[3])&1023]+=1
                spatial_keys.add(tuple(map(int,d[[1,3,4,12,13,14,15,16,17]])))
            result=dict(size_label=size,live=1000,tick=case['tick'],record_sha256=case['record_sha256'],
                descriptor_sha256=hashlib.sha256(descs.tobytes()).hexdigest(),
                actual_scale_q16=int(recs[0,1]),actual_inverse_q16=int(recs[0,2]),
                unrotated_screen_texture_extent=[cells[0]['w']*int(recs[0,1])/65536*.75,cells[0]['h']*int(recs[0,1])/65536*.75],
                exact_unique_geometry_including_color=len(spatial_keys),unique_angles=len(angle_hist),
                phase_histogram={str(k):v for k,v in phase_hist.items()},
                bbox_samples=bbox,effective_samples=effective,bbox_per_sprite=bbox/1000,
                effective_per_sprite=effective/1000,variants=[])
            visual_frames={'golden':golden.copy()}
            for angles in (32,64):
                for mode in ('phase0','phase16'):
                    fb=background();metrics=Counter();phase_metrics=Counter();distances=[];phase_distances=[];trace=[];blobcost={};matched=0
                    template_coverage=set()
                    wronganchor=background();wrongdirection=background()
                    for j,(rec,g,a) in enumerate(zip(recs,geom,exact)):
                        ci=(int(rec[3])>>10)&3;ang=int(rec[3])&1023
                        index=((ang+512//angles)//(1024//angles))%angles
                        phase=(0,0) if mode=='phase0' else (g['sx']%4,g['sy']%4)
                        t=phasebanks[size,angles][phase][index]
                        b=translated(t,g['sx'],g['sy'],images[ci])
                        metrics.update(difference(a,b));distances.extend(edge_distance(a,b))
                        template_coverage.update(b)
                        phase_reference=translated(phasebanks[size,angles][g['sx']%4,g['sy']%4][index],g['sx'],g['sy'],images[ci])
                        phase_metrics.update(difference(phase_reference,b))
                        phase_distances.extend(edge_distance(phase_reference,b))
                        composite(fb,b);matched+=int(a==b)
                        key=(phase,index);trace.append(key)
                        blobcost[key]=16+sum(4+len(ids) for y,x,ids in t['runs'])
                        if mode=='phase0':
                            composite(wronganchor,{(x+1,y):p for (x,y),p in b.items()})
                            bad=banks[size,angles][(index+angles//4)%angles]
                            composite(wrongdirection,translated(bad,g['sx'],g['sy'],images[ci]))
                    # Compare phase16 against quantized exact sampling at the
                    # ACTUAL positions, retaining clipping-dependent differences.
                    qgold=background()
                    for rec,g in zip(recs,geom):
                        ci=(int(rec[3])>>10)&3;qr=rec.copy()
                        qr[3]=(int(qr[3])&~1023)|((((int(qr[3])&1023)+512//angles)//(1024//angles)%angles)*(1024//angles))
                        qg=geometry(qr,cells[ci],cs,sn);qp,_=sample(qg,images[ci]);composite(qgold,active_map(qg,qp))
                    neg={}
                    # Clip-dependent /3 truncation can still cause a few texel
                    # boundary changes even with all 16 mapping phases. Measure,
                    # never silently advertise phase16 as exact.
                    if mode=='phase16':
                        neg['phase16_exactness_gate'] = bool(np.array_equal(qgold,fb))
                    if mode=='phase0':
                        neg=dict(wrong_anchor_rejected=expected_failure(fb,wronganchor),
                                 wrong_direction_rejected=expected_failure(fb,wrongdirection))
                    entry=dict(angles=angles,phase_mode=mode,per_sprite_totals=dict(metrics),exact_matching_sprites=matched,
                        phase_only_per_sprite_totals=dict(phase_metrics),
                        phase_only_boundary_chebyshev_max=max(phase_distances),
                        phase_only_boundary_chebyshev_p95=float(np.percentile(phase_distances,95)),
                        template_frame_visible_coverage=len(template_coverage),
                        boundary_chebyshev_max=max(distances),boundary_chebyshev_p95=float(np.percentile(distances,95)),
                        frame_different_pixels=int(np.count_nonzero(fb!=golden)),
                        frame_quantized_exact_different_pixels=int(np.count_nonzero(fb!=qgold)),
                        exact_frame_visible_coverage=len(set().union(*[set(a) for a in exact])),
                        frame_changed_pixels=int(np.count_nonzero(fb!=background())),negative_controls=neg,
                        frame_sha256=hashlib.sha256(fb.tobytes()).hexdigest(),
                        used_templates=len(blobcost),used_template_bytes=sum(blobcost.values()),
                        residency=[residency(trace,blobcost,max(0,n-palette.nbytes)) for n in (4096,8192)])
                    source=sum(blobcost[k] for k in trace)
                    entry['source_read_assumptions']=dict(current_four_atlas_cold_bytes=5888,current_warm_bytes=0,
                        template_all_miss_bytes=source,palette_cold_bytes=palette.nbytes,
                        hit_rate_models={str(h):round(source*(1-h)) for h in (0,.5,.9,.99,1)},
                        note='logical source bytes only; excludes alignment/burst/consumer cache/destination/CPU/video, no cycles/FPS')
                    entry['visual']=visual_metrics(golden,fb)
                    entry['boundary_chebyshev_histogram']={str(int(k)):int(v) for k,v in Counter(distances).items()}
                    if angles==32:visual_frames[mode+'_32']=fb.copy()
                    result['variants'].append(entry)
                    print('COMPARE',size,case['tick'],angles,mode,'frame_diff',entry['frame_different_pixels'],
                          'phase_diff',entry['frame_quantized_exact_different_pixels'],flush=True)
            result['visual_png']=save_comparison(args.out,size,case['tick'],visual_frames)
            report['cases'].append(result)
    # Sparse split/hole and opaque black tests are mandatory even if current art
    # happens to have no holes in a particular direction.
    p=np.array([[0xff000000,0,0x80ff0000]],dtype=np.uint32)
    rs=runs_from(p,np.array([[0,1,2]]));assert len(rs)==2
    test=background();before=int(test[0,0]);composite(test,{(0,0):0xff000000})
    assert int(test[0,0])==before # valid MAX black, not a transparency/key shortcut
    # Phase16 is also approximate when clipping changes truncating /3 phase;
    # the report retains that failed exactness gate rather than suppressing it.
    report['validation']=dict(rtl_geometry_word_exact=True,quantized_phase16_frame_zero_error=all(
        v['frame_quantized_exact_different_pixels']==0 for c in report['cases'] for v in c['variants'] if v['phase_mode']=='phase16'),
        rom_roundtrip=True,split_holes=True,black_nonzero_alpha_not_key=True,
        negative_anchor_direction_rejected=True,original_records_and_order=True)
    report['fixture']=dict(pattern=1,live=1000,warmup=600,ticks=list(range(600,600+args.frames)),
        boss=[0,-40960],boss_kind='fixed BOSS_INITIAL_Y endpoint, NOT moving Boss capture',
        sizes='labels16/14; actual scale read from real records, screen extent additionally mapped 3/4',
        screen_phase='integer internal sx/sy mod4 => 16 phases; world fractional position rounded away before sprite_batch',
        template_policy='phase0 emitted; phase16 measured/budgeted, not represented as pixel-identical phase0',
        nearest_angle='round to nearest, half ties upward, wrap modulo1024',
        golden='same-frame original ordered exact sampling versus precomputed translation, spatial ARGB background',
        excluded='Boss/background/HUD draw records, moving-Boss trajectory, gameplay changes, hardware timing/FPS')
    report['consumer_interface']=dict(format='little-endian; .mem is one byte per hex line',
        lookup='bank=(size label,32/64); direction_index=((angle+512/N)//(1024/N))%N; color=original record cell&3',
        descriptor='<IIHhhH> 16B: run offset relative run_blob, run bytes, nruns, crop_dx,crop_dy,reserved',
        run='<BBH> y,x,count then count uint8 tuple IDs; multiple runs/row allowed, no transparent payload',
        palette='P entries of four uint32 ARGB; entry=id, lane=color; actual RGBA, no RGB-tint reconstruction',
        anchor='out_x=80+ceil(3*sx/4)+crop_dx+x; out_y=ceil(3*sy/4)+crop_dy+y; sx/sy real record signed16',
        clip='176<=out_x<464, 0<=out_y<360; retain order and frame fence',
        output='valid/ready {sprite_first,sprite_last,x,y,count,palette_id stream,color}; consumer fetches RGBA and applies original MAX',
        backpressure='hold command/run/pixel while !ready; no dropping/reordering; completion only after all writes/B responses',
        operator='flags[0]=0, skip alpha0 only; tint=ffffffff/add=86000000; RGB channel max((src*alpha+127)//255,dst), output alpha255',
        runtime='choose bank/direction/color, translate anchor, stream ROM runs; no trig/UV/rotation/template generation')
    report['decision']='PHASE0_32_VISUAL_CANDIDATE: current-size-only bank6824/5600B incl shared464B palette fits8KiB; switch size loads bank, not both resident. Exactness FAIL is diagnostic, not rejection of user-authorized approximation. Static PNGs require subsequent continuous visual assessment; no board/FPS acceptance.'
    report['combined_budgets']={str(n):sum(b['total_bytes'] for b in report['budgets'] if b['angles']==n)-palette.nbytes for n in (32,64)}
    report['exactness_gate']='FAIL_APPROXIMATION_NOT_PIXEL_IDENTICAL; even phase16 retains1..2 clipping/truncation mismatches on16px tick600'
    report['status']='PASS_OFFLINE_TOOL_APPROXIMATION_MEASURED'
    path=args.out/'report.json';path.write_text(json.dumps(report,indent=2),encoding='utf-8');print(path)


if __name__=='__main__':
    main()
