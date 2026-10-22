#!/usr/bin/env python3
"""stream 固件：用 foe_sim_soa.c（dense + 跳过僵尸 BML）替换 foe_sim.c。

不改 scripts/build_firmware.py；在 stream 内生成并执行替换版。
产物与标准镜像同接口，热路径换 stream 补丁。
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GEN = ROOT / 'stream/scripts/gen_foe_soa.py'
IMPL = ROOT / 'stream/scripts/_bf_soa_impl.py'
BF = ROOT / 'scripts/build_firmware.py'

subprocess.run([sys.executable, str(GEN)], check=True)
subprocess.run([sys.executable, str(ROOT / 'stream/scripts/gen_frame_soa.py')], check=True)
subprocess.run([sys.executable, str(ROOT / 'stream/scripts/gen_draw2_soa.py')], check=True)
subprocess.run([sys.executable, str(ROOT / 'stream/scripts/gen_rr_port_soa.py')], check=True)

src = BF.read_text(encoding='utf-8')
src = src.replace(
    "game_center_sources.append((rr+'/rr_port.c', [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))",
    "game_center_sources.append((str(__import__('pathlib').Path(r'%s')/'stream'/'firmware'/'rr_port_soa.c'), [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))" % str(ROOT).replace('\\', '/'),
    1)
old = "game_center_sources.append((rr+'/'+n+'.c',rr_opts,'rr_'+n+'.o'))"
new = (
    "soa = __import__('pathlib').Path(r'%s')/'stream'/'firmware'\n"
    "        src_path = str(soa/'foe_sim_soa.c') if n=='foe_sim' else "
    "(str(soa/'frame_sim_soa.c') if n=='frame_sim' else "
    "(str(soa/'draw2_sim_soa.c') if n=='draw2_sim' else (str(soa/'rr_port_soa.c') if n=='rr_port' else rr+'/'+n+'.c')))\n"
    "        game_center_sources.append((src_path,rr_opts,'rr_'+n+'.o'))"
) % str(ROOT).replace('\\', '/')
if old not in src:
    raise SystemExit('build_firmware_soa: pattern not found')
src = src.replace(old, new, 1)
# op9 测量模块 rr_perf.c（引擎 14 根 perf 事件快照）
# 外部叠加：给 SoA 树加 -DRR_SOA=1 宏（自检代码只在 SoA 树编译）
src = src.replace("    rr_opts += rr_prof_opts",
                  """    rr_prof_opts += ['-DRR_SOA=1']
    rr_opts += rr_prof_opts
    rr_opts += ['-DFRAG_PROBE_IMMORTAL', '-DFRAG_PROBE_DUMP']   # 临时""", 1)
_RRPORT = "game_center_sources.append((str(__import__('pathlib').Path(r'{root}')/'stream'/'firmware'/'rr_port_soa.c'), [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))"
_RRPERF = "    game_center_sources.append((str(__import__('pathlib').Path(r'{root}')/'stream'/'firmware'/'rr_perf.c'), [*opts,'-I',rr], 'rr_perf.o'))"
src = src.replace(
    _RRPORT.format(root=str(ROOT).replace('\\', '/')),
    _RRPORT.format(root=str(ROOT).replace('\\', '/')) + "\n" + _RRPERF.format(root=str(ROOT).replace('\\', '/')),
    1)
# 生成物放在 stream/scripts/，原脚本的 ROOT=parent.parent 会指到 stream/，改为工程根
src = src.replace(
    "ROOT = Path(__file__).resolve().parent.parent",
    "ROOT = Path(r'%s')" % str(ROOT).replace('\\', '/'),
    1)
IMPL.write_text(src, encoding='utf-8')
print('wrote', IMPL)
# 【2026-09-28 计数源修复】completed（B(0x64)）被 sprite_batch 子描述符放大 ~5 倍
# （每个 op9 = 1 feeder + 4 children，各 +1）。旧 clamp min(done,r_submitted) 把
# 背压整段关掉 → CPU 追尾取指器、覆写未取走的环槽 → 描述符撕裂 → 引擎 CHECK
# 报错（板上 FAIL=0x201，361 帧后偶发）。槽位可复用的真实条件是"已被取指器读走"：
# f_got（B(0xb8)，绝对单调）。帧栅栏同理：completed 会被放大 → 提前放行；
# 改等队列排空（0x58: count/active/packing 全清）。
hw = ROOT / 'firmware/hw.c'
hw_src = hw.read_text(encoding='utf-8')
orig = hw_src
hw_src = hw_src.replace('uint32_t done=B(0x64)-r_base;', 'uint32_t done=B(0xb8);')
hw_src = hw_src.replace(
    'if(done>r_reclaimed)r_reclaimed=(done>r_submitted)?r_submitted:done;',
    'if(done>r_reclaimed)r_reclaimed=done;')
hw_src = hw_src.replace('while(B(0x64)<target){', 'while(B(0x58)&0x11fu){')
hw_src = hw_src.replace('while(B(0x64)!=target){', 'while(B(0x58)&0x11fu){')
# FAIL=8 现场取证：把队列/取指/sprite_batch 的状态打出来再停机
hw_src = hw_src.replace(
    'if(tick()-t>200000000u) fail(8);',
    'if(tick()-t>200000000u){ report(" r_st=",B(0x58));report(" r_b8=",B(0xb8));'
    'report(" r_b4=",B(0xb4));report(" r_64=",B(0x64));report(" r_sb=",REG(0xf8100908u));'
    'report(" r_sub=",r_submitted);report(" r_rec=",r_reclaimed); fail(8); }')
# op9 环内喂弹：暴露 ring_slot/ring_commit 给 stream 适配层（幂等：只注入一次）
if 'blit_ring_slot_raw' not in hw_src:
    hw_src = hw_src.replace(
        '/* Frame fence: the tail is already current',
        'uint32_t* blit_ring_slot_raw(void){ return ring_slot(); }\n'
        'void blit_ring_commit_raw(void){ ring_commit(); }\n'
        '/* Frame fence: the tail is already current', 1)
    hw.write_text(hw_src, encoding='utf-8')
    print('patched hw.c ring wrappers')
# 【kit op9 环交错收口】ring_slot/ring_flush_all 在让出环槽前先收口未满的 op9 组。
# 不收口的后果（kit g_sp_kit=1 有敌人必卡死的根因）：sp_draw_cell 每 4 颗才
# commit 一次，半组占着 ring_slot；此时 death_sprite/player_sprite 等普通环命令
# 调 ring_slot 拿到同一个槽，op9 字与 op4 字互相覆盖（ds/twth 被换成位置/tint
# 字）→ 描述符撕裂，且 sp_cnt==4 的 commit 又推进一个从未写过的陈旧槽 → 引擎
# 执行垃圾命令/越界写 → 永不排空（jtag_reload "Blit engine did not drain"）。
# sp_flush 把半组补齐空弹（屏外+零缩放，bbox 裁剪丢弃）再 commit，保序且无像素。
if 'if(sp_flush)sp_flush();' not in hw_src:
    hw_src = hw_src.replace(
        'static void ring_flush_all(void);     /* forward: used by blit_fence above */',
        'static void ring_flush_all(void);     /* forward: used by blit_fence above */\n'
        'extern void sp_flush(void) __attribute__((weak));  /* op9 组收口；stock 链接=0 */',
        1)
    hw_src = hw_src.replace(
        'static uint32_t* ring_slot(void){\n uint32_t limit=',
        'static uint32_t* ring_slot(void){\n'
        ' if(sp_flush)sp_flush();   /* 抢槽前收口未满 op9 组（弱符号；无喂入器为空操作） */\n'
        ' uint32_t limit=',
        1)
    hw_src = hw_src.replace(
        'static void ring_flush_all(void){\n if(r_cleaned!=r_submitted){',
        'static void ring_flush_all(void){\n if(sp_flush)sp_flush();\n if(r_cleaned!=r_submitted){',
        1)
    if 'if(sp_flush)sp_flush();' not in hw_src:
        raise SystemExit('hw.c op9 close hook: anchors not found')
    hw.write_text(hw_src, encoding='utf-8')
    print('patched hw.c op9 group close hooks')
# 【2026-09-28 kit op9 板上 FAIL=201 根因链】两条：
# ① .rrbss 不在任何清零表里：link.ld 把 rr_*.o 的 .bss 单独截进 .rrbss（NOLOAD），
#    boot_init 只清 .bss/.gcram_bss_start..__gcram_end——上一会话残留的 sp_cnt=2/
#    sp_slot 会让 ring_slot 收口钩子（sp_flush）提交幽灵组：tail 推进到一个从未
#    写过的槽 → 取指器读到 op=0 的陈旧描述符 → 引擎 CHECK 报错（板上 FAIL=201，
#    JTAG 槽位取证：pad 组落在旧 sp_slot、失败槽全 0）。在队列 init 清一次
#    （= bss 语义；rr 的 .rrdata 每次 launch 自行恢复，不受影响）。
# ② realign 的 drain 判据 (B(0xb4)&0xff)!=0 有 8 位盲：0xb4 读回是
#    {f_busy,f_remain} 且 f_remain 只有 8 位，发布在途描述符是 256 的倍数时
#    看不见；旧 app 的 f_tail 又只能单调抬高——残余描述符必被取指。改成
#    f_busy|f_remain 全判 + 连续 4 次静默才算排空。
if '__rrbss_start' not in hw_src:
    hw_src = hw_src.replace(
        '__attribute__((section(".text.ddr"))) void blit_queue_init(void) {\n',
        '__attribute__((section(".text.ddr"))) void blit_queue_init(void) {\n'
        ' { extern uint32_t __rrbss_start[],__rrbss_end[];\n'
        '   for(uint32_t *p=__rrbss_start;p<__rrbss_end;p++)*p=0; }\n',
        1)
    hw_src = hw_src.replace(
        'while((B(0xb4)&0xffu)!=0u){ if(B(0x58)&0x200u)break; if(tick()-wt>100000000u)break; }',
        '{ unsigned idle=0; while(idle<4){ if(B(0x58)&0x200u)break;\n'
        '    if((B(0xb4)&0x1ffu)==0u){ if(++idle>=4)break; } else idle=0;\n'
        '    if(tick()-wt>100000000u)break; } }',
        1)
    if '__rrbss_start' not in hw_src:
        raise SystemExit('hw.c rrbss clear: anchor not found')
    hw.write_text(hw_src, encoding='utf-8')
    print('patched hw.c rrbss clear + realign drain')
if hw_src != orig:
    hw.write_text(hw_src, encoding='utf-8')
    print('patched hw.c ring wait + reclaimed clamp')
# kit op9 接入：render.c 的 enemy_identity 恒等路径路由到 sp_draw_cell（A/B g_sp_kit 默认 0）。
# u0f 映射（解析解）：锚点=(w/2,h/2)、位置=精灵中心、sc=1,inv=1,ang=0,raw=1；flip 走镜像。
# 裁剪不影响像素（纹理坐标在屏像素 X 处 = ia·X+const，const 与裁剪角无关）。
# 【v2】raw=1 紧凑约定：w1=tint、w2=add（完整 32 位直通 → 与 enemy_identity 的
# blit_affine 描述符逐像素等价，含 burn 红 tint 与 hit 加亮 add）；sc/inv 隐含 1.0。
rt = ROOT / 'firmware/render.c'
rt_src = rt.read_text(encoding='utf-8')
_OLD_KIT = r'''
#define SPB_BASE 0xF8100900u
extern void sp_draw_cell(int cell,int x,int y,int32_t sc,int32_t inv,int ang,int flip,int alpha) __attribute__((weak));
uint32_t g_sp_kit __attribute__((section(".ddr_bss")));  /* 'k2' A/B：1=op9，0=旧 blit_affine */
static int sp_kit_cells_up;
static void sp_kit_frame(uint32_t fb){
  extern uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2,dual_sample,burst_cap;
  if(!sp_kit_cells_up){ int t;
    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);
      REG(SPB_BASE+0x10)=t;
      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);
      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;
      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u); }
    sp_kit_cells_up=1; }
  { uint32_t flags=(affine_uncached?256u:0u)|(row_pipeline?0u:512u)|(background_pipeline?0u:1024u)
      |(read_pipe2?2048u:0u)|(write_pipe2?4096u:0u)|(dual_sample?8192u:0u);
    /* 配置寄存器每帧一次（fb 换缓冲才重写）：每体 4 次 APB 写是纯浪费。 */
    static uint32_t sp_last_fb; static uint32_t sp_last_flags;
    if(fb!=sp_last_fb||flags!=sp_last_flags){
      REG(SPB_BASE+0x40)=fb; REG(SPB_BASE+0x44)=flags; REG(SPB_BASE+0x48)=burst_cap;
      REG(SPB_BASE+0x4c)=((uint32_t)640u<<16);
      sp_last_fb=fb; sp_last_flags=flags;
    } }
}
static void sp_kit_body(uint32_t fb,const EnemyHot* hh,int32_t x,int32_t y,unsigned flip,uint32_t tint,uint32_t add){
  (void)add; sp_kit_frame(fb);
  sp_draw_cell((int)(hh-enemy_hot(0)),(int)((x+128)>>8),(int)((y+128)>>8),
               65536,65536,0,(int)flip,(int)(tint>>24));
}
'''
_NEW_KIT = r'''/* kit op9 v2 */
#define SPB_BASE 0xF8100900u
extern void sp_draw_cell(int cell,int x,int y,uint32_t tint,uint32_t add,int ang,int flip) __attribute__((weak));
extern uint32_t sp_cell_owner __attribute__((weak));
uint32_t g_sp_kit __attribute__((section(".ddr_bss")));  /* '2' A/B：1=op9，0=旧 blit_affine */
uint32_t g_sp_full __attribute__((section(".ddr_bss")));  /* '3' A/B：1=全纹理盒（crop 前行为，量流量刀用） */
static void sp_kit_frame(uint32_t fb){
  extern uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2,dual_sample,burst_cap;
  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;
    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);
      REG(SPB_BASE+0x10)=t;
      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);
      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;
      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u);  /* 锚点（raw=1 不用，语义留 raw=0） */
      REG(SPB_BASE+0x34)=g_sp_full?(((uint32_t)hh->h<<24)|((uint32_t)hh->w<<16)):hh->crop; }   /* crop 盒 {ch,cw,sy0,sx0}，RTL 直接推导盒 */
    if(&sp_cell_owner)sp_cell_owner=2; }
  { uint32_t flags=(affine_uncached?256u:0u)|(row_pipeline?0u:512u)|(background_pipeline?0u:1024u)
      |(read_pipe2?2048u:0u)|(write_pipe2?4096u:0u)|(dual_sample?8192u:0u);
    REG(SPB_BASE+0x40)=fb; REG(SPB_BASE+0x44)=flags; REG(SPB_BASE+0x48)=burst_cap;
    REG(SPB_BASE+0x4c)=((uint32_t)640u<<16); }
}
static void sp_kit_body(uint32_t fb,const EnemyHot* hh,int32_t x,int32_t y,unsigned flip,uint32_t tint,uint32_t add){
  sp_kit_frame(fb);
  sp_draw_cell((int)(hh-enemy_hot(0)),(int)((x+128)>>8),(int)((y+128)>>8),
               tint,add,0,(int)flip);
}
'''
if '/* kit op9 v2 */' not in rt_src:
    if _OLD_KIT in rt_src:
        rt_src = rt_src.replace(_OLD_KIT, _NEW_KIT, 1)
        rt_src = rt_src.replace(
            ' if(g_sp_kit){ sp_kit_body(fb,h,x,y,flip,tint,add); return; }',
            ' if(g_sp_kit&&sp_draw_cell){ sp_kit_body(fb,h,x,y,flip,tint,add); return; }', 1)
        print('render.c kit op9 upgraded to v2')
    else:
        _anchor = '__attribute__((noinline,section(".text.ddr"))) static void enemy_identity('
        if _anchor not in rt_src:
            raise SystemExit('render.c kit patch: enemy_identity anchor not found')
        rt_src = rt_src.replace(_anchor, _NEW_KIT + '\n' + _anchor, 1)
        _rt_anchor = '  return;\n }\n Affine out;'
        if _rt_anchor not in rt_src:
            raise SystemExit('render.c kit patch: identity-path anchor not found')
        rt_src = rt_src.replace(_rt_anchor,
            '  return;\n }\n if(g_sp_kit&&sp_draw_cell){ sp_kit_body(fb,h,x,y,flip,tint,add); return; }\n Affine out;', 1)
        print('render.c kit op9 routing inserted (v2)')
    rt.write_text(rt_src, encoding='utf-8')
# g_sp_kit 诊断键（'2'）：板上像素对拍用，切 op9/旧路径（数字键不撞玩法）
gc = ROOT / 'firmware/game.c'
gc_src = gc.read_text(encoding='utf-8')
if "g_sp_kit^=1" not in gc_src:
    _gk_anchor = " if(ch==']'){blit_fence();sort_kc^=1;continue;}"
    if _gk_anchor not in gc_src:
        raise SystemExit('game.c kit key patch: sort_kc anchor not found')
    gc_src = gc_src.replace(_gk_anchor,
        _gk_anchor + "\n if(ch=='2'){blit_fence();{extern uint32_t g_sp_kit;g_sp_kit^=1;}continue;}", 1)
    gc.write_text(gc_src, encoding='utf-8')
    print('patched game.c g_sp_kit key (2)')
# '3' = g_sp_full A/B（量 crop 流量刀）：切全纹理盒并强制 cell 表重载
if "g_sp_full^=1" not in gc_src:
    _gf2_anchor = " if(ch=='2'){blit_fence();{extern uint32_t g_sp_kit;g_sp_kit^=1;}continue;}"
    if _gf2_anchor not in gc_src:
        raise SystemExit('game.c g_sp_full key patch: anchor not found')
    gc_src = gc_src.replace(_gf2_anchor, _gf2_anchor +
        "\n if(ch=='3'){blit_fence();{extern uint32_t g_sp_full;g_sp_full^=1;"
        "{extern uint32_t sp_cell_owner __attribute__((weak));if(&sp_cell_owner)sp_cell_owner=0;}}"
        "continue;}", 1)
    gc.write_text(gc_src, encoding='utf-8')
    print('patched game.c g_sp_full key (3)')
# 【开销账本】kit 阴影段/身体段的引擎 14 事件归因窗口（rr_perf 第二/三窗口）：
# 段前 snap、段后 accum，报告期在 kit 报告里各打一行 [RREV1 shad]/[RREV2 body]。
# 弱符号守卫：stock 固件不链 rr_perf。
if 'rr_perf_snap1' not in rt_src:
    rt_src = rt.read_text(encoding='utf-8')
    rt_src = rt_src.replace(
        ' unsigned t_marker=tick();\n for(unsigned k=0;k<n;k++)enemy_marker(fb,order[k]);',
        ' {extern void rr_perf_snap1(void)__attribute__((weak));if(rr_perf_snap1)rr_perf_snap1();}\n'
        ' unsigned t_marker=tick();\n for(unsigned k=0;k<n;k++)enemy_marker(fb,order[k]);', 1)
    rt_src = rt_src.replace(
        ' cpu_shadow+=tick()-ct;stage_sample(2);',
        ' cpu_shadow+=tick()-ct;stage_sample(2);\n'
        ' {extern void rr_perf_accum1(void)__attribute__((weak));if(rr_perf_accum1)rr_perf_accum1();}', 1)
    rt_src = rt_src.replace(
        ' unsigned player_drawn=0;ct=tick();\n unsigned enemy_count_visible=0;',
        ' {extern void rr_perf_snap2(void)__attribute__((weak));if(rr_perf_snap2)rr_perf_snap2();}\n'
        ' unsigned player_drawn=0;ct=tick();\n unsigned enemy_count_visible=0;', 1)
    rt_src = rt_src.replace(
        ' if(!player_drawn)player_sprite(fb);\n unsigned cpu_enemy_render=tick()-ct;',
        ' if(!player_drawn)player_sprite(fb);\n'
        ' {extern void rr_perf_accum2(void)__attribute__((weak));if(rr_perf_accum2)rr_perf_accum2();}\n'
        ' unsigned cpu_enemy_render=tick()-ct;', 1)
    if 'rr_perf_snap2' not in rt_src:
        raise SystemExit('render.c perf-window patch: anchors not found')
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c perf windows (shad/body)')
if 'sp_last_fb' not in rt_src:
    _cfg_old = (
        "    REG(SPB_BASE+0x40)=fb; REG(SPB_BASE+0x44)=flags; REG(SPB_BASE+0x48)=burst_cap;\n"
        "    REG(SPB_BASE+0x4c)=((uint32_t)640u<<16); }\n}")
    _cfg_new = (
        "    static uint32_t sp_last_fb; static uint32_t sp_last_flags;\n"
        "    if(fb!=sp_last_fb||flags!=sp_last_flags){\n"
        "      REG(SPB_BASE+0x40)=fb; REG(SPB_BASE+0x44)=flags; REG(SPB_BASE+0x48)=burst_cap;\n"
        "      REG(SPB_BASE+0x4c)=((uint32_t)640u<<16);\n"
        "      sp_last_fb=fb; sp_last_flags=flags;\n    } }\n}")
    if _cfg_old in rt_src:
        rt_src = rt_src.replace(_cfg_old, _cfg_new, 1)
        rt.write_text(rt_src, encoding='utf-8')
        print('patched render.c sp_kit_frame per-frame')
# 【crop 盒】v2 树幂等升级：cell 装载写 crop 参数（0x34=hh->crop {ch,cw,sy0,sx0}），
# 0x1c 回归锚点语义。RTL 由 (sx0,sy0,cw,ch,w,h) 直接推导盒（c_box 走 BRAM，
# XLR 已贴死，寄存器阵列会溢出）；u0f 全纹素坐标不动，行数/AR/读流量随盒下降。
_cr_final = (
    "  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;\n"
    "    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);\n"
    "      REG(SPB_BASE+0x10)=t;\n"
    "      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);\n"
    "      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;\n"
    "      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u);  /* 锚点（raw=1 不用，语义留 raw=0） */\n"
    "      REG(SPB_BASE+0x34)=g_sp_full?(((uint32_t)hh->h<<24)|((uint32_t)hh->w<<16)):hh->crop; }   /* crop 盒 {ch,cw,sy0,sx0}，RTL 直接推导盒 */")
_cr_v3 = (   # crop v3：0x34=hh->crop（无 g_sp_full 开关）
    "  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;\n"
    "    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);\n"
    "      REG(SPB_BASE+0x10)=t;\n"
    "      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);\n"
    "      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;\n"
    "      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u);  /* 锚点（raw=1 不用，语义留 raw=0） */\n"
    "      REG(SPB_BASE+0x34)=hh->crop; }   /* crop 盒 {ch,cw,sy0,sx0}，RTL 直接推导盒 */")
_cr_v1 = (   # v2 但未写 0x34（原锚点形式）
    "  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;\n"
    "    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);\n"
    "      REG(SPB_BASE+0x10)=t;\n"
    "      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);\n"
    "      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;\n"
    "      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u); }")
_cr_v2 = (   # 过渡态：0x34={ch,cw}、0x1c={oy,ox}（RTL 曾按 ox/oy 存盒）
    "  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;\n"
    "    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);\n"
    "      unsigned sx0=hh->crop&255u, sy0=(hh->crop>>8)&255u, cw=(hh->crop>>16)&255u, ch=(hh->crop>>24)&255u;\n"
    "      int ox=(int)(2u*sx0+cw)-(int)hh->w, oy=(int)(2u*sy0+ch)-(int)hh->h;\n"
    "      REG(SPB_BASE+0x10)=t;\n"
    "      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);\n"
    "      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;\n"
    "      REG(SPB_BASE+0x1c)=((uint32_t)(uint16_t)(int16_t)oy<<16)|(uint16_t)(int16_t)ox;\n"
    "      REG(SPB_BASE+0x34)=((uint32_t)ch<<16)|(uint16_t)cw; }")
if _cr_final not in rt_src:
    if _cr_v3 in rt_src:
        rt_src = rt_src.replace(_cr_v3, _cr_final, 1)
        rt.write_text(rt_src, encoding='utf-8')
        print('render.c kit cells upgraded to crop-v4 (g_sp_full A/B)')
    elif _cr_v2 in rt_src:
        rt_src = rt_src.replace(_cr_v2, _cr_final, 1)
        rt.write_text(rt_src, encoding='utf-8')
        print('render.c kit cells upgraded to crop-v4 (g_sp_full A/B)')
    elif _cr_v1 in rt_src:
        rt_src = rt_src.replace(_cr_v1, _cr_final, 1)
        rt.write_text(rt_src, encoding='utf-8')
        print('render.c kit cells upgraded to crop-v4 (g_sp_full A/B)')
if 'uint32_t g_sp_full __attribute__' not in rt_src:
    _gf_anchor = 'uint32_t g_sp_kit __attribute__((section(".ddr_bss")));  /* \'2\' A/B：1=op9，0=旧 blit_affine */'
    if _gf_anchor not in rt_src:
        raise SystemExit('render.c g_sp_full patch: anchor not found')
    rt_src = rt_src.replace(_gf_anchor, _gf_anchor +
        '\nuint32_t g_sp_full __attribute__((section(".ddr_bss")));  /* \'3\' A/B：1=全纹理盒（crop 前行为，量流量刀用） */', 1)
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c g_sp_full')
mc = ROOT / 'firmware/main.c'
mc_src = mc.read_text(encoding='utf-8')
if 'rr_perf_report1' not in mc_src:
    _mc_anchor = 'report(" chit=",B(0x94));report(" cmiss=",B(0x98));'
    if _mc_anchor not in mc_src:
        raise SystemExit('main.c perf report patch: anchor not found')
    mc_src = mc_src.replace(_mc_anchor, _mc_anchor +
        '\n  {extern void rr_perf_report1(const char*)__attribute__((weak));'
        'extern void rr_perf_report2(const char*)__attribute__((weak));'
        'if(rr_perf_report1)rr_perf_report1("shad");if(rr_perf_report2)rr_perf_report2("body");}', 1)
    mc.write_text(mc_src, encoding='utf-8')
    print('patched main.c perf report (shad/body)')
# sp_flush 弱兜底（stock build_firmware.py 链接）：hw.c 的收口钩子是弱引用，但
# RISC-V --no-relax 不折叠未定义弱符号（实测 'undefined reference to sp_flush'）。
# 兜底定义必须放非调用 TU（main.c）——放 hw.c 会被 GCC 局部绑定，SOA 的强定义
# （draw2_sim_soa.o）覆盖不到调用点。stock 链接=空操作，SOA 链接=强定义。
if '__attribute__((weak)) void sp_flush(void) {}' not in mc_src:
    _sf_anchor = 'static uint32_t boot_init(void) {'
    if _sf_anchor not in mc_src:
        raise SystemExit('main.c sp_flush stub: anchor not found')
    mc_src = mc_src.replace(_sf_anchor,
        '/* stock 链接的 sp_flush 弱兜底（无喂入器=空操作；SOA 强定义覆盖） */\n'
        'void sp_flush(void) __attribute__((weak));\n'
        '__attribute__((weak)) void sp_flush(void) {}\n' + _sf_anchor, 1)
    mc.write_text(mc_src, encoding='utf-8')
    print('patched main.c sp_flush weak stub')
# 【bg eager】flag14：行分配即发 bg 读（拆掉"采样撞到半透明像素才发 AR"的行内串行，
# 与本行采样完全重叠）。默认开；'4' 键同板 A/B（切 flag14 需重建描述符流，立即生效）。
if 'bg_eager' not in (ROOT / 'firmware/hw.c').read_text(encoding='utf-8'):
    hw_b = ROOT / 'firmware/hw.c'
    hbs = hw_b.read_text(encoding='utf-8')
    _b1 = 'uint32_t dual_sample;           /* flag13: affine sampler issues two pixels per clock */'
    if _b1 not in hbs:
        raise SystemExit('hw.c bg_eager: anchor1 not found')
    hbs = hbs.replace(_b1, _b1 +
        '\nuint32_t bg_eager;             /* flag14: bg read issued at row alloc (eager) */', 1)
    _b2 = ' dual_sample=1;'
    if _b2 not in hbs:
        raise SystemExit('hw.c bg_eager: anchor2 not found')
    hbs = hbs.replace(_b2, _b2 + '\n bg_eager=0;   /* 默认关：竞态已闭环但实测净损 ~1.6%（白读>重叠收益）；数字键 4 实验用 */', 1)
    if hbs.count('flags|=dual_sample?8192u:0u;') != 2:
        raise SystemExit('hw.c bg_eager: flags sites changed')
    hbs = hbs.replace('flags|=dual_sample?8192u:0u;',
                      'flags|=dual_sample?8192u:0u;\n  flags|=bg_eager?16384u:0u;', 2)
    hw_b.write_text(hbs, encoding='utf-8')
    print('patched hw.c bg_eager (global+flags)')
if ',bg_eager;' not in rt_src:
    rt_src = rt.read_text(encoding='utf-8')
    _b3 = 'extern uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2,dual_sample,burst_cap;'
    _b4 = '|(read_pipe2?2048u:0u)|(write_pipe2?4096u:0u)|(dual_sample?8192u:0u);'
    if _b3 not in rt_src or _b4 not in rt_src:
        raise SystemExit('render.c bg_eager: anchors not found')
    rt_src = rt_src.replace(_b3,
        'extern uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2,dual_sample,burst_cap,bg_eager;', 1)
    rt_src = rt_src.replace(_b4,
        '|(read_pipe2?2048u:0u)|(write_pipe2?4096u:0u)|(dual_sample?8192u:0u)|(bg_eager?16384u:0u);', 1)
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c bg_eager flag')
if 'bg_eager^=1' not in gc_src:
    _b5 = " if(ch=='2'){blit_fence();{extern uint32_t g_sp_kit;g_sp_kit^=1;}continue;}"
    if _b5 not in gc_src:
        raise SystemExit('game.c bg_eager key: anchor not found')
    gc_src = gc_src.replace(_b5, _b5 +
        "\n if(ch=='4'){blit_fence();{extern uint32_t bg_eager;bg_eager^=1;}continue;}", 1)
    gc.write_text(gc_src, encoding='utf-8')
    print('patched game.c bg_eager key (4)')
if "burst_cap==32?128" not in (ROOT / 'firmware/game.c').read_text(encoding='utf-8'):
    gc_src = gc.read_text(encoding='utf-8')
    _bc_old = "burst_cap=burst_cap==128?32:128;B(0x48)=burst_cap;"
    _bc_new = ("burst_cap=burst_cap==32?128:(burst_cap==128?256:32);"
               "B(0x48)=burst_cap;report(\" cap=\",burst_cap);")
    if _bc_old not in gc_src:
        raise SystemExit('game.c burst_cap cycle: anchor not found')
    gc_src = gc_src.replace(_bc_old, _bc_new, 1)
    gc.write_text(gc_src, encoding='utf-8')
    print('patched game.c burst_cap cycle 32/128/256')
_V3C_EXPAND = r'''/* ground 256x256 -> 16 contiguous 64x64 tiles (tile-major):
    the affine texture cache only accepts contiguous <=64x64
    sources (tex_shape_ok/tex_source_ok), and per-block tint needs
    the affine sampler, so each tile must be one contiguous 16KB. */
 for(unsigned t=0;t<16;t++)for(unsigned r=0;r<64;r++)for(unsigned c=0;c<64;c++)
  REG(GROUND_BASE+(t*4096u+r*64u+c)*4u)=
   kit_ground_palette[kit_ground_pixels[((t>>2)*64u+r)*256u+(t&3u)*64u+c]];
'''
_V3C_TERRAIN = r'''/* Cached 256x256 terrain, macro-modulated (v3c): the 100x100 packed world
    map (kit_ground_macro: gain byte + warm byte per 32px world block, derived
    from art/kit/ground/map_world.png by repack_kit.py) shades each 64px
    world-anchored block through the affine sampler, breaking the 256-tile
    repetition. Ground is laid out as 16 contiguous 64x64 tiles (tile-major);
    the affine texture cache only accepts contiguous <=64x64 sources, so every
    block is one tw=th=64 command with identity u0=(ux<<16)+32768, du=rv=65536
    (algebraically identical to affine_make_cropped's identity branch). Edge
    blocks clip via u0/v0 offsets and narrowed w/h. Tint = 2x2 average of the
    32px macro cells (clamped 99) to soften block boundaries; darken-only keeps
    bright attacks/pickups readable. Software reference shares the decode +
    affine_shade math with integer texel indexing (bit-exact audits). */
 {
  int ytop=software?0:44;
  int camx=(int)kg.cam_x,camy=(int)kg.cam_y;
  int tx0=camx>>6,ty0=camy>>6;
  if(tx0<0)tx0=0;
  if(ty0<0)ty0=0;
  for(int ty=ty0;;ty++){
   int Y=ty*64-camy;
   if(Y>=H)break;
   int uy=0,bh=64;
   if(Y<ytop){uy=ytop-Y;bh=64-uy;Y=ytop;}
   if(Y+bh>H)bh=H-Y;
   if(bh<=0)continue;
   for(int tx=tx0;;tx++){
    int X=tx*64-camx;
    if(X>=W)break;
    int ux=0,bw=64;
    if(X<0){ux=-X;bw=64-ux;X=0;}
    if(X+bw>W)bw=W-X;
    if(bw<=0)continue;
    unsigned tile=((unsigned)tx&3u)+(((unsigned)ty&3u)<<2);
    unsigned mx=(unsigned)tx*2,my=(unsigned)ty*2,gs=0,wm=0;
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++){
     unsigned cx2=mx+i,cy2=my+j;
     if(cx2>99u)cx2=99u;
     if(cy2>99u)cy2=99u;
     unsigned mm=kit_ground_macro[cy2*100u+cx2];
     gs+=(mm>>8)&255u;
     wm+=mm&255u;
    }
    gs=(gs+2u)/4u;
    wm=(wm+2u)/4u;
    int tilt=(int)((wm>=128u?wm-128u:128u-wm))*3/255; if(wm<128u)tilt=-tilt;
    unsigned base=184u+gs*72u/255u;
    int tr=(int)base+tilt,tg=(int)base,tb=(int)base-tilt;
    uint32_t tint=0xff000000u
      |((tr>256?255u:((unsigned)tr*255u)>>8)<<16)
      |((tg>256?255u:((unsigned)tg*255u)>>8)<<8)
      | (tb>256?255u:((unsigned)tb*255u)>>8);
    uint32_t src=GROUND_BASE+tile*16384u,dst=fb+(unsigned)Y*STRIDE+(unsigned)X*4;
    if(software){for(unsigned r=0;r<(unsigned)bh;r++)for(unsigned c=0;c<(unsigned)bw;c++)
     REG(dst+r*STRIDE+c*4)=affine_shade(
      REG(src+((unsigned)uy+r)*64u*4u+((unsigned)ux+c)*4u),tint,0u);}
    else blit_affine_scalars(src,fb,(unsigned)X,(unsigned)Y,(unsigned)bw,(unsigned)bh,
      ((int32_t)ux<<16)+32768,((int32_t)uy<<16)+32768,65536,0,0,65536,
      ((uint32_t)64<<16)|64u,tint,0u);
    calls_bg++;
   }
  }
 }
'''
# 【v3c 地面恢复】用户要求换回 wm4 之前的 v3c 小块地面（wm4 分页合成开销大、
# 上移卡顿）。三段区间替换幂等（wm4_map 消失即完成）：展开回 tile-major、
# 拆除 wm4 机器块、地面循环回 v3c。kit_ground_macro 宏表仍由 repack 生成。
if 'wm4_map' in (ROOT / 'firmware/render.c').read_text(encoding='utf-8'):
    rt_src = rt.read_text(encoding='utf-8')
    _ra = '{extern void world_map_load(void);world_map_load();}'
    if _ra not in rt_src:
        raise SystemExit('render.c v3c restore: load call not found')
    rt_src = rt_src.replace(_ra, _V3C_EXPAND, 1)
    _rb_i = rt_src.find('/* ============ world map paging (wm4_map)')
    _rb_j = rt_src.find('void draw_world(uint32_t fb,int sw){')
    if _rb_i < 0 or _rb_j < 0 or _rb_j < _rb_i:
        raise SystemExit('render.c v3c restore: machinery anchors not found')
    rt_src = rt_src[:_rb_i] + rt_src[_rb_j:]
    _rc_i = rt_src.find('/* World map paging (wm4_map): the visible world window')
    _rc_j = rt_src.find('cpu_terrain+=tick()-ct;')
    if _rc_i < 0 or _rc_j < 0 or _rc_j < _rc_i:
        raise SystemExit('render.c v3c restore: terrain anchors not found')
    rt_src = rt_src[:_rc_i] + _V3C_TERRAIN + rt_src[_rc_j:]
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c ground restored to v3c')

# 【地面 tile 分组装载 v3d】纹理缓存大槽只有 1 个（4096px=64x64），v3c 按世界块
# 顺序画 66 块会让 16 个 tile 轮流踢出重载（~66 次 16KB 装载/帧）。地面块不透明
# 且不重叠、绘制顺序不可见——按 tile 分组后每 tile 每帧只装载一次（66->16）。
# 区间替换幂等（v3d 标记）。
if 'v3d tile-grouped' not in (ROOT / 'firmware/render.c').read_text(encoding='utf-8'):
    rt_src = rt.read_text(encoding='utf-8')
    _v3d_i = rt_src.find(' /* Cached 256x256 terrain, macro-modulated (v3c)')
    _v3d_j = rt_src.find('cpu_terrain+=tick()-ct;')
    if _v3d_i < 0 or _v3d_j < 0 or _v3d_j < _v3d_i:
        raise SystemExit('render.c v3d: terrain anchors not found')
    _v3d_new = rt_src[_v3d_i:_v3d_j]
    _loop_old = ' for(int ty=ty0;;ty++){'
    if _loop_old not in _v3d_new:
        raise SystemExit('render.c v3d: loop header not found')
    _v3d_new = _v3d_new.replace(
        ' /* Cached 256x256 terrain, macro-modulated (v3c):',
        ' /* Cached 256x256 terrain, macro-modulated (v3c) - v3d tile-grouped:', 1)
    _v3d_new = _v3d_new.replace(
        _loop_old,
        ' for(unsigned want=0;want<16;want++)\n  for(int ty=ty0;;ty++){', 1)
    _v3d_new = _v3d_new.replace(
        '    unsigned tile=((unsigned)tx&3u)+(((unsigned)ty&3u)<<2);',
        '    unsigned tile=((unsigned)tx&3u)+(((unsigned)ty&3u)<<2);\n'
        '    if(tile!=want)continue;', 1)
    rt_src = rt_src[:_v3d_i] + _v3d_new + rt_src[_v3d_j:]
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c terrain tile-grouped (v3d)')
# 【阴影按类型分组 v3e】纹理缓存 8 个小槽（1024px）对 28 类阴影纹理轮踢，
# 深度序绘制=每帧数百次全 miss（RREV 阴影窗 cache=1.7M）。阴影是暗叠暗、
# 组内相对顺序保留（同型内仍按深度）——按类型分组后每类每帧只装载一次。
# 区间替换幂等（v3e shadow type-grouped 标记）。
if 'v3e shadow type-grouped' not in (ROOT / 'firmware/render.c').read_text(encoding='utf-8'):
    rt_src = rt.read_text(encoding='utf-8')
    _v3e_old = ' for(unsigned k=0;k<n;k++)enemy_marker(fb,order[k]);'
    if _v3e_old not in rt_src:
        raise SystemExit('render.c v3e: shadow loop anchor not found')
    _v3e_new = (
        ' /* v3e shadow type-grouped: 按敌人类型分组绘制阴影（纹理缓存小槽 28 类轮踢）。\n'
        '    同型内保持深度序；阴影暗叠暗的混合次序变化肉眼不可辨，软硬参考同序。 */\n'
        ' for(unsigned kt=0;kt<28;kt++)for(unsigned k=0;k<n;k++){\n'
        '  unsigned i=order[k];\n'
        '  unsigned ty=(i<KE_MAX)?kenemies[i].type:kdeaths[i-KE_MAX].type;\n'
        '  if(ty==kt)enemy_marker(fb,i);\n'
        ' }')
    rt_src = rt_src.replace(_v3e_old, _v3e_new, 1)
    rt.write_text(rt_src, encoding='utf-8')
    print('patched render.c shadow type-grouped (v3e)')
subprocess.run([sys.executable, str(IMPL), *sys.argv[1:]], cwd=ROOT, check=True)
print('firmware SOA ok (foe_sim_soa linked as rr_foe_sim.o)')
