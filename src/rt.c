/* Minimal runtime shims so the program needs NO C runtime (works on a bare Windows 7). */
#include <stddef.h>

__attribute__((used)) void *memcpy(void *d, const void *s, size_t n)
{
    void *r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}

__attribute__((used)) void *memset(void *d, int c, size_t n)
{
    void *r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}

__attribute__((used)) void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd == ss || n == 0) return d;
    if (dd < ss || dd >= ss + n) {
        void *r = d;
        __asm__ volatile("rep movsb" : "+D"(dd), "+S"(ss), "+c"(n) : : "memory");
        return r;
    }
    dd += n - 1; ss += n - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld" : "+D"(dd), "+S"(ss), "+c"(n) : : "memory");
    return d;
}

/* 64-bit division helpers (32-bit x86 has no native 64-bit divide) */
static unsigned long long udivmod64(unsigned long long a, unsigned long long b, unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;
    int i;
    if (b == 0) { if (rem) *rem = a; return 0; }
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((a >> i) & 1ULL);
        if (r >= b) { r -= b; q |= (1ULL << i); }
    }
    if (rem) *rem = r;
    return q;
}

__attribute__((used)) unsigned long long __udivdi3(unsigned long long a, unsigned long long b)
{ return udivmod64(a, b, 0); }

__attribute__((used)) unsigned long long __umoddi3(unsigned long long a, unsigned long long b)
{ unsigned long long r; udivmod64(a, b, &r); return r; }

__attribute__((used)) long long __divdi3(long long a, long long b)
{
    int neg = 0; unsigned long long ua, ub, q;
    if (a < 0) { ua = (unsigned long long)(-a); neg ^= 1; } else ua = (unsigned long long)a;
    if (b < 0) { ub = (unsigned long long)(-b); neg ^= 1; } else ub = (unsigned long long)b;
    q = udivmod64(ua, ub, 0);
    return neg ? -(long long)q : (long long)q;
}

__attribute__((used)) long long __moddi3(long long a, long long b)
{
    int neg = (a < 0); unsigned long long ua, ub, r;
    ua = (a < 0) ? (unsigned long long)(-a) : (unsigned long long)a;
    ub = (b < 0) ? (unsigned long long)(-b) : (unsigned long long)b;
    udivmod64(ua, ub, &r);
    return neg ? -(long long)r : (long long)r;
}

/* stack probe for large frames (MSVC-style __chkstk / mingw __alloca) */
__asm__(
    ".text\n"
    ".globl __alloca\n"
    "__alloca:\n"
    ".globl ___chkstk\n"
    "___chkstk:\n"
    "    pushl %ecx\n"
    "    leal 8(%esp), %ecx\n"
    "    cmpl $0x1000, %eax\n"
    "    jb 2f\n"
    "1:\n"
    "    subl $0x1000, %ecx\n"
    "    orl $0, (%ecx)\n"
    "    subl $0x1000, %eax\n"
    "    cmpl $0x1000, %eax\n"
    "    ja 1b\n"
    "2:\n"
    "    subl %eax, %ecx\n"
    "    orl $0, (%ecx)\n"
    "    movl %esp, %eax\n"
    "    movl %ecx, %esp\n"
    "    movl (%eax), %ecx\n"
    "    movl 4(%eax), %eax\n"
    "    pushl %eax\n"
    "    ret\n"
);

/* never called (entry point is WinMainCRTStartup); only satisfies the toolchain's default startup object */
int __stdcall WinMain(void *a, void *b, char *c, int d) { (void)a; (void)b; (void)c; (void)d; return 0; }
