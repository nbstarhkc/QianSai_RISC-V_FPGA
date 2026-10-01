"""Generate the Sapphire SoC for gpu_soc via Efinity's own IP manager.

Run with Efinity's python after bin/setup.bat (needs grpc from the IP manager).
Reads ip/soc/settings.json + riscv_hdmi.xml/.peri.xml, writes the generated
netlist under ip/soc/source/hardware/netlist/.

This project's SoC configuration (vs the old soc_unified):
  FPU=1, FPEXT=0     单精度浮点（省掉双精度那一大截 LE，同时避免重写游戏代码的 float）
  DCacheSize=16KiB, DCACHEWAY=4   ★ 根除旧工程 4KB 单路 D-cache 造成的 stride 别名灾难
  ICacheSize=16KiB, ICACHEWAY=4
  CustomInstruction=0  本工程前端不走 CFU；定点 ALU 到 P4 再加
  I2C0=0               未用
"""
import json
import os
import socket
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    ef = Path(os.environ['EFINITY_HOME'])
    sys.path[:0] = [str(ef / 'ipm/bin'), str(ef / 'ipm/bin/rpc')]
    import grpc
    from rpc import service_pb2, service_pb2_grpc

    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    env = os.environ.copy()
    env.update(PYTHONHOME=str(ef / 'python311'), EFXIPM_HOME=str(ef / 'ipm'),
               EFXPT_HOME=str(ef / 'pt'), EFXPGM_HOME=str(ef / 'pgm'),
               EFINITY_USER_DIR_INI=str(Path(os.environ['LOCALAPPDATA']) / 'efinity/user_dir.ini'))
    (ROOT / 'logs').mkdir(exist_ok=True)
    cmd = [sys.executable, '-u', str(ef / 'ipm/bin/rpc/ipm_server.py'), '--port', str(port)]
    with (ROOT / 'logs' / 'ipm_server.log').open('w', encoding='utf-8') as log:
        proc = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            with grpc.insecure_channel(f'127.0.0.1:{port}') as channel:
                grpc.channel_ready_future(channel).result(timeout=30)
                stub = service_pb2_grpc.IpmStub(channel)
                req = service_pb2.GenerateIPRequest(
                    project_path=str(ROOT),
                    settings_json_path=str(ROOT / 'ip/soc/settings.json'),
                    device_name='Ti60F225', family_name='Titanium',
                    peri_xml_file_path=str(ROOT / 'riscv_hdmi.peri.xml'),
                    project_xml_path=str(ROOT / 'riscv_hdmi.xml'))
                result = stub.GenerateIP(req, timeout=900)
                print('GenerateIP:', result.result, flush=True)
                if result.result != 'ok':
                    raise RuntimeError(result.result)
        finally:
            proc.terminate()
            proc.wait(timeout=10)
    netlist = ROOT / 'ip/soc/source/hardware/netlist/EfxSapphireSoc.v'
    if not netlist.exists():
        raise RuntimeError('netlist missing after generation')
    txt = netlist.read_text(encoding='utf-8', errors='replace')
    print('netlist ok; FpuCore present:', 'FpuCore' in txt, flush=True)


if __name__ == '__main__':
    main()
