#!/usr/bin/env python3
"""Parse t2.vcd and print a per-cycle trace of blit_dma_v2 handshake signals
from t=3.0us onward (T1 ends ~3.2us, T2 hangs after)."""
import re, sys

SIGS = ["clk","state","w_state","r_state","aff_state","w_beats","w_index","b_beats","b_valid","b_busy",
        "m_awvalid","m_awready","m_awlen","m_wvalid","m_wready","m_wlast","bvalid_s","m_bready",
        "m_arvalid","m_arready","m_arlen","m_rvalid","m_rready","r_beats","r_remaining","r_rows",
        "op_in_valid","op_in_ready","op_out_valid","op_out_last","cfg_op","r_dst_phase","r_buf","w_buf"]

path = sys.argv[1] if len(sys.argv)>1 else "t2.vcd"
ids = {}      # id -> name
name_want = set(SIGS)
cur_time = 0
# pass 1: header
with open(path) as f:
    for line in f:
        if line.startswith("$var"):
            m = re.match(r"\$var\s+\w+\s+(\d+)\s+(\S+)\s+(\S+)", line)
            if m:
                width, ident, name = m.group(1), m.group(2), m.group(3)
                base = name.split("[")[0]
                if base in name_want:
                    ids.setdefault(ident, []).append((base, int(width)))
        elif line.startswith("$enddefinitions"):
            break

vals = {}   # name -> int
rows = []
with open(path) as f:
    in_hdr = True
    for line in f:
        if in_hdr:
            if line.startswith("$enddefinitions"): in_hdr=False
            continue
        line=line.strip()
        if not line: continue
        if line[0]=='#':
            cur_time = int(line[1:])
        elif line[0]=='b':
            _, ident = line.split()[:2] if len(line.split())>=2 else (None,None)
            # value may contain x/z
            parts=line.split(None,1)
            if len(parts)==2:
                v, ident = parts[0][1:], parts[1].strip()
                if ident in ids:
                    for (nm,w) in ids[ident]:
                        try: vals[nm]=int(v,2) if not any(c in v for c in "xz") else -1
                        except: vals[nm]=-1
        elif line[0] in "01xz":
            ident=line[1:].strip()
            if ident in ids:
                for (nm,w) in ids[ident]:
                    vals[nm]= 1 if line[0]=='1' else (0 if line[0]=='0' else -1)
        # snapshot on clk rise
        # detect clk posedge: track separately
        if ident=="!" if False else False:
            pass
# simpler: rescan tracking clk
vals={}
clk_prev=0
clk_id=None
for k,(lst) in [(k,v) for k,v in ids.items()]:
    pass
# find clk ident
for ident,lst in ids.items():
    for (nm,w) in lst:
        if nm=="clk": clk_id=ident
out=[]
with open(path) as f:
    in_hdr=True
    for line in f:
        if in_hdr:
            if line.startswith("$enddefinitions"): in_hdr=False
            continue
        line=line.rstrip()
        if not line: continue
        if line[0]=='#':
            cur_time=int(line[1:]); continue
        c=line[0]
        if c=='b':
            parts=line.split(None,1)
            if len(parts)==2:
                v,ident=parts[0][1:],parts[1].strip()
                if ident in ids:
                    for (nm,w) in ids[ident]:
                        vals[nm]= int(v,2) if not any(ch in v for ch in "xz") else -1
        elif c in "01xz":
            ident=line[1:].strip()
            v = 1 if c=='1' else (0 if c=='0' else -1)
            if ident in ids:
                for (nm,w) in ids[ident]:
                    vals[nm]=v
            if ident==clk_id:
                if v==1 and clk_prev==0 and cur_time>=3000000:
                    out.append((cur_time, dict(vals)))
                clk_prev=v
for t,sn in out[:120]:
    def g(n): 
        v=sn.get(n,-1)
        return v if v>=0 else -1
    print(f"t={t:7d} st={g('state')} rs={g('r_state')} ws={g('w_state')} wbe={g('w_beats')} wie={g('w_index')} "
          f"arv={g('m_arvalid')} arr={g('m_arready')} arl={g('m_arlen')} rv={g('m_rvalid')} "
          f"awv={g('m_awvalid')} awr={g('m_awready')} awl={g('m_awlen')} wv={g('m_wvalid')} wr={g('m_wready')} wl={g('m_wlast')} bv={g('bvalid_s')} "
          f"iv={g('op_in_valid')} ov={g('op_out_valid')} ol={g('op_out_last')} rdp={g('r_dst_phase')} rb={g('r_buf')} wb={g('w_buf')} "
          f"bvalid0={g('b_valid')} op={g('cfg_op')}")
