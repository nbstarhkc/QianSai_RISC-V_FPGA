"""Generate an isolated Sapphire FPU candidate with Efinity's own IP manager.

Run using Efinity/bin/python3.bat after bin/setup.bat. The active IP is not
modified; generated files and logs stay under the requested output directory.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, default=ROOT/'logs/rr_soc_candidate')
    ap.add_argument('--ocr-kib', type=int, choices=(32,64), default=32)
    ap.add_argument('--icache-kib', type=int, choices=(4,8,16,32), default=16)
    ap.add_argument('--icache-ways', type=int, choices=(1,2,4,8), default=4)
    # Defaults reproduce the active core (D$ 4 KiB direct-mapped, no custom
    # instruction port). --custom-instruction exposes the CPU's custom-0
    # opcode as an external command/response port for a coupled accelerator.
    ap.add_argument('--dcache-kib', type=int, choices=(4,8,16), default=4)
    ap.add_argument('--dcache-ways', type=int, choices=(1,2,4), default=1)
    ap.add_argument('--custom-instruction', action='store_true')
    ap.add_argument('--no-fpu', action='store_true', help='generate an RV32IM core without FPU')
    args = ap.parse_args()
    if args.icache_kib*1024//args.icache_ways>4096:
        ap.error('Sapphire supports at most 4 KiB per instruction-cache way')
    if args.dcache_kib*1024//args.dcache_ways>4096:
        ap.error('Sapphire supports at most 4 KiB per data-cache way')
    out = args.out.resolve()
    if out.exists():
        raise SystemExit(f'Refusing to overwrite existing candidate: {out}')
    settings = out/'ip/soc/settings.json'
    settings.parent.mkdir(parents=True)
    conf = json.loads((ROOT/'ip/soc/settings.json').read_text(encoding='utf-8'))
    conf['conf']['FPU'] = "1'b0" if args.no_fpu else "1'b1"
    conf['conf']['FPEXT'] = "1'b0"
    conf['conf']['BARREL_SHIFTER'] = "1'b1"
    conf['conf']['OCRSize'] = str(args.ocr_kib*1024)
    conf['conf']['ICacheSize'] = str(args.icache_kib*1024)
    conf['conf']['ICACHEWAY'] = str(args.icache_ways)
    conf['conf']['DCacheSize'] = str(args.dcache_kib*1024)
    conf['conf']['DCACHEWAY'] = str(args.dcache_ways)
    conf['conf']['CustomInstruction'] = "1'b1" if args.custom_instruction else "1'b0"
    settings.write_text(json.dumps(conf, indent=4)+'\n', encoding='utf-8')
    for name in ('riscv_hdmi.xml', 'riscv_hdmi.peri.xml'):
        shutil.copy2(ROOT/name, out/name)
    ef = Path(os.environ['EFINITY_HOME'])
    sys.path[:0] = [str(ef/'ipm/bin'), str(ef/'ipm/bin/rpc')]
    import grpc
    from rpc import service_pb2, service_pb2_grpc
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    env = os.environ.copy()
    env.update(PYTHONHOME=str(ef/'python311'), EFXIPM_HOME=str(ef/'ipm'),
               EFXPT_HOME=str(ef/'pt'), EFXPGM_HOME=str(ef/'pgm'),
               EFINITY_USER_DIR_INI=str(Path(os.environ['LOCALAPPDATA'])/'efinity/user_dir.ini'))
    cmd = [sys.executable, '-u', str(ef/'ipm/bin/rpc/ipm_server.py'), '--port', str(port)]
    with (out/'ipm_server.log').open('w', encoding='utf-8') as log:
        proc = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            with grpc.insecure_channel(f'127.0.0.1:{port}') as channel:
                grpc.channel_ready_future(channel).result(timeout=30)
                stub = service_pb2_grpc.IpmStub(channel)
                req = service_pb2.GenerateIPRequest(
                    project_path=str(out), settings_json_path=str(settings),
                    device_name='Ti60F225', family_name='Titanium',
                    peri_xml_file_path=str(out/'riscv_hdmi.peri.xml'),
                    project_xml_path=str(out/'riscv_hdmi.xml'))
                result = stub.GenerateIP(req, timeout=900)
                print('GenerateIP:', result.result, flush=True)
                if result.result != 'ok':
                    raise RuntimeError(result.result)
        finally:
            proc.terminate()
            proc.wait(timeout=10)
    netlist = out/'ip/soc/source/hardware/netlist/EfxSapphireSoc.v'
    if not netlist.exists():
        raise RuntimeError('Generated netlist is missing')
    has_fpu = 'FpuCore' in netlist.read_text(encoding='utf-8')
    if has_fpu == args.no_fpu:
        raise RuntimeError('Generated netlist FPU presence does not match the requested configuration')
    print('Isolated official IP candidate:', out, flush=True)


if __name__ == '__main__':
    main()
