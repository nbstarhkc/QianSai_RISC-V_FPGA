import re,sys
# Parse PHASE report fields (hex cycles) from a UART log, average the last N
# steady blocks. CPU is 100 MHz: ms = cycles/100000, fps = 100e6/cpf.
fields=['cpf','wshad','wmake','wsub','wbody','wproj','wsort','p00','p05','p15','perf_ticks']
def parse(path):
    txt=open(path,'r',errors='ignore').read()
    blocks=[]
    for block in re.split(r'(?:HW|SW) fps=',txt)[1:]:
        values={k:int(v,16) for k,v in re.findall(r'\b(\w+)=([0-9a-fA-F]{8})',block)}
        if all(f in values for f in ('cpf','wshad','cpu')):
            blocks.append(values)
    n=len(blocks)
    tail=max(0,n- (int(sys.argv[2]) if len(sys.argv)>2 else 5))  # last N blocks
    out={}
    for f in fields:
        if n>0 and all(f in b for b in blocks[tail:]):
            seg=[b[f] for b in blocks[tail:]]
            out[f]=sum(seg)/len(seg) if seg else 0.0
    return out,n
for path in sys.argv[1:2]:
    o,n=parse(path)
    print('==',path,' blocks=',n)
    cpf=o.get('cpf',0)
    for f in fields[:7]:
        if f in o and o[f]:
            print('  %-6s %8.3f ms'%(f,o[f]/100000.0))
    if cpf: print('  fps     %8.2f'%(100000000.0/cpf))
    for f in ('p00','p05','p15'):
        if o.get('perf_ticks') and f in o:
            print('  %-6s %8.2f %%'%(f,100*o[f]/o['perf_ticks']))
    if not n: raise SystemExit('No complete performance reports')
