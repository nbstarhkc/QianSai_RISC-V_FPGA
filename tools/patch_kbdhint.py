# -*- coding: utf-8 -*-
"""给 rr_keyboard.py 加一个"板子静默"提示，并把使用说明写得更直白。

背景：跑 `flash_tool.py read/write` 会把 flash-loader 位流打进 FPGA，游戏就停了；
      这时键盘脚本还能连串口但板子什么都不回，用户容易以为脚本坏了。
"""
import io

P = 'tools/rr_keyboard.py'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'

old = """            if now - last_status > 2.0:
                last_status = now
                ln = b.poll_log()
                if ln:
                    print("  板端: %s" % ln[:110])
                if not focused:
                    print("  (窗口不在前台，已暂停发送 —— 点一下这个窗口继续)")
            else:
                b.poll_log()"""
new = """            if now - last_status > 2.0:
                last_status = now
                ln = b.poll_log()
                if ln:
                    print("  板端: %s" % ln[:110])
                    silent = 0
                else:
                    silent += 1
                    if silent == 3:
                        print("")
                        print("  !! 板子一直没有日志输出。可能原因：")
                        print("     1) 刚跑过 flash_tool.py read/write（那会把 flash-loader 打进 FPGA，游戏停了）")
                        print("        解决：重新部署 -> python tools/deploy_app.py firmware/build/game.bin --bit board/outflow/riscv_hdmi.bit")
                        print("        或者干脆断电重上电（Flash 里已固化最新版）")
                        print("     2) 串口不对（当前 %s）—— 用 --port COMxx 指定" % b.port)
                        print("     3) 板子没上电 / USB 没插")
                        print("")
                if not focused:
                    print("  (窗口不在前台，已暂停发送 —— 点一下这个窗口继续)")
            else:
                b.poll_log()"""
assert old.replace('\n', CR) in s, 'silent hint'
s = s.replace(old.replace('\n', CR), new.replace('\n', CR), 1)

# silent 计数器
old2 = "    last_status = 0.0" + CR + "    try:"
new2 = "    last_status = 0.0" + CR + "    silent = 0" + CR + "    try:"
assert old2 in s, 'counter'
s = s.replace(old2, new2, 1)

# 说明书里加一句“板子要在跑游戏”
old3 = "* 键盘只在**这个窗口**是当前窗口时生效；切到别的窗口就自动停手。"
new3 = ("* 键盘只在**这个窗口**是当前窗口时生效；切到别的窗口就自动停手。\n"
        "* 前提：板子上正在跑游戏（屏幕上能看到标题页/游戏画面）。如果刚烧过 Flash，\n"
        "  板子会停在 flash-loader —— 断电重上电，或让我重新 deploy 一次。")
assert old3.replace('\n', CR) in s, 'banner'
s = s.replace(old3.replace('\n', CR), new3.replace('\n', CR), 1)

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok: 静默提示 + 说明')
