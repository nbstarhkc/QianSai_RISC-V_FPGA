#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "soc.h"
#include "usb_core.h"
#include "timer.h"
#define BASE 0xf8100200u
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
static uint8_t desc[512], report[64];
static struct usb_device dev;
static uint16_t u16(const uint8_t *p) { return p[0]|((uint16_t)p[1]<<8); }
static int get_desc(unsigned type,unsigned count) {
    return usb_send_control_read(&dev,0x80,6,type<<8,0,count,desc,count);
}
static int configure(unsigned *ep,unsigned *interval,unsigned *packet) {
    usb_reset_device(&dev);
    if(get_desc(1,8)!=8) return 0;
    unsigned mps=desc[7];
    if(mps!=8 && mps!=16 && mps!=32 && mps!=64) return 0;
    dev.interfaces[0].endpoint[0].max_packet_size=mps;
    if(get_desc(1,18)!=18) return 0;
    dev.vid=u16(desc+8); dev.pid=u16(desc+10);
    printf("USB device VID=%04x PID=%04x EP0=%u\n",dev.vid,dev.pid,mps);
    if(!usb_send_control_write(&dev,0,5,1,0,0,0)) return 0;
    timer_sleep(10); dev.address=1;
    if(get_desc(2,9)!=9) return 0;
    unsigned total=u16(desc+2), config=desc[5];
    if(total<9 || total>sizeof(desc)) { printf("Unsupported descriptor size %u\n",total); return 0; }
    if(get_desc(2,total)!=(int)total) return 0;
    unsigned klass=0,sub=0,proto=0,alt=1; *ep=0;
    for(unsigned off=0;off<total;) {
        if(total-off<2) return 0;
        unsigned len=desc[off],type=desc[off+1];
        if(len<2 || len>total-off) return 0;
        if(type==4 && len>=9) {
            alt=desc[off+3]; klass=desc[off+5]; sub=desc[off+6]; proto=desc[off+7];
            printf("Interface %u alt=%u class=%02x sub=%02x protocol=%02x\n",desc[off+2],alt,klass,sub,proto);
        }
        if(type==5 && len>=7 && alt==0 && !*ep &&
           (klass==3 || (klass==255 && sub==0x5d && proto==1)) &&
           (desc[off+2]&0x80) && (desc[off+3]&3)==3) {
            *ep=desc[off+2]&15; *packet=u16(desc+off+4); *interval=desc[off+6];
        }
        off+=len;
    }
    if(!*ep || !*interval || !*packet || *packet>64) return 0;
    if(!usb_send_control_write(&dev,0,9,config,0,0,0)) return 0;
    timer_sleep(10);
    printf("USB configured IN ep=%u max=%u interval=%u ms\n",*ep,*packet,*interval);
    return 1;
}
int main(void) {
    REG(SYSTEM_UART_0_IO_CTRL+8)=107; REG(SYSTEM_UART_0_IO_CTRL+12)=7;
    puts("USB GAMEPAD TEST: J28 D+=32 D-=34; internal weak pulldowns; experimental electrical interface");
    if(REG(BASE+0xfc)!=0x55534231u) { puts("USB host hardware missing"); for(;;){} }
    usbhw_init(BASE); usb_init();
    for(;;) {
        usbhw_hub_enable(1,0);
        printf("USB control=%08x (expected 000000e8) status=%08x\n",
               (unsigned)REG(BASE), (unsigned)REG(BASE+4));
        puts("Waiting for USB full-speed receiver...");
        unsigned long last=timer_now();
        while((REG(BASE+4)&3)!=1) {
            if(timer_now()-last>=1000) { printf("USB line=%u (1=FS,2=LS,3=invalid)\n",(unsigned)(REG(BASE+4)&3)); last=timer_now(); }
        }
        timer_sleep(100);
        usbhw_hub_reset(); timer_sleep(20);
        usbhw_hub_enable(1,1); timer_sleep(20);
        unsigned ep=0,interval=0,packet=0;
        if(!configure(&ep,&interval,&packet)) { puts("Enumeration failed; retrying"); timer_sleep(1000); continue; }
        uint8_t expected=PID_DATA0,previous[64]; unsigned previous_len=0,failures=0,count=0;
        unsigned long next=timer_now(),stats=next,last_good=next;
        for(;;) {
            unsigned long now=timer_now();
            if((long)(now-next)<0) continue;
            next=now+interval;
            uint8_t pid=0;
            int n=usbhw_transfer_in(PID_IN,1,ep,&pid,report,sizeof(report));
            if(n>=0 && pid==expected) {
                expected=expected==PID_DATA0 ? PID_DATA1 : PID_DATA0;
                failures=0; count++; last_good=now;
                if((unsigned)n!=previous_len || memcmp(report,previous,n)!=0) {
                    printf("PAD raw[%u]",(unsigned)n);
                    for(int i=0;i<n;i++) printf(" %02x",report[i]);
                    puts("");
                    if(dev.vid==0x045e && dev.pid==0x028e && n>=20 && report[0]==0 && report[1]==20)
                        printf("PAD buttons=%04x LX=%d LY=%d RX=%d RY=%d LT=%u RT=%u\n",
                               u16(report+2),(int)(int16_t)u16(report+6),(int)(int16_t)u16(report+8),
                               (int)(int16_t)u16(report+10),(int)(int16_t)u16(report+12),report[4],report[5]);
                    memcpy(previous,report,n); previous_len=n;
                }
            } else if(n==USB_RES_TIMEOUT || n==USB_RES_STALL) {
                if(++failures>=8) { puts("USB transfer failures; clear input and re-enumerate"); break; }
            }
            if(now-last_good>500 && previous_len) { previous_len=0; puts("PAD stale: input must be neutral"); }
            if(now-stats>=1000) { printf("USB reports=%u errors=%u last_age=%u ms\n",count,failures,(unsigned)(now-last_good)); stats=now; }
        }
    }
}
