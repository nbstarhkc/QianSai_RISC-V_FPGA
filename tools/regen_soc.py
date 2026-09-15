# -*- coding: utf-8 -*-
"""用 Efinity 自己的 IP manager（gRPC）按 settings.json 重新生成 SoC IP。

IDE 内部就是这么做的：起 ipm_server.py -> 调 GenerateIP。
注意 GenerateIP 只在 <ip>/ipm 不存在时才真的生成（那是"已生成"标记），
所以调用前要先删掉 board/ip/soc/ipm。
"""
import os
import subprocess
import sys
import time

EF = 'D:/Efinity/2026.1'                     # 正斜杠：Windows Python 同样接受
os.environ['EFINITY_HOME'] = EF
os.environ['EFXIPM_HOME'] = EF + '/ipm'
sys.path.insert(0, EF + '/python311/Lib/site-packages')
sys.path.insert(0, EF + '/ipm/bin')
sys.path.insert(0, EF + '/ipm/bin/rpc')

from efinity_plugin.IpmRpc import IpmRpcStub  # noqa: E402

BOARD = ('C:/Users/Eren_change/Desktop/some_document/code/2026qs/'
         'demo_runs/rrootage_engine/board')
settings = BOARD + '/ip/soc/settings.json'
peri = BOARD + '/riscv_hdmi.peri.xml'

stub = IpmRpcStub()
port = stub.get_port()
cmd = [sys.executable, '-u', EF + '/ipm/bin/rpc/ipm_server.py', '--port', port]
env = os.environ.copy()
env['PYTHONHOME'] = EF + '/python311'
env['EFINITY_HOME'] = EF
env['EFXIPM_HOME'] = EF + '/ipm'
env['EFXPT_HOME'] = EF + '/pt'
env['EFXPGM_HOME'] = EF + '/pgm'
env['PATH'] = (EF + '/python311/bin' + os.pathsep + EF + '/bin' + os.pathsep
               + env.get('PATH', ''))
env['EFINITY_USER_DIR_INI'] = (os.environ.get('LOCALAPPDATA', 'C:/Users/Default') + '/efinity/user_dir.ini')
env['QT_QPA_PLATFORM_PLUGIN_PATH'] = EF + '/python311/platforms'
env['QT_PLUGIN_PATH'] = EF + '/bin'
print('python :', sys.executable)
print('server :', ' '.join(cmd))
log = open(BOARD + '/tmp/ipm_server.log', 'w', encoding='utf-8', errors='replace')
proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, env=env)
try:
    stub.PingServer(wait_for_ready=True)      # 非阻塞：结果走回调，返回 None
    for _ in range(60):                       # 等 server ready
        if stub.is_connected():
            break
        time.sleep(0.5)
    print('server connected :', stub.is_connected())
    if not stub.is_connected():
        raise SystemExit(2)
    # 直接走 gRPC（不经过会吞异常的 helper），把服务端的真实错误打出来
    import grpc
    from rpc import service_pb2, service_pb2_grpc
    ch = grpc.insecure_channel('127.0.0.1:' + port)
    st = service_pb2_grpc.IpmStub(ch)
    req = service_pb2.GenerateIPRequest()
    req.project_path = BOARD
    req.settings_json_path = settings
    req.device_name = 'Ti60F225'
    req.family_name = 'Titanium'
    req.peri_xml_file_path = peri
    try:
        resp = st.GenerateIP(req, timeout=900)
        r = (resp.result == 'ok')
        print('result field :', resp.result)
    except grpc.RpcError as e:
        print('RpcError :', e.code(), e.details())
        r = False
    print('GenerateIP  :', r)
finally:
    try:
        stub.StopServer()
    except Exception as e:  # noqa: BLE001
        print('StopServer  :', e)
    time.sleep(1.5)
    if proc.poll() is None:
        proc.terminate()
    log.close()
print('done')
