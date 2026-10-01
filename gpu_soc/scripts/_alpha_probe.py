import zlib, struct, sys, os

def read_png(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n'
    pos = 8; W=H=bd=ct=inter=0; idat=b''; plte=None; trns=None
    while pos < len(d):
        ln = struct.unpack('>I', d[pos:pos+4])[0]
        typ = d[pos+4:pos+8]
        dat = d[pos+8:pos+8+ln]
        if typ == b'IHDR':
            W,H,bd,ct,comp,filt,inter = struct.unpack('>IIBBBBB', dat)
        elif typ == b'PLTE': plte = dat
        elif typ == b'tRNS': trns = dat
        elif typ == b'IDAT': idat += dat
        elif typ == b'IEND': break
        pos += 12+ln
    raw = zlib.decompress(idat)
    ch = {0:1,2:3,3:1,4:2,6:4}[ct]
    stride = W*ch
    out = bytearray(); prev=bytearray(stride)
    def pa(a,b,c):
        p=a+b-c; aa=abs(p-a);bb=abs(p-b);cc=abs(p-c)
        return a if (aa<=bb and aa<=cc) else (b if bb<=cc else c)
    i=0
    for y in range(H):
        f=raw[i]; i+=1; line=bytearray(raw[i:i+stride]); i+=stride
        for x in range(stride):
            a=line[x-ch] if x>=ch else 0; b=prev[x]; c=prev[x-ch] if x>=ch else 0
            if f==1: line[x]=(line[x]+a)&255
            elif f==2: line[x]=(line[x]+b)&255
            elif f==3: line[x]=(line[x]+((a+b)>>1))&255
            elif f==4: line[x]=(line[x]+pa(a,b,c))&255
        out+=line; prev=line
    # extract alpha per pixel
    alpha=[]
    if ct==6:
        for p in range(W*H): alpha.append(out[p*4+3])
    elif ct==2:
        alpha=[255]*(W*H)
    elif ct==0:
        if trns:
            t=trns[0]; alpha=[0 if out[p]==t else 255 for p in range(W*H)]
        else: alpha=[255]*(W*H)
    elif ct==3:
        for p in range(W*H):
            idx=out[p]
            if plte and idx*4+3 < len(plte)+1 and False: pass
            if trns and idx < len(trns): alpha.append(trns[idx])
            elif plte:
                # PLTE may carry alpha if tRNS chunk; otherwise opaque
                alpha.append(255)
            else: alpha.append(255)
    elif ct==4:
        for p in range(W*H): alpha.append(out[p*2+1])
    return W,H,alpha

def analyze(path, lo=8, hi=247):
    W,H,A = read_png(path)
    n=W*H
    z=A.count(0); full=A.count(255); partial=n-z-full
    near=[a for a in A if 0<a<255]
    def cnt(lo_,hi_): return sum(1 for a in A if lo_<=a<=hi_)
    # rows that contain a partial pixel under strict vs thresholded rule
    rows_strict=0; rows_thresh=0; rows_anyink=0
    inkwidths=[]
    for y in range(H):
        row=A[y*W:(y+1)*W]
        ink=[x for x,a in enumerate(row) if a!=0]
        if any(0<a<255 for a in row): rows_strict+=1
        if any(lo<=a<=hi for a in row): rows_thresh+=1
        if ink:
            rows_anyink+=1; inkwidths.append(ink[-1]-ink[0]+1)
    iw = sum(inkwidths)/len(inkwidths) if inkwidths else 0
    print("%-26s %4dx%-4d a=0:%5d 255:%5d partial:%5d | 1..%d:%4d  %d..%d:%4d  %d..254:%4d | rows: ink=%4d strictPartial=%4d threshPartial=%4d  meanInkW=%5.1f" % (
        os.path.basename(path), W,H,z,full,partial,
        lo-1,cnt(1,lo-1), lo,hi,cnt(lo,hi), hi+1,cnt(hi+1,254),
        rows_anyink, rows_strict, rows_thresh, iw))

files = sys.argv[1:]
for f in files:
    try: analyze(f)
    except Exception as e: print(f, "ERR", e)
