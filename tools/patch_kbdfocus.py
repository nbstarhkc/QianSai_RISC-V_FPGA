# -*- coding: utf-8 -*-
"""修键盘脚本的两个问题（用户实测）：
1) Windows 11 默认终端是 Windows Terminal —— `GetConsoleWindow()` 返回的不是那个可见窗口，
   于是 `GetForegroundWindow() == GetConsoleWindow()` 永远为假，脚本认为"不在前台"、
   一个键都不发（用户看到刷屏的"已暂停发送"）。
   改法：默认**始终发送**（GetAsyncKeyState 本来就是全局的，不依赖焦点）；
   想恢复"只在窗口前台时发"用 --focus-only。另加 F12 随时暂停/继续发送。
2) "窗口不在前台" 每 2 秒打一次、板子静默提示也会重复 —— 改成只在状态变化时打一次。
"""
import io

P = 'tools/rr_keyboard.py'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# --- 1) 参数：--focus-only，去掉 --ignore-focus（保留兼容） ---
rep('''    ap.add_argument("--ignore-focus", action="store_true",
                    help="不在这个窗口是前台时也发键（默认只在窗口前台时发，防误操作）")''',
    '''    ap.add_argument("--focus-only", action="store_true",
                    help="只在控制台窗口是前台窗口时才发键（默认始终发送）")
    ap.add_argument("--ignore-focus", action="store_true",
                    help="（已废弃，忽略；默认就是始终发送）")''', '参数')

rep('''    IGNORE_FOCUS = bool(a.ignore_focus) or (os.environ.get("RR_KBD_IGNORE_FOCUS") == "1")''',
    '''    global FOCUS_ONLY
    # 默认始终发送：Windows 11 默认终端是 Windows Terminal，GetConsoleWindow() 拿到的是
    # 假句柄，用焦点判断会永远"不在前台"→ 一个键都发不出去（实测踩过）。
    FOCUS_ONLY = bool(a.focus_only) or (os.environ.get("RR_KBD_FOCUS_ONLY") == "1")''', '开关')

rep('IGNORE_FOCUS = False' + CR + CR + 'def main():', 'FOCUS_ONLY = False' + CR + CR + 'def main():', '全局变量')

# --- 2) 焦点判断 + F12 暂停状态 ---
rep('''            focused = IGNORE_FOCUS or foreground_is_console()''',
    '''            if FOCUS_ONLY:
                focused = foreground_is_console()
            else:
                focused = True
            # F12 暂停/继续（不依赖焦点判断，自己掌握）
            f12 = down(0x7B)
            if f12 and not prev.get(0x7B):
                paused = not paused
                print("")
                print("  == %s ==" % ("已暂停发送（再按 F12 继续）" if paused else "继续发送按键"))
                print("")
            prev[0x7B] = f12
            if paused:
                focused = False''', '焦点+F12')

rep('    last_status = 0.0' + CR + '    silent = 0', '    last_status = 0.0' + CR + '    silent = 0' + CR + '    paused = False' + CR + '    was_focused = True' + CR + '    warned_silent = False', 'paused 初值')

# --- 3) 提示只在状态变化时打一次 ---
rep('''                if ln:
                    print("  板端: %s" % ln[:110])
                    silent = 0
                else:
                    silent += 1
                    if silent == 3:''',
    '''                if ln:
                    print("  板端: %s" % ln[:110])
                    silent = 0
                    warned_silent = False
                else:
                    silent += 1
                    if silent == 3 and not warned_silent:
                        warned_silent = True''', '静默提示只打一次')

rep('''                if not focused:
                    print("  (窗口不在前台，已暂停发送 —— 点一下这个窗口继续)")''',
    '''                if not focused and was_focused:
                    print("  (已暂停发送 —— 按 F12 继续；或去掉 --focus-only)")''', '暂停提示只打一次')

rep('''            else:
                b.poll_log()''',
    '''            else:
                b.poll_log()
            was_focused = focused''', '记录 focus 变化')

# --- 4) 横幅说明更新 ---
rep('''* 键盘只在**这个窗口**是当前窗口时生效；切到别的窗口就自动停手。''',
    '''* 默认**始终发送**按键（不要求窗口在前台）—— 按 F12 可以随时暂停/继续。
  想恢复"只在窗口前台时发键"（防误操作），用 --focus-only 启动。''', '横幅')

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
