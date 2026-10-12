from pathlib import Path

p = Path('game_center/firmware/rrootage/draw2_sim.c')
t = p.read_text(encoding='utf-8')
old = '''void d2_flush_boxes(void)
{
    unsigned i,j;
    if(!d2_boxq_n)return;
    /* Everything submitted so far is already in the ring; wait for it so an
       in-flight descriptor cannot overwrite the pixels written below. */
    blit_fence();
    /* The D-cache is write-back: drop stale lines first, so flushing our own
       writes later cannot put old pixels back over fresh engine output. */
    sync_cache();
    for(i=0;i<d2_boxq_n;i++){
        int x,y,w,h;
        rr_map_box(d2_boxq[i].x,d2_boxq[i].y,d2_boxq[i].w,d2_boxq[i].h,&x,&y,&w,&h);
        if(w<=0||h<=0)continue;
        {
            uint32_t* p=(uint32_t*)(uintptr_t)(g_fb+(uint32_t)y*FB_STRIDE+(uint32_t)x*4u);
            for(j=0;j<(unsigned)h;j++,p+=FB_STRIDE/4u){
                unsigned k;
                for(k=0;k<(unsigned)w;k++)p[k]=d2_boxq[i].color;
            }
        }
    }
    d2_boxq_n=0;
    sync_cache();                 /* publish before the frame is flipped */
}'''
new = '''void d2_flush_boxes(void)
{
    unsigned i;
    if(!d2_boxq_n)return;
    /* Combat HUD is a handful of bars: emit ordered SOLID fills and let the
       frame-end fence drain once. The old CPU painter called blit_fence() here
       (outside every SEC bucket) which on explosion frames waited the full
       engine — measured as ~74 ms "other" on the worst hitch. Title still has
       300+ boxes; that path keeps the CPU painter after one fence. */
    if(d2_boxq_n < 64u){
        static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
        for(i=0;i<d2_boxq_n;i++){
            memset(dd,0,sizeof(dd));
            dd[0]=BL2_SOLID;
            dd[2]=g_fb+(uint32_t)d2_boxq[i].y*FB_STRIDE+(uint32_t)d2_boxq[i].x*4u;
            dd[3]=d2_boxq[i].w; dd[4]=d2_boxq[i].h;
            dd[5]=0; dd[6]=FB_STRIDE;
            dd[7]=d2_boxq[i].color; dd[9]=255;
            push_cmd(dd);
        }
        d2_boxq_n=0;
        return;
    }
    blit_fence();
    sync_cache();
    for(i=0;i<d2_boxq_n;i++){
        int x,y,w,h; unsigned j;
        rr_map_box(d2_boxq[i].x,d2_boxq[i].y,d2_boxq[i].w,d2_boxq[i].h,&x,&y,&w,&h);
        if(w<=0||h<=0)continue;
        {
            uint32_t* p=(uint32_t*)(uintptr_t)(g_fb+(uint32_t)y*FB_STRIDE+(uint32_t)x*4u);
            for(j=0;j<(unsigned)h;j++,p+=FB_STRIDE/4u){
                unsigned k;
                for(k=0;k<(unsigned)w;k++)p[k]=d2_boxq[i].color;
            }
        }
    }
    d2_boxq_n=0;
    sync_cache();
}'''
if old not in t:
    raise SystemExit('MISS flush')
t = t.replace(old, new, 1)
# push_cmd is static and declared later - need a forward decl visible.
# It's already `static void push_cmd` at line 38 and defined at 520. flush_boxes is at 57.
# Move flush_boxes after push_cmd OR add prototype. Prototype exists at 38.
p.write_text(t, encoding='utf-8')
print('flush_boxes hybrid ok')
