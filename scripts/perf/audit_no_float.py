"""RV32IM全固件门禁：最终ELF/boot ISA、浮点指令与软浮点/数学入口。"""
from pathlib import Path
import subprocess
import re
import hashlib
import json
ROOT=Path(__file__).resolve().parents[2]
TC=Path('D:/Efinity/efinity-riscv-ide-2026.1/toolchain/bin')
HELPER=re.compile(r'__(?:(?:add|sub|mul|div|neg|eq|ne|gt|ge|lt|le|unord)(?:sf|df|tf)\d|(?:fix|float|extend|trunc)\w*(?:sf|df|tf)\w*)|^(?:sin|cos|tan|sqrt|pow|floor|ceil|round|rint|lrint|fmod|exp|log)(?:f|l)?$')
FOP=re.compile(r'^(?:f(?:l[wdq]|s[wdq]|madd\.[sdq]|msub\.[sdq]|nmadd\.[sdq]|nmsub\.[sdq]|add\.[sdq]|sub\.[sdq]|mul\.[sdq]|div\.[sdq]|sqrt\.[sdq]|sgnj\w*\.[sdq]|min\.[sdq]|max\.[sdq]|cvt\.|mv\.|eq\.[sdq]|lt\.[sdq]|le\.[sdq]|class\.[sdq]))')

def main():
    result={}
    for name in ('blit','boot'):
        elf=ROOT/'firmware/build'/f'{name}.elf'
        syms=subprocess.check_output([str(TC/'riscv-none-elf-nm.exe'),str(elf)],text=True)
        bad=[l for l in syms.splitlines() if HELPER.search(l.split()[-1])]
        attrs=subprocess.check_output([str(TC/'riscv-none-elf-readelf.exe'),'-A',str(elf)],text=True)
        match=re.search(r'Tag_RISCV_arch: "([^"]+)"',attrs)
        header=subprocess.check_output([str(TC/'riscv-none-elf-readelf.exe'),'-h',str(elf)],text=True)
        assert re.search(r'Flags:\s+0x0\b',header),header
        isa=match.group(1) if match else 'attributes stripped; ELF flags=0 (soft ABI), disassembly audited'
        if match:assert 'rv32i' in isa and not re.search(r'_(?:f|d)\d',isa),isa
        dis=subprocess.check_output([str(TC/'riscv-none-elf-objdump.exe'),'-d',str(elf)],text=True)
        inst=[]
        for l in dis.splitlines():
            m=re.match(r'^\s*[0-9a-f]+:\s+[0-9a-f]+\s+(\S+)',l)
            if m and (FOP.match(m.group(1)) or ('fcsr' in l or 'fflags' in l or 'frm,' in l)):inst.append(l)
        assert not bad,(name,bad)
        assert not inst,(name,inst)
        result[name]={'isa':isa,'softfloat_symbols':len(bad),'floating_instructions':len(inst),'sha256':hashlib.sha256(elf.read_bytes()).hexdigest()}
    for n in ('blit.bin','app.flash.bin'):
        p=ROOT/'firmware/build'/n
        result[n]={'bytes':p.stat().st_size,'sha256':hashlib.sha256(p.read_bytes()).hexdigest()}
    output=ROOT/'tmp/integer_final_audit.json'
    output.write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(result,ensure_ascii=False,indent=2))
if __name__=='__main__':main()
