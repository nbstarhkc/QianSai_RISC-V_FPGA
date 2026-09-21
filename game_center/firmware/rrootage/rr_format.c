#include "rr_board.h"
#include <stdarg.h>
extern void putc_(char);
extern void fail(uint32_t);
typedef struct { char* buf; size_t cap; size_t len; } Sink;

static void sk_put(Sink* s, char c)
{
    if (s->buf) {
        if (s->cap && s->len + 1u < s->cap) s->buf[s->len] = c;
    } else {
        if (c == '\n') putc_('\r');
        putc_(c);
    }
    s->len++;
}

static void sk_str(Sink* s, const char* p) { while (*p) sk_put(s, *p++); }

static void sk_uint(Sink* s, unsigned long long v, int base, int upper, int width, char pad)
{
    char tmp[24];
    int n = 0;
    const char* dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = dig[v % (unsigned)base]; v /= (unsigned)base; }
    while (width > n) { sk_put(s, pad); width--; }
    while (n) sk_put(s, tmp[--n]);
}

static void sk_int(Sink* s, long long v, int width, char pad)
{
    if (v < 0) { sk_put(s, '-'); sk_uint(s, (unsigned long long)(-v), 10, 0, width ? width - 1 : 0, pad); }
    else sk_uint(s, (unsigned long long)v, 10, 0, width, pad);
}

/* 支持：%[-][0][width][l|ll]d/u/x/X/s/c/% 以及 %f（保留 1 位小数，够诊断用）*/
static void rr_vformat(Sink* s, const char* fmt, va_list ap)
{
    while (*fmt) {
        int width = 0, left = 0, zero = 0, lng = 0, dec = 1;
        if (*fmt != '%') { sk_put(s, *fmt++); continue; }
        fmt++;
        if (*fmt == '-') { left = 1; fmt++; }
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        if (*fmt == '.') { dec=0;fmt++; while (*fmt >= '0' && *fmt <= '9') { if(dec<10)dec = dec * 10 + (*fmt - '0'); fmt++; } }
        if(dec>9)dec=9;
        while (*fmt == 'l') { lng++; fmt++; }
        (void)left;
        switch (*fmt) {
        case 'd': case 'i':
            if (lng >= 2) sk_int(s, va_arg(ap, long long), width, zero ? '0' : ' ');
            else sk_int(s, (long long)va_arg(ap, int), width, zero ? '0' : ' ');
            break;
        case 'u':
            if (lng >= 2) sk_uint(s, va_arg(ap, unsigned long long), 10, 0, width, zero ? '0' : ' ');
            else sk_uint(s, (unsigned long long)va_arg(ap, unsigned int), 10, 0, width, zero ? '0' : ' ');
            break;
        case 'x': case 'X':
            if (lng >= 2) sk_uint(s, va_arg(ap, unsigned long long), 16, *fmt == 'X', width, zero ? '0' : ' ');
            else sk_uint(s, (unsigned long long)va_arg(ap, unsigned int), 16, *fmt == 'X', width, zero ? '0' : ' ');
            break;
        case 'p':
            sk_str(s, "0x");
            sk_uint(s, (unsigned long long)(uintptr_t)va_arg(ap, void*), 16, 0, 8, '0');
            break;
        case 'c': sk_put(s, (char)va_arg(ap, int)); break;
        case 's': { const char* p = va_arg(ap, const char*); sk_str(s, p ? p : "(null)"); break; }
        case 'f': {
            double d = va_arg(ap, double);
            long long ip = (long long)d;
            long long fp, lim = 1;
            int k, nd = 0;
            char digs[12];
            for (k = 0; k < dec && k < 9; k++) lim *= 10;
            fp = (long long)((d - (double)ip) * (double)lim + (d < 0 ? -0.5 : 0.5));
            if (fp < 0) fp = -fp;
            if (ip == 0 && d < 0) sk_put(s, '-');
            sk_int(s, ip, width, zero ? '0' : ' ');
            if (dec > 0) {
                sk_put(s, '.');
                for (k = 0; k < dec; k++) { digs[nd++] = (char)('0' + (int)(fp % 10)); fp /= 10; }
                while (nd < dec) digs[nd++] = '0';
                for (k = nd - 1; k >= 0; k--) sk_put(s, digs[k]);
            }
            break;
        }
        case '%': sk_put(s, '%'); break;
        case 0: return;
        default: sk_put(s, '%'); sk_put(s, *fmt); break;
        }
        fmt++;
    }
}

int rr_printf(const char* fmt, ...)
{
    Sink s = { 0, 0, 0 };
    va_list ap;
    va_start(ap, fmt);
    rr_vformat(&s, fmt, ap);
    va_end(ap);
    return (int)s.len;
}

int rr_snprintf(char* buf, size_t n, const char* fmt, ...)
{
    Sink s = { buf, n, 0 };
    va_list ap;
    if (n == 0) return 0;
    va_start(ap, fmt);
    rr_vformat(&s, fmt, ap);
    va_end(ap);
    buf[(s.len < n) ? s.len : (n - 1u)] = 0;
    return (int)s.len;
}


int rr_fprintf(FILE* f,const char* fmt,...){(void)f;Sink s={0,0,0};va_list ap;va_start(ap,fmt);rr_vformat(&s,fmt,ap);va_end(ap);return (int)s.len;}
_Noreturn void rr_exit(int status){rr_printf("[rr] fatal %d\n",status);fail(0x70);for(;;){}}
