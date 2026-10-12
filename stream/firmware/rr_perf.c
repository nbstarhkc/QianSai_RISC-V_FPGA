// rr_perf.c — op9 弹幕段零盲区测量：引擎 14 根 perf 事件（PER1 0x10+4i）
// 在 foe_draw_bullets 前后快照取差值；wall/cycle 由 CLINT tick 计。
#include <stdint.h>
#define RR_PER1_BASE 0xF8100200u
#ifndef REG
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#endif
extern uint32_t g_rr_ev[14];   /* 定义在生成的 rr_port_soa.c（两处定义会链接重定义） */
static uint32_t g_rr_ev_snap[14];
static uint32_t g_rr_t0, g_rr_sec_param, g_rr_qc0, g_rr_qc;
static uint8_t rr_perf_on;
extern uint32_t tick(void);
/* B() 是 firmware/game.h 的宏（APB 引擎窗），不是函数：本 TU 不 include 那棵头，
 * 直接等价定义，引 engine cycle counter 0x60。 */
#define B(o) REG(0xf8100000u + (o))
extern int rr_printf(const char*, ...);   /* rr_board.h 不在本 TU 的 include 链里 */
__attribute__((used)) void rr_perf_snap(void){
  uint32_t i;
  if(!rr_perf_on){ REG(RR_PER1_BASE+4u)=1u; rr_perf_on=1; }
  for(i=0;i<14;i++) g_rr_ev_snap[i]=REG(RR_PER1_BASE+0x10u+4u*i);
  g_rr_t0=tick();
  g_rr_qc0=B(0x60);
}
__attribute__((used)) void rr_perf_accum(void){
  uint32_t i,now;
  for(i=0;i<14;i++){
    now=REG(RR_PER1_BASE+0x10u+4u*i);
    g_rr_ev[i]+=now-g_rr_ev_snap[i];
  }
  now=tick(); g_rr_sec_param+=now-g_rr_t0;
  g_rr_qc+=B(0x60)-g_rr_qc0;
}
__attribute__((used)) void rr_perf_report(void){
  rr_printf("[RREV] busy=%u samp=%u cache=%u rwait=%u rdat=%u arb=%u wblk=%u wbeat=%u waitb=%u awb=%u wpend=%u sfeed=%u arok=%u awok=%u wall_us=%u qcyc=%u\n",
    g_rr_ev[0],g_rr_ev[1],g_rr_ev[2],g_rr_ev[3],g_rr_ev[4],g_rr_ev[5],g_rr_ev[6],g_rr_ev[7],
    g_rr_ev[8],g_rr_ev[9],g_rr_ev[10],g_rr_ev[11],g_rr_ev[12],g_rr_ev[13],g_rr_sec_param,g_rr_qc);
  { uint32_t i; for(i=0;i<14;i++) g_rr_ev[i]=0; }
  g_rr_sec_param=0; g_rr_qc=0;
}
/* 第二窗口（kit 用）：阴影/身体段独立归因，与 rr 主窗口互不干扰。 */
static uint32_t g_rr_ev1[14], g_rr_ev1_snap[14], g_rr_t1, g_rr_w1, g_rr_qc1, g_rr_qc1_0;
__attribute__((used)) void rr_perf_snap1(void){
  uint32_t i;
  if(!rr_perf_on){ REG(RR_PER1_BASE+4u)=1u; rr_perf_on=1; }
  for(i=0;i<14;i++) g_rr_ev1_snap[i]=REG(RR_PER1_BASE+0x10u+4u*i);
  g_rr_t1=tick(); g_rr_qc1_0=B(0x60);
}
__attribute__((used)) void rr_perf_accum1(void){
  uint32_t i,now;
  for(i=0;i<14;i++){ now=REG(RR_PER1_BASE+0x10u+4u*i); g_rr_ev1[i]+=now-g_rr_ev1_snap[i]; }
  now=tick(); g_rr_w1+=now-g_rr_t1; g_rr_qc1+=B(0x60)-g_rr_qc1_0;
}
__attribute__((used)) void rr_perf_report1(const char *tag){
  rr_printf("[RREV1 %s] busy=%u samp=%u cache=%u rwait=%u rdat=%u arb=%u wblk=%u wbeat=%u waitb=%u awb=%u wpend=%u sfeed=%u arok=%u awok=%u wall_us=%u qcyc=%u\n",
    tag,
    g_rr_ev1[0],g_rr_ev1[1],g_rr_ev1[2],g_rr_ev1[3],g_rr_ev1[4],g_rr_ev1[5],g_rr_ev1[6],g_rr_ev1[7],
    g_rr_ev1[8],g_rr_ev1[9],g_rr_ev1[10],g_rr_ev1[11],g_rr_ev1[12],g_rr_ev1[13],g_rr_w1,g_rr_qc1);
  { uint32_t i; for(i=0;i<14;i++) g_rr_ev1[i]=0; }
  g_rr_w1=0; g_rr_qc1=0;
}
/* 第三窗口：kit 身体段（与阴影段分开）。 */
static uint32_t g_rr_ev2[14], g_rr_ev2_snap[14], g_rr_t2, g_rr_w2, g_rr_qc2, g_rr_qc2_0;
__attribute__((used)) void rr_perf_snap2(void){
  uint32_t i;
  if(!rr_perf_on){ REG(RR_PER1_BASE+4u)=1u; rr_perf_on=1; }
  for(i=0;i<14;i++) g_rr_ev2_snap[i]=REG(RR_PER1_BASE+0x10u+4u*i);
  g_rr_t2=tick(); g_rr_qc2_0=B(0x60);
}
__attribute__((used)) void rr_perf_accum2(void){
  uint32_t i,now;
  for(i=0;i<14;i++){ now=REG(RR_PER1_BASE+0x10u+4u*i); g_rr_ev2[i]+=now-g_rr_ev2_snap[i]; }
  now=tick(); g_rr_w2+=now-g_rr_t2; g_rr_qc2+=B(0x60)-g_rr_qc2_0;
}
__attribute__((used)) void rr_perf_report2(const char *tag){
  rr_printf("[RREV2 %s] busy=%u samp=%u cache=%u rwait=%u rdat=%u arb=%u wblk=%u wbeat=%u waitb=%u awb=%u wpend=%u sfeed=%u arok=%u awok=%u wall_us=%u qcyc=%u\n",
    tag,
    g_rr_ev2[0],g_rr_ev2[1],g_rr_ev2[2],g_rr_ev2[3],g_rr_ev2[4],g_rr_ev2[5],g_rr_ev2[6],g_rr_ev2[7],
    g_rr_ev2[8],g_rr_ev2[9],g_rr_ev2[10],g_rr_ev2[11],g_rr_ev2[12],g_rr_ev2[13],g_rr_w2,g_rr_qc2);
  { uint32_t i; for(i=0;i<14;i++) g_rr_ev2[i]=0; }
  g_rr_w2=0; g_rr_qc2=0;
}
