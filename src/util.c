#include "jb.h"

void *MAlloc(size_t n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
void  MFree(void *p)   { if (p) HeapFree(GetProcessHeap(), 0, p); }

int WLen(const WCHAR *s) { return lstrlenW(s); }

void WCopy(WCHAR *d, const WCHAR *s, int cap)
{
    if (cap <= 0) return;
    lstrcpynW(d, s, cap);
}

void WCat(WCHAR *d, const WCHAR *s, int cap)
{
    int n = lstrlenW(d);
    if (n >= cap - 1) return;
    lstrcpynW(d + n, s, cap - n);
}

/* append a path component, adding a backslash only if needed */
void WCatPath(WCHAR *d, const WCHAR *name, int cap)
{
    int n = lstrlenW(d);
    if (n > 0 && d[n - 1] != L'\\' && d[n - 1] != L'/') WCat(d, L"\\", cap);
    WCat(d, name, cap);
}

int WEqI(const WCHAR *a, const WCHAR *b) { return lstrcmpiW(a, b) == 0; }

int WStartsI(const WCHAR *s, const WCHAR *prefix)
{
    while (*prefix) {
        WCHAR a = *s, b = *prefix;
        if (a >= L'A' && a <= L'Z') a += 32;
        if (b >= L'A' && b <= L'Z') b += 32;
        if (a != b) return 0;
        s++; prefix++;
    }
    return 1;
}

u64 MulDivU64(u64 a, u64 b, u64 c)
{
    if (c == 0) return 0;
    /* avoid overflow for huge values by pre-dividing when needed */
    if (a != 0 && b > (0xFFFFFFFFFFFFFFFFULL / a)) return (a / c) * b;
    return (a * b) / c;
}

void FmtU64(u64 v, WCHAR *out)
{
    WCHAR tmp[24]; int n = 0, i;
    if (v == 0) { out[0] = L'0'; out[1] = 0; return; }
    while (v) { tmp[n++] = (WCHAR)(L'0' + (int)(v % 10)); v /= 10; }
    for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

void FmtComma(u64 v, WCHAR *out)
{
    WCHAR d[32], r[48]; int n, i, o = 0;
    FmtU64(v, d); n = lstrlenW(d);
    for (i = 0; i < n; i++) {
        if (i > 0 && ((n - i) % 3) == 0) r[o++] = L',';
        r[o++] = d[i];
    }
    r[o] = 0;
    lstrcpyW(out, r);
}

void FmtSize(u64 b, WCHAR *out)
{
    static const WCHAR *unit[] = { L"B", L"KB", L"MB", L"GB", L"TB", L"PB" };
    int u = 0; u64 div = 1; WCHAR a[32], f[8];
    if (b < 1024) { FmtU64(b, a); lstrcpyW(out, a); lstrcatW(out, L" B"); return; }
    while (u < 5 && b / div >= 1024) { div *= 1024; u++; }
    {
        u64 whole = b / div;
        u64 frac = ((b % div) * 100) / div;      /* two decimals */
        FmtU64(whole, a);
        lstrcpyW(out, a);
        if (whole < 100) {
            lstrcatW(out, L".");
            f[0] = (WCHAR)(L'0' + (int)(frac / 10)); f[1] = (WCHAR)(L'0' + (int)(frac % 10)); f[2] = 0;
            if (whole >= 10) f[1] = 0;
            lstrcatW(out, f);
        }
        lstrcatW(out, L" ");
        lstrcatW(out, unit[u]);
    }
}

void FmtHMS(u64 secs, WCHAR *out)
{
    unsigned h = (unsigned)(secs / 3600), m = (unsigned)((secs / 60) % 60), s = (unsigned)(secs % 60);
    wsprintfW(out, L"%02u:%02u:%02u", h, m, s);
}

void ErrText(DWORD code, WCHAR *out, int cap)
{
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, out, cap - 16, NULL);
    WCHAR num[16];
    while (n > 0 && (out[n - 1] == L'\r' || out[n - 1] == L'\n' || out[n - 1] == L' ' || out[n - 1] == L'.')) out[--n] = 0;
    wsprintfW(num, L" (error %u)", (unsigned)code);
    if (n == 0) { out[0] = 0; }
    lstrcatW(out, num);
}


/* ------------------------------------------------------------------ string builder */
void SBGrow(SB *s, int add)
{
    if (s->len + add + 1 <= s->cap) return;
    while (s->len + add + 1 > s->cap) s->cap = s->cap ? s->cap * 2 : 65536;
    s->p = s->p ? (WCHAR *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, s->p, s->cap * sizeof(WCHAR))
                : (WCHAR *)MAlloc(s->cap * sizeof(WCHAR));
}
void SBA(SB *s, const WCHAR *t)
{
    int n = lstrlenW(t);
    SBGrow(s, n);
    CopyMemory(s->p + s->len, t, (n + 1) * sizeof(WCHAR));
    s->len += n;
}
void SBC(SB *s, WCHAR c)
{
    SBGrow(s, 1);
    s->p[s->len++] = c; s->p[s->len] = 0;
}
void SBE(SB *s, const WCHAR *t)
{
    for (; *t; t++) {
        if (*t == L'&') SBA(s, L"&amp;");
        else if (*t == L'<') SBA(s, L"&lt;");
        else if (*t == L'>') SBA(s, L"&gt;");
        else if (*t == L'"') SBA(s, L"&quot;");
        else SBC(s, *t);
    }
}
void SBNum(SB *s, u64 v)
{
    WCHAR b[40]; FmtComma(v, b); SBA(s, b);
}

/* base64 of raw bytes into a WCHAR buffer (needs n*4/3 + 8 chars) */
void B64Enc(const BYTE *d, DWORD n, WCHAR *out)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    DWORD i; int o = 0;
    for (i = 0; i < n; i += 3) {
        DWORD v = (DWORD)d[i] << 16;
        if (i + 1 < n) v |= (DWORD)d[i + 1] << 8;
        if (i + 2 < n) v |= d[i + 2];
        out[o++] = (WCHAR)T[(v >> 18) & 63];
        out[o++] = (WCHAR)T[(v >> 12) & 63];
        out[o++] = i + 1 < n ? (WCHAR)T[(v >> 6) & 63] : L'=';
        out[o++] = i + 2 < n ? (WCHAR)T[v & 63] : L'=';
    }
    out[o] = 0;
}

/* friendly duration: "45 s", "12 min", "1 h 05 min" */
void FmtDur(u64 secs, WCHAR *out)
{
    unsigned h = (unsigned)(secs / 3600), m = (unsigned)((secs / 60) % 60), s = (unsigned)(secs % 60);
    if (secs < 60) wsprintfW(out, L"%u s", s ? s : 1);
    else if (h == 0) wsprintfW(out, L"%u min", m + (s >= 30 ? 1 : 0));
    else wsprintfW(out, L"%u h %02u min", h, m);
}


/* ------------------------------------------------------------------ diagnostics: breadcrumb log + crash report */
static WCHAR g_diagPath[MAX_PATH];
static volatile LONG g_crashing;

void Crumb(const WCHAR *what)
{
    HANDLE h; char buf[400]; WCHAR line[300]; DWORD w; int n;
    if (!g_diagPath[0]) return;
    wsprintfW(line, L"%u  %s\r\n", (unsigned)GetTickCount(), what);
    n = WideCharToMultiByte(CP_UTF8, 0, line, -1, buf, sizeof(buf) - 1, NULL, NULL);
    if (n <= 1) return;
    h = CreateFileW(g_diagPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    WriteFile(h, buf, (DWORD)(n - 1), &w, NULL);
    CloseHandle(h);
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep)
{
    WCHAR msg[900], mod[MAX_PATH]; HMODULE hm = NULL; DWORD64 dummy = 0; (void)dummy;
    if (InterlockedExchange(&g_crashing, 1)) return EXCEPTION_EXECUTE_HANDLER;
    mod[0] = 0;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)ep->ExceptionRecord->ExceptionAddress, &hm) && hm)
        GetModuleFileNameW(hm, mod, MAX_PATH);
    wsprintfW(msg, L"CRASH code=%08X address=%08X module=%s base=%08X rva=%08X thread=%u",
              (unsigned)ep->ExceptionRecord->ExceptionCode, (unsigned)(UINT_PTR)ep->ExceptionRecord->ExceptionAddress, mod,
              (unsigned)(UINT_PTR)hm, (unsigned)((UINT_PTR)ep->ExceptionRecord->ExceptionAddress - (UINT_PTR)hm), (unsigned)GetCurrentThreadId());
    Crumb(msg);
    wsprintfW(msg, L"Jon Bunch Data Backup hit an unexpected problem and has to close.\n\nNothing was changed on the customer's drive by this error.\n\n"
                   L"Details (please send these to support.jonbunch.com):\nError %08X at %08X  (%s)\n\nA log was saved to:\n%s",
              (unsigned)ep->ExceptionRecord->ExceptionCode, (unsigned)(UINT_PTR)ep->ExceptionRecord->ExceptionAddress,
              mod[0] ? mod : L"?", g_diagPath);
    MessageBoxW(NULL, msg, L"Jon Bunch Data Backup", MB_OK | MB_ICONERROR | MB_TOPMOST);
    return EXCEPTION_EXECUTE_HANDLER;
}

void DiagInit(void)
{
    WCHAR t[MAX_PATH];
    if (GetTempPathW(MAX_PATH, t) == 0) return;
    lstrcpyW(g_diagPath, t); WCatPath(g_diagPath, L"JonBunch_Backup_log.txt", MAX_PATH);
    DeleteFileW(g_diagPath);
    SetUnhandledExceptionFilter(CrashFilter);
    Crumb(L"start v1.1.1 (build with diagnostics)");
}
