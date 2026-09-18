import re, statistics, sys

path = sys.argv[1] if len(sys.argv) > 1 else 'logs/dev_uart.log'
lines = open(path, encoding='utf-8', errors='replace').read().splitlines()

names = {
    0x00:'engine_busy',0x01:'affine_sample',0x02:'texture_load',0x03:'narrow_read_wait',
    0x04:'narrow_read_beats',0x05:'narrow_ar_wait',0x07:'narrow_write_beats',0x08:'engine_b_wait',
    0x0a:'producer_buffer_wait',0x0b:'sample_pixels',0x0c:'narrow_read_requests',
    0x0d:'narrow_write_requests',0x0e:'queue_active',0x10:'shared_read_beats',0x11:'video_read_beats',
    0x12:'dma_read_beats',0x13:'dma_ar_wait',0x15:'shared_read_gap',0x16:'shared_read_backpressure',
    0x17:'wide_write_requests',0x18:'wide_write_beats',0x19:'wide_write_stall',
    0x1b:'wide_response_wait',0x1c:'shared_read_requests',0x1d:'video_ar_wait',0x1f:'wide_responses'}

# Walk lines; at each perf_ticks start a block until next perf_ticks
blocks=[]; cur=None
for ln in lines:
    s=ln.strip()
    m=re.match(r'perf_ticks=([0-9a-f]{8})$',s)
    if m:
        if cur: blocks.append(cur)
        cur={'pt':int(m.group(1),16),'p':{},'fps':None,'eng':None,'cpf':None,'world':None,'cpu':None}
        continue
    if cur is None: continue
    mp=re.match(r'p([01][0-9a-f])=([0-9a-f]{8})$',s)
    if mp: cur['p'][int(mp.group(1),16)]=int(mp.group(2),16); continue
    for key,patt in (('fps',r'HW fps=([0-9a-f]{8})'),('eng',r'eng=([0-9a-f]{8})'),
                     ('cpf',r'cpf=([0-9a-f]{8})'),('world',r'world_ticks=([0-9a-f]{8})'),
                     ('cpu',r'cpu=([0-9a-f]{8})')):
        mm=re.match(patt+'$',s)
        if mm: cur[key]=int(mm.group(1),16)
if cur: blocks.append(cur)

print("reports parsed:", len(blocks))
def fpb(b): return b['pt']/60
sel=[b for b in blocks if b['fps'] and 34<=b['fps']<=37 and fpb(b)<=3.0e6 and 0x15 in b['p']]
print("steady-heavy fps34-37:", len(sel))
if not sel: sys.exit()
pt=statistics.mean(fpb(b) for b in sel)
print("window/frame=%.0f cyc = %.2f ms  (HW fps mean %.2f)"%(pt,pt/1e5,statistics.mean(b['fps'] for b in sel)))
for key,lab in (('eng','eng'),('cpf','cpf'),('world','world_ticks'),('cpu','cpu')):
    vals=[b[key] for b in sel if b[key] is not None]
    if vals: print("%-12s %12.0f cyc = %6.2f ms"%(lab,statistics.mean(vals),statistics.mean(vals)/1e5))
print()
agg={}
for b in sel:
    for k,v in b['p'].items(): agg[k]=agg.get(k,0)+v
n=len(sel)
print("%-4s %-26s %14s %7s"%("idx","counter","cyc/frame","%win"))
for k in sorted(agg):
    v=agg[k]/n/60
    print("p%02x  %-26s %14.0f %6.1f%%"%(k,names.get(k,''),v,v/pt*100))
