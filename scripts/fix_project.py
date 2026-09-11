from pathlib import Path
import xml.etree.ElementTree as ET
p=Path(__file__).resolve().parent.parent/'riscv_hdmi.xml'
ns='http://www.efinixinc.com/enf_proj'
ET.register_namespace('efx',ns)
ET.register_namespace('xsi','http://www.w3.org/2001/XMLSchema-instance')
t=ET.parse(p)
d=t.getroot().find(f'{{{ns}}}design_info')
files=list(d.findall(f'{{{ns}}}design_file'))
for f in files: d.remove(f)
for i,f in enumerate(files): d.insert(i+1,f)
ET.indent(t,space='    ')
t.write(p,encoding='utf-8',xml_declaration=False)
