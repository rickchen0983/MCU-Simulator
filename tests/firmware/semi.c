/* newlib 輸出改走 semihosting */
#include <stdint.h>
static int semi(int op, const void *arg) {
    register int r0 __asm("r0") = op; register const void *r1 __asm("r1") = arg;
    __asm volatile("bkpt 0xAB" : "+r"(r0) : "r"(r1) : "memory");
    return r0;
}
int _write(int fd, const char *p, int n) { uint32_t a[3] = {(uint32_t)fd, (uint32_t)p, (uint32_t)n}; semi(5, a); return n; }
void *_sbrk(int n) { extern char end; static char *p = &end; char *o = p; p += n; return o; }
int _close(int f) { (void)f; return -1; }
int _fstat(int f, void *s) { (void)f; ((int *)s)[1] = 020000; return 0; }
int _isatty(int f) { (void)f; return 1; }
int _lseek(int f, int o, int w) { (void)f; (void)o; (void)w; return 0; }
int _read(int f, char *p, int n) { (void)f; (void)p; (void)n; return 0; }
void _exit(int c) { (void)c; semi(0x18, (void *)0x20026); for (;;) {} }
int _kill(int a, int b) { (void)a; (void)b; return -1; }
int _getpid(void) { return 1; }
