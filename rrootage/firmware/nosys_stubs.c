/* nosys_stubs.c — newlib 的最小 syscall 桩：printf 走串口，其它一律返回失败。
 * （板端没有文件系统/堆，_sbrk 给一块静态堆，够 newlib 的 printf 缓冲用。） */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>

#define RR_UART   0xf8010000u
#define RR_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))

static void uart_putc_raw(char c)
{
    while (((RR_REG(RR_UART + 4u) >> 16) & 0xffu) == 0u) { }
    RR_REG(RR_UART) = (uint32_t)(uint8_t)c;
}

int _write(int fd, const char* buf, int len)
{
    int i;
    (void)fd;
    for (i = 0; i < len; i++) {
        if (buf[i] == '\n') uart_putc_raw('\r');
        uart_putc_raw(buf[i]);
    }
    return len;
}

int _read(int fd, char* buf, int len) { (void)fd; (void)buf; (void)len; return 0; }
int _close(int fd) { (void)fd; return -1; }
int _fstat(int fd, struct stat* st) { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd) { (void)fd; return 1; }
int _lseek(int fd, int off, int whence) { (void)fd; (void)off; (void)whence; return 0; }
int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
void _exit(int code) { (void)code; for (;;) { } }

extern char _end[];                       /* 链接脚本里的堆起点 */
static char* g_brk = 0;
static char  g_heap[16384];               /* printf 的缓冲够用了 */

void* _sbrk(int incr)
{
    char* prev;
    if (!g_brk) g_brk = g_heap;
    if (g_brk + incr > g_heap + sizeof(g_heap)) { errno = ENOMEM; return (void*)-1; }
    prev = g_brk;
    g_brk += incr;
    return prev;
}
