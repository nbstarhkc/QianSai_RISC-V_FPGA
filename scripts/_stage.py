import re,sys
# Last-PHASE-block stage breakdown. se0,1,2,4,5 are accumulated engine-busy
# cycles (reported /phase -> per-frame). se3 (shadow make time) and se6 (shadow
# command count) are overwritten each frame then ALSO divided by phase on report,
# so they must be multiplied by phase(60). CPU 100MHz: ms=cyc/100000.
txt=open(sys.argv[1],'r',errors='ignore').read()
def last(tag):
    v=re.findall(r'\b%s=([0-9a-fA-F]{8})'%tag,txt)
    return int(v[-1],16) if v else 0
phase=60
wall={'wterr':None,'wsort':None,'wshad':None,'wbody':None,'wproj':None,'wfence':None,'wmake':None,'wsub':None,'cpf':None}
for k in wall: wall[k]=last(k)/100000.0
print('CPU wall (ms/frame):')
for k,v in wall.items(): print('  %-6s %6.2f'%(k,v))
print('engine busy (ms/frame):')
for i in [0,1,2,4,5]:
    print('  se%-4d %6.2f'%(i,last('se%d'%i)/100000.0))
print('shadow make se3 = %.2f ms (x60 restored)'%(last('se3')*phase/100000.0))
print('shadow cmds se6 = %.1f (x60 restored)'%(last('se6')*phase))
print('fps from cpf = %.2f'%(100000000.0/last('cpf')))
