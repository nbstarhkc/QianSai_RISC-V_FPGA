#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "usb_core.h"
static int mode,in_calls,status_fail;
static unsigned long ticks;
void usbhw_timer_sleep(int ms) { ticks+=ms; }
t_time usbhw_timer_now(void) { return ticks; }
int usbhw_transfer_out(uint8_t pid,int address,int ep,int hs,uint8_t req,uint8_t *tx,int len) {
    (void)address;(void)ep;(void)hs;(void)req;(void)tx;(void)len;
    return pid==PID_OUT && status_fail ? USB_RES_TIMEOUT : USB_RES_OK;
}
int usbhw_transfer_in(uint8_t pid,int address,int ep,uint8_t *response,uint8_t *rx,int cap) {
    (void)pid;(void)address;(void)ep;
    in_calls++; *response=PID_DATA1;
    if(mode==2 && in_calls==1) { *response=PID_DATA0;return 0; }
    if(mode==3) { *response=PID_NAK;return USB_RES_NAK; }
    int count=mode==1 ? 18 : 8;
    assert(cap==(mode==1 ? 64 : 8));
    memset(rx,0x5a,count);return count;
}
int main(void) {
    struct usb_device d;
    struct { uint8_t pre[8],data[64],post[8]; } b;
    for(mode=0;mode<5;mode++) {
        memset(&b,0xcc,sizeof(b));usb_reset_device(&d);
        d.interfaces[0].endpoint[0].max_packet_size=64;
        in_calls=0;status_fail=mode==4;
        int n=usb_send_control_read(&d,0x80,6,0x100,0,mode==1?64:8,b.data,mode==1?64:8);
        if(mode==3 || mode==4) assert(n<0);
        else assert(n==(mode==1?18:8));
        if(mode==0 || mode==1) assert(in_calls==1);
        if(mode==2) assert(in_calls==2);
        if(mode==3) assert(in_calls==25);
        for(int j=0;j<8;j++) assert(b.pre[j]==0xcc && b.post[j]==0xcc);
        for(int j=mode==1?18:8;j<64;j++) assert(b.data[j]==0xcc);
    }
    puts("PASS: control read bounds, short packets, duplicate toggle, bounded NAK, failed status");
    return 0;
}
